// Licensed under GPLv2 or any later version. See misc/licenses/gplv2.txt.
package org.citra.citra_emu.utils

import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.Uri
import android.os.SystemClock
import java.io.File
import androidx.annotation.Keep
import androidx.core.app.NotificationCompat
import androidx.work.Data
import androidx.work.ForegroundInfo
import androidx.work.Worker
import androidx.work.WorkerParameters
import org.citra.citra_emu.NativeLibrary
import org.citra.citra_emu.R

@Keep
class CiaInstallWorker(private val context: Context, params: WorkerParameters) : Worker(context, params) {
    private val prefs = CiaQueue.prefs(context)
    private val key = id.toString()
    private val manager = context.getSystemService(NotificationManager::class.java)
    private val notification = NotificationCompat.Builder(
        context, context.getString(R.string.cia_install_notification_channel_id)
    ).setContentTitle(context.getString(R.string.install_cia_title))
        .setSmallIcon(R.drawable.ic_stat_notification_logo)
        .setOnlyAlertOnce(true)
        .setContentIntent(PendingIntent.getActivity(context, 0,
            Intent(context, CiaInstallerActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT))

    private var index = 0
    private var committing = false
    private var checkpoint = ""
    private var started = 0L
    private var notified = 0L
    private val cancelled get() = isStopped || prefs.getBoolean("$key/cancel", false)

    override fun getForegroundInfo() = ForegroundInfo(
        0xC1A0001, notification.setOngoing(true).build(),
        ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC
    )

    @Keep
    fun setProgressCallback(done: Long, total: Long): Boolean {
        if (cancelled || NativeLibrary.isRunning()) return false
        if (done < 0) {
            if (!CiaQueue.enterCommit(context, key)) return false
            committing = true
            update("commit")
            return true
        }
        val now = SystemClock.elapsedRealtime()
        if (done != total && now - notified < 500) return true
        notified = now
        val bps = (done.toDouble() * 1000 / (now - started).coerceAtLeast(1)).toLong()
        update(if (done == total) "verify" else "copy", done, total, bps)
        return !cancelled
    }

    private fun update(stage: String, done: Long = 0, total: Long = 0, bps: Long = 0) {
        val percent = (done.toDouble() * 100 / total.coerceAtLeast(1)).toInt().coerceIn(0, 99)
        runCatching {
            setProgressAsync(Data.Builder().putInt("position", index).putString("stage", stage)
                .putLong("done", done).putLong("total", total).putLong("bps", bps).build())
            if (stage == "commit") {
                notification.setContentText(context.ciaText("正在提交，停止仅影响后续项目",
                    "Committing. Stop applies to remaining items."))
            }
            manager.notify(0xC1A0001, notification.setProgress(100, percent, stage != "copy").build())
        }
    }

    private fun install(item: CiaItem): String {
        if (!DirectoryInitialization.areCitraDirectoriesReady()) return "directory"
        if (NativeLibrary.isRunning()) return "playing"
        if ((CiaDocuments.freeSpace() ?: Long.MAX_VALUE) < item.bytes) return "space"
        return try {
            CiaDocuments.open(context, Uri.parse(item.uri)) { path ->
                // Native code compares the full preview while holding the title lock.
                started = SystemClock.elapsedRealtime()
                notified = 0L
                val result = installCIA(path, item.info, checkpoint, "$key:$index")
                if (result == "failed" && cancelled && !committing) "cancel" else result
            }
        } catch (_: Exception) {
            "read"
        }
    }

    private fun halt(message: String, retry: Boolean = false): Result {
        prefs.edit().putString("$key/summary", message).commit()
        runCatching {
            manager.notify(0xC1A0002, notification.setOngoing(false).setAutoCancel(true)
                .setProgress(0, 0, false).setContentText(message).build())
        }
        return if (retry && runAttemptCount < 2 && !cancelled) Result.retry() else Result.failure()
    }

    override fun doWork(): Result {
        // Even a stopped request must reconcile a completed native commit.
        if (!cancelled) {
            try {
                setForegroundAsync(getForegroundInfo()).get()
            } catch (e: Exception) {
                android.util.Log.w("CiaInstall", "Foreground start failed", e)
                return halt(context.ciaText("无法启动前台安装，请回到应用重试",
                    "Cannot start foreground installation. Reopen the app and retry."), true)
            }
        }
        val lock = CiaQueue.directoryLock.readLock()
        if (!lock.tryLock()) return Result.retry()
        try {
            checkpoint = CiaQueue.journal(context)
            if (inputData.getString("directory")?.let { it != checkpoint } == true) {
                return halt(context.ciaText("用户目录已变更，请重新扫描", "User directory changed. Rescan."))
            }
            prefs.edit().remove("$key/committing").apply()
            val items = runCatching { CiaQueue.read(context, key) }.getOrElse {
                // Pre-Installer releases used only WorkData. Preserve the list for
                // manual review instead of silently overwriting an existing title.
                val old = inputData.getStringArray("CIA_FILES")
                if (!old.isNullOrEmpty()) {
                    CiaQueue.save(context, key, old.map { uri ->
                        CiaItem(uri, Uri.parse(uri).lastPathSegment.orEmpty(), "", "legacy")
                    })
                    CiaQueue.remember(context, key)
                }
                return halt(context.ciaText("旧队列或清单不可读，请重新扫描并确认",
                    "Old or unreadable queue. Rescan and confirm."))
            }
            return runBatch(items)
        } finally {
            prefs.edit().remove("$key/committing").apply()
            lock.unlock()
        }
    }

    private fun runBatch(items: List<CiaItem>): Result {
        var ok = 0
        var errors = 0
        val receipt = File("$checkpoint.receipt")
        val lastCommit = if (receipt.exists()) {
            runCatching {
                check(receipt.length() in 1L..80L)
                receipt.readText()
            }.getOrElse {
                return halt(context.ciaText("无法确认上次提交结果，请核对后重试",
                    "Cannot confirm previous commit. Check installed content before retrying."))
            }
        } else null
        val failedBases = mutableSetOf<String>()
        for ((i, item) in items.withIndex()) {
            if (lastCommit == "$key:$i" && prefs.getString("$key/$i", "") != "ok") {
                if (!prefs.edit().putString("$key/$i", "ok")
                        .putString("libraryRevision", "$key/$i").commit()) {
                    return halt(context.ciaText("无法保存上次安装记录", "Cannot save last install status."))
                }
            }
            if (prefs.getString("$key/$i", "") == "ok") {
                ok++
                continue
            }
            if (cancelled) continue
            index = i
            notification.setContentText(context.getString(R.string.cia_install_notification_installing,
                item.name, i + 1, items.size))
            committing = false
            val status = if (item.kind in 1..2 && item.group in failedBases) {
                "base_failed"
            } else {
                install(item)
            }
            if (item.kind == 0 && item.installed == -1 && status != "ok") {
                failedBases.add(item.group)
            }
            val change = prefs.edit().remove("$key/committing").putString("$key/$i", status)
            if (status == "ok") {
                ok++
                change.putString("libraryRevision", "$key/$i")
            } else if (status != "cancel") {
                errors++
            }
            if (!change.commit()) return halt(context.ciaText("无法保存安装记录，请检查空间",
                "Cannot save installation status. Check storage."))
            if (status == "playing" && !cancelled) {
                if (runAttemptCount < 2) {
                    update("paused")
                    return Result.retry()
                }
                return halt(context.ciaText("游戏启动，队列已暂停。退出游戏后重试未完成项",
                    "Game started. Close it and retry unfinished items."))
            }
            if (status == "recovery" || status == "journal" || status == "conflict") {
                return halt(context.ciaText("队列已停止。保留备份，检查存储空间和权限后重启应用",
                    "Queue stopped. Keep backups, check storage and permissions, then restart."))
            }
        }
        if (isStopped) return Result.failure()
        val skipped = items.size - ok - errors
        val summary = context.ciaText("完成 $ok · 失败 $errors · 未安装 $skipped",
            "Installed $ok · Failed $errors · Skipped $skipped")
        prefs.edit().putString("$key/summary", summary).commit()
        runCatching {
            manager.cancel(0xC1A0001)
            manager.notify(0xC1A0002, notification.setOngoing(false).setAutoCancel(true)
                .setProgress(0, 0, false).setContentText(summary).build())
        }
        return if (errors > 0) Result.failure() else Result.success()
    }

    private external fun installCIA(path: String, expected: String, journal: String, token: String): String
}

// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

package org.citra.citra_emu.features.updatechecker

import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInfo
import android.content.pm.PackageInstaller
import android.content.pm.PackageManager
import android.os.Build
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.citra.citra_emu.BuildConfig
import org.citra.citra_emu.R
import org.citra.citra_emu.features.settings.model.CitraSettings
import org.citra.citra_emu.features.settings.model.IntSetting
import org.citra.citra_emu.utils.BuildUtil
import org.citra.citra_emu.utils.Log

/**
 * This fork's releases on GitHub: the latest one, when it is newer than this app, with its notes
 * and its APK. A check runs once as the games list opens (when the setting says so) and on demand
 * from the home list; the APK is downloaded into the cache, checked to be this app, signed as
 * this app and a later build of it, and handed to the system installer, which asks the user
 * (UpdateInstallReceiver takes its answers).
 */
object UpdateChecker {
    private const val TAG = "[UpdateChecker]"
    private const val TIMEOUT_MS = 15_000

    /** Where the download of a release's APK is. */
    sealed interface Download {
        data object Idle : Download

        /** Bytes so far and in all (0: not known). */
        class Running(val done: Long, val total: Long) : Download

        /** The installer now owns cancellation. */
        data object Committing : Download

        class Failed(val reason: String) : Download

        /** The APK is with the system installer, which asks the user now. */
        data object HandedOver : Download
    }

    private val _available = MutableStateFlow<GpRelease?>(null)

    /** The newer release the last check found, or null. */
    val available: StateFlow<GpRelease?> = _available

    private val _checking = MutableStateFlow(false)

    /** A check is under way. */
    val checking: StateFlow<Boolean> = _checking

    private val _download = MutableStateFlow<Download>(Download.Idle)
    val download: StateFlow<Download> = _download

    private val startChecked = AtomicBoolean(false)

    // A download outlives the dialog that started it (a turn of the screen makes a new one)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var downloadJob: Job? = null

    val installedVersion: String get() = BuildConfig.VERSION_NAME.substringBefore("-gp-")

    /** Release candidates are looked for too: the update channel says Prerelease. */
    val candidatesWanted: Boolean
        get() = CitraSettings.activeSettings.get(IntSetting.UPDATE_CHECK_CHANNEL) == 1

    /** Only an explicit channel choice opts into prereleases. Network and JSON errors propagate. */
    suspend fun check(): GpRelease? {
        if (!BuildUtil.supportsGpUpdates || !_checking.compareAndSet(false, true)) return null
        try {
            val includeCandidates = candidatesWanted
            return withContext(Dispatchers.IO) {
                GpReleases.latest(
                    read(GpReleases.API), installedVersion, BuildUtil.isGpStandalone, includeCandidates
                )
            }.also { _available.value = it }
        } finally {
            _checking.value = false
        }
    }

    /**
     * The check as the games list opens: once a process, quietly (a failure is only logged).
     * Leftover downloads go first. The release found, or null.
     */
    suspend fun checkAtStart(context: Context): GpRelease? {
        if (!startChecked.compareAndSet(false, true)) {
            return null
        }
        return try {
            if (downloadJob?.isActive != true) {
                withContext(Dispatchers.IO) { File(context.cacheDir, "updates").deleteRecursively() }
            }
            check()
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            Log.warning("$TAG The check at start failed: $e")
            null
        }
    }

    /**
     * Downloads [release]'s APK and hands it to the system installer; [download] tells how far
     * it is. Nothing happens while a download runs.
     */
    fun startDownload(context: Context, release: GpRelease) {
        if (downloadJob?.isActive == true) return
        if (release != available.value || (release.candidate && !candidatesWanted)) {
            _download.value = Download.Failed(context.getString(R.string.update_check_again))
            return
        }
        val appContext = context.applicationContext
        _download.value = Download.Running(0, release.apkSize)
        downloadJob = scope.launch {
            try {
                val apk = fetch(appContext, release) { done, total ->
                    _download.value = Download.Running(done, total)
                }
                install(appContext, apk)
                _download.value = Download.HandedOver
            } catch (e: CancellationException) {
                _download.value = Download.Idle
                throw e
            } catch (e: Exception) {
                Log.warning("$TAG The update to ${release.name} failed: $e")
                _download.value = Download.Failed(e.message ?: e.javaClass.simpleName)
            }
        }
    }

    fun cancelDownload() {
        if (_download.value is Download.Running) downloadJob?.cancel()
    }

    /** A failure or a hand-over has been shown: the next download starts from nothing. */
    fun resetDownload() {
        if (_download.value !is Download.Running && _download.value != Download.Committing) {
            _download.value = Download.Idle
        }
    }

    private fun ByteArray.toHex(): String = joinToString("") { "%02x".format(it) }

    private fun open(url: String): HttpURLConnection =
        (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = TIMEOUT_MS
            readTimeout = TIMEOUT_MS
            instanceFollowRedirects = true // a release's file redirects to GitHub's file host
            setRequestProperty("User-Agent", "Azahar-RF-GP/$installedVersion (Android)")
        }

    private fun read(url: String): String {
        val connection = open(url)
        connection.setRequestProperty("Accept", "application/vnd.github+json")
        try {
            if (connection.responseCode != HttpURLConnection.HTTP_OK) {
                throw IOException("GitHub answered ${connection.responseCode}")
            }
            return connection.inputStream.bufferedReader().use { it.readText() }
        } finally {
            connection.disconnect()
        }
    }

    /**
     * The release's APK, downloaded into the cache and checked: the file GitHub tells of, this
     * app's package, signed as this app is, and a later build than this one. Cancelled with its
     * coroutine.
     */
    private suspend fun fetch(
        context: Context,
        release: GpRelease,
        progress: (Long, Long) -> Unit
    ): File = withContext(Dispatchers.IO) {
        val directory = File(context.cacheDir, "updates").apply {
            deleteRecursively()
            mkdirs()
        }
        val apk = File(directory, "update.apk")
        val part = File(directory, "update.apk.part")
        val digest = MessageDigest.getInstance("SHA-256")
        val connection = open(release.apkUrl)
        try {
            if (connection.responseCode != HttpURLConnection.HTTP_OK) {
                throw IOException("the download answered ${connection.responseCode}")
            }
            val total = release.apkSize
            var done = 0L
            var told = 0L
            connection.inputStream.use { input ->
                part.outputStream().use { output ->
                    val buffer = ByteArray(1 shl 16)
                    while (true) {
                        currentCoroutineContext().ensureActive()
                        val count = input.read(buffer)
                        if (count < 0) {
                            break
                        }
                        if (count > total - done) {
                            throw IOException(context.getString(R.string.update_error_other_file))
                        }
                        output.write(buffer, 0, count)
                        digest.update(buffer, 0, count)
                        done += count
                        if (done - told >= (1 shl 19)) {
                            told = done
                            progress(done, total)
                        }
                    }
                }
            }
            if (done != total) {
                throw IOException("the download stopped at $done of $total bytes")
            }
            progress(done, total)
        } finally {
            connection.disconnect()
        }
        if (digest.digest().toHex() != release.apkSha256) {
            throw IOException(context.getString(R.string.update_error_other_file))
        }
        if (!part.renameTo(apk)) {
            throw IOException("the download could not be kept")
        }
        verify(context, apk, release.name)
        apk
    }

    @Suppress("DEPRECATION")
    private fun signers(info: PackageInfo): Set<String> {
        val signing = info.signingInfo
        val signatures = when {
            signing == null -> info.signatures
            signing.hasMultipleSigners() -> signing.apkContentsSigners
            else -> signing.signingCertificateHistory
        }
        return signatures.orEmpty().map { it.toCharsString() }.toSet()
    }

    /** The APK is this app, signed with this app's key, and built after this app. */
    private fun verify(context: Context, apk: File, version: String) {
        val manager = context.packageManager
        // An archive's signing certificates come back empty on some versions of Android: the
        // older way of asking is tried then
        @Suppress("DEPRECATION")
        val flags = PackageManager.GET_SIGNING_CERTIFICATES or PackageManager.GET_SIGNATURES
        val theirs = manager.getPackageArchiveInfo(apk.path, flags)
            ?: throw IOException(context.getString(R.string.update_error_not_an_app))
        val ours = manager.getPackageInfo(context.packageName, flags)
        if (theirs.packageName != context.packageName) {
            throw IOException(
                context.getString(R.string.update_error_other_app, theirs.packageName)
            )
        }
        if (theirs.versionName?.substringBefore("-gp-") != version) {
            throw IOException(context.getString(R.string.update_error_other_file))
        }
        @Suppress("DEPRECATION")
        val theirSigners = signers(theirs).ifEmpty {
            manager.getPackageArchiveInfo(apk.path, PackageManager.GET_SIGNATURES)
                ?.let { signers(it) }.orEmpty()
        }
        if (theirSigners.isEmpty() || theirSigners != signers(ours)) {
            throw IOException(context.getString(R.string.update_error_other_key))
        }
        if (theirs.longVersionCode <= ours.longVersionCode) {
            throw IOException(context.getString(R.string.update_error_not_newer))
        }
    }

    /**
     * The APK to the system installer (a PackageInstaller session): it asks the user, then
     * replaces this app (UpdateInstallReceiver takes its answers).
     */
    private suspend fun install(context: Context, apk: File) = withContext(Dispatchers.IO) {
        val installer = context.packageManager.packageInstaller
        // What an earlier try left behind, never answered, would only take up room
        installer.mySessions.filter { it.appPackageName == context.packageName }.forEach {
            try {
                installer.abandonSession(it.sessionId)
            } catch (e: Exception) {
                Log.warning("$TAG An earlier install session could not be given up: $e")
            }
        }
        val parameters =
            PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL)
        parameters.setAppPackageName(context.packageName)
        parameters.setSize(apk.length())
        val id = installer.createSession(parameters)
        var committed = false
        try {
            installer.openSession(id).use { session ->
                session.openWrite("base.apk", 0, apk.length()).use { output ->
                    apk.inputStream().use { input ->
                        val buffer = ByteArray(1 shl 16)
                        while (true) {
                            currentCoroutineContext().ensureActive()
                            val count = input.read(buffer)
                            if (count < 0) break
                            output.write(buffer, 0, count)
                        }
                    }
                    session.fsync(output)
                }
                val flags = PendingIntent.FLAG_UPDATE_CURRENT or
                    (if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0)
                val answer = PendingIntent.getBroadcast(
                    context,
                    id,
                    Intent(context, UpdateInstallReceiver::class.java).setPackage(context.packageName),
                    flags
                )
                // Serialize the final cancellation decision with clicks on the dialog.
                withContext(Dispatchers.Main.immediate) {
                    currentCoroutineContext().ensureActive()
                    _download.value = Download.Committing
                }
                session.commit(answer.intentSender)
                committed = true
            }
        } finally {
            if (!committed) {
                try {
                    installer.abandonSession(id)
                } catch (e: Exception) {
                    Log.warning("$TAG Could not abandon update session $id: $e")
                }
            }
        }
        Log.info("$TAG ${apk.length()} bytes handed to the system installer, session $id")
    }
}

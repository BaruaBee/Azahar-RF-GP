// Licensed under GPLv3 or any later version
package org.citra.citra_emu.utils

import androidx.documentfile.provider.DocumentFile
import java.io.File
import java.io.InputStream
import org.citra.citra_emu.BuildConfig
import org.citra.citra_emu.CitraApplication
import org.citra.citra_emu.NativeLibrary

internal object CrashLogs {
    private val context get() = CitraApplication.appContext
    private val archive by lazy { CrashArchive(File(context.noBackupFilesDir, "compat1")) }

    private fun openLog(): InputStream? {
        if (!BuildUtil.isGooglePlayBuild) {
            val root = NativeLibrary.getUserDirectory()
            if (root.isBlank()) return null
            return File(root, "log/azahar_log.txt").inputStream()
        }
        val file = DocumentFile.fromTreeUri(context, PermissionsHandler.citraDirectory)
            ?.findFile("log")?.findFile("azahar_log.txt") ?: return null
        return context.contentResolver.openInputStream(file.uri)
    }

    private fun warn(error: Throwable) {
        android.util.Log.w("Azahar", "Compat1 log unavailable", error)
    }

    fun recover() {
        runCatching { archive.recover(::openLog) }.onFailure(::warn)
    }

    fun begin(title: Long): String? = runCatching {
        archive.begin(title, BuildConfig.VERSION_NAME)
    }.onFailure(::warn).getOrNull()

    fun finish(id: String?, error: Int) {
        if (id != null) runCatching { archive.finish(id, error, ::openLog) }.onFailure(::warn)
    }

    fun reports(): List<File> = runCatching { archive.reports() }.getOrDefault(emptyList())
}

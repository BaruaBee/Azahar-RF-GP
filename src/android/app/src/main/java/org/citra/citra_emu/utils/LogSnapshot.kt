// Licensed under GPLv3 or any later version

package org.citra.citra_emu.utils

import java.io.File
import java.io.IOException
import java.io.InputStream

/** Copy the selected session so a receiver can read it even after log rotation. */
internal fun createLogSnapshot(
    cacheDir: File,
    gameLaunched: Boolean,
    open: (String) -> InputStream?
): File? {
    val current = "azahar_log.txt"
    // After a restart the previous session can contain a crash. Once a game starts,
    // never silently send an unrelated session if the current file is unreadable.
    val names = if (gameLaunched) listOf(current) else listOf("azahar_log.old.txt", current)
    val dir = File(cacheDir, "shared-logs")
    if (!dir.isDirectory && !dir.mkdirs()) return null
    dir.listFiles()?.filter { it.isFile }?.sortedByDescending { it.lastModified() }
        ?.drop(2)?.forEach { it.delete() }

    for (name in names) {
        val snapshot = File.createTempFile(name.removeSuffix(".txt") + "-", ".txt", dir)
        var complete = false
        try {
            val bytes = open(name)?.use { input ->
                snapshot.outputStream().use { output -> input.copyTo(output) }
            } ?: 0L
            if (bytes > 0L) {
                complete = true
                return snapshot
            }
        } catch (_: IOException) {
            // The previous file may have disappeared during rotation.
        } catch (_: SecurityException) {
            // Storage providers may deny individual documents.
        } finally {
            if (!complete) snapshot.delete()
        }
    }
    return null
}

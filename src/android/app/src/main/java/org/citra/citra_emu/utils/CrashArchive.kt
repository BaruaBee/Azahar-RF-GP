// Licensed under GPLv3 or any later version
package org.citra.citra_emu.utils

import java.io.File
import java.io.FileOutputStream
import java.io.InputStream
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.UUID

/** Private, bounded snapshots. Never perform file operations from a fatal signal handler. */
internal class CrashArchive(private val dir: File) {
    private val marker = File(dir, "running")
    private var active: String? = null

    @Synchronized
    fun begin(title: Long, version: String): String {
        dir.mkdirs()
        val id = "${System.currentTimeMillis()}-${UUID.randomUUID()}"
        publish(marker) {
            it.write(("session=$id\nversion=$version\ntitle=%016X\n".format(title)).toByteArray())
        }
        active = id
        return id
    }

    @Synchronized
    fun recover(open: () -> InputStream?) {
        if (active == null && marker.isFile) save("interrupted (cause unknown)", open)
    }

    @Synchronized
    fun finish(id: String, error: Int, open: () -> InputStream?) {
        if (id != active) return
        active = null
        if (error == 0) {
            marker.delete()
            return
        }
        save(when (error) {
            1001 -> "Vulkan device lost"
            1002 -> "Vulkan capacity or allocation failure"
            1003 -> "graphics driver error"
            1004 -> "Vulkan initialization failed"
            1005 -> "host memory allocation failed"
            1006 -> "host system error"
            1007 -> "emulation runtime error"
            1101 -> "savestate restore failed after teardown"
            1102 -> "fatal emulation core error"
            else -> "unclassified error $error"
        }, open)
    }

    @Synchronized
    fun reports(): List<File> = dir.listFiles().orEmpty()
        .filter { it.isFile && it.name.startsWith("compat-") && it.extension == "txt" }
        .sortedByDescending { it.lastModified() }

    private fun save(reason: String, open: () -> InputStream?) {
        val info = marker.readText()
        val report = File(dir, "compat-${System.currentTimeMillis()}-${UUID.randomUUID()}.txt")
        val tail = runCatching { open()?.use { readTail(it) } }.getOrNull()
        publish(report) {
            it.write(("[Compat1] $reason\n$info\n").toByteArray())
            it.write(tail?.takeIf { bytes -> bytes.isNotEmpty() }
                ?: "No flushed log available.\n".toByteArray())
        }
        marker.delete()
        reports().filter { it != report }.drop(2).forEach { it.delete() }
    }

    private fun publish(dest: File, write: (FileOutputStream) -> Unit) {
        val tmp = File.createTempFile("session-", ".tmp", dir)
        try {
            FileOutputStream(tmp).use { write(it); it.fd.sync() }
            Files.move(tmp.toPath(), dest.toPath(), StandardCopyOption.ATOMIC_MOVE,
                StandardCopyOption.REPLACE_EXISTING)
        } finally {
            tmp.delete()
        }
    }

    private fun readTail(input: InputStream): ByteArray {
        val size = 512 * 1024
        val ring = ByteArray(size)
        if (input is java.io.FileInputStream) {
            runCatching { input.channel.position((input.channel.size() - size).coerceAtLeast(0L)) }
        }
        var pos = 0
        var full = false
        while (true) {
            val count = input.read(ring, pos, size - pos)
            if (count <= 0) break
            pos += count
            if (pos == size) {
                pos = 0
                full = true
            }
        }
        if (!full) return ring.copyOf(pos)
        return ring.copyOfRange(pos, size) + ring.copyOfRange(0, pos)
    }
}

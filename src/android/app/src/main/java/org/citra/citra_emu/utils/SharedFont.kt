// Licensed under GPLv3 or any later version
package org.citra.citra_emu.utils

import android.content.Context
import android.net.Uri
import android.util.AtomicFile
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.File
import java.io.InputStream
import org.citra.citra_emu.NativeLibrary

object SharedFont {
    private const val MAX_SIZE = 0x332000
    private const val SUPPLEMENT_START = 8192 + 9 * 32768
    private const val SUPPLEMENT_SIZE = (96 - 9) * 32768

    private fun importedFile(context: Context) =
        AtomicFile(File(context.noBackupFilesDir, "font1-shared.bin"))

    // A document provider may report an unknown or incorrect size.
    private fun readBounded(input: InputStream): ByteArray? {
        val output = ByteArrayOutputStream()
        val buffer = ByteArray(32768)
        while (true) {
            val n = input.read(buffer)
            if (n < 0) break
            if (n == 0 || n > MAX_SIZE - output.size()) return null
            output.write(buffer, 0, n)
        }
        return output.toByteArray()
    }

    // The private copy is a regular file. Read it once into a bounded buffer.
    private fun readPrivateCopy(file: AtomicFile): ByteArray? = file.openRead().use { stream ->
        val size = stream.channel.size()
        if (size !in 1L..MAX_SIZE.toLong()) return null
        val data = ByteArray(size.toInt())
        DataInputStream(stream).readFully(data)
        if (stream.read() == -1) data else null
    }

    @Synchronized
    fun importFile(context: Context, uri: Uri): Boolean {
        try {
            val bytes = context.contentResolver.openInputStream(uri)?.use { readBounded(it) }
                ?: return false
            if (!NativeLibrary.validateSharedFont(bytes)) return false
            val target = importedFile(context)
            val stream = target.startWrite()
            try {
                stream.write(bytes)
                stream.fd.sync()
                target.finishWrite(stream)
            } catch (e: Exception) {
                target.failWrite(stream)
                throw e
            }
            return readPrivateCopy(target)?.contentEquals(bytes) == true
        } catch (_: Exception) {
            return false
        }
    }

    fun read(context: Context, imported: Boolean): ByteArray? {
        try {
            if (imported) return synchronized(this) {
                readPrivateCopy(importedFile(context))
            }
            // CFNT declares its full size at offset 12. Avoid growing/copying a
            // ByteArrayOutputStream for each load of the bundled font.
            val base = DataInputStream(context.assets.open("font1/base.bcfnt")).use {
                val header = ByteArray(20)
                it.readFully(header)
                val size = java.nio.ByteBuffer.wrap(header)
                    .order(java.nio.ByteOrder.LITTLE_ENDIAN).getInt(12)
                if (size !in (SUPPLEMENT_START + SUPPLEMENT_SIZE)..(MAX_SIZE - 128)) return null
                val data = ByteArray(size)
                header.copyInto(data)
                it.readFully(data, header.size, size - header.size)
                if (it.read() != -1) return null
                data
            }
            DataInputStream(context.assets.open("font1/supplement.a4")).use {
                it.readFully(base, SUPPLEMENT_START, SUPPLEMENT_SIZE)
                if (it.read() != -1) return null
            }
            return base
        } catch (_: Exception) {
            return null
        }
    }
}

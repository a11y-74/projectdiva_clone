package org.comfy.port

import android.media.MediaCodec
import android.media.MediaFormat
import android.media.MediaMuxer
import java.io.BufferedInputStream
import java.io.DataInputStream
import java.io.EOFException
import java.io.File
import java.io.InputStream
import java.nio.ByteBuffer

/**
 * CRI USM -> VP9 WebM, video only. Audio is always the song's OGG on AAudio.
 * The supplied MegaMix+ sample uses a standard DKIF/VP90 elementary stream.
 * Unsupported USM codecs fail explicitly rather than playing a blank movie.
 */
internal object UsmVideo {
    private fun le16(b: ByteArray, p: Int): Int =
        (b[p].toInt() and 255) or ((b[p + 1].toInt() and 255) shl 8)

    private fun le32(b: ByteArray, p: Int): Long =
        (0..3).fold(0L) { v, i -> v or ((b[p + i].toLong() and 255) shl (i * 8)) }

    private fun le64(b: ByteArray, p: Int): Long =
        (0..7).fold(0L) { v, i -> v or ((b[p + i].toLong() and 255) shl (i * 8)) }

    private fun skipFully(input: DataInputStream, length: Long) {
        require(length >= 0)
        var left = length
        while (left > 0) {
            val skipped = input.skipBytes(left.coerceAtMost(Int.MAX_VALUE.toLong()).toInt())
            if (skipped <= 0) {
                if (input.read() < 0) throw EOFException("Обрезан USM")
                left--
            } else left -= skipped
        }
    }

    private fun extractIvf(source: InputStream, output: File) {
        DataInputStream(BufferedInputStream(source, 256 * 1024)).use { input ->
            output.outputStream().buffered(256 * 1024).use { ivf ->
                val header = ByteArray(32)
                var first = true
                while (true) {
                    try { input.readFully(header) }
                    catch (_: EOFException) { break }
                    val magic = String(header, 0, 4, Charsets.US_ASCII)
                    if (first) require(magic == "CRID") { "Неизвестный формат USM" }
                    first = false
                    val size = ByteBuffer.wrap(header, 4, 4).int.toLong() and 0xffffffffL
                    val offset = ((header[8].toInt() and 255) shl 8) or
                        (header[9].toInt() and 255)
                    val padding = ((header[10].toInt() and 255) shl 8) or
                        (header[11].toInt() and 255)
                    val flags = ((header[14].toInt() and 255) shl 8) or
                        (header[15].toInt() and 255)
                    val payload = size - offset - padding
                    require(size >= 24 && size <= 64L * 1024 * 1024 &&
                        offset >= 24 && payload >= 0) { "Повреждён блок USM" }
                    skipFully(input, (offset - 24).toLong())
                    if (magic == "@SFV" && flags and 3 == 0 && header[12].toInt() == 0) {
                        var left = payload
                        val buffer = ByteArray(256 * 1024)
                        while (left > 0) {
                            val n = input.read(buffer, 0, minOf(left, buffer.size.toLong()).toInt())
                            if (n < 0) throw EOFException("Обрезан видеопоток USM")
                            ivf.write(buffer, 0, n)
                            left -= n
                        }
                    } else skipFully(input, payload)
                    skipFully(input, padding.toLong())
                }
            }
        }
        check(output.length() > 44) { "USM не содержит видеодорожки" }
    }

    private fun muxVp9(ivf: File, output: File) {
        DataInputStream(BufferedInputStream(ivf.inputStream(), 256 * 1024)).use { input ->
            val header = ByteArray(32)
            input.readFully(header)
            require(String(header, 0, 4, Charsets.US_ASCII) == "DKIF" &&
                String(header, 8, 4, Charsets.US_ASCII) == "VP90") {
                "USM содержит неподдерживаемый видеокодек (ожидался VP9)"
            }
            val width = le16(header, 12)
            val height = le16(header, 14)
            val rate = le32(header, 16)
            val scale = le32(header, 20)
            require(width in 1..8192 && height in 1..8192 && rate > 0 && scale > 0)
            val format = MediaFormat.createVideoFormat(
                MediaFormat.MIMETYPE_VIDEO_VP9, width, height)
            val muxer = MediaMuxer(output.absolutePath, MediaMuxer.OutputFormat.MUXER_OUTPUT_WEBM)
            var started = false
            try {
                val track = muxer.addTrack(format)
                muxer.start()
                started = true
                var frame = ByteArray(256 * 1024)
                val frameHeader = ByteArray(12)
                var count = 0
                while (true) {
                    try { input.readFully(frameHeader) }
                    catch (_: EOFException) { break }
                    val size = le32(frameHeader, 0)
                    require(size in 1..(16L * 1024 * 1024)) { "Некорректный кадр IVF" }
                    if (frame.size < size) frame = ByteArray(size.toInt())
                    input.readFully(frame, 0, size.toInt())
                    val info = MediaCodec.BufferInfo()
                    val timestamp = le64(frameHeader, 4)
                    info.set(0, size.toInt(), timestamp * scale * 1_000_000L / rate,
                        if (frame[0].toInt() and 0x04 == 0) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0)
                    muxer.writeSampleData(track, ByteBuffer.wrap(frame, 0, size.toInt()), info)
                    count++
                }
                check(count > 0) { "В USM нет кадров" }
            } finally {
                if (started) muxer.stop()
                muxer.release()
            }
        }
    }

    fun prepare(source: InputStream, destination: File): File {
        if (destination.isFile && destination.length() > 1024) {
            source.close()
            return destination
        }
        destination.parentFile?.mkdirs()
        val ivf = File(destination.parentFile, destination.name + ".ivf.partial")
        val partial = File(destination.parentFile, destination.name + ".partial")
        try {
            extractIvf(source, ivf)
            muxVp9(ivf, partial)
            check(partial.renameTo(destination)) { "Не удалось сохранить подготовленное видео" }
            return destination
        } finally {
            ivf.delete()
            partial.delete()
        }
    }
}

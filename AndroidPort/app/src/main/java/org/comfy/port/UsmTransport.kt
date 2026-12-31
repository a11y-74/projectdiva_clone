package org.comfy.port

import java.io.OutputStream
import java.nio.ByteBuffer

/** Single video PID with PCR and PTS from the USM clock. Audio is played separately. */
internal class UsmTransport(private val out: OutputStream, private val codec: Int) {
    private var videoCounter = 0
    private var tables = 0
    private val packet = ByteArray(188)

    private fun section(pid: Int, vararg bytes: Int) {
        packet.fill(-1)
        val buffer = ByteBuffer.wrap(packet)
        buffer.putInt(0x47400010 or (pid shl 8) or (tables and 15))
        buffer.put(0)
        var crc = -1
        for (b in bytes) {
            buffer.put(b.toByte())
            crc = crc xor (b shl 24)
            repeat(8) { crc = (crc shl 1) xor (if (crc < 0) 0x04c11db7 else 0) }
        }
        buffer.putInt(crc)
        out.write(packet)
    }

    fun write(data: ByteArray, pts: Long, refresh: Boolean) {
        if (refresh) {
            section(0, 0, 0xb0, 13, 0, 1, 0xc1, 0, 0, 0, 1, 0xe1, 0)
            section(256, 2, 0xb0, 18, 0, 1, 0xc1, 0, 0, 0xe1, 1, 0xf0, 0,
                codec, 0xe1, 1, 0xf0, 0)
            tables++
        }
        var pos = 0
        while (pos < data.size) {
            val first = pos == 0
            val size = minOf(if (first) 162 else 184, data.size - pos)
            val pad = 184 - size - if (first) 14 else 0
            packet[0] = 0x47
            packet[1] = if (first) 0x41 else 1
            packet[2] = 1
            packet[3] = ((if (pad > 0) 0x30 else 0x10) or (videoCounter++ and 15)).toByte()
            if (pad > 0) packet[4] = (pad - 1).toByte()
            if (pad > 1) {
                packet[5] = if (first) 0x10 else 0
                packet.fill(-1, 6, 4 + pad)
            }
            if (first) {
                val b = ByteBuffer.wrap(packet)
                b.position(6)
                b.putInt((pts ushr 1).toInt())
                b.put((((pts and 1) shl 7) or 0x7e).toByte()).put(0)
                b.position(4 + pad)
                b.putInt(0x1e0).putShort(0).putShort(0x8080.toShort()).put(5)
                b.put((0x21 or ((pts ushr 29).toInt() and 14)).toByte())
                b.putShort(((pts ushr 14).toInt() and 0xfffe or 1).toShort())
                b.putShort(((pts shl 1).toInt() or 1).toShort())
            }
            data.copyInto(packet, 188 - size, pos, pos + size)
            out.write(packet)
            pos += size
        }
    }
}

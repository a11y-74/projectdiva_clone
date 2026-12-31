package org.comfy.port

import android.content.Context
import android.media.AudioFormat
import android.media.MediaCodec
import android.media.MediaExtractor
import android.media.MediaFormat
import android.net.Uri
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Normalize short picker clips to the PCM16 WAV format used by the native mixer. */
internal object SfxImport {
    fun decode(context: Context, uri: Uri, target: File) {
        val source = MediaExtractor()
        try {
            source.setDataSource(context, uri, null)
            val track = (0 until source.trackCount).first {
                source.getTrackFormat(it).getString(MediaFormat.KEY_MIME)?.startsWith("audio/") == true
            }
            source.selectTrack(track)
            val format = source.getTrackFormat(track)
            if (format.containsKey(MediaFormat.KEY_DURATION))
                require(format.getLong(MediaFormat.KEY_DURATION) <= 30_000_000L)
            val decoder = MediaCodec.createDecoderByType(format.getString(MediaFormat.KEY_MIME)!!)
            try {
                decoder.configure(format, null, null, 0)
                decoder.start()
                val pcm = ByteArrayOutputStream()
                val info = MediaCodec.BufferInfo()
                var ended = false
                var idle = 0
                while (true) {
                    check(idle++ < 500)
                    if (!ended) {
                        val slot = decoder.dequeueInputBuffer(10000)
                        if (slot >= 0) {
                            val n = source.readSampleData(decoder.getInputBuffer(slot)!!, 0)
                            ended = n < 0
                            decoder.queueInputBuffer(slot, 0, maxOf(n, 0), maxOf(source.sampleTime, 0L),
                                if (ended) MediaCodec.BUFFER_FLAG_END_OF_STREAM else 0)
                            if (!ended) source.advance()
                        }
                    }
                    val slot = decoder.dequeueOutputBuffer(info, 10000)
                    if (slot < 0) continue
                    idle = 0
                    if (info.size > 0 && info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG == 0) {
                        require(pcm.size() + info.size <= 30 * 192000 * 4)
                        val data = ByteArray(info.size)
                        decoder.getOutputBuffer(slot)!!.get(data)
                        pcm.write(data)
                    }
                    decoder.releaseOutputBuffer(slot, false)
                    if (info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0) break
                }
                val output = decoder.outputFormat
                val channels = output.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
                val rate = output.getInteger(MediaFormat.KEY_SAMPLE_RATE)
                require(channels in 1..2 && rate in 8000..192000)
                require(!output.containsKey(MediaFormat.KEY_PCM_ENCODING) ||
                    output.getInteger(MediaFormat.KEY_PCM_ENCODING) == AudioFormat.ENCODING_PCM_16BIT)
                val stride = 2 * channels
                require(pcm.size() in 1..(30 * rate * stride) && pcm.size() % stride == 0)
                val header = ByteBuffer.allocate(44).order(ByteOrder.LITTLE_ENDIAN)
                    .put("RIFF".toByteArray()).putInt(36 + pcm.size()).put("WAVEfmt ".toByteArray())
                    .putInt(16).putShort(1).putShort(channels.toShort()).putInt(rate)
                    .putInt(rate * stride).putShort(stride.toShort()).putShort(16)
                    .put("data".toByteArray()).putInt(pcm.size())
                target.outputStream().use { it.write(header.array()); pcm.writeTo(it) }
            } finally { decoder.release() }
        } finally { source.release() }
    }
}

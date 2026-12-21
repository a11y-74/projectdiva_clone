package org.comfy.port

import android.content.Context
import android.media.AudioManager

/** Music and predecoded SFX share one native Float32 AAudio stream. */
class ButtonSoundPlayer(private val context: Context, captureSafe: Boolean = true) {
    private external fun create(rate: Int, burst: Int, captureSafe: Boolean): Long
    private external fun setCaptureSafe(handle: Long, enabled: Boolean)
    private external fun decodeFd(handle: Long, fd: Int): Long
    private external fun decode(handle: Long, bytes: ByteArray): Long
    private external fun install(handle: Long, song: Long)
    private external fun discard(song: Long)
    private external fun event(handle: Long, type: Int, slot: Int, index: Int, volume: Float, name: String)
    private external fun position(handle: Long, eventNs: Long): Double
    private external fun seek(handle: Long, seconds: Double)
    private external fun play(handle: Long, playing: Boolean)
    private external fun volumes(handle: Long, bgm: Float, buttons: Float, effects: Float)
    private external fun vocals(handle: Long, enabled: Boolean)
    private external fun service(handle: Long): Boolean
    private external fun metronome(handle: Long, enabled: Boolean)
    private external fun destroy(handle: Long)

    private val manager = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
    private var handle = create(
        manager.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE)?.toIntOrNull() ?: 48000,
        manager.getProperty(AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER)?.toIntOrNull() ?: 192,
        captureSafe
    ).also { check(it != 0L) { context.getString(R.string.native_audio_open_failed) } }

    fun setCaptureSafeMode(enabled: Boolean) {
        if (handle != 0L) setCaptureSafe(handle, enabled)
    }

    // decodeSong runs on the loader, all other methods on the UI thread.
    // The activity joins its loader before releasing this object.
    fun decodeLocalSong(uri: android.net.Uri): Long =
        context.contentResolver.openFileDescriptor(uri, "r")?.use { decodeFd(handle, it.fd) } ?: 0L
    fun decodeSong(bytes: ByteArray): Long = decode(handle, bytes)
        .also { check(it != 0L) { context.getString(R.string.ogg_decode_failed) } }
    fun installSong(song: Long) = install(handle, song)
    fun discardSong(song: Long) = discard(song)
    fun positionSeconds(eventNs: Long = 0L): Double = position(handle, eventNs)
    fun seekSeconds(seconds: Double) = seek(handle, seconds)
    fun setPlaying(playing: Boolean) = play(handle, playing)
    fun setVolumes(bgm: Float, buttons: Float, effects: Float) = volumes(handle, bgm, buttons, effects)
    fun setVocalsEnabled(enabled: Boolean) = vocals(handle, enabled)
    fun service(): Boolean = service(handle)
    fun setMetronome(enabled: Boolean) = metronome(handle, enabled)

    fun onEvent(record: String, buttonVolume: Float = 1f, seVolume: Float = 1f) {
        val parts = record.split('|', limit = 5)
        if (parts.size != 5 || handle == 0L) return
        // Gains are set once on the unified mixer, not multiplied twice here.
        event(handle, parts[0].toInt(), parts[1].toInt(), parts[2].toInt(),
            parts[3].toFloat(), parts[4])
    }

    fun release() {
        if (handle == 0L) return
        destroy(handle)
        handle = 0L
    }
}

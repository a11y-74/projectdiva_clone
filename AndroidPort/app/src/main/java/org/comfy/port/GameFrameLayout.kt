package org.comfy.port

/** Storage contract for GameJni.cpp; each section occurs exactly once. */
internal class GameFrameLayout(frame: FloatArray) {
    val targets = 32
    val trails: Int
    val syncLines: Int
    val buttons: Int
    val hits: Int

    init {
        require(frame.size >= targets) { "Truncated game frame header" }
        fun count(index: Int): Int {
            val value = frame[index]
            require(value.isFinite() && value >= 0f && value <= 1_000_000f &&
                value == value.toInt().toFloat()) { "Invalid game frame count" }
            return value.toInt()
        }
        trails = targets + count(3) * 12
        syncLines = trails + count(4) * 12
        buttons = syncLines + count(5) * 20
        hits = buttons + count(6) * 9
        require(hits + count(7) * 10 == frame.size) { "Invalid game frame sections" }
    }
}

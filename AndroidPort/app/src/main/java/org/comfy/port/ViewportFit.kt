package org.comfy.port

/** One 16:9 viewport shared by the movie, GLES content and touch coordinates. */
internal data class ViewportFit(val left: Int, val top: Int, val width: Int, val height: Int) {
    fun contains(x: Float, y: Float): Boolean =
        x >= left && x < left + width && y >= top && y < top + height

    fun gameX(x: Float): Float = (x - left) * 1920f / width
    fun gameY(y: Float): Float = (y - top) * 1080f / height

    companion object {
        fun calculate(screenWidth: Int, screenHeight: Int, reservedLeft: Int = 0): ViewportFit {
            require(screenWidth > 0 && screenHeight > 0)
            require(reservedLeft in 0 until screenWidth)
            val availableWidth = screenWidth - reservedLeft
            val fitByHeight = availableWidth.toLong() * 9 > screenHeight.toLong() * 16
            val width = if (fitByHeight) (screenHeight.toLong() * 16 / 9).toInt() else availableWidth
            val height = if (fitByHeight) screenHeight else (availableWidth.toLong() * 9 / 16).toInt()
            return ViewportFit(reservedLeft + (availableWidth - width) / 2,
                (screenHeight - height) / 2, width, height)
        }
    }
}

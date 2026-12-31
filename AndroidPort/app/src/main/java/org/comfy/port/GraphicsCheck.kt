package org.comfy.port

internal object GraphicsCheck {
    init {
        runCatching { System.loadLibrary("comfy_android") }
    }

    private external fun nativeRun(preferAngle: Boolean): String
    private external fun nativePrecompileShaders(cacheDir: String, preferAngle: Boolean): Int

    fun run(preferAngle: Boolean = false): String {
        return runCatching { nativeRun(preferAngle) }
            .getOrElse { "Could not run native ANGLE/GLES3 check: ${it.message}" }
    }

    fun precompileShaders(cacheDir: String, preferAngle: Boolean = false): Int {
        return runCatching { nativePrecompileShaders(cacheDir, preferAngle) }.getOrDefault(0)
    }
}

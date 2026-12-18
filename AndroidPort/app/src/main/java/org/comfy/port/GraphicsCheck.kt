package org.comfy.port

internal object GraphicsCheck {
    init {
        runCatching { System.loadLibrary("comfy_android") }
    }

    fun preferAngle(context: android.content.Context) =
        context.getSharedPreferences("graphics", 0).getBoolean("angle", true)

    fun setAngle(context: android.content.Context, enabled: Boolean) {
        context.getSharedPreferences("graphics", 0).edit().putBoolean("angle", enabled).apply()
    }

    private external fun nativeRun(preferAngle: Boolean): String
    private external fun nativePrecompileShaders(cacheDir: String, preferAngle: Boolean): Int

    fun run(preferAngle: Boolean = true): String {
        return runCatching { nativeRun(preferAngle) }
            .getOrElse { "Could not run native ANGLE/GLES3 check: ${it.message}" }
    }

    fun precompileShaders(cacheDir: String, preferAngle: Boolean = true): Int {
        return runCatching { nativePrecompileShaders(cacheDir, preferAngle) }.getOrDefault(0)
    }
}

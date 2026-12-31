package org.comfy.port

object NativeRar {
    interface ProgressListener {
        fun onProgress(count: Int)
    }

    init {
        System.loadLibrary("comfy_android")
    }

    @JvmStatic
    external fun nativeListEntries(path: String): Array<String>

    @JvmStatic
    external fun nativeExtract(
        path: String,
        destDir: String,
        stripPrefix: String,
        listener: ProgressListener?
    ): Int
}

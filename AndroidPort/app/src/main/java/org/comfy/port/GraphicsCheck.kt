package org.comfy.port

import android.opengl.EGL14
import android.opengl.GLES30

internal object GraphicsCheck {
    fun run(): String {
        val display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        if (display == EGL14.EGL_NO_DISPLAY || !EGL14.eglInitialize(display, null, 0, null, 0))
            return "Could not start the graphics driver."
        var context = EGL14.EGL_NO_CONTEXT
        var surface = EGL14.EGL_NO_SURFACE
        try {
            val configs = arrayOfNulls<android.opengl.EGLConfig>(1)
            val count = IntArray(1)
            val attributes = intArrayOf(
                EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                EGL14.EGL_RENDERABLE_TYPE, 0x40,
                EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8,
                EGL14.EGL_DEPTH_SIZE, 24, EGL14.EGL_NONE
            )
            if (!EGL14.eglChooseConfig(display, attributes, 0, configs, 0, configs.size, count, 0) || count[0] == 0)
                return "An OpenGL ES 3 context is unavailable."
            val config = configs[0] ?: return "No compatible framebuffer configuration."
            context = EGL14.eglCreateContext(display, config, EGL14.EGL_NO_CONTEXT,
                intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE), 0)
            surface = EGL14.eglCreatePbufferSurface(display, config,
                intArrayOf(EGL14.EGL_WIDTH, 640, EGL14.EGL_HEIGHT, 360, EGL14.EGL_NONE), 0)
            if (!EGL14.eglMakeCurrent(display, surface, surface, context))
                return "Could not create an off-screen OpenGL ES framebuffer."
            val major = IntArray(1)
            val minor = IntArray(1)
            GLES30.glGetIntegerv(GLES30.GL_MAJOR_VERSION, major, 0)
            GLES30.glGetIntegerv(GLES30.GL_MINOR_VERSION, minor, 0)
            val renderer = GLES30.glGetString(GLES30.GL_RENDERER) ?: "Unknown GPU"
            val version = GLES30.glGetString(GLES30.GL_VERSION)
            GLES30.glClearColor(0.25f, 0.5f, 0.75f, 1f)
            GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT or GLES30.GL_DEPTH_BUFFER_BIT)
            val pixel = java.nio.ByteBuffer.allocateDirect(4)
            GLES30.glReadPixels(0, 0, 1, 1, GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, pixel)
            val rendered = GLES30.glGetError() == GLES30.GL_NO_ERROR && (pixel.get(1).toInt() and 255) in 124..132
            val minimum = major[0] > 3 || (major[0] == 3 && minor[0] >= 1)
            val status = when {
                !rendered -> "Off-screen drawing failed."
                !minimum -> "Off-screen drawing passed. OpenGL ES 3.1 is unavailable."
                else -> "Off-screen drawing passed. OpenGL ES 3.1 or newer is available."
            }
            return "$renderer\n$version\n\n$status\nFull 3D PV performance requires the mobile renderer."
        } finally {
            EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
            if (surface != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(display, surface)
            if (context != EGL14.EGL_NO_CONTEXT) EGL14.eglDestroyContext(display, context)
            EGL14.eglTerminate(display)
        }
    }
}

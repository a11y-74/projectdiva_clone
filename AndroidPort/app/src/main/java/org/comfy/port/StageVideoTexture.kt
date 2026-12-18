package org.comfy.port

import android.graphics.SurfaceTexture
import android.media.MediaPlayer
import android.opengl.GLES11Ext
import android.opengl.GLES30 as GL
import android.view.Surface
import java.util.concurrent.atomic.AtomicBoolean

class StageVideoTexture {
    // Android MediaPlayer and SurfaceTexture always use the framework GLES
    // context. Only bridge updated frames when the game uses a separate driver.
    private external fun isBundled(): Boolean
    private external fun uploadFrame(texture: Int, width: Int, height: Int, pixels: java.nio.ByteBuffer): Int
    private external fun freeFrame(texture: Int)
    private var transfer: java.nio.ByteBuffer? = null
    private var gameTexture = 0
    private var player: MediaPlayer? = null
    private var surfaceTexture: SurfaceTexture? = null
    private var surface: Surface? = null
    private var external = 0
    private var texture = 0
    private var framebuffer = 0
    private var program = 0
    private var movieLoc = -1
    private var transformLoc = -1
    private var vao = 0
    private var lastTime = Double.NaN
    private var lastUploadNanos = 0L
    private val ready = AtomicBoolean(false)

    fun open(path: String): Boolean {
        close()
        return runCatching {
            val ids = IntArray(1)
            GL.glGenTextures(1, ids, 0)
            external = ids[0]
            GL.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, external)
            GL.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GL.GL_TEXTURE_MIN_FILTER, GL.GL_LINEAR)
            GL.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GL.GL_TEXTURE_MAG_FILTER, GL.GL_LINEAR)
            GL.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GL.GL_TEXTURE_WRAP_S, GL.GL_CLAMP_TO_EDGE)
            GL.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GL.GL_TEXTURE_WRAP_T, GL.GL_CLAMP_TO_EDGE)
            val st = SurfaceTexture(external)
            st.setOnFrameAvailableListener { ready.set(true) }
            surfaceTexture = st
            surface = Surface(st)
            val media = MediaPlayer()
            player = media
            media.setDataSource(path)
            media.setSurface(surface)
            media.setVolume(0f, 0f)
            media.prepare()
            val ratio = minOf(1f, 640f / maxOf(media.videoWidth, media.videoHeight).coerceAtLeast(1))
            val width = (media.videoWidth * ratio).toInt().coerceAtLeast(1)
            val height = (media.videoHeight * ratio).toInt().coerceAtLeast(1)
            if (isBundled()) transfer = java.nio.ByteBuffer.allocateDirect(width * height * 4)
            GL.glGenTextures(1, ids, 0)
            texture = ids[0]
            GL.glBindTexture(GL.GL_TEXTURE_2D, texture)
            GL.glTexImage2D(GL.GL_TEXTURE_2D, 0, GL.GL_RGBA8, width, height, 0, GL.GL_RGBA, GL.GL_UNSIGNED_BYTE, null)
            GL.glTexParameteri(GL.GL_TEXTURE_2D, GL.GL_TEXTURE_MIN_FILTER, GL.GL_LINEAR)
            GL.glTexParameteri(GL.GL_TEXTURE_2D, GL.GL_TEXTURE_MAG_FILTER, GL.GL_LINEAR)
            GL.glTexParameteri(GL.GL_TEXTURE_2D, GL.GL_TEXTURE_WRAP_S, GL.GL_CLAMP_TO_EDGE)
            GL.glTexParameteri(GL.GL_TEXTURE_2D, GL.GL_TEXTURE_WRAP_T, GL.GL_CLAMP_TO_EDGE)
            GL.glGenFramebuffers(1, ids, 0)
            framebuffer = ids[0]
            val previous = IntArray(1)
            GL.glGetIntegerv(GL.GL_FRAMEBUFFER_BINDING, previous, 0)
            GL.glBindFramebuffer(GL.GL_FRAMEBUFFER, framebuffer)
            GL.glFramebufferTexture2D(GL.GL_FRAMEBUFFER, GL.GL_COLOR_ATTACHMENT0, GL.GL_TEXTURE_2D, texture, 0)
            check(GL.glCheckFramebufferStatus(GL.GL_FRAMEBUFFER) == GL.GL_FRAMEBUFFER_COMPLETE)
            GL.glViewport(0, 0, width, height)
            GL.glClearColor(0f, 0f, 0f, 1f)
            GL.glClear(GL.GL_COLOR_BUFFER_BIT)
            GL.glBindFramebuffer(GL.GL_FRAMEBUFFER, previous[0])
            fun shader(type: Int, source: String): Int {
                val result = GL.glCreateShader(type)
                GL.glShaderSource(result, source)
                GL.glCompileShader(result)
                val status = IntArray(1)
                GL.glGetShaderiv(result, GL.GL_COMPILE_STATUS, status, 0)
                check(status[0] != 0) { GL.glGetShaderInfoLog(result) }
                return result
            }
            val vs = shader(GL.GL_VERTEX_SHADER, """#version 300 es
                uniform mat4 transform;
                out vec2 uv;
                void main() {
                    vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
                    gl_Position=vec4(p*2.0-1.0,0,1);
                    uv=(transform*vec4(p.x,1.0-p.y,0,1)).xy;
                }""")
            val fs = shader(GL.GL_FRAGMENT_SHADER, """#version 300 es
                #extension GL_OES_EGL_image_external_essl3 : require
                precision mediump float;
                uniform lowp samplerExternalOES movie;
                in vec2 uv;
                out vec4 color;
                void main(){ color=vec4(texture(movie,uv).rgb,1); }""")
            program = GL.glCreateProgram()
            GL.glAttachShader(program, vs)
            GL.glAttachShader(program, fs)
            GL.glLinkProgram(program)
            GL.glDeleteShader(vs)
            GL.glDeleteShader(fs)
            val status = IntArray(1)
            GL.glGetProgramiv(program, GL.GL_LINK_STATUS, status, 0)
            check(status[0] != 0)
            movieLoc = GL.glGetUniformLocation(program, "movie")
            transformLoc = GL.glGetUniformLocation(program, "transform")
            GL.glGenVertexArrays(1, ids, 0)
            vao = ids[0]
            videoWidth = width
            videoHeight = height
            true
        }.getOrElse {
            android.util.Log.e("StageVideo", "Cannot open scene video $path", it)
            close()
            false
        }
    }

    private var videoWidth = 0
    private var videoHeight = 0

    fun frame(seconds: Double): Int {
        val media = player ?: return 0
        val changed = lastTime.isNaN() || kotlin.math.abs(seconds - lastTime) > 0.0001
        if (changed) {
            if (lastTime.isNaN() || seconds < lastTime - 0.1 || kotlin.math.abs(media.currentPosition / 1000.0 - seconds) > 0.35)
                media.seekTo((seconds.coerceAtLeast(0.0) * 1000).toInt())
            if (!media.isPlaying) media.start()
        } else if (media.isPlaying) media.pause()
        lastTime = seconds
        val nowNanos = android.os.SystemClock.elapsedRealtimeNanos()
        if (lastUploadNanos != 0L && (nowNanos - lastUploadNanos) < 33_000_000L) return if (transfer != null) gameTexture else texture
        if (!ready.getAndSet(false)) return if (transfer != null) gameTexture else texture
        lastUploadNanos = nowNanos
        surfaceTexture?.updateTexImage()
        val transform = FloatArray(16)
        surfaceTexture?.getTransformMatrix(transform)
        val previous = IntArray(1)
        val viewport = IntArray(4)
        GL.glGetIntegerv(GL.GL_FRAMEBUFFER_BINDING, previous, 0)
        GL.glGetIntegerv(GL.GL_VIEWPORT, viewport, 0)
        GL.glBindFramebuffer(GL.GL_FRAMEBUFFER, framebuffer)
        GL.glViewport(0, 0, videoWidth, videoHeight)
        GL.glDisable(GL.GL_DEPTH_TEST)
        GL.glDisable(GL.GL_BLEND)
        GL.glDisable(GL.GL_CULL_FACE)
        GL.glUseProgram(program)
        GL.glActiveTexture(GL.GL_TEXTURE0)
        GL.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, external)
        GL.glUniform1i(movieLoc, 0)
        GL.glUniformMatrix4fv(transformLoc, 1, false, transform, 0)
        GL.glBindVertexArray(vao)
        GL.glDrawArrays(GL.GL_TRIANGLES, 0, 3)
        transfer?.let { pixels ->
            GL.glReadPixels(0, 0, videoWidth, videoHeight, GL.GL_RGBA, GL.GL_UNSIGNED_BYTE, pixels)
            gameTexture = uploadFrame(gameTexture, videoWidth, videoHeight, pixels)
        }
        GL.glBindVertexArray(0)
        GL.glBindFramebuffer(GL.GL_FRAMEBUFFER, previous[0])
        GL.glViewport(viewport[0], viewport[1], viewport[2], viewport[3])
        return if (transfer != null) gameTexture else texture
    }

    fun close() {
        if (gameTexture != 0 && isBundled()) freeFrame(gameTexture)
        gameTexture = 0
        transfer = null
        player?.release()
        player = null
        surface?.release()
        surface = null
        surfaceTexture?.release()
        surfaceTexture = null
        for (id in intArrayOf(texture, external)) if (id != 0) GL.glDeleteTextures(1, intArrayOf(id), 0)
        if (framebuffer != 0) GL.glDeleteFramebuffers(1, intArrayOf(framebuffer), 0)
        if (vao != 0) GL.glDeleteVertexArrays(1, intArrayOf(vao), 0)
        if (program != 0) GL.glDeleteProgram(program)
        texture = 0; external = 0; framebuffer = 0; vao = 0; program = 0
        movieLoc = -1; transformLoc = -1
        lastTime = Double.NaN
        lastUploadNanos = 0L
        ready.set(false)
    }
}

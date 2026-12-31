package org.comfy.port

import android.app.Activity
import android.content.ActivityNotFoundException
import android.content.Intent
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.RectF
import android.graphics.SurfaceTexture
import android.graphics.drawable.ColorDrawable
import android.net.Uri
import android.opengl.GLSurfaceView
import android.opengl.Matrix
import android.os.Bundle
import android.os.SystemClock
import android.provider.OpenableColumns
import android.provider.DocumentsContract
import android.util.Log
import android.view.Choreographer
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Surface
import android.view.View
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.TextView
import java.io.File
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.Player
import androidx.media3.common.PlaybackException
import androidx.media3.common.PlaybackParameters
import androidx.media3.common.VideoSize
import androidx.media3.exoplayer.DefaultLoadControl
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.exoplayer.SeekParameters
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.abs
import kotlin.math.min


class MainActivity : Activity() {
    private lateinit var externalAssetsDir: File
    private lateinit var externalModsDir: File

    private external fun setAssetManager(manager: android.content.res.AssetManager)
    private external fun setExternalAssetsDir(directory: String)
    private external fun hasGameAssets(): Boolean
    private external fun loadGame(data: ByteArray, fileName: String): DoubleArray?
    private external fun gameUpdate(time: Double, delta: Double): Boolean
    private external fun gameHitTestTarget(x: Float, y: Float): Int
    private external fun gameSoundEvents(): Array<String>
    private external fun gameCommands(): FloatArray
    private external fun gamePress(id: Int, types: Int, slidePosition: Int, time: Double)
    private external fun gameRelease(id: Int, time: Double)
    private external fun gameTogglePause()
    private external fun gameMenuAction(action: Int): Boolean
    private external fun gameMenuActive(): Int
    private external fun gameResultFailed(): Boolean
    private external fun gameClassicEnabled(): Boolean
    private external fun gameMenuTouch(x: Float, y: Float): Boolean
    private external fun gameTimingOffsetSeconds(): Double
    private external fun gameTouchDown(pointerId: Int, normX: Float, normY: Float, time: Double): Boolean
    private external fun gameTouchMove(pointerId: Int, normX: Float, normY: Float, time: Double)
    private external fun gameTouchUp(pointerId: Int, time: Double)
    private external fun gameTouchCancel(time: Double)
    private external fun gameTakeExit(): Int
    private external fun gameSetWmvVideo(path: String, movieOffset: Double)
    private external fun prepareUsmVideoNative(usmPath: String, cacheDir: String): String?
    private external fun prepareSoundMods(root: String)
    private external fun openSongPack(root: String, sharedMedia: Boolean): Boolean
    private external fun menuScreen(): Int
    private external fun menuMainCursor(): Int
    private external fun menuVolumes(): IntArray
    private external fun menuVideoScaling(): Int
    private external fun menuPresentation(): Int
    private external fun menuUpdate(delta: Double)
    private external fun menuInput(action: Int)
    private external fun menuScroll(steps: Int)
    private external fun menuTouch(x: Float, y: Float): Int
    private external fun menuPointerDown(x: Float, y: Float): Boolean
    private external fun menuPointerMove(x: Float, y: Float)
    private external fun menuPointerUp(): Boolean
    private external fun selectedSong(): Array<String>?
    private external fun menuSetPlaying(playing: Boolean)
    private external fun renderPrepared(): Boolean
    private external fun menuSetLoading()
    private external fun menuSetDefaultStandardForGamepad()

    private external fun renderSurfaceCreated()
    private external fun renderSurfaceChanged(width: Int, height: Int)
    private external fun renderSurfaceDestroyed()
    private external fun renderGetBgVideoTexture(): Int
    private external fun renderDrawFrame(drawBackground: Boolean, hasBgVideoFrame: Boolean, bgVideoW: Int, bgVideoH: Int, bgVideoMatrix: FloatArray)

    private lateinit var movie: ExoPlayer
    private lateinit var menuAudio: ExoPlayer
    private lateinit var glView: GLSurfaceView
    private var bgSurfaceTexture: SurfaceTexture? = null
    private var bgVideoSurface: Surface? = null
    private val bgVideoFrameDirty = AtomicBoolean(false)
    @Volatile private var bgVideoHasFrame = false
    @Volatile private var bgVideoWidth = 0
    @Volatile private var bgVideoHeight = 0
    private val bgVideoMatrix = FloatArray(16).apply { Matrix.setIdentityM(this, 0) }
    private var currentUsmSourceUri = ""
    private var currentUsmLocalPath = ""
    private var currentPreparedVideoFile: File? = null
    private var currentUsmUsedNative = false
    private var currentUsmRetried = false
    private lateinit var touchOverlay: TouchOverlayView
    private lateinit var startupOverlay: FrameLayout
    @Volatile private var startupPacksReady = false
    @Volatile private var startupFirstFrameRendered = false
    private var startupOverlayDismissed = false
    private lateinit var buttonSounds: ButtonSoundPlayer

    private var songOffset = 0.0
    private var movieOffset = 0.0
    private var musicStarted = false
    private var musicReady = false
    private var vocalsEnabled = true
    private var songGeneration = 0
    private val songLoaders = mutableListOf<Thread>()
    private var shuttingDown = false
    private var transportPlaying = true
    private var transportTime = 0.0
    private var clockAnchor = 0L
    @Volatile private var movieStarted = false
    @Volatile private var hasPendingExternalVideo = false
    private var videoFirstFrameReady = false
    private var videoWarmupStartedAt = 0L
    private var lastVideoSync = 0L
    private var largeVideoDriftCount = 0
    private var nextRenderNanos = 0L
    private var lastFrameTime = Double.NaN
    private var frameLoopActive = false
    private var lastUiFrameNanos = 0L
    private var buttonVolume = 1f
    private var seVolume = 1f
    private var lastOverlayMode = -1
    private var lastVideoScaling = -1
    private var lastGamepadNav = -1
    private var lastGamepadNavAt = 0L
    private var heldSongArrowId = -1
    private var heldSongArrowDirection = 0
    private var nextSongRepeatAt = 0L
    private var songRepeatCount = 0
    private var lastPauseKeyTapAt = 0L
    private var lastPauseTouchTapAt = 0L
    private var pauseTouchId = -1
    private var lastPreviewPath = ""
    private var previewCandidate = ""
    private var previewCandidateAt = 0L
    private var previewStartedAt = 0L
    private var previewStartMs = 30_000L
    private var previewDurationChecked = false
    private var lastPreviewCheckAt = 0L
    private var stickSlideLeftDown = false
    private var stickSlideRightDown = false
    private val triggerKeyDown = BooleanArray(2)
    private val triggerAxisDown = BooleanArray(2)
    private val triggerComboDown = BooleanArray(2)
    private var hatNoteType = -1
    private val digitalDpadHeld = mutableSetOf<Int>()

    private val frameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!frameLoopActive) return
            if (::buttonSounds.isInitialized && !buttonSounds.service() && musicReady) {
                musicReady = false
                transportPlaying = false
                movie.pause()
                touchOverlay.message = getString(R.string.audio_lost)
                touchOverlay.invalidate()
            }
            val t = chartTime()
            val dt = if (lastFrameTime.isNaN()) 0.0 else (t - lastFrameTime).coerceIn(0.0, 0.25)
            lastFrameTime = t
            val uiDt = if (lastUiFrameNanos == 0L) 0.0
                else (frameTimeNanos - lastUiFrameNanos).coerceAtLeast(0L) / 1e9
            lastUiFrameNanos = frameTimeNanos
            if (menuScreen() == 4) {
                // Audio time is stationary in pause/results, but their UI
                // animations must still advance on the display clock.
                val vocalNow = gameUpdate(t, if (transportPlaying) dt else uiDt.coerceIn(0.0, 0.25))
                if (vocalsEnabled != vocalNow) {
                    vocalsEnabled = vocalNow
                    buttonSounds.setVocalsEnabled(vocalNow)
                }
                applyCommands()
                flushSounds()
                syncVideo(t)
                val exit = gameTakeExit()
                if (exit != 0) {
                    returnToSongs()
                    if (exit == 2) {
                        menuScroll(1)
                        selectSong()
                    }
                }
            } else {
                if (renderPrepared() && menuScreen() == 5 && musicReady &&
                    (movie.currentMediaItem == null || videoFirstFrameReady ||
                        (videoWarmupStartedAt != 0L &&
                            SystemClock.uptimeMillis() - videoWarmupStartedAt >= 2500L))) {
                    // Loading AET disappears before transport starts; no chart
                    // clock or note judgement runs during OGG/USM preparation.
                    menuSetPlaying(true)
                    transportPlaying = true
                    clockAnchor = System.nanoTime()
                    lastFrameTime = Double.NaN
                    val start = audioAt(transportTime)
                    if (start >= 0.0) {
                        buttonSounds.seekSeconds(start)
                        buttonSounds.setPlaying(true)
                        musicStarted = true
                    }
                    touchOverlay.message = ""
                    touchOverlay.invalidate()
                }
                menuUpdate(uiDt)
                if (menuScreen() == 2 && heldSongArrowId >= 0 &&
                    SystemClock.uptimeMillis() >= nextSongRepeatAt) {
                    menuScroll(heldSongArrowDirection * if (songRepeatCount > 18) 3 else 1)
                    songRepeatCount++
                    nextSongRepeatAt = SystemClock.uptimeMillis() +
                        if (songRepeatCount > 18) 65L else 105L
                    touchOverlay.invalidate()
                }
            }
            val presentation = menuPresentation()
            updateMenuAudio(presentation and 3)
            val overlayMode = if (menuScreen() == 4) 4 + gameMenuActive() else menuScreen()
            if (overlayMode != lastOverlayMode) {
                lastOverlayMode = overlayMode
                touchOverlay.invalidate()
            }
            val cap = presentation ushr 2
            val step = if (cap > 0) 1_000_000_000L / cap else 0L
            if (step == 0L || frameTimeNanos + 500_000L >= nextRenderNanos || nextRenderNanos - frameTimeNanos > step) {
                nextRenderNanos = when {
                    step == 0L -> 0L
                    frameTimeNanos - nextRenderNanos > step || nextRenderNanos - frameTimeNanos > step -> frameTimeNanos + step
                    else -> nextRenderNanos + step
                }
                glView.requestRender()
            }
            Choreographer.getInstance().postFrameCallback(this)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // Request highest supported display refresh rate (90Hz / 120Hz / 144Hz) for ultra-smooth rhythm gameplay!
        runCatching {
            val disp = if (android.os.Build.VERSION.SDK_INT >= 30) display else windowManager.defaultDisplay
            if (disp != null) {
                val cur = disp.mode
                val best = disp.supportedModes
                    .filter { it.physicalWidth == cur.physicalWidth && it.physicalHeight == cur.physicalHeight }
                    .maxByOrNull { it.refreshRate }
                if (best != null && best.refreshRate > cur.refreshRate) {
                    val lp = window.attributes
                    lp.preferredDisplayModeId = best.modeId
                    window.attributes = lp
                }
            }
        }
        window.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
        window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
        externalAssetsDir = intent.getStringExtra(EXTRA_ASSETS_DIR)?.let(::File)
            ?: LauncherPrefs.getAssetsDir(this)
        externalModsDir = intent.getStringExtra(EXTRA_MODS_DIR)?.let(::File)
            ?: LauncherPrefs.getModsDir(this)
        setAssetManager(assets)
        setExternalAssetsDir(externalAssetsDir.absolutePath)
        if (!hasGameAssets()) {
            startActivity(Intent(this, LauncherActivity::class.java))
            finish()
            return
        }

        movie = ExoPlayer.Builder(this).build()
        movie.addListener(object : Player.Listener {
            override fun onVideoSizeChanged(videoSize: VideoSize) {
                if (videoSize.width > 0 && videoSize.height > 0) {
                    bgVideoWidth = videoSize.width
                    bgVideoHeight = videoSize.height
                }
            }

            override fun onPlaybackStateChanged(state: Int) {
                if (state == Player.STATE_READY && menuScreen() == 5 &&
                    !videoFirstFrameReady && videoWarmupStartedAt == 0L) {
                    videoWarmupStartedAt = SystemClock.uptimeMillis()
                    movie.play()
                }
            }

            override fun onRenderedFirstFrame() {
                bgVideoHasFrame = true
                bgVideoFrameDirty.set(true)
                if (menuScreen() == 5) {
                    videoFirstFrameReady = true
                    movie.pause()
                }
                glView.requestRender()
            }

            override fun onPlayerError(error: PlaybackException) {
                Log.e("ComfyGame", "Video prepare/playback failed (usedNative=$currentUsmUsedNative retried=$currentUsmRetried file=${currentPreparedVideoFile?.absolutePath})", error)
                val gen = songGeneration
                val retryUri = currentUsmSourceUri
                val retryLocal = currentUsmLocalPath
                // Delete broken cached WebM/TS before retrying the alternate muxer
                runCatching { currentPreparedVideoFile?.delete() }
                currentPreparedVideoFile = null
                if (!currentUsmRetried && (retryUri.isNotEmpty() || retryLocal.isNotEmpty())) {
                    currentUsmRetried = true
                    val useNativeNext = !currentUsmUsedNative
                    currentUsmUsedNative = useNativeNext
                    thread(name = "ComfyUsmRetry") {
                        val altFile = prepareUsmFile(retryUri, retryLocal, preferNative = useNativeNext, forceSingleMethod = true)
                        runOnUiThread {
                            if (gen == songGeneration && !shuttingDown) {
                                if (altFile != null) {
                                    currentPreparedVideoFile = altFile
                                    hasPendingExternalVideo = true
                                    bgVideoHasFrame = false
                                    bgVideoSurface?.let { movie.setVideoSurface(it) }
                                    movie.setMediaItem(MediaItem.fromUri(Uri.fromFile(altFile)))
                                    movie.prepare()
                                } else {
                                    hasPendingExternalVideo = false
                                    bgVideoHasFrame = false
                                }
                            }
                        }
                    }
                    return
                }
                hasPendingExternalVideo = false
                bgVideoHasFrame = false
                movie.stop()
                movie.clearMediaItems()
            }
        })
        // Audio is authoritative; video locks via PLL playback-speed nudging for small
        // drift (25..220 ms) and exact seek for large drift (> 220 ms) or seeks.
        movie.setSeekParameters(SeekParameters.EXACT)
        movie.videoScalingMode = C.VIDEO_SCALING_MODE_SCALE_TO_FIT
        movie.trackSelectionParameters = movie.trackSelectionParameters.buildUpon()
            .setTrackTypeDisabled(C.TRACK_TYPE_AUDIO, true).build()
        val fastAudioLoadControl = DefaultLoadControl.Builder()
            .setBufferDurationsMs(1500, 5000, 50, 100)
            .build()
        val recordableAudioAttrs = AudioAttributes.Builder()
            .setUsage(C.USAGE_MEDIA)
            .setContentType(C.AUDIO_CONTENT_TYPE_MUSIC)
            .setAllowedCapturePolicy(C.ALLOW_CAPTURE_BY_ALL)
            .build()
        menuAudio = ExoPlayer.Builder(this)
            .setLoadControl(fastAudioLoadControl)
            .setAudioAttributes(recordableAudioAttrs, false)
            .build()
        // Pre-prepare main menu BGM immediately so it starts instantaneously on Main Menu entry
        val preloadedMenuTrack = externalAssetAudioUri("menu_vox.mp3", "menu_vox_ipad.mp3")
        if (preloadedMenuTrack.isNotEmpty()) {
            lastPreviewPath = preloadedMenuTrack
            menuAudio.setMediaItem(MediaItem.fromUri(preloadedMenuTrack))
            menuAudio.repeatMode = Player.REPEAT_MODE_ONE
            menuAudio.playWhenReady = false
            menuAudio.prepare()
        }

        // Single GLES3 surface owns the window, 2D MV SurfaceTexture, 3D PV and 2D HUD.
        // Rendering ExoPlayer directly via GL_TEXTURE_EXTERNAL_OES eliminates all dual-SurfaceView
        // Z-order / translucency black-screen bugs across Android OEMs!
        glView = GLSurfaceView(this).apply {
            setEGLContextClientVersion(3)
            setEGLConfigChooser(8, 8, 8, 8, 0, 0)
            preserveEGLContextOnPause = true
            setRenderer(object : GLSurfaceView.Renderer {
                override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
                    renderSurfaceCreated()
                    val oesTex = renderGetBgVideoTexture()
                    val oldSurf = bgVideoSurface
                    val oldSt = bgSurfaceTexture
                    bgVideoSurface = null
                    bgSurfaceTexture = null
                    bgVideoHasFrame = false
                    bgVideoFrameDirty.set(false)
                    Matrix.setIdentityM(bgVideoMatrix, 0)
                    if (oesTex != 0) {
                        val st = SurfaceTexture(oesTex)
                        st.setOnFrameAvailableListener {
                            bgVideoFrameDirty.set(true)
                            bgVideoHasFrame = true
                            glView.requestRender()
                        }
                        val surf = Surface(st)
                        bgSurfaceTexture = st
                        bgVideoSurface = surf
                        runOnUiThread {
                            if (!shuttingDown) movie.setVideoSurface(surf)
                            oldSurf?.release()
                            oldSt?.release()
                        }
                    } else {
                        runOnUiThread {
                            oldSurf?.release()
                            oldSt?.release()
                        }
                    }
                }
                override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
                    renderSurfaceChanged(width, height)
                }
                override fun onDrawFrame(gl: GL10?) {
                    val st = bgSurfaceTexture
                    val needUpdate = bgVideoFrameDirty.getAndSet(false) ||
                        (movieStarted && !bgVideoHasFrame)
                    if (st != null && needUpdate) {
                        runCatching {
                            st.updateTexImage()
                            st.getTransformMatrix(bgVideoMatrix)
                        }.onFailure {
                            Log.w("ComfyVideo", "SurfaceTexture.updateTexImage failed", it)
                        }
                    }
                    val showOesVideo = bgVideoHasFrame && (movieStarted || hasPendingExternalVideo)
                    renderDrawFrame(!showOesVideo && !hasPendingExternalVideo, showOesVideo, bgVideoWidth, bgVideoHeight, bgVideoMatrix)
                    if (!startupFirstFrameRendered) {
                        startupFirstFrameRendered = true
                        runOnUiThread { maybeDismissStartupOverlay() }
                    }
                }
            })
            renderMode = GLSurfaceView.RENDERMODE_WHEN_DIRTY
        }

        touchOverlay = TouchOverlayView()
        startupOverlay = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor("#0F171A"))
            isClickable = true
            val box = LinearLayout(this@MainActivity).apply {
                orientation = LinearLayout.VERTICAL
                gravity = android.view.Gravity.CENTER_HORIZONTAL
            }
            val spinner = ProgressBar(this@MainActivity).apply {
                isIndeterminate = true
                indeterminateTintList = android.content.res.ColorStateList.valueOf(Color.parseColor("#68D6E4"))
            }
            val label = TextView(this@MainActivity).apply {
                text = getString(R.string.app_name)
                setTextColor(Color.WHITE)
                textSize = 18f
                setPadding(0, (16 * resources.displayMetrics.density).toInt(), 0, 0)
            }
            val spinPx = (52 * resources.displayMetrics.density).toInt()
            box.addView(spinner, LinearLayout.LayoutParams(spinPx, spinPx))
            box.addView(label, LinearLayout.LayoutParams(-2, -2))
            addView(box, FrameLayout.LayoutParams(-2, -2, android.view.Gravity.CENTER))
        }
        val stage = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }
        stage.addView(glView, FrameLayout.LayoutParams(-1, -1))
        stage.addView(touchOverlay, FrameLayout.LayoutParams(-1, -1))
        stage.addView(startupOverlay, FrameLayout.LayoutParams(-1, -1))
        val rom = externalModsDir.apply { mkdirs() }
        // Populate global mod roots BEFORE setContentView starts the GL thread so
        // TargetRenderHelper immediately finds New Classics and mod 2D archives!
        prepareSoundMods(rom.absolutePath)
        setContentView(stage)

        thread(name = "ComfyStartupInit") {
            try {
                File(cacheDir, "usm").listFiles()?.filter { it.name.startsWith("smoke-") }
                    ?.forEach { it.delete() }
                prepareSoundMods(rom.absolutePath)
                buttonSounds = ButtonSoundPlayer(this)
                check(hasGameAssets()) { getString(R.string.assets_missing) }
                if (packageName == "org.comfy.port.latency512") {
                    prepareSharedSongCache(rom)
                    openSongPack(rom.absolutePath, true)
                } else {
                    openSongPack(rom.absolutePath, false)
                }
                if (hasGamepadConnected()) menuSetDefaultStandardForGamepad()
                runOnUiThread {
                    syncVolumes()
                    startupPacksReady = true
                    touchOverlay.message = ""
                    touchOverlay.invalidate()
                    glView.requestRender()
                    maybeDismissStartupOverlay()
                }
            } catch (e: Exception) {
                Log.e("ComfyGame", "Cannot initialize game", e)
                runOnUiThread {
                    startupPacksReady = true
                    maybeDismissStartupOverlay()
                    touchOverlay.message = e.message ?: getString(R.string.chart_start_failed)
                    touchOverlay.invalidate()
                }
            }
        }
    }

    private fun maybeDismissStartupOverlay() {
        if (startupOverlayDismissed || !startupPacksReady || !startupFirstFrameRendered) return
        startupOverlayDismissed = true
        startupOverlay.animate()
            .alpha(0f)
            .setDuration(220L)
            .withEndAction { startupOverlay.visibility = View.GONE }
            .start()
    }

    private fun sharedNames(relative: String): List<String> =
        contentResolver.call(SongPackProvider.uri("rom"), "list", relative, null)
            ?.getStringArrayList("names")
            ?: error(getString(R.string.shared_app_outdated))

    /** Cache only engine artwork/scripts; large OGG/MP4 remain in the original app. */
    private fun prepareSharedSongCache(root: File) {
        fun copy(relative: String) {
            val destination = File(root, relative)
            val uri = SongPackProvider.uri(relative)
            val size = contentResolver.query(uri, arrayOf(OpenableColumns.SIZE), null, null, null)
                ?.use { cursor ->
                    if (cursor.moveToFirst()) cursor.getLong(0) else -1L
                } ?: -1L
            if (size >= 0 && destination.isFile && destination.length() == size) return
            destination.parentFile?.mkdirs()
            val partial = File(destination.parentFile, destination.name + ".partial")
            contentResolver.openInputStream(uri).use { input ->
                checkNotNull(input) { getString(R.string.shared_file_missing, relative) }
                partial.outputStream().use { output -> input.copyTo(output) }
            }
            check(partial.renameTo(destination)) { getString(R.string.file_save_failed, relative) }
        }
        for (name in sharedNames(""))
            if (name == "pv_db.txt" || name.endsWith("_pv_db.txt")) copy(name)
        for (name in sharedNames("script"))
            if (name.endsWith(".dsc")) copy("script/$name")
        for (name in sharedNames("2d"))
            if (name.endsWith(".farc") || name.endsWith("_spr_db.bin"))
                copy("2d/$name")
        // The comparison package shares large OGG/MP4 files via provider,
        // while every independent mod folder retains its own database/scripts/art.
        for (folder in runCatching { sharedNames("mods") }.getOrDefault(emptyList())) {
            val base = "mods/$folder"
            val rom = if (runCatching { sharedNames("$base/rom") }.isSuccess)
                "$base/rom" else base
            for (name in runCatching { sharedNames(rom) }.getOrDefault(emptyList()))
                if (name == "pv_db.txt" || name.endsWith("_pv_db.txt")) copy("$rom/$name")
            for (name in runCatching { sharedNames("$rom/script") }.getOrDefault(emptyList()))
                if (name.endsWith(".dsc")) copy("$rom/script/$name")
            for (name in runCatching { sharedNames("$rom/2d") }.getOrDefault(emptyList()))
                if (name.endsWith(".farc") || name.endsWith("_spr_db.bin"))
                    copy("$rom/2d/$name")
            for (name in runCatching { sharedNames("$rom/movie") }.getOrDefault(emptyList()))
                if (name.endsWith(".usm", true)) {
                    // Presence marker only; the 60+ MB movie is opened through
                    // the original app's read-only provider during conversion.
                    val marker = File(root, "$rom/movie/$name")
                    marker.parentFile?.mkdirs()
                    if (!marker.exists()) marker.createNewFile()
                }
        }
    }

    private fun songMediaUri(path: String): String {
        val local = File(path)
        if (packageName != "org.comfy.port.latency512" || (local.isFile && local.length() > 0L)) {
            return path.takeIf { local.isFile }?.let { Uri.fromFile(local).toString() } ?: ""
        }
        val root = File(getExternalFilesDir(null), "rom").canonicalFile
        val file = File(path).canonicalFile
        val relative = file.relativeToOrNull(root)?.invariantSeparatorsPath ?: return ""
        if (!relative.startsWith("sound/") && !relative.startsWith("movie/") &&
            !relative.startsWith("mods/")) return ""
        return SongPackProvider.uri(relative).toString()
    }

    private fun prepareUsmFile(video: String, rawLocalPath: String, preferNative: Boolean, forceSingleMethod: Boolean = false): File? {
        val videoUri = if (video.isNotEmpty()) Uri.parse(video) else Uri.EMPTY
        val localFile = when {
            rawLocalPath.isNotEmpty() && File(rawLocalPath).isFile -> File(rawLocalPath)
            videoUri.scheme == "file" && !videoUri.path.isNullOrEmpty() -> File(videoUri.path!!)
            videoUri.scheme.isNullOrEmpty() && video.isNotEmpty() -> File(video)
            else -> null
        }
        val usmCacheDir = File(cacheDir, "usm").apply { mkdirs() }
        fun tryKotlinMux(): File? {
            val size = localFile?.length()
                ?: contentResolver.query(videoUri, arrayOf(OpenableColumns.SIZE),
                    null, null, null)?.use { cursor ->
                        if (cursor.moveToFirst()) cursor.getLong(0) else -1L
                    } ?: -1L
            val modified = localFile?.lastModified() ?: 0L
            val keySource = localFile?.absolutePath ?: video
            val key = java.security.MessageDigest.getInstance("SHA-256")
                .digest("v2:$keySource:$size:$modified".toByteArray(Charsets.UTF_8))
                .take(16).joinToString("") { "%02x".format(it) }
            val output = File(usmCacheDir, "v2_$key.webm")
            val input = localFile?.inputStream()
                ?: contentResolver.openInputStream(videoUri)
                ?: return null
            return runCatching { UsmVideo.prepare(input, output) }.onFailure {
                Log.w("USM", "UsmVideo.prepare failed for $keySource", it)
            }.getOrNull()
        }
        fun tryNativeDemux(): File? {
            if (localFile == null || !localFile.isFile) return null
            return runCatching { prepareUsmVideoNative(localFile.absolutePath, usmCacheDir.absolutePath) }
                .onFailure { Log.w("USM", "prepareUsmVideoNative failed for ${localFile.absolutePath}", it) }
                .getOrNull()?.takeIf { it.isNotEmpty() }?.let(::File)?.takeIf { it.isFile && it.length() > 64 }
        }
        val prepared = if (preferNative) {
            tryNativeDemux()?.also { currentUsmUsedNative = true }
                ?: if (forceSingleMethod) null else tryKotlinMux()?.also { currentUsmUsedNative = false }
        } else {
            tryKotlinMux()?.also { currentUsmUsedNative = false }
                ?: if (forceSingleMethod) null else tryNativeDemux()?.also { currentUsmUsedNative = true }
        }
        Log.i("USM", "Prepared USM '${localFile?.absolutePath ?: video}' -> '${prepared?.absolutePath ?: "NULL"}' (native=$currentUsmUsedNative)")
        return prepared
    }

    private fun uiSound(name: String) {
        if (::buttonSounds.isInitialized)
            buttonSounds.onEvent("7|0|0|1.0|$name", buttonVolume, seVolume)
    }

    private fun startChart(bytes: ByteArray, fileName: String,
                           audio: String = "",
                           video: String = "",
                           videoLocalPath: String = "") {
        val offsets = loadGame(bytes, fileName)
            ?: throw IllegalArgumentException(getString(R.string.chart_import_failed))
        menuAudio.stop()
        lastPreviewPath = ""
        menuSetLoading()
        val generation = ++songGeneration
        songOffset = offsets[0]
        vocalsEnabled = true
        movieOffset = offsets[1]
        buttonSounds.setPlaying(false)
        movie.stop()
        movie.clearMediaItems()
        musicStarted = false
        musicReady = false
        movieStarted = false
        hasPendingExternalVideo = false
        bgVideoHasFrame = false
        // Do NOT clear bgVideoFrameDirty to false here: any pending SurfaceTexture buffer
        // from the previous song MUST still be drained by updateTexImage() on the GL thread
        // or MediaCodec's BufferQueue can stall permanently!
        bgVideoWidth = 0
        bgVideoHeight = 0
        val isUsmVideo = video.endsWith(".usm", true) || videoLocalPath.endsWith(".usm", true)
        val isWmvVideo = video.endsWith(".wmv", true) || video.endsWith(".asf", true) ||
            videoLocalPath.endsWith(".wmv", true) || videoLocalPath.endsWith(".asf", true)
        currentUsmSourceUri = if (isUsmVideo) video else ""
        currentUsmLocalPath = if (isUsmVideo) videoLocalPath else ""
        currentPreparedVideoFile = null
        currentUsmUsedNative = false
        currentUsmRetried = false
        largeVideoDriftCount = 0
        videoFirstFrameReady = false
        videoWarmupStartedAt = 0L
        transportTime = 0.0
        transportPlaying = false
        clockAnchor = System.nanoTime()
        if (isWmvVideo) {
            val wmvLocal = videoLocalPath.takeIf { it.isNotEmpty() } ?: run {
                val vUri = android.net.Uri.parse(video)
                if (vUri.scheme == "file") vUri.path.orEmpty() else video
            }
            gameSetWmvVideo(wmvLocal, movieOffset)
        } else {
            gameSetWmvVideo("", 0.0)
            if (video.isNotEmpty() && !isUsmVideo) {
                hasPendingExternalVideo = true
                bgVideoSurface?.let { movie.setVideoSurface(it) }
                movie.setMediaItem(MediaItem.fromUri(video))
                movie.prepare()
            }
        }
        lastFrameTime = Double.NaN
        applyCommands()
        transportPlaying = false
        flushSounds()
        touchOverlay.message = ""
        touchOverlay.invalidate()
        Log.i("ComfyGame", "Game chart loaded ($fileName). songOffset=$songOffset movieOffset=$movieOffset video='$videoLocalPath' uri='$video'")
        glView.requestRender()
        if (audio.isEmpty() && !isUsmVideo) {
            buttonSounds.installSong(0L)
            musicReady = true
            touchOverlay.message = ""
            return
        }
        buttonSounds.installSong(0L)
        val loader = thread(name = "ComfySongDecode") {
            var song = 0L
            try {
                if (audio.isNotEmpty()) {
                    val uri = android.net.Uri.parse(audio)
                    if (uri.scheme == "file") song = buttonSounds.decodeLocalSong(uri)
                    if (song == 0L) {
                        val data = if (uri.scheme == "asset")
                            assets.open(uri.path!!.trimStart('/')).use { it.readBytes() }
                        else contentResolver.openInputStream(uri)?.use { it.readBytes() }
                            ?: error(getString(R.string.audio_open_failed, audio))
                        song = buttonSounds.decodeSong(data)
                    }
                }
                val preparedVideo = if (isUsmVideo) {
                    // Prefer native C++ UsmDemux (writes full EBML WebM with DefaultDuration + Cues and
                    // supports encrypted CRI USMs), automatically falling back to Kotlin MediaMuxer.
                    prepareUsmFile(video, videoLocalPath, preferNative = true, forceSingleMethod = false)
                } else null
                val decoded = song
                runOnUiThread {
                    if (generation != songGeneration || shuttingDown) {
                        buttonSounds.discardSong(decoded)
                    } else {
                        buttonSounds.installSong(decoded)
                        buttonSounds.seekSeconds(audioAt(transportTime).coerceAtLeast(0.0))
                        if (preparedVideo != null) {
                            currentPreparedVideoFile = preparedVideo
                            hasPendingExternalVideo = true
                            bgVideoSurface?.let { movie.setVideoSurface(it) }
                            movie.setMediaItem(MediaItem.fromUri(android.net.Uri.fromFile(preparedVideo)))
                            movie.prepare()
                        } else if (isUsmVideo) {
                            hasPendingExternalVideo = false
                            Log.e("ComfyGame", "USM video preparation returned null for '$videoLocalPath' / '$video'")
                        }
                        musicReady = true
                        clockAnchor = System.nanoTime()
                    }
                }
            } catch (e: Exception) {
                if (song != 0L) buttonSounds.discardSong(song)
                Log.e("ComfyGame", "Song decode failed", e)
                runOnUiThread {
                    if (generation == songGeneration && !shuttingDown) {
                        movie.stop()
                        buttonSounds.setPlaying(false)
                        menuSetPlaying(false)
                        musicReady = false
                        touchOverlay.message = e.message ?: getString(R.string.song_decode_failed)
                        touchOverlay.invalidate()
                    }
                }
            }
        }
        songLoaders.add(loader)
    }

    private fun selectSong() {
        val paths = selectedSong() ?: return
        try {
            val chart = File(paths[0])
            check(chart.isFile) { getString(R.string.song_missing, chart) }
            startChart(chart.readBytes(), chart.name,
                songMediaUri(paths[1]), songMediaUri(paths[2]), paths[2])
        } catch (e: Exception) {
            Log.e("ComfyGame", "Cannot start selected song", e)
            touchOverlay.message = e.message ?: getString(R.string.song_open_failed)
            touchOverlay.invalidate()
        }
    }

    private fun returnToSongs() {
        ++songGeneration
        releaseTriggers()
        setHatNote(-1)
        setStickSlide(true, false)
        setStickSlide(false, false)
        buttonSounds.setPlaying(false)
        gameSetWmvVideo("", 0.0)
        movie.pause()
        musicStarted = false
        musicReady = false
        movieStarted = false
        hasPendingExternalVideo = false
        bgVideoHasFrame = false
        currentUsmSourceUri = ""
        currentUsmLocalPath = ""
        currentPreparedVideoFile = null
        menuSetPlaying(false)
        lastFrameTime = Double.NaN
        touchOverlay.invalidate()
    }

    private fun externalAssetAudioUri(vararg names: String): String {
        for (name in names) {
            val f = File(externalAssetsDir, name)
            if (f.isFile && f.length() > 0L) return Uri.fromFile(f).toString()
        }
        return ""
    }

    private fun updateMenuAudio(theme: Int) {
        val screen = menuScreen()
        val inResult = (screen == 4 && gameMenuActive() == 2)
        if (inResult) {
            previewCandidate = ""
            val targetResultTrack = if (gameResultFailed()) externalAssetAudioUri("result_fail_bgm.mp3") else when (theme) {
                1 -> "asset:///music/shine.mp3"
                2 -> "asset:///music/doitagain.mp3"
                else -> externalAssetAudioUri("result_bgm.mp3")
            }
            if (targetResultTrack.isNotEmpty() && lastPreviewPath != targetResultTrack) {
                lastPreviewPath = targetResultTrack
                menuAudio.setMediaItem(MediaItem.fromUri(lastPreviewPath))
                menuAudio.repeatMode = Player.REPEAT_MODE_ONE
                menuAudio.volume = (menuVolumes()[0] / 100f) * 0.7f
                menuAudio.prepare()
                menuAudio.play()
            }
            return
        }
        if (screen != 2) {
            previewCandidate = ""
            if (screen != 1 && screen != 3 && screen != 6) {
                if (menuAudio.playWhenReady) menuAudio.pause()
                return
            }
            val targetMenuTrack = when (theme) {
                1 -> "asset:///music/ironia.mp3"
                2 -> "asset:///music/deadheat.mp3"
                else -> externalAssetAudioUri("menu_vox.mp3", "menu_vox_ipad.mp3")
            }
            if (targetMenuTrack.isEmpty()) return
            if (lastPreviewPath != targetMenuTrack) {
                lastPreviewPath = targetMenuTrack
                menuAudio.setMediaItem(MediaItem.fromUri(targetMenuTrack))
                menuAudio.repeatMode = Player.REPEAT_MODE_ONE
                menuAudio.prepare()
            }
            menuAudio.volume = (menuVolumes()[0] / 100f) * 0.6f
            if (!menuAudio.playWhenReady) {
                menuAudio.play()
            }
            return
        }
        val now = SystemClock.uptimeMillis()
        val path = selectedSong()?.getOrNull(1)?.let(::songMediaUri).orEmpty()
        if (path != previewCandidate) {
            previewCandidate = path
            previewCandidateAt = now
            // Immediately cut previous song preview on switch!
            menuAudio.stop()
            menuAudio.clearMediaItems()
            lastPreviewPath = ""
        }
        if (path.isEmpty()) return
        if (path != lastPreviewPath) {
            lastPreviewPath = path
            previewStartMs = 30_000L
            previewDurationChecked = false
            menuAudio.repeatMode = Player.REPEAT_MODE_OFF
            menuAudio.volume = (menuVolumes()[0] / 100f) * 0.55f
            menuAudio.setMediaItem(MediaItem.fromUri(path))
            menuAudio.seekTo(previewStartMs)
            menuAudio.prepare()
            menuAudio.play()
            previewStartedAt = now
        } else {
            if (!previewDurationChecked && menuAudio.playbackState == Player.STATE_READY &&
                menuAudio.duration > 0) {
                previewDurationChecked = true
                previewStartMs = minOf(30_000L, (menuAudio.duration - 12_000L).coerceAtLeast(0L))
                menuAudio.seekTo(previewStartMs)
                previewStartedAt = now
            }
            if (now - previewStartedAt >= 12_000 ||
                menuAudio.playbackState == Player.STATE_ENDED) {
                menuAudio.seekTo(previewStartMs)
                menuAudio.play()
                previewStartedAt = now
            }
        }
    }

    private fun syncVolumes() {
        val volumes = menuVolumes()
        buttonVolume = volumes[1] / 100f
        seVolume = volumes[2] / 100f
        menuAudio.volume = (volumes[0] / 100f) * 0.6f
        if (::buttonSounds.isInitialized) {
            buttonSounds.setVolumes(volumes[0] / 100f, buttonVolume, seVolume)
        }
        lastVideoScaling = menuVideoScaling()
    }

    private fun frontendAction(action: Int) {
        val screen = menuScreen()
        if (screen == 1 && action == 4 && menuMainCursor() == 4) {
            uiSound("se_ft_sys_select_01")
            openDmaStoreInGame()
            return
        }
        val sound = when (action) {
            0, 1 -> if (screen == 2) "se_ft_music_selector_select_01" else "se_ft_sys_select_01"
            2, 3 -> if (screen == 2) "se_ft_music_selector_difficulty_change_01" else "se_ft_sys_select_01"
            4 -> when (screen) {
                0 -> "se_ft_main_enter_01"
                2 -> "se_ft_music_selector_enter_01"
                else -> "se_ft_sys_select_01"
            }
            5 -> "se_ft_sys_cansel_01"
            6, 9, 10 -> "se_ft_music_selector_sortfilter_change_01"
            8 -> "se_ft_music_selector_select_01"
            else -> "se_ft_sys_select_01"
        }
        uiSound(sound)
        if (menuScreen() == 0 && action == 5) { finish(); return }
        if (menuScreen() == 2 && action == 4) selectSong()
        else menuInput(action)
        syncVolumes()
        touchOverlay.invalidate()
    }

    private fun openDmaStoreInGame() {
        DmaStoreHelper.showDmaStoreDialog(this, externalModsDir) {
            thread(name = "ReloadSongPack") {
                openSongPack(externalModsDir.absolutePath, false)
                runOnUiThread { glView.requestRender() }
            }
        }
    }

    private fun openGameFiles() {
        val authority = "$packageName.files"
        File(LauncherPrefs.getModsDir(this), "mods").mkdirs()
        // The actual mod directory used by openSongPack(), exposed through
        // our DocumentsProvider (not Android's generic storage root).
        val root = DocumentsContract.buildDocumentUri(authority, "root/rom/mods")
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
            putExtra(DocumentsContract.EXTRA_INITIAL_URI, root)
        }
        try {
            startActivity(intent)
        } catch (e: ActivityNotFoundException) {
            Log.w("ComfyGame", "No document browser for game files", e)
            touchOverlay.message = getString(R.string.files_browser_missing)
            touchOverlay.invalidate()
        }
    }

    private fun scrollSongs(steps: Int) {
        if (steps == 0) return
        uiSound("se_ft_music_selector_select_01")
        menuScroll(steps.coerceIn(-50, 50))
        touchOverlay.invalidate()
    }

    /** Applies PlaySession's SessionCommand list to the platform clocks. */
    private fun applyCommands() {
        val commands = gameCommands()
        var i = 0
        while (i + 2 < commands.size) {
            val type = commands[i].toInt()
            val flag = commands[i + 1] != 0f
            val time = commands[i + 2].toDouble()
            i += 3
            when (type) {
                0, 1 -> {
                    if (!flag) transportTime = chartTime()
                    transportPlaying = flag
                    clockAnchor = System.nanoTime()
                    if (musicStarted) buttonSounds.setPlaying(flag)
                }
                // SeekSong
                2 -> {
                    buttonSounds.setPlaying(false)
                    buttonSounds.seekSeconds(audioAt(time).coerceAtLeast(0.0))
                    buttonSounds.setVocalsEnabled(true)
                    vocalsEnabled = true
                    clockAnchor = System.nanoTime()
                    transportTime = time
                    musicStarted = false
                    lastFrameTime = Double.NaN
                }
                // SeekMovie
                3 -> {
                    val position = ((time + movieOffset) * 1000).toLong().coerceAtLeast(0L)
                    movie.seekTo(position)
                    movie.pause()
                    movieStarted = false
                }
                // SetMoviePlaying
                4 -> if (flag && movieStarted) movie.play() else movie.pause()
            }
        }
    }

    private fun togglePauseNow() {
        gameTogglePause()
        applyCommands()
        // Refresh the native menu state on the first press rather than waiting
        // for the next audio-clock tick or a second tap.
        gameUpdate(chartTime(), 0.0)
        flushSounds()
        touchOverlay.invalidate()
        glView.requestRender()
    }

    private fun pauseKeyTap(eventTime: Long) {
        if (menuScreen() != 4 || gameMenuActive() == 2) return
        if (lastPauseKeyTapAt > 0 && eventTime - lastPauseKeyTapAt in 40L..350L) {
            lastPauseKeyTapAt = 0L
            togglePauseNow()
        } else lastPauseKeyTapAt = eventTime
    }

    private fun pauseTouchTap(eventTime: Long) {
        if (menuScreen() != 4 || gameMenuActive() == 2) return
        if (lastPauseTouchTapAt > 0 && eventTime - lastPauseTouchTapAt in 40L..350L) {
            lastPauseTouchTapAt = 0L
            togglePauseNow()
        } else lastPauseTouchTapAt = eventTime
    }

    private fun audioAt(chart: Double) = chart + songOffset - gameTimingOffsetSeconds()

    private fun chartTime(): Double {
        val now = System.nanoTime()
        val delta = if (clockAnchor == 0L) 0.0 else (now - clockAnchor) / 1e9
        clockAnchor = now
        if (!transportPlaying || !musicReady) return transportTime
        val origin = gameTimingOffsetSeconds() - songOffset
        if (musicStarted) {
            transportTime = buttonSounds.positionSeconds() + origin
        } else {
            // Only the silent lead-in uses elapsed time. Once audio starts,
            // both the chart and input use the same PCM presentation clock.
            if (transportTime < origin) transportTime = min(transportTime + delta, origin)
            if (transportTime >= origin) {
                buttonSounds.seekSeconds(transportTime - origin)
                buttonSounds.setPlaying(true)
                musicStarted = true
            }
        }
        return transportTime
    }

    private fun hitTime(eventTimeMs: Long): Double {
        if (!musicStarted || !musicReady || !transportPlaying) return chartTime()
        // System.nanoTime() uses CLOCK_MONOTONIC on Android — the exact same clock domain as
        // AAudioStream_getTimestamp(CLOCK_MONOTONIC) (unlike elapsedRealtimeNanos / CLOCK_BOOTTIME).
        val nowNs = System.nanoTime()
        val queuedMs = (SystemClock.uptimeMillis() - eventTimeMs).coerceAtLeast(0L)
        return buttonSounds.positionSeconds(nowNs - queuedMs * 1_000_000L) - songOffset + gameTimingOffsetSeconds()
    }

    private fun flushSounds(): Int {
        val events = gameSoundEvents()
        if (::buttonSounds.isInitialized)
            for (event in events) buttonSounds.onEvent(event, buttonVolume, seVolume)
        return events.size
    }

    private fun hasGamepadConnected(): Boolean {
        for (deviceId in InputDevice.getDeviceIds()) {
            val dev = InputDevice.getDevice(deviceId) ?: continue
            val src = dev.sources
            if ((src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
                (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
                return true
            }
        }
        return false
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        if ((event.source and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (event.source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            if (event.repeatCount != 0) return true
            if (menuScreen() != 4) {
                val action = when (keyCode) {
                    KeyEvent.KEYCODE_DPAD_UP -> 0
                    KeyEvent.KEYCODE_DPAD_DOWN -> 1
                    KeyEvent.KEYCODE_DPAD_LEFT -> 2
                    KeyEvent.KEYCODE_DPAD_RIGHT -> 3
                    KeyEvent.KEYCODE_BUTTON_L1 -> if (menuScreen() == 2) 9 else 2
                    KeyEvent.KEYCODE_BUTTON_R1 -> if (menuScreen() == 2) 10 else 3
                    KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_START -> 4
                    KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_SELECT -> 5
                    KeyEvent.KEYCODE_BUTTON_X -> 6
                    KeyEvent.KEYCODE_BUTTON_Y -> if (menuScreen() == 2) 8 else 7
                    else -> -1
                }
                if (action >= 0) { frontendAction(action); return true }
            } else {
                if (keyCode == KeyEvent.KEYCODE_BUTTON_L2 ||
                    keyCode == KeyEvent.KEYCODE_BUTTON_R2) {
                    setTriggerCombo(keyCode == KeyEvent.KEYCODE_BUTTON_L2,
                        true, true, event.eventTime)
                    return true
                }
                if (keyCode in KeyEvent.KEYCODE_DPAD_UP..KeyEvent.KEYCODE_DPAD_RIGHT) {
                    digitalDpadHeld.add(keyCode)
                    setHatNote(-1)
                }
                if (keyCode == KeyEvent.KEYCODE_BUTTON_START) {
                    setHatNote(-1)
                    setStickSlide(true, false)
                    setStickSlide(false, false)
                    pauseKeyTap(event.eventTime)
                    return true
                }
                val action = when (keyCode) {
                    KeyEvent.KEYCODE_DPAD_UP -> 0
                    KeyEvent.KEYCODE_DPAD_DOWN -> 1
                    KeyEvent.KEYCODE_DPAD_LEFT -> 2
                    KeyEvent.KEYCODE_DPAD_RIGHT -> 3
                    KeyEvent.KEYCODE_BUTTON_A -> 4
                    KeyEvent.KEYCODE_BUTTON_B -> 5
                    else -> -1
                }
                if (action >= 0 && gameMenuAction(action)) {
                    applyCommands()
                    flushSounds()
                    return true
                }
                val type = when (keyCode) {
                    KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_DPAD_UP -> 0
                    KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_DPAD_LEFT -> 1
                    KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_DOWN -> 2
                    KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_DPAD_RIGHT -> 3
                    KeyEvent.KEYCODE_BUTTON_L1 -> 4
                    KeyEvent.KEYCODE_BUTTON_R1 -> 5
                    else -> -1
                }
                if (type >= 0) {
                    val queuedMs = SystemClock.uptimeMillis() - event.eventTime
                    val startNs = SystemClock.elapsedRealtimeNanos()
                    gamePress(20000 + keyCode, 1 shl type, if (type >= 4) type - 3 else 0,
                        hitTime(event.eventTime))
                    flushSounds()
                    val handledMs = (SystemClock.elapsedRealtimeNanos() - startNs) / 1_000_000
                    if (queuedMs > 20 || handledMs > 20)
                        Log.w("ComfyGame", "Gamepad slow input: queued=${queuedMs}ms " +
                            "handled=${handledMs}ms key=$keyCode")
                    return true
                }
            }
        }
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            if (event.repeatCount == 0) {
                if (menuScreen() != 4) frontendAction(5)
                else if (gameMenuActive() != 0) gameMenuAction(5)
                else pauseKeyTap(event.eventTime)
                applyCommands()
                flushSounds()
            }
            return true
        }
        return super.onKeyDown(keyCode, event)
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        if (keyCode == KeyEvent.KEYCODE_BUTTON_START || keyCode == KeyEvent.KEYCODE_BACK)
            return true
        if ((event.source and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (event.source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            if (keyCode == KeyEvent.KEYCODE_BUTTON_L2 ||
                keyCode == KeyEvent.KEYCODE_BUTTON_R2) {
                setTriggerCombo(keyCode == KeyEvent.KEYCODE_BUTTON_L2,
                    false, true, event.eventTime)
                return true
            }
            digitalDpadHeld.remove(keyCode)
            gameRelease(20000 + keyCode, hitTime(event.eventTime))
            return true
        }
        return super.onKeyUp(keyCode, event)
    }

    private fun setStickSlide(left: Boolean, pressed: Boolean,
                              eventTimeMs: Long = SystemClock.uptimeMillis()) {
        if (left) {
            if (stickSlideLeftDown == pressed) return
            stickSlideLeftDown = pressed
        } else {
            if (stickSlideRightDown == pressed) return
            stickSlideRightDown = pressed
        }
        val id = if (left) 30001 else 30002
        if (pressed) gamePress(id, if (left) 1 shl 4 else 1 shl 5, if (left) 1 else 2,
            hitTime(eventTimeMs))
        else gameRelease(id, hitTime(eventTimeMs))
        flushSounds()
    }

    private fun setTriggerCombo(left: Boolean, pressed: Boolean, fromKey: Boolean,
                                eventTimeMs: Long = SystemClock.uptimeMillis()) {
        val index = if (left) 0 else 1
        if (fromKey) triggerKeyDown[index] = pressed else triggerAxisDown[index] = pressed
        val down = triggerKeyDown[index] || triggerAxisDown[index]
        if (triggerComboDown[index] == down) return
        triggerComboDown[index] = down
        val id = 30004 + index
        if (down) gamePress(id, 0x0f, 0, hitTime(eventTimeMs))
        else gameRelease(id, hitTime(eventTimeMs))
        flushSounds()
    }

    private fun releaseTriggers() {
        for (index in 0..1) {
            triggerKeyDown[index] = false
            triggerAxisDown[index] = false
            if (triggerComboDown[index]) {
                triggerComboDown[index] = false
                gameRelease(30004 + index, chartTime())
            }
        }
    }

    private fun setHatNote(type: Int, eventTimeMs: Long = SystemClock.uptimeMillis()) {
        if (hatNoteType == type) return
        if (hatNoteType >= 0) gameRelease(30003, hitTime(eventTimeMs))
        hatNoteType = type
        if (type >= 0) gamePress(30003, 1 shl type, 0, hitTime(eventTimeMs))
        flushSounds()
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if ((event.source and InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK ||
            event.actionMasked != MotionEvent.ACTION_MOVE) return super.onGenericMotionEvent(event)
        val hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X)
        val hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y)
        val stickX = event.getAxisValue(MotionEvent.AXIS_X)
        val x = hatX.takeIf { abs(it) > 0.4f } ?: stickX
        val y = hatY.takeIf { abs(it) > 0.4f } ?: event.getAxisValue(MotionEvent.AXIS_Y)
        if (menuScreen() != 4 || gameMenuActive() != 0) {
            setHatNote(-1)
            val action = when {
                y < -0.5f -> 0
                y > 0.5f -> 1
                x < -0.5f -> 2
                x > 0.5f -> 3
                else -> -1
            }
            val now = SystemClock.uptimeMillis()
            if (action >= 0 && (action != lastGamepadNav || now - lastGamepadNavAt >= 220)) {
                if (menuScreen() == 4) {
                    if (gameMenuAction(action)) { applyCommands(); flushSounds() }
                } else frontendAction(action)
                lastGamepadNavAt = now
            }
            lastGamepadNav = action
        } else {
            setHatNote(if (digitalDpadHeld.isNotEmpty()) -1 else when {
                hatY < -0.5f -> 0  // Up = Triangle
                hatX < -0.5f -> 1  // Left = Square
                hatY > 0.5f -> 2   // Down = Cross
                hatX > 0.5f -> 3   // Right = Circle
                else -> -1
            }, event.eventTime)
            val rightX = event.getAxisValue(MotionEvent.AXIS_Z)
            val triggerLeft = event.getAxisValue(MotionEvent.AXIS_LTRIGGER)
            val triggerRight = event.getAxisValue(MotionEvent.AXIS_RTRIGGER)
            setTriggerCombo(true, triggerLeft > 0.52f, false, event.eventTime)
            setTriggerCombo(false, triggerRight > 0.52f, false, event.eventTime)
            setStickSlide(true, stickX < -0.52f || rightX < -0.52f,
                event.eventTime)
            setStickSlide(false, stickX > 0.52f || rightX > 0.52f,
                event.eventTime)
        }
        return true
    }

    private var currentVideoSpeed = 1.0f

    private fun syncVideo(time: Double) {
        if (!transportPlaying || !musicReady || movie.currentMediaItem == null) return
        // Lock video strictly to the audio master clock (independent of user hit-timing offset).
        val mediaTime = time - gameTimingOffsetSeconds()
        val desiredMs = ((mediaTime + movieOffset) * 1000.0).toLong()
        if (movie.playbackState != Player.STATE_READY) return
        if (desiredMs < 0L) {
            if (movie.isPlaying) movie.pause()
            return
        }
        if (!movieStarted || !movie.isPlaying) {
            if (abs(movie.currentPosition - desiredMs) > 60L)
                movie.seekTo(desiredMs)
            if (currentVideoSpeed != 1.0f) {
                currentVideoSpeed = 1.0f
                movie.setPlaybackParameters(PlaybackParameters(1.0f))
            }
            movie.play()
            movieStarted = true
            lastVideoSync = SystemClock.elapsedRealtime()
            return
        }
        val now = SystemClock.elapsedRealtime()
        if (now - lastVideoSync < 100L) return
        lastVideoSync = now
        val drift = desiredMs - movie.currentPosition
        if (abs(drift) > 220L) {
            // Hard resync for large drift (e.g. decode stall / resume).
            movie.seekTo(desiredMs)
            if (currentVideoSpeed != 1.0f) {
                currentVideoSpeed = 1.0f
                movie.setPlaybackParameters(PlaybackParameters(1.0f))
            }
            largeVideoDriftCount = 0
        } else if (abs(drift) > 25L) {
            // Proportional PLL speed lock brings video within ±25ms smoothly without keyframe stalls.
            val targetSpeed = (1.0f + drift / 750f).coerceIn(0.92f, 1.08f)
            if (abs(targetSpeed - currentVideoSpeed) > 0.005f) {
                currentVideoSpeed = targetSpeed
                movie.setPlaybackParameters(PlaybackParameters(targetSpeed))
            }
        } else if (currentVideoSpeed != 1.0f) {
            currentVideoSpeed = 1.0f
            movie.setPlaybackParameters(PlaybackParameters(1.0f))
        }
    }

    override fun onResume() {
        super.onResume()
        glView.onResume()
        frameLoopActive = true
        Choreographer.getInstance().postFrameCallback(frameCallback)
    }

    override fun onPause() {
        frameLoopActive = false
        Choreographer.getInstance().removeFrameCallback(frameCallback)
        menuAudio.pause()
        lastPauseKeyTapAt = 0L
        lastPauseTouchTapAt = 0L
        pauseTouchId = -1
        lastPreviewPath = ""
        if (::touchOverlay.isInitialized) touchOverlay.releaseAllGameTouches()
        releaseTriggers()
        setHatNote(-1)
        digitalDpadHeld.clear()
        setStickSlide(true, false)
        setStickSlide(false, false)
        if (menuScreen() == 4 && transportPlaying) {
            togglePauseNow()
        }
        glView.onPause()
        super.onPause()
    }

    override fun onDestroy() {
        shuttingDown = true
        ++songGeneration
        frameLoopActive = false
        Choreographer.getInstance().removeFrameCallback(frameCallback)
        for (loader in songLoaders) loader.join()
        glView.queueEvent { renderSurfaceDestroyed() }

        if (::buttonSounds.isInitialized) buttonSounds.release()
        menuAudio.release()
        movie.clearVideoSurface()
        movie.release()
        bgVideoSurface?.release()
        bgVideoSurface = null
        bgSurfaceTexture?.release()
        bgSurfaceTexture = null
        super.onDestroy()
    }

    @Deprecated("Kept for compatibility with the native chart file picker")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode in 11..13 && resultCode == RESULT_OK) {
            val uri = data?.data ?: return
            val category = requestCode - 10
            thread(name = "ImportSFX") {
                val dir = File(externalAssetsDir, "custom_sfx/$category")
                val result = runCatching {
                    dir.mkdirs()
                    val title = contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
                        ?.use { if (it.moveToFirst()) it.getString(0) else null }
                        ?.substringBeforeLast('.')?.replace(Regex("[^a-zA-Z0-9 _-]"), "_")?.take(64) ?: "SFX"
                    val tmp = File.createTempFile("clip", ".tmp", dir)
                    try {
                        SfxImport.decode(this, uri, tmp)
                        val file = File(dir, "${System.currentTimeMillis()}_$title.wav")
                        check(tmp.renameTo(file))
                        file
                    } finally { tmp.delete() }
                }
                runOnUiThread {
                    val file = result.getOrNull()
                    if (shuttingDown || isDestroyed) return@runOnUiThread
                    if (file == null || !buttonSounds.addSound(category, file.name)) {
                        file?.delete()
                        android.widget.Toast.makeText(this, "Cannot import SFX. Choose mono or stereo audio up to 30 seconds.",
                            android.widget.Toast.LENGTH_LONG).show()
                    } else glView.requestRender()
                }
            }
            return
        }
        if (requestCode != 1 || resultCode != RESULT_OK) return
        try {
            val uri = data?.data ?: return
            var fileName = "custom_chart.dsc"
            contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (idx >= 0) fileName = cursor.getString(idx) ?: fileName
                }
            }
            startChart(contentResolver.openInputStream(uri)?.use { it.readBytes() } ?: return, fileName)
        } catch (e: Exception) {
            Log.e("ComfyGame", "Cannot open chart", e)
            touchOverlay.message = e.message ?: getString(R.string.file_error)
            touchOverlay.invalidate()
        }
    }

    /** Touch events share the native viewport; the start control is drawn above GLES. */
    // Transparent raw multi-touch forwarder: ALL UI controls (Tap Mode lanes,
    // Pause button, Back button, Start button) are rendered and hit-tested inside
    // the native C++ engine with zero Android Canvas control overlays.
    private inner class TouchOverlayView : View(this@MainActivity) {
        var message = ""
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val menuTouches = mutableMapOf<Int, Pair<Float, Float>>()
        private var menuDragPointerId = -1
        private var menuDragLastY = 0f
        private var menuDragAccumY = 0f
        private var menuDragScrolled = false
        private var modDragPointerId = -1

        fun releaseAllGameTouches() {
            heldSongArrowId = -1
            gameTouchCancel(chartTime())
            menuTouches.clear()
            menuDragPointerId = -1
            menuDragAccumY = 0f
            menuDragScrolled = false
            if (modDragPointerId >= 0) {
                menuPointerUp()
                modDragPointerId = -1
            }
            pauseTouchId = -1
            lastPauseTouchTapAt = 0L
        }

        private fun screenToAdaptiveWorld(sx: Float, sy: Float): Pair<Float, Float> {
            val w = width.toFloat().coerceAtLeast(1f)
            val h = height.toFloat().coerceAtLeast(1f)
            val aspect = w / h
            val baseAspect = 1920f / 1080f
            val left: Float
            val right: Float
            val top: Float
            val bottom: Float
            if (aspect >= baseAspect) {
                val vw = 1080f * aspect
                val extra = (vw - 1920f) * 0.5f
                left = -extra; right = 1920f + extra; top = 0f; bottom = 1080f
            } else {
                val vh = 1920f / aspect
                val extra = (vh - 1080f) * 0.5f
                left = 0f; right = 1920f; top = -extra; bottom = 1080f + extra
            }
            return Pair(left + (sx / w) * (right - left), top + (sy / h) * (bottom - top))
        }

        override fun onDraw(canvas: Canvas) {
            if (message.isNotEmpty()) {
                paint.style = Paint.Style.FILL
                paint.textAlign = Paint.Align.CENTER
                paint.color = Color.WHITE
                paint.textSize = 17f * resources.displayMetrics.scaledDensity
                canvas.drawText(message, width * 0.5f, height * 0.2f, paint)
            }
        }

        override fun onTouchEvent(event: MotionEvent): Boolean {
            val action = event.actionMasked
            if (width <= 0 || height <= 0) return true
            val w = width.toFloat()
            val h = height.toFloat()

            if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
                val index = event.actionIndex
                val id = event.getPointerId(index)
                val sx = event.getX(index)
                val sy = event.getY(index)
                if (menuScreen() != 4) {
                    val pt = screenToAdaptiveWorld(sx, sy)
                    if (modDragPointerId < 0 && menuPointerDown(pt.first, pt.second)) {
                        modDragPointerId = id
                        uiSound("se_ft_sys_select_01")
                        glView.requestRender()
                        return true
                    }
                    menuTouches[id] = pt
                    if (menuScreen() == 2 && menuDragPointerId < 0 &&
                        pt.first < 920f && pt.second in 110f..980f &&
                        !(pt.first <= 130f && pt.second >= 955f)) {
                        menuDragPointerId = id
                        menuDragLastY = pt.second
                        menuDragAccumY = 0f
                        menuDragScrolled = false
                    }
                    return true
                }
                if (gameTouchDown(id, sx / w, sy / h, hitTime(event.eventTime))) {
                    applyCommands()
                    flushSounds()
                    if (nextRenderNanos == 0L) glView.requestRender()
                }
            } else if (action == MotionEvent.ACTION_MOVE && modDragPointerId >= 0) {
                val pIdx = event.findPointerIndex(modDragPointerId)
                if (pIdx >= 0) {
                    val (wx, wy) = screenToAdaptiveWorld(event.getX(pIdx), event.getY(pIdx))
                    menuPointerMove(wx, wy)
                    glView.requestRender()
                }
            } else if (action == MotionEvent.ACTION_MOVE && menuScreen() == 2 && menuDragPointerId >= 0) {
                val pIdx = event.findPointerIndex(menuDragPointerId)
                if (pIdx >= 0) {
                    val (_, wy) = screenToAdaptiveWorld(event.getX(pIdx), event.getY(pIdx))
                    menuDragAccumY += (wy - menuDragLastY)
                    menuDragLastY = wy
                    val stepPx = 74f
                    while (abs(menuDragAccumY) >= stepPx) {
                        val step = if (menuDragAccumY < 0f) 1 else -1
                        scrollSongs(step)
                        menuDragAccumY -= if (menuDragAccumY < 0f) -stepPx else stepPx
                        menuDragScrolled = true
                        if (nextRenderNanos == 0L) glView.requestRender()
                    }
                }
            } else if (action == MotionEvent.ACTION_MOVE && menuScreen() == 4) {
                val t = hitTime(event.eventTime)
                for (i in 0 until event.pointerCount) {
                    val id = event.getPointerId(i)
                    gameTouchMove(id, event.getX(i) / w, event.getY(i) / h, t)
                }
                flushSounds()
            } else if (action == MotionEvent.ACTION_CANCEL) {
                releaseAllGameTouches()
            } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) {
                val index = event.actionIndex
                val id = event.getPointerId(index)
                if (id == modDragPointerId) {
                    menuPointerUp()
                    modDragPointerId = -1
                    uiSound("se_ft_sys_enter_01")
                    glView.requestRender()
                    return true
                }
                val origin = menuTouches.remove(id)
                val wasDragged = (id == menuDragPointerId && menuDragScrolled)
                if (id == menuDragPointerId) {
                    menuDragPointerId = -1
                    menuDragAccumY = 0f
                    menuDragScrolled = false
                }
                if (origin != null && menuScreen() != 4) {
                    if (wasDragged) {
                        if (nextRenderNanos == 0L) glView.requestRender()
                        return true
                    }
                    val (x, y) = screenToAdaptiveWorld(event.getX(index), event.getY(index))
                    val dx = x - origin.first
                    val dy = y - origin.second
                    if (menuScreen() == 2 && abs(dy) > 75f && abs(dy) > abs(dx))
                        scrollSongs((if (dy > 0) -1 else 1) * (abs(dy) / 95f).toInt().coerceAtLeast(1))
                    else if (menuScreen() == 2 && abs(dx) > 130f && abs(dx) > abs(dy))
                        frontendAction(if (dx > 0) 2 else 3)
                    else {
                        val before = menuScreen()
                        when (val hit = menuTouch(x, y)) {
                            in 11..13 -> startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                                addCategory(Intent.CATEGORY_OPENABLE)
                                type = "audio/*"
                            }, hit)
                            1 -> { uiSound("se_ft_music_selector_enter_01"); selectSong() }
                            2, 6 -> uiSound("se_ft_music_selector_select_01")
                            3 -> uiSound("se_ft_music_selector_difficulty_change_01")
                            4 -> uiSound("se_ft_sys_select_01")
                            5 -> uiSound("se_ft_sys_cansel_01")
                            7 -> uiSound("se_ft_main_enter_01")
                            8 -> { uiSound("se_ft_sys_select_01"); openDmaStoreInGame() }
                            else -> if (menuScreen() != before) uiSound("se_ft_sys_select_01")
                        }
                    }
                    syncVolumes()
                    if (nextRenderNanos == 0L) glView.requestRender()
                } else if (menuScreen() == 4) {
                    gameTouchUp(id, hitTime(event.eventTime))
                    flushSounds()
                }
            }
            return true
        }
    }

    companion object {
        const val EXTRA_ASSETS_DIR = "extra_assets_dir"
        const val EXTRA_MODS_DIR = "extra_mods_dir"
        init { System.loadLibrary("comfy_android") }
    }
}

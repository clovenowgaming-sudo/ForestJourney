package com.vinzgd.forestjourney

import android.app.ActivityManager
import android.content.Context
import android.graphics.Bitmap
import android.opengl.GLSurfaceView
import android.view.Choreographer
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/** Input written by the UI thread and consumed once per frame by the GL thread. */
class Controls {
    @Volatile var moveX = 0f
    @Volatile var moveY = 0f
    @Volatile var jump = false
    @Volatile var run = false
    private var lookX = 0f
    private var lookY = 0f

    @Synchronized fun addLook(x: Float, y: Float) { lookX += x; lookY += y }
    @Synchronized fun takeLook(out: FloatArray) { out[0] = lookX; out[1] = lookY; lookX = 0f; lookY = 0f }
}

class GameView(context: Context, private val controls: Controls, private val listener: (FloatArray) -> Unit) :
    GLSurfaceView(context), GLSurfaceView.Renderer, Choreographer.FrameCallback {

    @Volatile var fpsCap = 30
    private var active = false
    private var lastRequest = 0L
    private var lastFrame = 0L
    private var lastReport = 0L
    private var seenSteps = -1
    private val look = FloatArray(2)
    private val state = FloatArray(S.COUNT)

    init {
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
        val info = ActivityManager.MemoryInfo().also { am.getMemoryInfo(it) }
        // Texture budget: about 1/16 of physical RAM, within sane limits.
        val budget = (info.totalMem / 16 / (1024 * 1024)).toInt().coerceIn(64, 384)
        setEGLContextClientVersion(3)   // drivers hand out their highest ES 3.x context
        setEGLConfigChooser(8, 8, 8, 0, 0, 0)
        preserveEGLContextOnPause = true
        setRenderer(this)
        renderMode = RENDERMODE_WHEN_DIRTY
        val assets = context.applicationContext.assets
        queueEvent { Native.create(assets, budget) }
    }

    fun resumeGame() {
        onResume()
        active = true
        lastFrame = 0
        Choreographer.getInstance().postFrameCallback(this)
    }

    fun pauseGame() {
        active = false
        Choreographer.getInstance().removeFrameCallback(this)
        onPause()
    }

    override fun doFrame(frameTimeNanos: Long) {
        if (!active) return
        Choreographer.getInstance().postFrameCallback(this)
        // Small tolerance so a 60 Hz display yields an even 30 or 60 fps.
        if (frameTimeNanos - lastRequest >= 1_000_000_000L / fpsCap - 4_000_000L) {
            lastRequest = frameTimeNanos
            requestRender()
        }
    }

    fun apply(g: Gfx) {
        fpsCap = g.fpsCap
        val v = g.toNative()
        queueEvent { Native.settings(v) }
    }

    fun command(id: Int, value: Float) = queueEvent { Native.command(id, value) }

    fun capture(done: (Bitmap?) -> Unit) = queueEvent {
        val data = Native.capture()
        if (data == null) { post { done(null) }; return@queueEvent }
        val w = data[0]
        val h = data[1]
        val px = IntArray(w * h)
        for (y in 0 until h) {
            val src = 2 + (h - 1 - y) * w
            for (x in 0 until w) {
                val c = data[src + x]   // RGBA bytes read as ABGR
                px[y * w + x] = -0x1000000 or (c and 0x00ff00) or ((c and 0xff) shl 16) or ((c shr 16) and 0xff)
            }
        }
        val bmp = Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
        post { done(bmp) }
    }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) = Native.surfaceCreated()

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) = Native.resize(width, height)

    override fun onDrawFrame(gl: GL10?) {
        val now = System.nanoTime()
        val dt = if (lastFrame == 0L) 1f / fpsCap else (now - lastFrame) / 1e9f
        lastFrame = now
        controls.takeLook(look)
        Native.frame(dt, controls.moveX, controls.moveY, look[0], look[1], controls.jump, controls.run, state)
        // Report ~10x per second, and immediately for events that must not be missed.
        val steps = state[S.STEPS].toInt()
        if (now - lastReport > 100_000_000L || steps != seenSteps || state[S.NEWSPOT] >= 0f) {
            lastReport = now
            seenSteps = steps
            val copy = state.copyOf()
            post { listener(copy) }
        }
    }
}

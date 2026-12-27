package com.vinzgd.forestjourney

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.view.MotionEvent
import android.view.View
import kotlin.math.hypot

/** Left half: floating joystick. Right half: drag to turn the camera. */
class TouchLayer(context: Context, private val controls: Controls) : View(context) {
    private val d = resources.displayMetrics.density
    private val radius = 60 * d
    private var stickId = -1
    private var lookId = -1
    private var baseX = 0f; private var baseY = 0f; private var knobX = 0f; private var knobY = 0f
    private var lastX = 0f; private var lastY = 0f
    private val ring = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0x66ffffff; style = Paint.Style.STROKE; strokeWidth = 2 * d }
    private val knob = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0x88ffffff.toInt() }
    var showStick = true
        set(v) { field = v; invalidate() }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        val i = e.actionIndex
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val x = e.getX(i)
                if (x < width * 0.45f && stickId < 0) {
                    stickId = e.getPointerId(i)
                    baseX = x; baseY = e.getY(i); knobX = baseX; knobY = baseY
                } else if (lookId < 0) {
                    lookId = e.getPointerId(i)
                    lastX = x; lastY = e.getY(i)
                }
            }
            MotionEvent.ACTION_MOVE -> for (p in 0 until e.pointerCount) {
                when (e.getPointerId(p)) {
                    stickId -> {
                        var dx = e.getX(p) - baseX
                        var dy = e.getY(p) - baseY
                        val len = hypot(dx, dy)
                        if (len > radius) { dx *= radius / len; dy *= radius / len }
                        knobX = baseX + dx; knobY = baseY + dy
                        controls.moveX = dx / radius
                        controls.moveY = -dy / radius
                    }
                    lookId -> {
                        val k = 3.6f / width
                        controls.addLook((e.getX(p) - lastX) * k, -(e.getY(p) - lastY) * k)
                        lastX = e.getX(p); lastY = e.getY(p)
                    }
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> release(e.getPointerId(i))
            MotionEvent.ACTION_CANCEL -> { release(stickId); release(lookId) }
        }
        invalidate()
        return true
    }

    private fun release(id: Int) {
        if (id == stickId) { stickId = -1; controls.moveX = 0f; controls.moveY = 0f }
        if (id == lookId) lookId = -1
    }

    override fun onDraw(canvas: Canvas) {
        if (!showStick) return
        if (stickId >= 0) {
            canvas.drawCircle(baseX, baseY, radius, ring)
            canvas.drawCircle(knobX, knobY, radius * 0.4f, knob)
        } else {
            canvas.drawCircle(110 * d, height - 110 * d, radius, ring)
        }
    }
}

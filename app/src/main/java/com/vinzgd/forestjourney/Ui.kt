package com.vinzgd.forestjourney

import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.view.MotionEvent
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.TextView

fun Context.dp(v: Int) = (v * resources.displayMetrics.density).toInt()

private fun pill(context: Context) = GradientDrawable().apply {
    cornerRadius = context.dp(22).toFloat()
    setColor(0x88101810.toInt())
    setStroke(context.dp(1), 0x55ffffff)
}

fun Context.label(text: String, size: Float = 14f) = TextView(this).apply {
    this.text = text
    textSize = size
    setTextColor(Color.WHITE)
    setShadowLayer(3f, 1f, 1f, Color.BLACK)
}

fun Context.button(text: String, onClick: () -> Unit) = label(text, 14f).apply {
    background = pill(context)
    gravity = android.view.Gravity.CENTER
    setPadding(dp(16), dp(10), dp(16), dp(10))
    isClickable = true
    setOnClickListener { onClick() }
}

/** A button that stays active while held, for jump and run. */
fun Context.holdButton(text: String, onHold: (Boolean) -> Unit) = label(text, 14f).apply {
    background = pill(context)
    gravity = android.view.Gravity.CENTER
    setOnTouchListener { v, e ->
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> { onHold(true); v.alpha = 0.6f }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> { onHold(false); v.alpha = 1f; v.performClick() }
        }
        true
    }
}

fun LinearLayout.slider(title: String, min: Int, max: Int, value: Int, format: (Int) -> String, onChange: (Int) -> Unit) {
    val text = context.label("$title: ${format(value)}")
    addView(text)
    addView(SeekBar(context).apply {
        this.max = max - min
        progress = value - min
        setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(s: SeekBar?, p: Int, fromUser: Boolean) {
                text.text = "$title: ${format(p + min)}"
                if (fromUser) onChange(p + min)
            }
            override fun onStartTrackingTouch(s: SeekBar?) {}
            override fun onStopTrackingTouch(s: SeekBar?) {}
        })
    })
}

fun LinearLayout.toggle(title: String, value: Boolean, onChange: (Boolean) -> Unit) {
    addView(CheckBox(context).apply {
        text = title
        setTextColor(Color.WHITE)
        isChecked = value
        setOnCheckedChangeListener { _, v -> onChange(v) }
    })
}

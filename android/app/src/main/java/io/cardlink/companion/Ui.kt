package io.cardlink.companion

import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.content.res.ColorStateList
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView

/** Small helpers for the UI that is built in code. */
object Ui {
    val BG = Color.rgb(20, 22, 26)
    val PANEL = Color.rgb(31, 35, 43)
    val KEY = Color.rgb(48, 53, 63)
    val KEY_ON = Color.rgb(224, 160, 48)
    val TEXT = Color.rgb(232, 228, 218)
    val DIM = Color.rgb(150, 152, 160)
    val OK = Color.rgb(79, 209, 139)
    val BAD = Color.rgb(235, 100, 90)

    fun Context.dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    fun bg(color: Int, radius: Float) = GradientDrawable().apply {
        setColor(color); cornerRadius = radius
    }

    fun Context.keyButton(label: String, color: Int = KEY, onClick: (View) -> Unit): Button =
        Button(this).apply {
            text = label
            isAllCaps = false
            setTextColor(TEXT)
            textSize = 15f
            minWidth = 0; minimumWidth = 0
            minHeight = 0; minimumHeight = dp(44)
            setPadding(dp(12), dp(6), dp(12), dp(6))
            isFocusable = false // focus stays on the screen (keyboard)
            stateListAnimator = null
            background = RippleDrawable(ColorStateList.valueOf(Color.argb(60, 255, 255, 255)),
                bg(color, dp(8).toFloat()), null)
            setOnClickListener(onClick)
        }

    fun Button.tint(color: Int) {
        background = RippleDrawable(ColorStateList.valueOf(Color.argb(60, 255, 255, 255)),
            bg(color, context.dp(8).toFloat()), null)
        setTextColor(if (color == KEY_ON) Color.BLACK else TEXT)
    }

    fun Context.label(t: String, size: Float = 14f, color: Int = TEXT) = TextView(this).apply {
        text = t; textSize = size; setTextColor(color); gravity = Gravity.CENTER_VERTICAL
    }

    fun Context.row(vararg views: View, spacing: Int = 6): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
        for (v in views) addView(v, LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT
        ).apply { marginEnd = dp(spacing) })
    }

    fun lp(w: Int, h: Int, weight: Float = 0f) = LinearLayout.LayoutParams(w, h, weight)
    const val MATCH = ViewGroup.LayoutParams.MATCH_PARENT
    const val WRAP = ViewGroup.LayoutParams.WRAP_CONTENT

    fun human(n: Long): String = when {
        n < 1024 -> "$n B"
        n < 1024 * 1024 -> String.format("%.1f KB", n / 1024.0)
        n < 1024L * 1024 * 1024 -> String.format("%.1f MB", n / 1048576.0)
        else -> String.format("%.2f GB", n / 1073741824.0)
    }
}

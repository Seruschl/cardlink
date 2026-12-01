package io.cardlink.companion

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.text.InputType
import android.view.KeyEvent
import android.view.View
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import java.nio.ByteBuffer

/**
 * Shows the Cardputer display enlarged pixel-perfect and takes keyboard input
 * (hardware keyboard and on-screen keyboard).
 */
class ScreenView(ctx: Context) : View(ctx) {

    /** Receives finished input. */
    interface Sink {
        fun text(s: String)
        fun key(linuxCode: Int, mods: List<Int>)
        /** Press/release a key separately so that holding a key reaches the Cardputer. */
        fun keyState(linuxCode: Int, down: Boolean)
    }

    var sink: Sink? = null
    var smooth = false
        set(v) { field = v; paint.isFilterBitmap = v; invalidate() }

    private val lock = Any()
    private var pending: ByteArray? = null
    private var bmp: Bitmap? = null
    private val paint = Paint().apply { isFilterBitmap = false }
    private val border = Paint().apply { color = Color.rgb(60, 64, 72); style = Paint.Style.STROKE; strokeWidth = 2f }
    private val hint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.GRAY; textAlign = Paint.Align.CENTER }
    private val dst = RectF()
    var message: String? = L.t("Verbinde …", "Connecting …")
        set(v) { field = v; postInvalidate() }

    init {
        isFocusable = true
        isFocusableInTouchMode = true
        setBackgroundColor(Color.BLACK)
        setOnClickListener { toggleKeyboard() }
    }

    private var kbdShown = false

    /** Show/hide the on-screen keyboard (tap the image or the "Keyboard" button). */
    fun toggleKeyboard() {
        requestFocus()
        val c = windowInsetsController
        val visible = rootWindowInsets?.isVisible(android.view.WindowInsets.Type.ime()) ?: kbdShown
        if (visible) c?.hide(android.view.WindowInsets.Type.ime()) else c?.show(android.view.WindowInsets.Type.ime())
        kbdShown = !visible
    }

    fun setSize(w: Int, h: Int) {
        synchronized(lock) {
            bmp = Bitmap.createBitmap(w, h, Bitmap.Config.RGB_565)
            pending = null
        }
        postInvalidate()
    }

    /** Called from the stream thread: take the buffer, draw on the UI thread. */
    fun pushFrame(buf: ByteArray) {
        synchronized(lock) {
            val p = pending
            if (p == null || p.size != buf.size) pending = buf.copyOf() else System.arraycopy(buf, 0, p, 0, buf.size)
        }
        postInvalidate()
    }

    fun snapshot(scale: Int): Bitmap? = synchronized(lock) {
        val b = bmp ?: return null
        Bitmap.createScaledBitmap(b.copy(Bitmap.Config.ARGB_8888, false), b.width * scale, b.height * scale, false)
    }

    override fun onDraw(canvas: Canvas) {
        synchronized(lock) {
            val b = bmp
            val p = pending
            if (b != null && p != null && p.size == b.byteCount) {
                b.copyPixelsFromBuffer(ByteBuffer.wrap(p))
            }
            if (b != null && p != null) {
                // largest integer scale, otherwise smooth
                val sx = width.toFloat() / b.width
                val sy = height.toFloat() / b.height
                var s = minOf(sx, sy)
                if (!smooth && s >= 2f) s = kotlin.math.floor(s)
                val w = b.width * s
                val h = b.height * s
                dst.set((width - w) / 2, (height - h) / 2, (width + w) / 2, (height + h) / 2)
                canvas.drawBitmap(b, null as Rect?, dst, paint)
                canvas.drawRect(dst.left - 2, dst.top - 2, dst.right + 2, dst.bottom + 2, border)
            }
        }
        message?.let {
            hint.textSize = 18f * resources.displayMetrics.density
            canvas.drawText(it, width / 2f, height - hint.textSize, hint)
        }
    }

    // ---------------------------------------------------------------- Input

    override fun onCheckIsTextEditor() = true

    override fun onCreateInputConnection(outAttrs: EditorInfo): InputConnection {
        outAttrs.inputType = InputType.TYPE_CLASS_TEXT or
            InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD or
            InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_FLAG_NO_FULLSCREEN or
            EditorInfo.IME_ACTION_NONE
        return Conn(this)
    }

    /** Forwards text from the on-screen keyboard, including composing text. */
    private inner class Conn(v: View) : BaseInputConnection(v, false) {
        private var composing = ""

        private fun replaceComposing(new: String) {
            var p = 0
            while (p < composing.length && p < new.length && composing[p] == new[p]) p++
            repeat(composing.length - p) { sink?.key(Keys.BACKSPACE, emptyList()) }
            if (p < new.length) sink?.text(new.substring(p))
            composing = new
        }

        override fun commitText(text: CharSequence, newCursorPosition: Int): Boolean {
            replaceComposing(text.toString()); composing = ""; return true
        }

        override fun setComposingText(text: CharSequence, newCursorPosition: Int): Boolean {
            replaceComposing(text.toString()); return true
        }

        override fun finishComposingText(): Boolean { composing = ""; return true }

        override fun deleteSurroundingText(beforeLength: Int, afterLength: Int): Boolean {
            repeat(beforeLength.coerceAtMost(64)) { sink?.key(Keys.BACKSPACE, emptyList()) }
            repeat(afterLength.coerceAtMost(64)) { sink?.key(Keys.DELETE, emptyList()) }
            return true
        }

        override fun sendKeyEvent(event: KeyEvent): Boolean {
            if (event.action == KeyEvent.ACTION_DOWN) handleKey(event)
            return true
        }

        override fun performEditorAction(actionCode: Int): Boolean {
            sink?.key(Keys.ENTER, emptyList()); return true
        }
    }

    /** Hardware keys currently held: Android code -> Linux code. */
    private val held = HashMap<Int, Int>()

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        val s = sink ?: return super.onKeyDown(keyCode, event)
        if (keyCode == KeyEvent.KEYCODE_BACK) return super.onKeyDown(keyCode, event)
        // Shift is already part of the character, do not forward it
        if (keyCode == KeyEvent.KEYCODE_SHIFT_LEFT || keyCode == KeyEvent.KEYCODE_SHIFT_RIGHT) return true
        val ch = event.unicodeChar
        if (ch != 0 && !event.isCtrlPressed && !event.isAltPressed && ch >= 0x20 && ch != 0x7f) {
            s.text(String(Character.toChars(ch)))
            return true
        }
        val code = Keys.fromAndroid(keyCode) ?: return super.onKeyDown(keyCode, event)
        if (event.repeatCount == 0 && keyCode !in held) {
            held[keyCode] = code
            s.keyState(code, true)
        }
        return true
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        val code = held.remove(keyCode)
        if (code != null) { sink?.keyState(code, false); return true }
        return if (Keys.fromAndroid(keyCode) != null || event.isPrintingKey ||
            keyCode == KeyEvent.KEYCODE_SHIFT_LEFT || keyCode == KeyEvent.KEYCODE_SHIFT_RIGHT) true
        else super.onKeyUp(keyCode, event)
    }

    /** Release all held keys (focus lost, app in background). */
    fun releaseAll() {
        for (code in held.values) sink?.keyState(code, false)
        held.clear()
    }

    override fun onFocusChanged(gainFocus: Boolean, direction: Int, previouslyFocusedRect: android.graphics.Rect?) {
        super.onFocusChanged(gainFocus, direction, previouslyFocusedRect)
        if (!gainFocus) releaseAll()
    }

    /** Key from the on-screen keyboard (only arrives as a short tap). */
    fun handleKey(e: KeyEvent): Boolean {
        val s = sink ?: return false
        if (e.keyCode == KeyEvent.KEYCODE_BACK) return false
        val ch = e.unicodeChar
        if (ch != 0 && !e.isCtrlPressed && !e.isAltPressed && ch >= 0x20 && ch != 0x7f) {
            s.text(String(Character.toChars(ch)))
            return true
        }
        val code = Keys.fromAndroid(e.keyCode) ?: return false
        s.key(code, Keys.modsOf(e))
        return true
    }
}

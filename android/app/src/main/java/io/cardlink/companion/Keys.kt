package io.cardlink.companion

import android.view.KeyEvent

/** Linux key codes (input-event-codes.h) and translation from Android key codes. */
object Keys {
    const val ESC = 1
    const val BACKSPACE = 14
    const val TAB = 15
    const val ENTER = 28
    const val LEFTCTRL = 29
    const val LEFTSHIFT = 42
    const val LEFTALT = 56
    const val SPACE = 57
    const val HOME = 102
    const val UP = 103
    const val PAGEUP = 104
    const val LEFT = 105
    const val RIGHT = 106
    const val END = 107
    const val DOWN = 108
    const val PAGEDOWN = 109
    const val DELETE = 111
    const val VOLUMEDOWN = 114
    const val VOLUMEUP = 115

    private val map: Map<Int, Int> by lazy {
        val m = HashMap<Int, Int>()
        val letters = "QWERTYUIOP" to 16
        val l2 = "ASDFGHJKL" to 30
        val l3 = "ZXCVBNM" to 44
        for ((row, start) in listOf(letters, l2, l3)) {
            row.forEachIndexed { i, c -> m[KeyEvent.KEYCODE_A + (c - 'A')] = start + i }
        }
        m[KeyEvent.KEYCODE_0] = 11
        for (d in 1..9) m[KeyEvent.KEYCODE_0 + d] = 1 + d
        m[KeyEvent.KEYCODE_ESCAPE] = ESC
        m[KeyEvent.KEYCODE_DEL] = BACKSPACE
        m[KeyEvent.KEYCODE_FORWARD_DEL] = DELETE
        m[KeyEvent.KEYCODE_TAB] = TAB
        m[KeyEvent.KEYCODE_ENTER] = ENTER
        m[KeyEvent.KEYCODE_NUMPAD_ENTER] = ENTER
        m[KeyEvent.KEYCODE_SPACE] = SPACE
        m[KeyEvent.KEYCODE_DPAD_UP] = UP
        m[KeyEvent.KEYCODE_DPAD_DOWN] = DOWN
        m[KeyEvent.KEYCODE_DPAD_LEFT] = LEFT
        m[KeyEvent.KEYCODE_DPAD_RIGHT] = RIGHT
        m[KeyEvent.KEYCODE_MOVE_HOME] = HOME
        m[KeyEvent.KEYCODE_MOVE_END] = END
        m[KeyEvent.KEYCODE_PAGE_UP] = PAGEUP
        m[KeyEvent.KEYCODE_PAGE_DOWN] = PAGEDOWN
        m[KeyEvent.KEYCODE_MINUS] = 12
        m[KeyEvent.KEYCODE_EQUALS] = 13
        m[KeyEvent.KEYCODE_LEFT_BRACKET] = 26
        m[KeyEvent.KEYCODE_RIGHT_BRACKET] = 27
        m[KeyEvent.KEYCODE_SEMICOLON] = 39
        m[KeyEvent.KEYCODE_APOSTROPHE] = 40
        m[KeyEvent.KEYCODE_GRAVE] = 41
        m[KeyEvent.KEYCODE_BACKSLASH] = 43
        m[KeyEvent.KEYCODE_COMMA] = 51
        m[KeyEvent.KEYCODE_PERIOD] = 52
        m[KeyEvent.KEYCODE_SLASH] = 53
        for (f in 0..9) m[KeyEvent.KEYCODE_F1 + f] = 59 + f
        m[KeyEvent.KEYCODE_F11] = 87
        m[KeyEvent.KEYCODE_F12] = 88
        m[KeyEvent.KEYCODE_CTRL_LEFT] = LEFTCTRL
        m[KeyEvent.KEYCODE_CTRL_RIGHT] = LEFTCTRL
        m[KeyEvent.KEYCODE_ALT_LEFT] = LEFTALT
        m[KeyEvent.KEYCODE_ALT_RIGHT] = LEFTALT
        m
    }

    fun fromAndroid(keyCode: Int): Int? = map[keyCode]

    fun modsOf(e: KeyEvent): List<Int> = buildList {
        if (e.isCtrlPressed) add(LEFTCTRL)
        if (e.isAltPressed) add(LEFTALT)
        if (e.isShiftPressed) add(LEFTSHIFT)
    }
}

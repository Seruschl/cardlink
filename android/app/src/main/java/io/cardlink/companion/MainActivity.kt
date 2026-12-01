package io.cardlink.companion

import android.app.Activity
import android.app.AlertDialog
import android.content.ContentValues
import android.content.Intent
import android.graphics.Bitmap
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.MediaStore
import android.text.InputType
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.WindowInsets
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import io.cardlink.companion.Ui.MATCH
import io.cardlink.companion.Ui.WRAP
import io.cardlink.companion.Ui.dp
import io.cardlink.companion.Ui.keyButton
import io.cardlink.companion.Ui.label
import io.cardlink.companion.Ui.lp
import io.cardlink.companion.Ui.row
import io.cardlink.companion.Ui.tint
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class MainActivity : Activity(), ScreenView.Sink {

    private val main = Handler(Looper.getMainLooper())
    private lateinit var conn: Conn
    private lateinit var api: Api

    private lateinit var screen: ScreenView
    private lateinit var status: TextView
    private lateinit var screenPage: View
    private lateinit var files: FilesPanel
    private lateinit var tabScreen: Button
    private lateinit var tabFiles: Button

    @Volatile private var streamThread: Thread? = null
    @Volatile private var frames = 0

    // latching modifiers of the key bar
    private val latched = linkedSetOf<Int>()
    private val modButtons = HashMap<Int, Button>()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        L.init(this)
        conn = Conn.load(this)
        api = Api(conn)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        setContentView(buildUi())
        if (!conn.valid) showSettings(first = true)
    }

    override fun onStart() {
        super.onStart()
        startStream()
        main.post(fpsTick)
    }

    override fun onStop() {
        super.onStop()
        screen.releaseAll()
        stopStream()
        main.removeCallbacks(fpsTick)
    }

    // ------------------------------------------------------------------ UI

    private fun buildUi(): View {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Ui.BG)
            setPadding(dp(10), dp(8), dp(10), dp(8))
            // Android 15 draws edge-to-edge: keep status bar, navigation and keyboard clear ourselves
            setOnApplyWindowInsetsListener { v, ins ->
                val i = ins.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.ime() or WindowInsets.Type.displayCutout())
                v.setPadding(i.left + dp(10), i.top + dp(8), i.right + dp(10), i.bottom + dp(8))
                WindowInsets.CONSUMED
            }
        }

        // header
        tabScreen = keyButton(L.t("Bildschirm", "Screen")) { showPage(true) }
        tabFiles = keyButton(L.t("Dateien", "Files")) { showPage(false) }
        status = label("", 13f, Ui.DIM).apply { setPadding(dp(12), 0, dp(12), 0) }
        val top = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            addView(label("CardLink", 20f).apply { setPadding(dp(4), 0, dp(16), 0) })
            addView(tabScreen, lp(WRAP, WRAP).apply { marginEnd = dp(6) })
            addView(tabFiles)
            addView(status, lp(0, WRAP, 1f))
            addView(keyButton(L.t("Einstellungen", "Settings")) { showSettings(false) })
        }
        root.addView(top, lp(MATCH, WRAP))

        val content = FrameLayout(this)
        screenPage = buildScreenPage()
        files = FilesPanel(this, api)
        content.addView(screenPage, FrameLayout.LayoutParams(MATCH, MATCH))
        content.addView(files.view, FrameLayout.LayoutParams(MATCH, MATCH))
        root.addView(content, lp(MATCH, 0, 1f).apply { topMargin = dp(8) })
        showPage(true)
        return root
    }

    private fun showPage(screenTab: Boolean) {
        screenPage.visibility = if (screenTab) View.VISIBLE else View.GONE
        files.view.visibility = if (screenTab) View.GONE else View.VISIBLE
        tabScreen.tint(if (screenTab) Ui.KEY_ON else Ui.KEY)
        tabFiles.tint(if (screenTab) Ui.KEY else Ui.KEY_ON)
        if (screenTab) screen.requestFocus() else files.refreshIfEmpty()
    }

    private fun buildScreenPage(): View {
        val page = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        screen = ScreenView(this).also {
            it.sink = this
            it.smooth = getSharedPreferences("conn", MODE_PRIVATE).getBoolean("smooth", false)
        }
        page.addView(screen, lp(MATCH, 0, 1f))

        // key bar 1: special keys
        fun k(label: String, code: Int) = holdButton(label, code)
        fun mod(label: String, code: Int) = keyButton(label) { toggleLatch(code) }.also { modButtons[code] = it }
        val keys1 = row(
            k("Esc", Keys.ESC), k("Tab", Keys.TAB),
            mod("Shift", Keys.LEFTSHIFT), mod(L.t("Strg", "Ctrl"), Keys.LEFTCTRL), mod("Alt", Keys.LEFTALT),
            k("←", Keys.LEFT), k("↑", Keys.UP), k("↓", Keys.DOWN), k("→", Keys.RIGHT),
            k("⌫", Keys.BACKSPACE), k(L.t("Entf", "Del"), Keys.DELETE), k("Enter", Keys.ENTER),
            k(L.t("Pos1", "Home"), Keys.HOME), k(L.t("Ende", "End"), Keys.END), k(L.t("Bild↑", "PgUp"), Keys.PAGEUP), k(L.t("Bild↓", "PgDn"), Keys.PAGEDOWN),
        )
        page.addView(HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            addView(keys1)
        }, lp(MATCH, WRAP).apply { topMargin = dp(8) })

        // row 2: send text, on-screen keyboard, screenshot
        val input = EditText(this).apply {
            hint = L.t("Text zum Eintippen auf dem Cardputer …", "Text to type on the Cardputer …")
            setTextColor(Ui.TEXT); setHintTextColor(Ui.DIM)
            isSingleLine = true
            inputType = InputType.TYPE_CLASS_TEXT
            imeOptions = EditorInfo.IME_ACTION_SEND
            background = Ui.bg(Ui.PANEL, dp(8).toFloat())
            setPadding(dp(12), dp(8), dp(12), dp(8))
        }
        var withEnter = false
        lateinit var enterBtn: Button
        enterBtn = keyButton("+ Enter") {
            withEnter = !withEnter; enterBtn.tint(if (withEnter) Ui.KEY_ON else Ui.KEY)
        }
        val send = {
            val t = input.text.toString()
            if (t.isNotEmpty() || withEnter) {
                text(t + if (withEnter) "\n" else "")
                input.setText("")
            }
        }
        input.setOnEditorActionListener { _, id, ev ->
            if (id == EditorInfo.IME_ACTION_SEND || ev?.keyCode == KeyEvent.KEYCODE_ENTER) { send(); true } else false
        }
        val row2 = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            addView(input, lp(0, WRAP, 1f).apply { marginEnd = dp(6) })
            addView(enterBtn, lp(WRAP, WRAP).apply { marginEnd = dp(6) })
            addView(keyButton(L.t("Senden", "Send")) { send() }, lp(WRAP, WRAP).apply { marginEnd = dp(16) })
            addView(keyButton(L.t("Tastatur", "Keyboard")) { screen.toggleKeyboard() }, lp(WRAP, WRAP).apply { marginEnd = dp(6) })
            addView(keyButton("Screenshot") { saveScreenshot() })
        }
        page.addView(row2, lp(MATCH, WRAP).apply { topMargin = dp(8) })
        return page
    }

    // ------------------------------------------------------------ Input

    private fun toggleLatch(code: Int) {
        if (!latched.remove(code)) latched.add(code)
        modButtons[code]?.tint(if (code in latched) Ui.KEY_ON else Ui.KEY)
    }

    private fun consumeLatched(): List<Int> {
        val m = latched.toList()
        latched.clear()
        modButtons.values.forEach { it.tint(Ui.KEY) }
        return m
    }

    /**
     * Key bar button: press and release are sent separately so that
     * "hold Esc" etc. works. Latched modifiers are pressed along
     * and released afterwards.
     */
    @android.annotation.SuppressLint("ClickableViewAccessibility")
    private fun holdButton(label: String, code: Int): Button {
        val b = keyButton(label) { }
        var mods = emptyList<Int>()
        var down = false
        b.setOnTouchListener { v, ev ->
            when (ev.actionMasked) {
                android.view.MotionEvent.ACTION_DOWN -> {
                    screen.requestFocus()
                    v.isPressed = true
                    b.tint(Ui.KEY_ON)
                    mods = consumeLatched()
                    down = true
                    val m = mods
                    queue(L.t("Taste", "Key")) { m.forEach { api.keyValue(it, true) }; api.keyValue(code, true) }
                }
                android.view.MotionEvent.ACTION_UP, android.view.MotionEvent.ACTION_CANCEL -> if (down) {
                    down = false
                    v.isPressed = false
                    b.tint(Ui.KEY)
                    val m = mods
                    queue(L.t("Taste", "Key")) { api.keyValue(code, false); m.asReversed().forEach { api.keyValue(it, false) } }
                }
            }
            true
        }
        return b
    }

    override fun keyState(linuxCode: Int, down: Boolean) {
        queue(L.t("Taste", "Key")) { api.keyValue(linuxCode, down) }
    }

    private fun queue(what: String, block: () -> Unit) {
        Api.inputQueue.execute {
            try { block() } catch (e: Exception) {
                main.post { Toast.makeText(this, "$what: ${e.message}", Toast.LENGTH_SHORT).show() }
            }
        }
    }

    override fun key(linuxCode: Int, mods: List<Int>) {
        val all = (mods + consumeLatched()).distinct()
        queue(L.t("Taste", "Key")) { api.key(linuxCode, all) }
    }

    override fun text(s: String) {
        val mods = consumeLatched()
        if (mods.isNotEmpty() && s.length == 1) {
            // e.g. Ctrl + C via the on-screen keyboard
            queue(L.t("Taste", "Key")) { api.keyChar(s.lowercase(), mods) }
        } else {
            queue("Text") {
                val skipped = api.text(s)
                if (skipped > 0) main.post {
                    Toast.makeText(this, L.t("$skipped Zeichen gibt es auf dem Cardputer nicht (z. B. Umlaute)", "$skipped characters don't exist on the Cardputer (e.g. umlauts)"), Toast.LENGTH_SHORT).show()
                }
            }
        }
    }

    // ------------------------------------------------------------- Stream

    private fun startStream() {
        if (streamThread != null || !conn.valid) return
        val t = Thread {
            var wait = 500L
            while (streamThread === Thread.currentThread()) {
                try {
                    screen.message = L.t("Verbinde mit ${conn.host} …", "Connecting to ${conn.host} …")
                    api.stream(15,
                        onSize = { w, h -> screen.setSize(w, h) },
                        onFrame = { buf, _, _ ->
                            // completely black = display is asleep (the launcher clears the framebuffer then)
                            val dark = buf.all { it == 0.toByte() }
                            val m = if (dark) L.t("Display aus – eine Taste (z. B. Tab) weckt es", "Display off – any key (e.g. Tab) wakes it") else null
                            if (screen.message != m) screen.message = m
                            frames++
                            screen.pushFrame(buf)
                            wait = 500L
                        },
                        isActive = { streamThread === Thread.currentThread() })
                } catch (e: Exception) {
                    if (streamThread !== Thread.currentThread()) break
                    val msg = if (e is ApiException && e.code == 401) L.t("Token falsch – bitte Einstellungen prüfen", "Wrong token – please check the settings")
                    else L.t("Keine Verbindung (${e.javaClass.simpleName}) – neuer Versuch …", "No connection (${e.javaClass.simpleName}) – retrying …")
                    screen.message = msg
                    main.post { setStatus(false) }
                    try { Thread.sleep(wait) } catch (_: InterruptedException) { break }
                    wait = (wait * 2).coerceAtMost(5000L)
                }
            }
        }
        streamThread = t
        t.isDaemon = true
        t.start()
    }

    private fun stopStream() {
        val t = streamThread
        streamThread = null
        t?.interrupt()
    }

    private val fpsTick = object : Runnable {
        override fun run() {
            setStatus(screen.message == null || screen.message!!.startsWith("Display"))
            main.postDelayed(this, 1000)
        }
    }

    private fun setStatus(connected: Boolean) {
        val f = frames; frames = 0
        status.text = if (connected) L.t("● ${conn.host} · $f Bilder/s", "● ${conn.host} · $f fps") else L.t("● getrennt", "● disconnected")
        status.setTextColor(if (connected) Ui.OK else Ui.BAD)
    }

    // ---------------------------------------------------------- Screenshot

    private fun saveScreenshot() {
        val bmp = screen.snapshot(4) ?: return toast(L.t("Noch kein Bild", "No image yet"))
        Api.io.execute {
            try {
                val name = "cardputer_" + SimpleDateFormat("yyyyMMdd_HHmmss", Locale.GERMANY).format(Date()) + ".png"
                val v = ContentValues().apply {
                    put(MediaStore.Images.Media.DISPLAY_NAME, name)
                    put(MediaStore.Images.Media.MIME_TYPE, "image/png")
                    put(MediaStore.Images.Media.RELATIVE_PATH, "Pictures/Cardputer")
                }
                val uri = contentResolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, v)!!
                contentResolver.openOutputStream(uri)!!.use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it) }
                main.post { toast(L.t("Gespeichert: Bilder/Cardputer/$name", "Saved: Pictures/Cardputer/$name")) }
            } catch (e: Exception) {
                main.post { toast(L.t("Screenshot fehlgeschlagen: ${e.message}", "Screenshot failed: ${e.message}")) }
            }
        }
    }

    fun toast(s: String) = Toast.makeText(this, s, Toast.LENGTH_LONG).show()

    // ---------------------------------------------------------- Settings

    private fun showSettings(first: Boolean) {
        fun field(hint: String, value: String, type: Int) = EditText(this).apply {
            this.hint = hint; setText(value); inputType = type; isSingleLine = true
        }
        val host = field(L.t("Adresse (IP, Name oder Tailscale-IP)", "Address (IP, host name or Tailscale IP)"), conn.host, InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI)
        val port = field("Port", conn.port.toString(), InputType.TYPE_CLASS_NUMBER)
        val token = field("Token", conn.token, InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD)
        val smooth = android.widget.CheckBox(this).apply { text = L.t("Bild weichzeichnen statt Pixel", "Smooth image instead of sharp pixels"); isChecked = screen.smooth }
        // language: automatic (like the device), German or English
        val langValues = arrayOf("auto", "de", "en")
        val langGroup = android.widget.RadioGroup(this).apply {
            orientation = LinearLayout.HORIZONTAL
            arrayOf(L.t("Automatisch", "Automatic"), "Deutsch", "English").forEachIndexed { i, txt ->
                addView(android.widget.RadioButton(this@MainActivity).apply { id = 100 + i; text = txt })
            }
            check(100 + langValues.indexOf(L.pref(this@MainActivity)).coerceAtLeast(0))
        }
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(8), dp(20), 0)
            addView(label(L.t("Adresse", "Address"), 12f, Ui.DIM)); addView(host)
            addView(label("Port", 12f, Ui.DIM)); addView(port)
            addView(label(L.t("Token (auf dem Cardputer: cat ~/.config/cardlink/token)", "Token (on the Cardputer: cat ~/.config/cardlink/token)"), 12f, Ui.DIM)); addView(token)
            addView(smooth)
            addView(label(L.t("Sprache / Language", "Language / Sprache"), 12f, Ui.DIM)); addView(langGroup)
        }
        val dlg = AlertDialog.Builder(this)
            .setTitle(if (first) L.t("Mit Cardputer verbinden", "Connect to Cardputer") else L.t("Einstellungen", "Settings"))
            .setView(box)
            .setPositiveButton(L.t("Verbinden", "Connect"), null)
            .setNegativeButton(L.t("Abbrechen", "Cancel"), null)
            .create()
        dlg.setOnShowListener {
            dlg.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
                val c = Conn(host.text.toString().trim(), port.text.toString().toIntOrNull() ?: 8822, token.text.toString().trim())
                screen.smooth = smooth.isChecked
                getSharedPreferences("conn", MODE_PRIVATE).edit().putBoolean("smooth", smooth.isChecked).apply()
                L.set(this, langValues[(langGroup.checkedRadioButtonId - 100).coerceIn(0, 2)])
                Api.io.execute {
                    val err = try { Api(c).info(); null } catch (e: Exception) { e.message ?: e.javaClass.simpleName }
                    main.post {
                        if (err != null) {
                            toast(L.t("Verbindung fehlgeschlagen: $err", "Connection failed: $err"))
                        } else {
                            c.save(this)
                            dlg.dismiss()
                            recreateWith(c)
                        }
                    }
                }
            }
        }
        dlg.show()
    }

    @Deprecated("Activity-API")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == FilesPanel.REQ_UPLOAD && resultCode == RESULT_OK) files.onPicked(data)
    }

    private fun recreateWith(c: Conn) {
        stopStream()
        conn = c
        api = Api(c)
        setContentView(buildUi())
        startStream()
    }
}

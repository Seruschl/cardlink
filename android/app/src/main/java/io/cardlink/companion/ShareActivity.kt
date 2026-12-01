package io.cardlink.companion

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.widget.Toast
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Target in the Android share menu: files end up on the Cardputer in ~/Tablet,
 * shared text is saved there as a text file.
 */
class ShareActivity : Activity() {

    private val main = Handler(Looper.getMainLooper())

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        L.init(this)
        val conn = Conn.load(this)
        if (!conn.valid) {
            toast(L.t("Bitte zuerst CardLink öffnen und verbinden", "Please open CardLink and connect first"))
            startActivity(Intent(this, MainActivity::class.java))
            finish(); return
        }
        val api = Api(conn)
        val uris = mutableListOf<Uri>()
        @Suppress("DEPRECATION")
        when (intent.action) {
            Intent.ACTION_SEND -> (intent.getParcelableExtra<Uri>(Intent.EXTRA_STREAM))?.let { uris += it }
            Intent.ACTION_SEND_MULTIPLE -> intent.getParcelableArrayListExtra<Uri>(Intent.EXTRA_STREAM)?.let { uris += it }
        }
        val text = intent.getStringExtra(Intent.EXTRA_TEXT)
        if (uris.isEmpty() && text.isNullOrEmpty()) { finish(); return }

        toast(L.t("Sende an Cardputer …", "Sending to Cardputer …"))
        Api.io.execute {
            var ok = 0
            var err: String? = null
            try {
                val inbox = api.info().optString("inbox", "~/Tablet")
                val taken = try { api.list(inbox).second.map { it.name }.toMutableSet() } catch (_: Exception) { mutableSetOf() }
                for (u in uris) {
                    try {
                        val (name, size) = Uploader.meta(this, u)
                        val unique = Uploader.uniqueName(name, taken); taken += unique
                        Uploader.upload(this, api, u, "$inbox/$unique", size) { _, _ -> }
                        ok++
                    } catch (e: Exception) { err = e.message; android.util.Log.w("CardLink", "Upload $u", e) }
                }
                if (uris.isEmpty() && text != null) {
                    val stamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.GERMANY).format(Date())
                    val bytes = text.toByteArray()
                    api.upload("$inbox/notiz_$stamp.txt", bytes.inputStream(), bytes.size.toLong(), false) { _, _ -> }
                    ok++
                }
            } catch (e: Exception) { err = e.message; android.util.Log.w("CardLink", "Teilen", e) }
            main.post {
                toast(if (err == null) L.t("✓ $ok an Cardputer gesendet (~/Tablet)", "✓ $ok sent to Cardputer (~/Tablet)") else L.t("$ok gesendet, Fehler: $err", "$ok sent, error: $err"))
                finish()
            }
        }
    }

    private fun toast(s: String) = Toast.makeText(applicationContext, s, Toast.LENGTH_LONG).show()
}

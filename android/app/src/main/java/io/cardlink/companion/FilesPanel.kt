package io.cardlink.companion

import android.app.Activity
import android.app.AlertDialog
import android.content.ContentValues
import android.content.Intent
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.webkit.MimeTypeMap
import android.widget.BaseAdapter
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.TextView
import io.cardlink.companion.Ui.MATCH
import io.cardlink.companion.Ui.WRAP
import io.cardlink.companion.Ui.dp
import io.cardlink.companion.Ui.keyButton
import io.cardlink.companion.Ui.label
import io.cardlink.companion.Ui.lp
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** File browser for the Cardputer: browse, download, upload, rename, delete. */
class FilesPanel(private val act: Activity, private val api: Api) {

    companion object {
        const val REQ_UPLOAD = 4711
        private var lastPath = "~"
    }

    private val main = Handler(Looper.getMainLooper())
    private var path = lastPath
    private var entries: List<Entry> = emptyList()
    private val pathView = act.label("", 15f)
    private val info = act.label("", 13f, Ui.DIM)
    private val progress = ProgressBar(act, null, android.R.attr.progressBarStyleHorizontal).apply {
        max = 1000; visibility = View.GONE
    }
    private val list = ListView(act)
    private val dateFmt = SimpleDateFormat("dd.MM.yy HH:mm", Locale.GERMANY)
    private var busy = false

    private val adapter: BaseAdapter by lazy { object : BaseAdapter() {
        override fun getCount() = entries.size
        override fun getItem(p: Int) = entries[p]
        override fun getItemId(p: Int) = p.toLong()
        override fun getView(p: Int, convert: View?, parent: ViewGroup): View {
            val rowView = (convert as? LinearLayout) ?: LinearLayout(act).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(act.dp(8), act.dp(10), act.dp(8), act.dp(10))
                addView(act.label("", 18f).apply { minWidth = act.dp(36) })
                addView(act.label("", 16f), lp(0, WRAP, 1f))
                addView(act.label("", 13f, Ui.DIM).apply { gravity = Gravity.END }, lp(act.dp(110), WRAP))
                addView(act.label("", 13f, Ui.DIM).apply { gravity = Gravity.END }, lp(act.dp(130), WRAP))
            }
            val e = entries[p]
            (rowView.getChildAt(0) as TextView).text = if (e.dir) "📁" else "📄"
            (rowView.getChildAt(1) as TextView).text = e.name + if (e.link) " ↪" else ""
            (rowView.getChildAt(2) as TextView).text = if (e.dir) "" else Ui.human(e.size)
            (rowView.getChildAt(3) as TextView).text = if (e.mtime > 0) dateFmt.format(Date(e.mtime * 1000)) else ""
            return rowView
        }
    } }

    val view: View = LinearLayout(act).apply {
        orientation = LinearLayout.VERTICAL
        val bar = LinearLayout(act).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            addView(act.keyButton("⬆") { up() }, lp(WRAP, WRAP).apply { marginEnd = act.dp(6) })
            addView(act.keyButton("~") { go("~") }, lp(WRAP, WRAP).apply { marginEnd = act.dp(10) })
            addView(pathView, lp(0, WRAP, 1f))
            addView(act.keyButton(L.t("Neu laden", "Reload")) { load(path) }, lp(WRAP, WRAP).apply { marginEnd = act.dp(6) })
            addView(act.keyButton(L.t("Neuer Ordner", "New folder")) { newFolder() }, lp(WRAP, WRAP).apply { marginEnd = act.dp(6) })
            addView(act.keyButton(L.t("Hochladen", "Upload"), Ui.KEY_ON) { pickUpload() }.apply { setTextColor(android.graphics.Color.BLACK) })
        }
        addView(bar, lp(MATCH, WRAP))
        addView(progress, lp(MATCH, WRAP).apply { topMargin = act.dp(4) })
        list.divider = Ui.bg(Ui.PANEL, 0f); list.dividerHeight = act.dp(1)
        list.adapter = adapter
        list.setOnItemClickListener { _, _, pos, _ -> onClick(entries[pos]) }
        list.setOnItemLongClickListener { _, _, pos, _ -> menu(entries[pos]); true }
        addView(list, lp(MATCH, 0, 1f).apply { topMargin = act.dp(6) })
        addView(info, lp(MATCH, WRAP))
    }

    fun refreshIfEmpty() { if (entries.isEmpty()) load(path) }

    private fun child(name: String) = if (path.endsWith("/")) path + name else "$path/$name"

    private fun up() {
        if (path == "/") return
        load(path.substringBeforeLast('/').ifEmpty { "/" })
    }

    private fun go(p: String) = load(p)

    fun load(p: String) {
        info.text = L.t("Lade …", "Loading …")
        Api.io.execute {
            try {
                val (real, list) = api.list(p)
                main.post {
                    path = real; lastPath = real; entries = list
                    pathView.text = real
                    val nd = list.count { it.dir }
                    info.text = L.t("$nd Ordner, ${list.size - nd} Dateien · lange drücken für Umbenennen/Löschen", "$nd folders, ${list.size - nd} files · long-press to rename/delete")
                    adapter.notifyDataSetChanged()
                    this.list.setSelection(0)
                }
            } catch (e: Exception) {
                main.post { info.text = L.t("Fehler: ${e.message}", "Error: ${e.message}") }
            }
        }
    }

    private fun onClick(e: Entry) {
        if (e.dir) load(child(e.name)) else menu(e)
    }

    private fun menu(e: Entry) {
        val opts = if (e.dir) arrayOf(L.t("Öffnen", "Open"), L.t("Umbenennen", "Rename"), L.t("Löschen", "Delete"))
        else arrayOf(L.t("Aufs Tablet laden (Downloads/Cardputer)", "Download to tablet (Downloads/Cardputer)"), L.t("Umbenennen", "Rename"), L.t("Löschen", "Delete"))
        AlertDialog.Builder(act).setTitle(e.name).setItems(opts) { _, i ->
            when (i) {
                0 -> if (e.dir) load(child(e.name)) else download(e)
                1 -> rename(e)
                2 -> confirmDelete(e)
            }
        }.show()
    }

    private fun ask(title: String, value: String, ok: (String) -> Unit) {
        val et = EditText(act).apply { setText(value); setSelection(0, value.substringBeforeLast('.').ifEmpty { value }.length) }
        val box = LinearLayout(act).apply { setPadding(act.dp(20), act.dp(8), act.dp(20), 0); addView(et, lp(MATCH, WRAP)) }
        AlertDialog.Builder(act).setTitle(title).setView(box)
            .setPositiveButton("OK") { _, _ -> et.text.toString().trim().takeIf { it.isNotEmpty() && '/' !in it }?.let(ok) }
            .setNegativeButton(L.t("Abbrechen", "Cancel"), null).show()
    }

    private fun op(what: String, block: () -> Unit) {
        Api.io.execute {
            try { block(); main.post { load(path) } } catch (e: Exception) {
                main.post { info.text = L.t("$what fehlgeschlagen: ${e.message}", "$what failed: ${e.message}") }
            }
        }
    }

    private fun newFolder() = ask(L.t("Neuer Ordner", "New folder"), "") { n -> op(L.t("Ordner anlegen", "Create folder")) { api.mkdir(child(n)) } }

    private fun rename(e: Entry) = ask(L.t("Umbenennen", "Rename"), e.name) { n ->
        if (n != e.name) op(L.t("Umbenennen", "Rename")) { api.mv(child(e.name), child(n)) }
    }

    private fun confirmDelete(e: Entry) {
        AlertDialog.Builder(act)
            .setTitle(L.t("Löschen?", "Delete?"))
            .setMessage(if (e.dir) L.t("Ordner „${e.name}“ mit gesamtem Inhalt löschen?", "Delete folder “${e.name}” with all its contents?") else L.t("Datei „${e.name}“ löschen?", "Delete file “${e.name}”?"))
            .setPositiveButton(L.t("Löschen", "Delete")) { _, _ -> op(L.t("Löschen", "Delete")) { api.rm(child(e.name)) } }
            .setNegativeButton(L.t("Abbrechen", "Cancel"), null).show()
    }

    // ------------------------------------------------------------- Transfer

    private fun showProgress(text: String, done: Long, total: Long) = main.post {
        progress.visibility = View.VISIBLE
        progress.progress = if (total > 0) (done * 1000 / total).toInt() else 0
        info.text = "$text  ${Ui.human(done)}" + if (total > 0) " / ${Ui.human(total)}" else ""
    }

    private fun endProgress(msg: String) = main.post {
        progress.visibility = View.GONE; busy = false; info.text = msg
    }

    private fun download(e: Entry) {
        if (busy) return
        busy = true
        val remote = child(e.name)
        Api.io.execute {
            val res = act.contentResolver
            var uri: Uri? = null
            try {
                val ext = e.name.substringAfterLast('.', "").lowercase()
                val mime = MimeTypeMap.getSingleton().getMimeTypeFromExtension(ext) ?: "application/octet-stream"
                val v = ContentValues().apply {
                    put(MediaStore.Downloads.DISPLAY_NAME, e.name)
                    put(MediaStore.Downloads.MIME_TYPE, mime)
                    put(MediaStore.Downloads.RELATIVE_PATH, "Download/Cardputer")
                    put(MediaStore.Downloads.IS_PENDING, 1)
                }
                uri = res.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v)!!
                res.openOutputStream(uri)!!.use { out ->
                    api.download(remote, out) { d, t -> showProgress("↓ ${e.name}", d, t) }
                }
                res.update(uri, ContentValues().apply { put(MediaStore.Downloads.IS_PENDING, 0) }, null, null)
                endProgress(L.t("✓ ${e.name} liegt in Download/Cardputer", "✓ ${e.name} saved to Download/Cardputer"))
            } catch (ex: Exception) {
                uri?.let { try { res.delete(it, null, null) } catch (_: Exception) {} }
                endProgress(L.t("Download fehlgeschlagen: ${ex.message}", "Download failed: ${ex.message}"))
            }
        }
    }

    private fun pickUpload() {
        if (busy) return
        val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
        }
        act.startActivityForResult(i, REQ_UPLOAD)
    }

    /** Called from MainActivity.onActivityResult. */
    fun onPicked(data: Intent?) {
        val uris = buildList {
            data?.clipData?.let { c -> for (i in 0 until c.itemCount) add(c.getItemAt(i).uri) }
            if (isEmpty()) data?.data?.let { add(it) }
        }
        if (uris.isEmpty()) return
        busy = true
        val target = path
        Api.io.execute {
            val names = entries.map { it.name }.toMutableSet()
            var ok = 0
            var lastErr: String? = null
            for (u in uris) {
                try {
                    val (name, size) = Uploader.meta(act, u)
                    val unique = Uploader.uniqueName(name, names)
                    names += unique
                    Uploader.upload(act, api, u, "$target/$unique", size) { d, t -> showProgress("↑ $unique", d, t) }
                    ok++
                } catch (e: Exception) {
                    lastErr = e.message
                }
            }
            endProgress(if (lastErr == null) L.t("✓ $ok Datei(en) hochgeladen", "✓ $ok file(s) uploaded") else L.t("$ok hochgeladen, Fehler: $lastErr", "$ok uploaded, error: $lastErr"))
            main.post { load(path) }
        }
    }
}

/** Shared upload helpers for the file browser and the share menu. */
object Uploader {
    fun meta(act: Activity, u: Uri): Pair<String, Long> {
        var name = u.lastPathSegment?.substringAfterLast('/') ?: "datei"
        var size = -1L
        act.contentResolver.query(u, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use { c ->
            if (c.moveToFirst()) {
                c.getString(0)?.let { name = it }
                if (!c.isNull(1)) size = c.getLong(1)
            }
        }
        if (size < 0) {
            size = act.contentResolver.openAssetFileDescriptor(u, "r")?.use { it.length } ?: -1L
        }
        return name.replace('/', '_') to size
    }

    fun uniqueName(name: String, taken: Set<String>): String {
        if (name !in taken) return name
        val base = name.substringBeforeLast('.', name)
        val ext = if ('.' in name) "." + name.substringAfterLast('.') else ""
        var i = 1
        while ("$base ($i)$ext" in taken) i++
        return "$base ($i)$ext"
    }

    fun upload(act: Activity, api: Api, u: Uri, remote: String, knownSize: Long, progress: (Long, Long) -> Unit) {
        var size = knownSize
        if (size < 0) {
            // size unknown: count it once
            size = act.contentResolver.openInputStream(u)!!.use { s ->
                var n = 0L; val b = ByteArray(65536)
                while (true) { val r = s.read(b); if (r < 0) break; n += r }
                n
            }
        }
        act.contentResolver.openInputStream(u)!!.use { inp ->
            api.upload(remote, inp, size, overwrite = false, progress = progress)
        }
    }
}

package io.cardlink.companion

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject
import java.io.DataInputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.util.concurrent.Executors
import java.util.zip.Inflater

class ApiException(val code: Int, message: String) : IOException(message)

data class Entry(val name: String, val dir: Boolean, val size: Long, val mtime: Long, val link: Boolean)

/** Connection settings, stored in SharedPreferences. */
data class Conn(val host: String, val port: Int, val token: String) {
    val base get() = "http://${if (host.contains(':')) "[$host]" else host}:$port"
    val valid get() = host.isNotBlank() && token.isNotBlank()

    companion object {
        fun load(ctx: Context): Conn {
            val p = ctx.getSharedPreferences("conn", Context.MODE_PRIVATE)
            return Conn(
                p.getString("host", "")!!,
                p.getInt("port", 8822),
                p.getString("token", "")!!
            )
        }
    }

    fun save(ctx: Context) {
        ctx.getSharedPreferences("conn", Context.MODE_PRIVATE).edit()
            .putString("host", host.trim()).putInt("port", port).putString("token", token.trim()).apply()
    }
}

class Api(val conn: Conn) {

    private fun enc(s: String) = URLEncoder.encode(s, "UTF-8")

    private fun open(path: String, method: String = "GET", timeout: Int = 8000): HttpURLConnection {
        val c = URL(conn.base + path).openConnection() as HttpURLConnection
        c.requestMethod = method
        c.connectTimeout = 5000
        c.readTimeout = timeout
        c.setRequestProperty("X-Token", conn.token)
        c.setRequestProperty("Accept-Language", if (L.en) "en" else "de")
        return c
    }

    private fun check(c: HttpURLConnection) {
        val code = c.responseCode
        if (code !in 200..299) {
            val msg = try {
                JSONObject(c.errorStream?.bufferedReader()?.readText() ?: "").optString("error", "HTTP $code")
            } catch (e: Exception) {
                "HTTP $code"
            }
            c.disconnect()
            throw ApiException(code, if (code == 401) L.t("Token falsch", "Wrong token") else msg)
        }
    }

    private fun getJson(path: String): JSONObject {
        val c = open(path)
        check(c)
        return c.inputStream.bufferedReader().use { JSONObject(it.readText()) }
    }

    private fun postJson(path: String, body: JSONObject): JSONObject {
        val c = open(path, "POST")
        c.doOutput = true
        c.setRequestProperty("Content-Type", "application/json")
        val b = body.toString().toByteArray()
        c.setFixedLengthStreamingMode(b.size)
        c.outputStream.use { it.write(b) }
        check(c)
        return c.inputStream.bufferedReader().use { JSONObject(it.readText()) }
    }

    fun info(): JSONObject = getJson("/api/info")

    fun list(path: String): Pair<String, List<Entry>> {
        val j = getJson("/api/ls?path=" + enc(path))
        val arr: JSONArray = j.getJSONArray("entries")
        val out = (0 until arr.length()).map {
            val e = arr.getJSONObject(it)
            Entry(e.getString("name"), e.getBoolean("dir"), e.getLong("size"), e.getLong("mtime"), e.optBoolean("link"))
        }
        return j.getString("path") to out
    }

    fun key(code: Int, mods: List<Int> = emptyList()) {
        postJson("/api/key", JSONObject().put("code", code).put("mods", JSONArray(mods)))
    }

    /** Press (true) or release (false) a key. */
    fun keyValue(code: Int, down: Boolean) {
        postJson("/api/key", JSONObject().put("code", code).put("value", if (down) 1 else 0))
    }

    fun keyChar(ch: String, mods: List<Int>) {
        postJson("/api/key", JSONObject().put("char", ch).put("mods", JSONArray(mods)))
    }

    fun text(t: String): Int = postJson("/api/text", JSONObject().put("text", t)).optInt("skipped")

    fun mkdir(path: String) { postJson("/api/mkdir", JSONObject().put("path", path)) }
    fun rm(path: String) { postJson("/api/rm", JSONObject().put("path", path)) }
    fun mv(from: String, to: String) { postJson("/api/mv", JSONObject().put("from", from).put("to", to)) }

    /** Downloads a file and writes it to [out]. */
    fun download(path: String, out: OutputStream, progress: (Long, Long) -> Unit) {
        val c = open("/api/get?path=" + enc(path), timeout = 30000)
        check(c)
        val total = c.contentLengthLong
        c.inputStream.use { inp -> copy(inp, out, total, progress) }
    }

    /** Uploads [size] bytes from [inp] to [path]. */
    fun upload(path: String, inp: InputStream, size: Long, overwrite: Boolean, progress: (Long, Long) -> Unit) {
        val c = open("/api/put?path=" + enc(path) + if (overwrite) "&overwrite=1" else "", "PUT", 60000)
        c.doOutput = true
        c.setRequestProperty("Content-Type", "application/octet-stream")
        c.setFixedLengthStreamingMode(size)
        c.outputStream.use { out -> copy(inp, out, size, progress) }
        check(c)
        c.inputStream.close()
    }

    private fun copy(inp: InputStream, out: OutputStream, total: Long, progress: (Long, Long) -> Unit) {
        val buf = ByteArray(64 * 1024)
        var done = 0L
        var last = 0L
        while (true) {
            val n = inp.read(buf)
            if (n < 0) break
            out.write(buf, 0, n)
            done += n
            val now = System.currentTimeMillis()
            if (now - last > 150) { progress(done, total); last = now }
        }
        progress(done, total)
    }

    /**
     * Reads the image stream until the thread is interrupted or the connection drops.
     * [onFrame] receives the complete RGB565 buffer (it is reused!).
     */
    fun stream(fps: Int, onSize: (Int, Int) -> Unit, onFrame: (ByteArray, Int, Int) -> Unit, isActive: () -> Boolean) {
        val c = open("/api/stream?fps=$fps", timeout = 7000)
        check(c)
        val din = DataInputStream(c.inputStream.buffered(64 * 1024))
        val inf = Inflater()
        var frame = ByteArray(0)
        var w = 0
        var h = 0
        var comp = ByteArray(0)
        try {
            while (isActive()) {
                val y = din.readUnsignedShort()
                val rows = din.readUnsignedShort()
                val fw = din.readUnsignedShort()
                val fh = din.readUnsignedShort()
                val len = din.readInt()
                if (fw != w || fh != h) {
                    w = fw; h = fh
                    frame = ByteArray(w * h * 2)
                    onSize(w, h)
                }
                if (rows == 0) continue
                if (comp.size < len) comp = ByteArray(len)
                din.readFully(comp, 0, len)
                inf.reset()
                inf.setInput(comp, 0, len)
                val off = y * w * 2
                var got = 0
                val want = rows * w * 2
                while (got < want && !inf.finished()) {
                    val n = inf.inflate(frame, off + got, want - got)
                    if (n == 0 && (inf.needsInput() || inf.needsDictionary())) break
                    got += n
                }
                onFrame(frame, w, h)
            }
        } finally {
            inf.end()
            c.disconnect()
        }
    }

    companion object {
        /** One queue for input so the order is preserved. */
        val inputQueue = Executors.newSingleThreadExecutor()
        val io = Executors.newCachedThreadPool()
    }
}

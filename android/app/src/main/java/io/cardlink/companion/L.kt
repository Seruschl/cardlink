package io.cardlink.companion

import android.content.Context
import java.util.Locale

/**
 * Language of the UI: "auto" (follows the device), "de" or "en".
 */
object L {
    @Volatile var en = true
        private set

    fun pref(ctx: Context): String =
        ctx.getSharedPreferences("conn", Context.MODE_PRIVATE).getString("lang", "auto") ?: "auto"

    fun init(ctx: Context) {
        en = when (pref(ctx)) {
            "de" -> false
            "en" -> true
            else -> Locale.getDefault().language != "de"
        }
    }

    fun set(ctx: Context, value: String) {
        ctx.getSharedPreferences("conn", Context.MODE_PRIVATE).edit().putString("lang", value).apply()
        init(ctx)
    }

    /** Returns the German or the English text. */
    fun t(de: String, en: String) = if (this.en) en else de
}

package jp.nao700.imadoko

import android.content.Context

class Settings(context: Context) {
    private val prefs = context.getSharedPreferences("settings", Context.MODE_PRIVATE)

    var radiusKm: Int
        get() = prefs.getInt("radius_km", 20)
        set(v) = prefs.edit().putInt("radius_km", v).apply()
    var pota: Boolean
        get() = prefs.getBoolean("pota", true)
        set(v) = prefs.edit().putBoolean("pota", v).apply()
    var sota: Boolean
        get() = prefs.getBoolean("sota", true)
        set(v) = prefs.edit().putBoolean("sota", v).apply()

    /** Send the place to JLOG. */
    var jlog: Boolean
        get() = prefs.getBoolean("jlog", false)
        set(v) = prefs.edit().putBoolean("jlog", v).apply()
    var lanCode: String
        get() = prefs.getString("lan_code", "")!!
        set(v) = prefs.edit().putString("lan_code", v).apply()

    /** Empty: search. */
    var lanAddress: String
        get() = prefs.getString("lan_address", "")!!
        set(v) = prefs.edit().putString("lan_address", v).apply()

    /** A random name for this phone, made once. */
    val lanDevice: String
        get() = prefs.getString("lan_device", null)
            ?: String(Core.makeLanDevice()).also { prefs.edit().putString("lan_device", it).apply() }
}

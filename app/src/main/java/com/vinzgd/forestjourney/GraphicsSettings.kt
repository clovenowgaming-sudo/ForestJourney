package com.vinzgd.forestjourney

import android.content.SharedPreferences

data class Gfx(
    val texSize: Int, val renderScale: Int, val shadows: Int, val bloom: Boolean, val ssao: Boolean,
    val godrays: Boolean, val volumetric: Boolean, val reflections: Boolean, val grass: Int,
    val viewDist: Int, val fpsCap: Int
) {
    fun toNative() = floatArrayOf(
        texSize.toFloat(), renderScale / 100f, shadows.toFloat(), b(bloom), b(ssao), b(godrays),
        b(volumetric), b(reflections), grass / 100f, viewDist.toFloat()
    )

    private fun b(v: Boolean) = if (v) 1f else 0f

    fun encode() = listOf(texSize, renderScale, shadows, b(bloom).toInt(), b(ssao).toInt(), b(godrays).toInt(),
        b(volumetric).toInt(), b(reflections).toInt(), grass, viewDist, fpsCap).joinToString(",")

    companion object {
        val KENTANG = Gfx(512, 50, 0, false, false, false, false, false, 15, 90, 30)
        val SEDANG = Gfx(1024, 70, 1, true, false, false, false, false, 45, 150, 30)
        val TINGGI = Gfx(2048, 85, 2, true, true, true, false, true, 70, 220, 30)
        val ULTRA = Gfx(2048, 100, 3, true, true, true, true, true, 100, 320, 60)
        val PRESETS = listOf("Kentang" to KENTANG, "Sedang" to SEDANG, "Tinggi" to TINGGI, "Ultra" to ULTRA)

        fun decode(s: String?): Gfx? {
            val v = s?.split(",")?.mapNotNull { it.toIntOrNull() } ?: return null
            if (v.size != 11) return null
            return Gfx(v[0], v[1], v[2], v[3] == 1, v[4] == 1, v[5] == 1, v[6] == 1, v[7] == 1, v[8], v[9], v[10])
        }
    }
}

/**
 * Persists settings and protects against configurations that crash the game.
 * A "running" flag is committed while the game is in the foreground; finding it still set at
 * launch means the last session died (native crash, ANR kill, out of memory) -> safe preset.
 */
class SettingsStore(private val prefs: SharedPreferences) {
    fun load(): Gfx = Gfx.decode(prefs.getString("gfx", null)) ?: Gfx.SEDANG

    fun save(g: Gfx) { prefs.edit().putString("gfx", g.encode()).apply() }

    /** @return the settings to start with and an optional message for the player. */
    fun startup(): Pair<Gfx, String?> {
        val trial = prefs.getBoolean("trial", false)
        val crashed = prefs.getBoolean("running", false)
        val first = !prefs.contains("gfx")
        var g = load()
        var message: String? = null
        if (crashed) {
            g = Gfx.KENTANG
            message = "Game tertutup tidak normal, memakai preset aman (Kentang)."
            save(g)
        } else if (trial) {
            g = Gfx.decode(prefs.getString("before_trial", null)) ?: Gfx.KENTANG
            message = "Percobaan 2K belum dikonfirmasi, setting lama dipulihkan."
            save(g)
        } else if (first) {
            save(g)
        }
        prefs.edit().putBoolean("trial", false).commit()
        return g to message
    }

    fun setRunning(v: Boolean) { prefs.edit().putBoolean("running", v).commit() }

    /** The trial values are never saved as "gfx", so a crash can only return to the old ones. */
    fun beginTrial(previous: Gfx) {
        prefs.edit().putString("before_trial", previous.encode()).putBoolean("trial", true).commit()
    }

    fun endTrial() { prefs.edit().putBoolean("trial", false).commit() }
}

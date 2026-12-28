package com.vinzgd.forestjourney

import android.app.Activity
import android.app.AlertDialog
import android.content.ComponentCallbacks2
import android.content.Context
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Gravity
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Toast

class MainActivity : Activity() {
    private val controls = Controls()
    private val audio = AudioEngine()
    private val handler = Handler(Looper.getMainLooper())
    private val spots = listOf("Air Terjun Embun", "Telaga Bening", "Puncak Angin", "Pohon Raksasa", "Batu Lingkaran")

    private lateinit var store: SettingsStore
    private lateinit var gfx: Gfx
    private lateinit var game: GameView
    private lateinit var root: FrameLayout
    private lateinit var touch: TouchLayer
    private lateinit var stats: android.widget.TextView
    private lateinit var banner: android.widget.TextView
    private lateinit var hud: FrameLayout
    private lateinit var photoPanel: LinearLayout
    private var settingsPanel: View? = null

    private var last = FloatArray(S.COUNT)
    private var restored = false
    private var showStats = true
    private var photo = false
    private var running = false
    private var rainMode = -1
    private var fogLevel = 0
    private var cycle = true
    private var warnedMissing = false
    private var trial: Trial? = null

    /** State of a "Coba Tekstur 2K" attempt. */
    private class Trial(val previous: Gfx) {
        val start = SystemClock.elapsedRealtime()
        var slowSince = 0L
        var dialog: AlertDialog? = null
        var confirmAt = 0L
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val prefs = getSharedPreferences("forest", Context.MODE_PRIVATE)
        store = SettingsStore(prefs)
        val (start, message) = store.startup()
        gfx = start
        showStats = prefs.getBoolean("stats", true)

        root = FrameLayout(this)
        game = GameView(this, controls, ::onState)
        touch = TouchLayer(this, controls)
        root.addView(game)
        root.addView(touch)
        buildHud()
        setContentView(root)

        game.apply(gfx)
        if (prefs.contains("x")) {
            val x = prefs.getFloat("x", 0f); val z = prefs.getFloat("z", 0f)
            val yaw = prefs.getFloat("yaw", 0f); val hour = prefs.getFloat("hour", 9f)
            val found = prefs.getInt("found", 0)
            game.queueEvent { Native.restore(x, z, yaw, hour, found) }
        }
        message?.let { toast(it) }
    }

    private fun buildHud() {
        hud = FrameLayout(this)
        stats = label("", 12f)
        hud.addView(stats, params(Gravity.TOP or Gravity.START, 12, 8))
        banner = label("", 20f).apply { gravity = Gravity.CENTER }
        hud.addView(banner, params(Gravity.TOP or Gravity.CENTER_HORIZONTAL, 0, 56))

        val top = LinearLayout(this)
        top.addView(button("📷 Foto") { setPhoto(true) })
        top.addView(button("🗺 Spot") { showSpots() })
        top.addView(button("⚙ Grafik") { showSettings() })
        hud.addView(top, params(Gravity.TOP or Gravity.END, 12, 8))

        val jump = holdButton("LOMPAT") { controls.jump = it }
        val run = button("LARI") {}
        run.setOnClickListener {
            running = !running
            controls.run = running
            run.alpha = if (running) 1f else 0.7f
        }
        run.alpha = 0.7f
        hud.addView(jump, FrameLayout.LayoutParams(dp(84), dp(84), Gravity.BOTTOM or Gravity.END).apply { setMargins(0, 0, dp(28), dp(28)) })
        hud.addView(run, FrameLayout.LayoutParams(dp(72), dp(72), Gravity.BOTTOM or Gravity.END).apply { setMargins(0, 0, dp(128), dp(20)) })
        root.addView(hud)

        photoPanel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(0x88000000.toInt())
            setPadding(dp(10), dp(8), dp(10), dp(8))
            visibility = View.GONE
        }
        root.addView(photoPanel, FrameLayout.LayoutParams(dp(230), FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.END))
    }

    private fun params(gravity: Int, x: Int, y: Int) = FrameLayout.LayoutParams(
        FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT, gravity
    ).apply { setMargins(dp(x), dp(y), dp(x), dp(y)) }

    // ---- per frame state -------------------------------------------------

    private fun onState(st: FloatArray) {
        last = st
        restored = true
        audio.update(st)
        val hour = st[S.HOUR]
        stats.visibility = if (showStats) View.VISIBLE else View.GONE
        if (showStats) {
            val v = st[S.GLES].toInt()
            var text = "v1.2  •  FPS ${st[S.FPS].toInt()}  •  Tekstur ${st[S.TEX].toInt()} px  •  GLES ${v / 10}.${v % 10}  •  GPU ~${st[S.MEM].toInt()} MB  •  RAM ${appMemoryMb()} MB\n" +
                "Jam %02d:%02d  •  Spot %d/5".format(hour.toInt(), (hour % 1 * 60).toInt(), Integer.bitCount(st[S.FOUND].toInt()))
            if (st[S.LOAD] < 1f) text += "  •  Memuat tekstur ${(st[S.LOAD] * 100).toInt()}%"
            stats.text = text
        }
        val spot = st[S.NEWSPOT].toInt()
        if (spot in spots.indices) {
            showBanner("✨ Ditemukan: ${spots[spot]}")
            savePlayer()
        }
        if (st[S.MISSING] > 0f && !warnedMissing) {
            warnedMissing = true
            AlertDialog.Builder(this).setTitle("Tekstur tidak lengkap")
                .setMessage("File tekstur asli tidak ada atau rusak di APK ini. Build ulang lewat GitHub Actions lalu pasang lagi.")
                .setPositiveButton("Tutup", null).show()
        }
        checkTrial(st)
    }

    private var memoryStamp = 0L
    private var memoryMb = 0
    private fun appMemoryMb(): Int {
        val now = SystemClock.elapsedRealtime()
        if (now - memoryStamp > 3000) {
            memoryStamp = now
            memoryMb = (android.os.Debug.getPss() / 1024).toInt()
        }
        return memoryMb
    }

    private fun showBanner(text: String) {
        banner.text = text
        handler.removeCallbacksAndMessages(banner)
        handler.postAtTime({ banner.text = "" }, banner, SystemClock.uptimeMillis() + 4000)
    }

    private fun toast(text: String) = Toast.makeText(this, text, Toast.LENGTH_LONG).show()

    // ---- spots -----------------------------------------------------------

    private fun showSpots() {
        val found = last[S.FOUND].toInt()
        // Spot coordinates mirror World::generate().
        val x = floatArrayOf(riverX(-70f) + 13, riverX(120f) + 19, -190f, 175f, -135f)
        val z = floatArrayOf(-74f, 120f, -30f, 85f, 185f)
        val items = spots.indices.map { i ->
            val dx = x[i] - last[S.X]
            val dz = z[i] - last[S.Z]
            val dist = kotlin.math.hypot(dx, dz).toInt()
            var angle = Math.toDegrees((kotlin.math.atan2(dx, -dz) - last[S.YAW]).toDouble())
            angle = ((angle % 360) + 540) % 360 - 180
            val dir = when {
                angle > 135 || angle < -135 -> "↓ belakang"
                angle > 45 -> "→ kanan"
                angle < -45 -> "← kiri"
                else -> "↑ depan"
            }
            val name = if (found and (1 shl i) != 0) "✅ ${spots[i]}" else "❔ Belum ditemukan"
            "$name  —  $dist m, $dir"
        }.toTypedArray()
        AlertDialog.Builder(this).setTitle("Spot pemandangan").setItems(items, null).setPositiveButton("Tutup", null)
            .setNeutralButton("Kembali ke awal") { _, _ ->
                val hour = last[S.HOUR]
                val mask = last[S.FOUND].toInt()
                game.queueEvent { Native.restore(riverX(40f) + 20, 46f, -0.6f, hour, mask) }
            }.show()
    }

    private fun riverX(z: Float) = 42f * kotlin.math.sin(z * 0.012f) + 18f * kotlin.math.sin(z * 0.031f + 1f)

    // ---- photo mode ------------------------------------------------------

    private fun setPhoto(on: Boolean) {
        photo = on
        game.command(Cmd.PHOTO, if (on) 1f else 0f)
        hud.visibility = if (on) View.GONE else View.VISIBLE
        photoPanel.visibility = if (on) View.VISIBLE else View.GONE
        controls.run = !on && running
        if (!on) {
            game.apply(trial?.let { trialSettings() } ?: gfx)
            return
        }
        // Photos are rendered at full resolution.
        game.apply((trial?.let { trialSettings() } ?: gfx).let { if (trial == null) it.copy(renderScale = 100) else it })
        photoPanel.removeAllViews()
        photoPanel.addView(label("Mode foto: joystick = terbang"))
        photoPanel.slider("FOV", 25, 100, 68, { "$it°" }) { game.command(Cmd.FOV, it.toFloat()) }
        photoPanel.slider("Jam", 0, 95, (last[S.HOUR] * 4).toInt().coerceIn(0, 95),
            { "%02d:%02d".format(it / 4, it % 4 * 15) }) { game.command(Cmd.HOUR, it / 4f) }
        photoPanel.addView(button("📸 Simpan foto") {
            photoPanel.visibility = View.INVISIBLE
            touch.showStick = false
            handler.postDelayed({
                game.capture { bmp ->
                    photoPanel.visibility = if (photo) View.VISIBLE else View.GONE
                    touch.showStick = true
                    if (bmp == null) toast("Gagal mengambil foto") else Thread {
                        val where = PhotoSaver.save(applicationContext, bmp)
                        runOnUiThread { toast(where?.let { "Tersimpan: $it" } ?: "Gagal menyimpan foto") }
                    }.start()
                }
            }, 300)
        })
        photoPanel.addView(button("✖ Keluar") { setPhoto(false) })
    }

    // ---- settings --------------------------------------------------------

    private fun closeSettings() {
        settingsPanel?.let { root.removeView(it) }
        settingsPanel = null
    }

    private fun change(new: Gfx) {
        gfx = new
        store.save(new)
        game.apply(new)
    }

    private fun showSettings() {
        closeSettings()
        if (trial != null) return
        val list = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(18), dp(12), dp(18), dp(24))
        }
        list.addView(button("✖ Tutup") { closeSettings() })
        list.addView(label("Preset", 17f))
        val row = LinearLayout(this)
        for ((name, preset) in Gfx.PRESETS) {
            row.addView(button(if (gfx == preset) "• $name" else name) { change(preset); showSettings() })
        }
        list.addView(row)
        list.addView(button("🧪 Coba Tekstur 2K") { confirmTrial() })

        val sizes = intArrayOf(512, 1024, 2048)
        list.slider("Tekstur", 0, 2, sizes.indexOf(gfx.texSize).coerceAtLeast(0), { "${sizes[it]} px" }) {
            // Going to 2K by hand gets the same safety net as the trial button.
            if (sizes[it] == 2048 && gfx.texSize < 2048) confirmTrial() else change(gfx.copy(texSize = sizes[it]))
        }
        list.slider("Resolusi render", 50, 100, gfx.renderScale, { "$it%" }) { change(gfx.copy(renderScale = it)) }
        list.slider("Bayangan", 0, 3, gfx.shadows, { if (it == 0) "blob" else "$it cascade" }) { change(gfx.copy(shadows = it)) }
        list.slider("Jarak pandang", 60, 350, gfx.viewDist, { "$it m" }) { change(gfx.copy(viewDist = it)) }
        list.slider("Kepadatan rumput", 0, 100, gfx.grass, { "$it%" }) { change(gfx.copy(grass = it)) }
        list.toggle("Bloom", gfx.bloom) { change(gfx.copy(bloom = it)) }
        list.toggle("SSAO", gfx.ssao) { change(gfx.copy(ssao = it)) }
        list.toggle("God rays", gfx.godrays) { change(gfx.copy(godrays = it)) }
        list.toggle("Kabut volumetrik (berkas cahaya)", gfx.volumetric) { change(gfx.copy(volumetric = it)) }
        list.toggle("Refleksi air (screen-space)", gfx.reflections) { change(gfx.copy(reflections = it)) }
        list.toggle("Target 60 FPS", gfx.fpsCap == 60) { change(gfx.copy(fpsCap = if (it) 60 else 30)) }
        list.toggle("Tampilkan info (FPS, GLES, memori)", showStats) {
            showStats = it
            getSharedPreferences("forest", Context.MODE_PRIVATE).edit().putBoolean("stats", it).apply()
        }

        list.addView(label("Dunia", 17f))
        list.slider("Jam", 0, 95, (last[S.HOUR] * 4).toInt().coerceIn(0, 95), { "%02d:%02d".format(it / 4, it % 4 * 15) }) {
            game.command(Cmd.HOUR, it / 4f)
        }
        list.toggle("Siklus siang-malam berjalan", cycle) { cycle = it; game.command(Cmd.CYCLE, if (it) 1f else 0f) }
        list.slider("Hujan", -1, 1, rainMode, { if (it < 0) "otomatis" else if (it == 0) "mati" else "hujan" }) {
            rainMode = it
            game.command(Cmd.RAIN, it.toFloat())
        }
        list.slider("Kabut", 0, 100, fogLevel, { "$it%" }) { fogLevel = it; game.command(Cmd.FOG, it / 100f) }
        list.slider("Volume", 0, 100, (audio.volume * 100).toInt(), { "$it%" }) { audio.volume = it / 100f }

        val scroll = ScrollView(this).apply {
            setBackgroundColor(0xcc0d150d.toInt())
            isClickable = true
            addView(list)
        }
        root.addView(scroll, FrameLayout.LayoutParams(dp(360), FrameLayout.LayoutParams.MATCH_PARENT, Gravity.END))
        settingsPanel = scroll
    }

    // ---- "Coba Tekstur 2K" ----------------------------------------------

    private fun confirmTrial() {
        AlertDialog.Builder(this)
            .setTitle("⚠ Coba Tekstur 2K")
            .setMessage(
                "Tekstur 2K berat untuk HP lama. Game bisa patah-patah atau tertutup.\n\n" +
                    "Selama percobaan: render 50% dan jarak pandang 90 m. Setting lama kembali otomatis jika " +
                    "memori kritis, FPS di bawah 15, atau kamu tidak konfirmasi dalam 15 detik."
            )
            .setPositiveButton("Coba") { _, _ -> startTrial() }
            .setNegativeButton("Batal") { _, _ -> if (settingsPanel != null) showSettings() }
            .setOnCancelListener { if (settingsPanel != null) showSettings() }
            .show()
    }

    private fun trialSettings() = gfx.copy(texSize = 2048, renderScale = 50, viewDist = 90, shadows = minOf(gfx.shadows, 1),
        ssao = false, godrays = false, volumetric = false, reflections = false, grass = minOf(gfx.grass, 30), fpsCap = 30)

    private fun startTrial() {
        closeSettings()
        trial = Trial(gfx)
        store.beginTrial(gfx)
        game.apply(trialSettings())
        showBanner("Memuat tekstur 2K bertahap…")
        // Watchdog that does not depend on frames being rendered.
        val t = trial
        handler.postDelayed({ if (trial === t && t?.confirmAt == 0L) finishTrial(false, "tekstur terlalu lama dimuat") }, 60000)
    }

    private fun checkTrial(st: FloatArray) {
        val t = trial ?: return
        val now = SystemClock.elapsedRealtime()
        if (st[S.MEMCRIT] > 0f) return finishTrial(false, "memori GPU tidak cukup")
        val info = android.app.ActivityManager.MemoryInfo()
        (getSystemService(Context.ACTIVITY_SERVICE) as android.app.ActivityManager).getMemoryInfo(info)
        if (info.lowMemory) return finishTrial(false, "memori HP kritis")
        // A few seconds of grace for shader/texture uploads, then FPS must not stay below 15.
        if (now - t.start > 4000) {
            if (st[S.FPS] < 15f) {
                if (t.slowSince == 0L) t.slowSince = now
                if (now - t.slowSince > 2000) return finishTrial(false, "FPS di bawah 15")
            } else {
                t.slowSince = 0L
            }
        }
        if (t.confirmAt == 0L) {
            if (st[S.LOAD] >= 1f && now - t.start > 5000) askKeep(t)
        }
    }

    private fun askKeep(t: Trial) {
        t.confirmAt = SystemClock.elapsedRealtime()
        val dialog = AlertDialog.Builder(this)
            .setTitle("Pertahankan tekstur 2K?")
            .setMessage("Otomatis kembali dalam 15 detik.")
            .setCancelable(false)
            .setPositiveButton("Pertahankan") { _, _ -> finishTrial(true, "") }
            .setNegativeButton("Kembalikan") { _, _ -> finishTrial(false, "dibatalkan") }
            .create()
        t.dialog = dialog
        dialog.show()
        // Driven by a timer, not by rendered frames, so a frozen renderer still reverts.
        object : Runnable {
            override fun run() {
                if (trial !== t) return
                val left = 15 - ((SystemClock.elapsedRealtime() - t.confirmAt) / 1000).toInt()
                if (left <= 0) finishTrial(false, "tidak dikonfirmasi")
                else {
                    dialog.setMessage("Otomatis kembali dalam $left detik.")
                    handler.postDelayed(this, 500)
                }
            }
        }.run()
    }

    private fun finishTrial(keep: Boolean, reason: String) {
        val t = trial ?: return
        trial = null
        t.dialog?.dismiss()
        if (keep) {
            // Keep the cheap companions too; the player can raise them one by one.
            change(t.previous.copy(texSize = 2048, renderScale = minOf(t.previous.renderScale, 70), viewDist = minOf(t.previous.viewDist, 150)))
        } else {
            change(t.previous)
            toast("Kembali ke setting lama: $reason.")
        }
        store.endTrial()
    }

    // ---- lifecycle -------------------------------------------------------

    private fun savePlayer() {
        if (!restored) return
        getSharedPreferences("forest", Context.MODE_PRIVATE).edit()
            .putFloat("x", last[S.X]).putFloat("z", last[S.Z]).putFloat("yaw", last[S.YAW])
            .putFloat("hour", last[S.HOUR]).putInt("found", last[S.FOUND].toInt()).apply()
    }

    override fun onResume() {
        super.onResume()
        store.setRunning(true)
        immersive()
        game.resumeGame()
        audio.start()
    }

    override fun onPause() {
        finishTrial(false, "game dijeda")
        savePlayer()
        audio.stop()
        game.pauseGame()
        store.setRunning(false)
        super.onPause()
    }

    @Suppress("DEPRECATION")
    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        if (level == ComponentCallbacks2.TRIM_MEMORY_RUNNING_CRITICAL) finishTrial(false, "memori HP kritis")
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) immersive()
    }

    @Suppress("DEPRECATION")
    private fun immersive() {
        window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
    }
}

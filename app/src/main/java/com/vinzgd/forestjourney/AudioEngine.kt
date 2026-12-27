package com.vinzgd.forestjourney

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import kotlin.math.PI
import kotlin.math.exp
import kotlin.math.max
import kotlin.math.sin
import kotlin.random.Random

/** All sounds are synthesised here, so there are no audio files and no licences to track. */
class AudioEngine {
    @Volatile var volume = 0.8f
    @Volatile private var water = 100f
    @Volatile private var fall = 1000f
    @Volatile private var rain = 0f
    @Volatile private var hour = 9f
    @Volatile private var surface = 0
    @Volatile private var steps = 0
    @Volatile private var running = false
    private var thread: Thread? = null

    fun update(st: FloatArray) {
        water = st[S.WATER]; fall = st[S.FALL]; rain = st[S.RAIN]; hour = st[S.HOUR]
        surface = st[S.SURFACE].toInt(); steps = st[S.STEPS].toInt()
    }

    fun start() {
        if (running) return
        running = true
        thread = Thread({ loop() }, "audio").also { it.start() }
    }

    fun stop() {
        running = false
        thread?.join(500)
        thread = null
    }

    private fun loop() {
        val rate = 22050
        val chunk = 512
        val min = AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT)
        if (min <= 0) return
        val track = try {
            AudioTrack.Builder()
                .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build())
                .setAudioFormat(AudioFormat.Builder().setSampleRate(rate)
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_MONO).build())
                .setBufferSizeInBytes(max(min, chunk * 4))
                .setTransferMode(AudioTrack.MODE_STREAM)
                .build()
        } catch (e: Exception) {
            return
        }
        track.play()
        val out = ShortArray(chunk)
        val rnd = Random(3)
        var t = 0L
        var windLp = 0f; var windLp2 = 0f
        var waterLp = 0f; var waterHp = 0f
        var fallLp = 0f
        var rainHp = 0f; var prevNoise = 0f
        var lastStep = steps
        var stepAge = 100000
        var stepLp = 0f
        var chirpAge = 0; var chirpLen = 0; var chirpWait = rate
        var f0 = 3000f; var f1 = 4000f; var phase = 0.0; var notes = 0
        while (running) {
            val day = hour in 5.5f..18.2f
            val waterGain = 0.35f * exp(-water / 9f)
            val fallGain = 0.9f * exp(-fall / 28f)
            val rainGain = rain * 0.3f
            if (steps != lastStep) { lastStep = steps; stepAge = 0 }
            val kind = surface
            for (i in 0 until chunk) {
                val n = rnd.nextFloat() * 2f - 1f
                val seconds = t / rate.toDouble()
                // wind: low passed noise with slow gusts
                windLp += 0.02f * (n - windLp); windLp2 += 0.05f * (windLp - windLp2)
                var s = windLp2 * (0.55f + 0.35f * sin(seconds * 0.23).toFloat() * sin(seconds * 0.071).toFloat() + rain * 0.5f)
                // river: band passed noise, gurgling
                waterLp += 0.25f * (n - waterLp); waterHp += 0.04f * (waterLp - waterHp)
                s += (waterLp - waterHp) * waterGain * (0.7f + 0.3f * sin(seconds * 7.3 + sin(seconds * 2.9) * 3).toFloat())
                fallLp += 0.12f * (n - fallLp)
                s += fallLp * fallGain
                rainHp = 0.6f * (rainHp + n - prevNoise); prevNoise = n
                s += rainHp * rainGain * 0.5f
                if (rain > 0.05f && rnd.nextInt(900) == 0) s += n * rain * 0.4f
                // birds by day, crickets by night; silent in heavy rain
                if (rain < 0.5f) {
                    if (day) {
                        if (chirpWait > 0) chirpWait-- else {
                            if (chirpAge >= chirpLen) {
                                if (notes <= 0) {
                                    notes = 2 + rnd.nextInt(5); f0 = 2200f + rnd.nextFloat() * 2600f
                                    f1 = f0 * (0.7f + rnd.nextFloat() * 0.7f)
                                }
                                chirpAge = 0; chirpLen = rate / 25 + rnd.nextInt(rate / 12)
                            }
                            val u = chirpAge / chirpLen.toFloat()
                            phase += 2 * PI * (f0 + (f1 - f0) * u) / rate
                            s += sin(phase).toFloat() * sin(PI * u).toFloat() * 0.07f
                            if (++chirpAge >= chirpLen) {
                                notes--
                                chirpWait = if (notes > 0) rate / 30 else rate / 2 + rnd.nextInt(rate * 4)
                            }
                        }
                    } else {
                        val gate = if (sin(seconds * 2 * PI * 0.9) > 0 && sin(seconds * 2 * PI * 28) > 0.3) 1f else 0f
                        s += sin(seconds * 2 * PI * 4300).toFloat() * gate * 0.025f
                    }
                }
                // footsteps: grass rustle, dirt thud, rock click, water splash
                if (stepAge < rate / 3) {
                    val a = stepAge / rate.toFloat()
                    val lp = when (kind) { 0 -> 0.5f; 1 -> 0.12f; 2 -> 0.85f; else -> 0.35f }
                    stepLp += lp * (n - stepLp)
                    val env = when (kind) {
                        0 -> exp(-a * 22f) * 0.45f
                        1 -> exp(-a * 35f) * 0.9f
                        2 -> exp(-a * 70f) * 0.6f
                        else -> exp(-a * 10f) * 0.6f * (0.6f + 0.4f * sin(a * 190f))
                    }
                    s += stepLp * env
                    stepAge++
                }
                out[i] = ((s * volume).coerceIn(-1f, 1f) * 30000).toInt().toShort()
                t++
            }
            track.write(out, 0, chunk)
        }
        track.stop()
        track.release()
    }
}

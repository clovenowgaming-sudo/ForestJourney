package com.vinzgd.forestjourney

import android.content.res.AssetManager

object Native {
    init { System.loadLibrary("forestjourney") }

    external fun create(assets: AssetManager, budgetMb: Int)
    external fun surfaceCreated()
    external fun resize(w: Int, h: Int)
    external fun settings(values: FloatArray)
    external fun command(id: Int, value: Float)
    external fun restore(x: Float, z: Float, yaw: Float, hour: Float, found: Int)
    external fun frame(dt: Float, mx: Float, my: Float, lx: Float, ly: Float, jump: Boolean, run: Boolean, out: FloatArray)
    external fun capture(): IntArray?
}

/** Indices into the state array, mirrors `enum State` in engine.h. */
object S {
    const val FPS = 0; const val GLES = 1; const val MEM = 2; const val SURFACE = 3; const val WATER = 4
    const val FALL = 5; const val RAIN = 6; const val HOUR = 7; const val SPEED = 8; const val FOUND = 9
    const val NEWSPOT = 10; const val LOAD = 11; const val MEMCRIT = 12; const val X = 13; const val Y = 14
    const val Z = 15; const val YAW = 16; const val STEPS = 17; const val PITCH = 18; const val MISSING = 19
    const val TEX = 20; const val COUNT = 21
}

/** Command ids, mirrors `enum Command` in engine.h. */
object Cmd { const val HOUR = 0; const val RAIN = 1; const val FOG = 2; const val PHOTO = 3; const val FOV = 4; const val CYCLE = 5 }

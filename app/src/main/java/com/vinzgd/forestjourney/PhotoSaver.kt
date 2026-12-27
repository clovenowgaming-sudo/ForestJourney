package com.vinzgd.forestjourney

import android.content.ContentValues
import android.content.Context
import android.graphics.Bitmap
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import java.io.File

object PhotoSaver {
    /** Saves a PNG and returns a human readable location, or null on failure. */
    fun save(context: Context, bmp: Bitmap): String? = try {
        val name = "forest_${System.currentTimeMillis()}.png"
        if (Build.VERSION.SDK_INT >= 29) {
            val values = ContentValues().apply {
                put(MediaStore.Images.Media.DISPLAY_NAME, name)
                put(MediaStore.Images.Media.MIME_TYPE, "image/png")
                put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/ForestJourney")
            }
            val resolver = context.contentResolver
            val uri = resolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values)!!
            resolver.openOutputStream(uri)!!.use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it) }
            "Galeri › Pictures/ForestJourney"
        } else {
            // Android 7-9: app folder, so no storage permission is needed.
            val file = File(context.getExternalFilesDir(Environment.DIRECTORY_PICTURES), name)
            file.outputStream().use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it) }
            file.absolutePath
        }
    } catch (e: Exception) {
        null
    }
}

import java.nio.ByteBuffer
import java.nio.ByteOrder

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.vinzgd.forestjourney"
    compileSdk = 35
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "com.vinzgd.forestjourney"
        minSdk = 24
        targetSdk = 35
        versionCode = 3
        versionName = "1.2"
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a") }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    // A fixed, non-secret test key so every CI build can update the installed app.
    // Replace it with your own private key before publishing anywhere.
    signingConfigs {
        getByName("debug") {
            storeFile = file("debug.keystore")
            storePassword = "android"
            keyAlias = "androiddebugkey"
            keyPassword = "android"
        }
    }

    buildTypes {
        debug {
            externalNativeBuild { cmake { arguments += "-DCMAKE_BUILD_TYPE=Release" } }
        }
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("debug")
        }
    }

    lint { checkReleaseBuilds = false }

    // Textures are read at random offsets while streaming, so store them uncompressed.
    androidResources { noCompress += "fjt" }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
}

// Refuse to build an APK without the real 2048 px textures and scanned trees (tools/fetch_*.py).
val checkTextures by tasks.registering {
    val dir = file("src/main/assets/tex")
    val models = file("src/main/assets/models")
    doLast {
        val names = mutableListOf("forest", "path", "rock", "leaf", "grass")
        for (t in 0..2) {
            val m = models.resolve("tree$t.fjm")
            val head = if (m.isFile) m.inputStream().use { it.readNBytes(8) } else ByteArray(0)
            if (head.size != 8) throw GradleException("Model pohon tidak ada: ${m.name}. Jalankan tools/fetch_models.py")
            val parts = ByteBuffer.wrap(head, 4, 4).order(ByteOrder.LITTLE_ENDIAN).int
            for (k in 0 until parts) names.add("tree${t}p$k")
        }
        for (mat in names)
            for (map in listOf("a", "n")) for (codec in listOf("astc", "etc2")) {
                val f = dir.resolve("${mat}_$map.$codec.fjt")
                val head = if (f.isFile) f.inputStream().use { it.readNBytes(12) } else ByteArray(0)
                val size = if (head.size == 12) ByteBuffer.wrap(head, 8, 4)
                    .order(ByteOrder.LITTLE_ENDIAN).int else 0
                if (size != 2048) throw GradleException("Tekstur 2K tidak ada: ${f.name}. Jalankan skrip di tools/")
            }
    }
}
tasks.configureEach { if (name == "preBuild") dependsOn(checkTextures) }

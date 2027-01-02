// The game's C++ builds with the NDK from the repository's CMakeLists.txt, together with SDL2 from
// its source release (SDL2_DIR, or -Psdl2.dir=...); SDL's Java classes come from the same folder.
//
// Release builds are signed when these are set (never commit the keystore or its passwords):
//   MMR_KEYSTORE (path), MMR_KEYSTORE_PASSWORD, MMR_KEY_ALIAS, MMR_KEY_PASSWORD
plugins {
    id("com.android.application")
}

val sdl2Dir: String = (findProperty("sdl2.dir") as String?) ?: System.getenv("SDL2_DIR")
    ?: error("Set SDL2_DIR (or -Psdl2.dir) to an SDL2 2.32 source folder")

// The version comes from the top CMakeLists.txt: project(... VERSION x.y.z ...).
val gameVersion: String = Regex("""project\([^)]*VERSION\s+([0-9.]+)""")
    .find(rootProject.file("../CMakeLists.txt").readText())!!.groupValues[1]
val versionParts = gameVersion.split(".").map { it.toInt() }

android {
    namespace = "io.github.davidxp3p.moonlightmuseum"
    compileSdk = 36
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "io.github.davidxp3p.moonlightmuseum"
        minSdk = 26                                   // Android 8.0, as RecompLauncher
        targetSdk = 36
        versionName = gameVersion
        // Goes up with every release: 1.0.0 -> 10000, 1.2.3 -> 10203.
        versionCode = versionParts[0] * 10000 + versionParts[1] * 100 + versionParts[2]
        ndk {
            abiFilters += listOf("arm64-v8a", "x86_64")
        }
        externalNativeBuild {
            cmake {
                arguments += listOf("-DMMR_SDL2_SOURCE=$sdl2Dir", "-DANDROID_STL=c++_shared")
            }
        }
    }

    val keystore = System.getenv("MMR_KEYSTORE")
    signingConfigs {
        if (keystore != null) {
            create("release") {
                storeFile = file(keystore)
                storePassword = System.getenv("MMR_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("MMR_KEY_ALIAS")
                keyPassword = System.getenv("MMR_KEY_PASSWORD")
            }
        }
    }
    buildTypes {
        release {
            isMinifyEnabled = false
            if (keystore != null) signingConfig = signingConfigs.getByName("release")
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
            version = "3.31.6"
        }
    }

    sourceSets {
        getByName("main") {
            java.srcDir("$sdl2Dir/android-project/app/src/main/java")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}
dependencies {
    implementation("androidx.media3:media3-exoplayer:1.5.1")
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("androidx.activity:activity-ktx:1.9.3")
    implementation("androidx.documentfile:documentfile:1.0.1")
    implementation("com.google.android.material:material:1.12.0")
    testImplementation("junit:junit:4.13.2")
}
android {
    namespace = "org.comfy.port"
    sourceSets {
        getByName("main") {
            // Bundle ONLY custom DMCA-free UI assets in the APK.
            // SEGA / copyrighted assets are installed by the user via the Material You launcher.
            assets.setSrcDirs(listOf("src/main/apk_assets"))
        }
    }
    androidResources {
        noCompress += "wav"
    }
    compileSdk = 35
    defaultConfig {
        applicationId = "org.comfy.port"
        manifestPlaceholders["appLabel"] = "Project Diva Future Tone"
        minSdk = 26
        targetSdk = 35
        externalNativeBuild {
            cmake {
                cppFlags += "-std=c++17"
            }
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildTypes {
        getByName("release") {
            // Locally installable over the existing debug build without removing song data.
            // Replace with a private release keystore before public distribution.
            signingConfig = signingConfigs.getByName("debug")
        }
        create("latency512") {
            initWith(getByName("release"))
            applicationIdSuffix = ".latency512"
            manifestPlaceholders["appLabel"] = "Project Diva FT (Sync Test)"
            matchingFallbacks += listOf("release")
        }
    }
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }
}

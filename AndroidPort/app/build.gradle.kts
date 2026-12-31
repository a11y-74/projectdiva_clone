import java.net.URL
import java.security.MessageDigest
import java.util.Base64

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
    implementation("org.apache.commons:commons-compress:1.27.1")
    implementation("org.tukaani:xz:1.10")
    implementation("com.github.luben:zstd-jni:1.5.6-6@aar")
    testImplementation("junit:junit:4.13.2")
    testImplementation("com.github.luben:zstd-jni:1.5.6-6")
}
android {
    namespace = "org.comfy.port"
    sourceSets {
        getByName("main") {
            // Bundle ONLY custom DMCA-free UI assets in the APK.
            // SEGA / copyrighted assets are installed by the user via the Material You launcher.
            assets.setSrcDirs(listOf("src/main/apk_assets", "src/main/notices"))
            jniLibs.srcDir(rootProject.file("prebuilt/angle"))
        }
    }
    androidResources {
        noCompress += "wav"
    }
    compileSdk = 35
    defaultConfig {
        applicationId = "org.comfy.port"
        versionCode = 11
        versionName = "0.3.8"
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

// AOSP ANGLE binaries are cached outside the source tree. Validate even a
// pre-populated cache so an offline build cannot silently omit an ABI.
val angleDir = rootProject.file("prebuilt/angle")
val angleManifest = rootProject.file("angle.sha256")
val prepareAngle by tasks.registering {
    val revision = "9a0834cc8a5f3427dae2f6e87de4dfae50cb781c"
    inputs.property("revision", revision)
    inputs.file(angleManifest)
    outputs.dir(angleDir)
    val offline = gradle.startParameter.isOffline
    doLast {
        angleManifest.forEachLine { line ->
            val (digest, relative) = line.split("  ")
            val dest = angleDir.resolve(relative)
            fun valid(bytes: ByteArray) = MessageDigest.getInstance("SHA-256")
                .digest(bytes).joinToString("") { "%02x".format(it) } == digest
            if (!dest.isFile || !valid(dest.readBytes())) {
                check(!offline) { "Missing or invalid ANGLE library: $relative. Build online once." }
                val arch = relative.substringBefore('/').substringBefore('-')
                val url = URL("https://android.googlesource.com/platform/packages/modules/ANGLE/+/$revision/lib/$arch/${dest.name}?format=TEXT")
                val bytes = Base64.getMimeDecoder().decode(url.readBytes())
                check(valid(bytes)) { "SHA-256 mismatch for $relative" }
                dest.parentFile.mkdirs()
                dest.writeBytes(bytes)
            }
        }
    }
}
tasks.named("preBuild") { dependsOn(prepareAngle) }

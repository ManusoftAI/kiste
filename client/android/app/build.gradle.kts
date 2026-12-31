import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "io.github.manusoftai.kiste"
    compileSdk = 36
    defaultConfig {
        applicationId = "io.github.manusoftai.kiste"
        minSdk = 31 // what a widget can do began with Android 12
        targetSdk = 36
        versionName = System.getenv("KISTE_VERSION") ?: "0"
        versionCode = (System.getenv("KISTE_BUILD") ?: "1").toInt()
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }
    signingConfigs {
        // The same key for ever, or nobody can update. Without one: that of the computer, only to try it out
        System.getenv("KISTE_KEYSTORE")?.let { file ->
            create("ours") {
                storeFile = file(file)
                storePassword = System.getenv("KISTE_KEYSTORE_PASSWORD")
                keyAlias = "kiste"
                keyPassword = System.getenv("KISTE_KEYSTORE_PASSWORD")
            }
        }
    }
    buildTypes {
        debug { enableAndroidTestCoverage = true } // only for tests/android
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.findByName("ours") ?: signingConfigs.getByName("debug")
        }
    }
    sourceSets["main"].assets.srcDir(rootProject.file("build/assets"))
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    buildFeatures { buildConfig = true } // for the files of Tauri
    packaging { jniLibs.useLegacyPackaging = false }
}

kotlin { compilerOptions { jvmTarget = JvmTarget.JVM_17 } }

dependencies {
    implementation(project(":tauri-android"))
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("androidx.webkit:webkit:1.14.0")
    implementation("androidx.lifecycle:lifecycle-process:2.9.1")
    androidTestImplementation("androidx.test:runner:1.6.2")
    androidTestImplementation("androidx.test.ext:junit:1.2.1")
    androidTestImplementation("androidx.test.uiautomator:uiautomator:2.3.0")
}

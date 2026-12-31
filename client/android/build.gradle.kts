plugins {
    id("com.android.application") version "8.11.1" apply false
    id("com.android.library") version "8.11.1" apply false
    id("org.jetbrains.kotlin.android") version "2.1.21" apply false
}
// Nothing is written into the folder of Tauri, which others use as well
subprojects { layout.buildDirectory = rootProject.file("build/$name") }

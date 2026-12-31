// build.sh says where Tauri lies: it belongs to Rust, not to this folder
pluginManagement { repositories { google(); mavenCentral(); gradlePluginPortal() } }
dependencyResolutionManagement { repositories { google(); mavenCentral() } }
rootProject.name = "Kiste"
include(":app", ":tauri-android")
project(":tauri-android").projectDir = file(System.getenv("KISTE_TAURI") ?: error("use build.sh"))

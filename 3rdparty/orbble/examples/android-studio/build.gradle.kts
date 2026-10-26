plugins {
    alias(libs.plugins.androidApplication) apply false
    alias(libs.plugins.jetbrainsKotlinAndroid) apply false
}

layout.buildDirectory.set(file("../../build/android-example"))

subprojects {
    layout.buildDirectory.set(rootProject.layout.buildDirectory.dir(name))
}

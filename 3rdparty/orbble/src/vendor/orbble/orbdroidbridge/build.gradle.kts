plugins {
    id("com.android.library")
}

version = "v${file("../VERSION").readText().trim()}"

android {
    namespace = "com.orb.orbble.bridge"
    compileSdk = 35

    defaultConfig {
        minSdk = 24
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_1_9
        targetCompatibility = JavaVersion.VERSION_1_9
    }
    buildTypes {
        getByName("debug") {
            isJniDebuggable = true
        }
    }
}

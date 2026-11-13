plugins {
    alias(libs.plugins.androidApplication)
    alias(libs.plugins.jetbrainsKotlinAndroid)
}

val androidCompileSdk = providers.gradleProperty("androidCompileSdk").orElse("35").get().toInt()
val androidTargetSdk = providers.gradleProperty("androidTargetSdk").orElse("35").get().toInt()
val androidMinSdk = providers.gradleProperty("androidMinSdk").orElse("24").get().toInt()

// Native selects the self-developed Android implementation. Mirrors the AAR
// module's orbbleBackend setting.
val orbbleBackend = "native"
val orbbleCxxStandard = providers.gradleProperty("orbbleCxxStandard").orElse("11").get()

android {
    namespace = "com.orb.orbble.demo"
    compileSdk = androidCompileSdk

    defaultConfig {
        applicationId = "com.orb.orbble.demo"
        minSdk = androidMinSdk
        targetSdk = androidTargetSdk
        versionCode = 24
        versionName = "2.0.7"

        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a")
        }
        ndkVersion = providers.gradleProperty("orbble.ndkVersion").orElse("27.0.12077973").get()

        externalNativeBuild {
            cmake {
                cppFlags += ""
                arguments += "-DORBBLE_BACKEND=$orbbleBackend"
                arguments += "-DORBBLE_CXX_STANDARD=$orbbleCxxStandard"
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    buildFeatures {
        viewBinding = true
    }

    sourceSets {
        getByName("main") {
            // The self-developed backend's JNI bridge class
            // (com.orb.orbble.bridge.OrbBleBridge) lives in the shared bindings tree.
            java.srcDir("../../../src/bindings/android/bridge")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }
}

dependencies {
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.appcompat)
    implementation(libs.material)
    implementation(libs.androidx.lifecycle.viewmodel)
    implementation(libs.kotlinx.coroutines.android)
}

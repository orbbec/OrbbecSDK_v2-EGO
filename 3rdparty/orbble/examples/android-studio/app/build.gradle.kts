plugins {
    alias(libs.plugins.androidApplication)
    alias(libs.plugins.jetbrainsKotlinAndroid)
}

val androidCompileSdk = providers.gradleProperty("androidCompileSdk").orElse("35").get().toInt()
val androidTargetSdk = providers.gradleProperty("androidTargetSdk").orElse("35").get().toInt()
val androidMinSdk = providers.gradleProperty("androidMinSdk").orElse("24").get().toInt()

android {
    namespace = "com.orb.orbble.demo"
    compileSdk = androidCompileSdk

    defaultConfig {
        applicationId = "com.orb.orbble.demo"
        minSdk = androidMinSdk
        targetSdk = androidTargetSdk
        versionCode = 20
        versionName = "1.19"

        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a")
        }

        externalNativeBuild {
            cmake {
                cppFlags += ""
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
    implementation(project(":orbdroidbridge"))
}

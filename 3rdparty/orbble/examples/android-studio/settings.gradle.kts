pluginManagement {
    // Resolve the implementation modules directly, including in shared offline
    // caches: plugin markers are not cached anywhere on this machine.
    resolutionStrategy {
        eachPlugin {
            when (requested.id.id) {
                "com.android.application", "com.android.library" ->
                    useModule("com.android.tools.build:gradle:${requested.version}")
                "org.jetbrains.kotlin.android" ->
                    useModule("org.jetbrains.kotlin:kotlin-gradle-plugin:${requested.version}")
            }
        }
    }
    repositories {
        google {
            content {
                includeGroupByRegex("com\\.android.*")
                includeGroupByRegex("com\\.google.*")
                includeGroupByRegex("androidx.*")
            }
        }
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "OrbBleAndroidDemo"

include(":app")
include(":orbdroidbridge")

// The bridge module moved from src/vendor/orbble/orbdroidbridge into the
// vendored implementation tree when the independent third-party directory was
// removed.
project(":orbdroidbridge").projectDir = file("../../src/vendor/orbble/orbdroidbridge")

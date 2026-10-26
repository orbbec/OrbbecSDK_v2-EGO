param(
    [string[]]$Abi = @("arm64-v8a", "armeabi-v7a"),
    [int]$Api = 24,
    [string]$BuildType = "Release",
    [string]$Ndk = "",
    [string]$Cmake = "",
    [string]$Ninja = "",
    [switch]$BuildAar,
    [switch]$SkipDemo,
    [string]$Gradle = "",
    [string]$GradleUserHome = "build/gradle-cache",
    [switch]$Offline,
    [string]$Aapt2 = "",
    [string[]]$ExtraGradleArgs = @(),
    [string]$VendorRoot = "src/vendor/orbble",
    [string]$AndroidBuildRoot = "build/android",
    [string]$BuildDirPrefix = ""
)

$ErrorActionPreference = "Stop"

# Resolve Android toolchain paths from parameters or environment variables.
# Defaults match the previously hard-coded paths so existing setups keep working.
if ([string]::IsNullOrWhiteSpace($Ndk)) {
    $Ndk = ${env:ANDROID_NDK_HOME}
    if ([string]::IsNullOrWhiteSpace($Ndk)) { $Ndk = ${env:ANDROID_NDK} }
    if ([string]::IsNullOrWhiteSpace($Ndk)) { $Ndk = "D:\AndroidDev\android-sdk\ndk\27.0.12077973" }
}
if ([string]::IsNullOrWhiteSpace($Cmake)) {
    $Cmake = ${env:ANDROID_CMAKE}
    if ([string]::IsNullOrWhiteSpace($Cmake)) { $Cmake = "D:\AndroidDev\android-sdk\cmake\3.22.1\bin\cmake.exe" }
}
if ([string]::IsNullOrWhiteSpace($Ninja)) {
    $Ninja = ${env:ANDROID_NINJA}
    if ([string]::IsNullOrWhiteSpace($Ninja)) { $Ninja = "D:\AndroidDev\android-sdk\cmake\3.22.1\bin\ninja.exe" }
}
$supportedAbis = @("arm64-v8a", "armeabi-v7a")
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
. (Join-Path $PSScriptRoot "AndroidBuildCommon.ps1")

function Invoke-External {
    param(
        [string]$FilePath,
        [string[]]$Arguments,
        # Identifies the failed step in the failure report; defaults to the
        # executable name when a call site does not name it.
        [string]$StepName = "",
        [string]$Context = "",
        # Points the failure report at the Gradle user home whose daemon log
        # holds the detailed build output for Gradle-backed steps.
        [string]$GradleUserHome = ""
    )

    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        $detail = "Command failed with exit code ${LASTEXITCODE}: $FilePath $($Arguments -join ' ')"
        if (-not [string]::IsNullOrWhiteSpace($Context)) {
            $detail += "`n$Context"
        }
        if ([string]::IsNullOrWhiteSpace($StepName)) {
            $StepName = [System.IO.Path]::GetFileNameWithoutExtension($FilePath)
        }
        Write-AndroidFailureReport -StepName $StepName -Detail $detail -GradleUserHome $GradleUserHome
        throw "Command failed with exit code ${LASTEXITCODE}: $FilePath $($Arguments -join ' ')"
    }
}

function Resolve-RepoPath {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path
    )

    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }

    return [System.IO.Path]::GetFullPath((Join-Path $projectRoot $Path))
}

function Resolve-RequiredToolPath {
    param(
        [Parameter(Mandatory = $true)]
        [string]$EnvVarName,
        [Parameter(Mandatory = $true)]
        [string]$DefaultPath,
        [Parameter(Mandatory = $true)]
        [string]$ProbePath
    )

    $candidate = [Environment]::GetEnvironmentVariable($EnvVarName)
    if ([string]::IsNullOrWhiteSpace($candidate)) {
        $candidate = $DefaultPath
    }

    if ([string]::IsNullOrWhiteSpace($candidate)) {
        throw "$EnvVarName is not set."
    }

    $candidate = [System.IO.Path]::GetFullPath($candidate)
    if (-not (Test-Path -LiteralPath (Join-Path $candidate $ProbePath))) {
        throw "$EnvVarName is invalid: $candidate"
    }

    return $candidate
}

function Restore-EnvironmentVariable {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Name,
        [AllowNull()]
        [string]$Value
    )

    if ($null -eq $Value) {
        Remove-Item -Path "Env:$Name" -ErrorAction SilentlyContinue
    } else {
        Set-Item -Path "Env:$Name" -Value $Value
    }
}

function Get-AndroidSdkRoot {
    $candidates = @()

    if (-not [string]::IsNullOrWhiteSpace($env:ANDROID_SDK_ROOT)) {
        $candidates += $env:ANDROID_SDK_ROOT
    }
    if (-not [string]::IsNullOrWhiteSpace($env:ANDROID_HOME)) {
        $candidates += $env:ANDROID_HOME
    }

    $ndkParent = Split-Path -Parent $Ndk
    if (-not [string]::IsNullOrWhiteSpace($ndkParent)) {
        $sdkFromNdk = Split-Path -Parent $ndkParent
        if (-not [string]::IsNullOrWhiteSpace($sdkFromNdk)) {
            $candidates += $sdkFromNdk
        }
    }

    foreach ($candidate in $candidates) {
        if ([string]::IsNullOrWhiteSpace($candidate)) {
            continue
        }

        $resolvedCandidate = [System.IO.Path]::GetFullPath($candidate)
        if (Test-Path -LiteralPath (Join-Path $resolvedCandidate "build-tools")) {
            return $resolvedCandidate
        }
    }

    return $null
}

function Remove-StaleGradleTransformWorkspaces {
    param(
        [Parameter(Mandatory = $true)]
        [string]$GradleUserHome
    )

    $cacheRoot = Join-Path $GradleUserHome "caches"
    if (-not (Test-Path -LiteralPath $cacheRoot)) {
        return
    }

    $workspaceNamePattern = '^[0-9a-f]{32}-[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$'

    Get-ChildItem -LiteralPath $cacheRoot -Directory -ErrorAction SilentlyContinue | ForEach-Object {
        $transformsRoot = Join-Path $_.FullName "transforms"
        if (-not (Test-Path -LiteralPath $transformsRoot)) {
            return
        }

        Get-ChildItem -LiteralPath $transformsRoot -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match $workspaceNamePattern } |
            Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
    }
}

function Get-NativeBuildDir {
    param(
        [Parameter(Mandatory = $true)]
        [string]$AbiName
    )

    if (-not [string]::IsNullOrWhiteSpace($BuildDirPrefix)) {
        return [System.IO.Path]::GetFullPath((Join-Path $projectRoot "$BuildDirPrefix-$AbiName"))
    }

    return Resolve-RepoPath -Path "$AndroidBuildRoot-$AbiName"
}

function Invoke-AndroidCMakeBuild {
    param(
        [Parameter(Mandatory = $true)]
        [string]$SourceDir,
        [Parameter(Mandatory = $true)]
        [string]$BuildDir,
        [Parameter(Mandatory = $true)]
        [string]$CurrentAbi,
        [string[]]$ExtraConfigureArgs = @()
    )

    New-Item -ItemType Directory -Path $BuildDir -Force | Out-Null

    $configureArgs = @(
        "-S", $SourceDir,
        "-B", $BuildDir,
        "-G", "Ninja",
        "-DCMAKE_SYSTEM_NAME=Android",
        "-DCMAKE_BUILD_TYPE=$BuildType",
        "-DANDROID_PLATFORM=android-$Api",
        "-DANDROID_ABI=$CurrentAbi",
        "-DCMAKE_ANDROID_ARCH_ABI=$CurrentAbi",
        "-DANDROID_NDK=$Ndk",
        "-DCMAKE_ANDROID_NDK=$Ndk",
        "-DCMAKE_TOOLCHAIN_FILE=$toolchain",
        "-DCMAKE_MAKE_PROGRAM=$Ninja",
        # One configure builds OrbBle and OrbBleJni together; the checks
        # and demos are host-side concerns and would break the offline build.
        "-DORBBLE_BACKEND=vendor",
        "-DORBBLE_VENDOR_ROOT=$VendorRoot",
        "-DORBBLE_BUILD_CHECKS=OFF",
        "-DORBBLE_BUILD_DEMO=OFF"
    )

    if ($ExtraConfigureArgs.Count -gt 0) {
        $configureArgs += $ExtraConfigureArgs
    }

    $buildArgs = @(
        "--build", $BuildDir,
        "--config", $BuildType
    )

    # CMake probe/failure logs (CMakeFiles\CMakeError.log, CMakeConfigureLog.yaml)
    # live under the build directory; name it so the failure report can point there.
    $buildDirContext = "Build directory: $BuildDir (see CMakeFiles\CMakeError.log and CMakeConfigureLog.yaml there when configure fails)"
    Invoke-External -FilePath $Cmake -Arguments $configureArgs -StepName "Android native configure ($CurrentAbi)" -Context $buildDirContext
    Invoke-External -FilePath $Cmake -Arguments $buildArgs -StepName "Android native build ($CurrentAbi)" -Context $buildDirContext
}

$normalizedAbis = @(
    foreach ($entry in $Abi) {
        $entry -split "," | ForEach-Object { $_.Trim() } | Where-Object { -not [string]::IsNullOrWhiteSpace($_) }
    }
)
if ($normalizedAbis.Count -eq 0) {
    throw "At least one Android ABI is required."
}
$Abi = $normalizedAbis

foreach ($entry in $Abi) {
    if ($supportedAbis -notcontains $entry) {
        throw "Unsupported Android ABI: $entry. Supported ABIs: $($supportedAbis -join ', ')"
    }
}

if (-not (Test-Path $Cmake)) {
    throw "CMake not found: $Cmake"
}
if (-not (Test-Path $Ninja)) {
    throw "Ninja not found: $Ninja"
}
if (-not (Test-Path $Ndk)) {
    throw "Android NDK not found: $Ndk"
}

$toolchain = Join-Path $Ndk "build/cmake/android.toolchain.cmake"
if (-not (Test-Path $toolchain)) {
    throw "Android toolchain file not found: $toolchain"
}

if ([string]::IsNullOrWhiteSpace($VendorRoot)) {
    $VendorRoot = Resolve-RepoPath -Path "src/vendor/orbble"
} else {
    $VendorRoot = Resolve-RepoPath -Path $VendorRoot
}

if (-not (Test-Path (Join-Path $VendorRoot "orbble/CMakeLists.txt"))) {
    throw "Vendor source tree was not found: $VendorRoot"
}

if ($BuildAar) {
    # The Gradle module packs both ABIs through externalNativeBuild regardless
    # of the per-ABI native loop above; warn so the intent is explicit.
    if (Compare-Object $Abi $supportedAbis) {
        Write-Warning "The AAR build packages both ABIs (arm64-v8a, armeabi-v7a) via externalNativeBuild; -Abi only selects the standalone native builds."
    }

    $Gradle = Resolve-AndroidGradleExecutable -RequestedPath $Gradle -ProjectRoot $projectRoot
    $resolvedGradleUserHome = Resolve-RepoPath -Path $GradleUserHome
    # Preflight only the heavy artifacts that must sit in the Gradle user home.
    # The plugin-marker POMs resolve from Gradle's metadata cache and the lint
    # annotation extractor runs against the local file repo injected through
    # -ExtraGradleArgs '-I' (see android-aar/README.md), so neither belongs here.
    Assert-AndroidGradleCache -GradleUserHome $resolvedGradleUserHome -Offline:$Offline -ArtifactDirectories @(
        "com.android.tools.build\gradle\8.7.3",
        "org.jetbrains.kotlin\kotlin-gradle-plugin\1.9.23"
    )

    # Gradle writes its build tree to build/android-aar (fixed in
    # android-aar/build.gradle.kts); the redirected user directories live
    # beside it so an in-tree clean never touches them.
    $aarBuildRoot = Resolve-RepoPath -Path "build/android-aar"
    $aarEnvRoot = Resolve-RepoPath -Path "build/android-aar-env"
    Assert-AndroidDirectoryWritable -Path $aarBuildRoot -Label "Android AAR build root"
    Assert-AndroidDirectoryWritable -Path (Join-Path $aarEnvRoot "project-cache-local") -Label "Gradle project cache"
    Assert-AndroidDirectoryWritable -Path (Join-Path $aarEnvRoot "android-user-home-local") -Label "Android user home"
    Assert-AndroidDirectoryWritable -Path (Join-Path $aarEnvRoot "tmp-local") -Label "Android temporary directory"
    Assert-AndroidDirectoryWritable -Path (Join-Path $aarEnvRoot "localappdata") -Label "Local app data directory"
    Assert-AndroidDirectoryWritable -Path (Join-Path $aarEnvRoot "appdata") -Label "App data directory"
}

$nativeBuildDirs = @{}
foreach ($currentAbi in $Abi) {
    $buildDir = Get-NativeBuildDir -AbiName $currentAbi
    Assert-AndroidDirectoryWritable -Path $buildDir -Label "Android native build directory ($currentAbi)"
    $nativeBuildDirs[$currentAbi] = $buildDir
    Invoke-AndroidCMakeBuild -SourceDir $projectRoot -BuildDir $buildDir -CurrentAbi $currentAbi

    # The CMake option set routes libraries into <build>/lib; a single
    # configuration produces the main library and the JNI wrapper together.
    foreach ($artifact in @("libOrbBle.so", "libOrbBleJni.so")) {
        $artifactPath = Join-Path (Join-Path $buildDir "lib") $artifact
        if (-not (Test-Path -LiteralPath $artifactPath -PathType Leaf)) {
            throw "Required Android build artifact was not generated: $artifactPath"
        }
    }

    Write-Host "Android build completed: $buildDir ($currentAbi, android-$Api, $BuildType)"
}

if ($BuildAar) {
    $aarRoot = [System.IO.Path]::GetFullPath((Join-Path $projectRoot "android-aar"))
    $androidUserHome = Join-Path $aarEnvRoot "android-user-home-local"
    $tmpRoot = Join-Path $aarEnvRoot "tmp-local"
    $localAppData = Join-Path $aarEnvRoot "localappdata"
    $appData = Join-Path $aarEnvRoot "appdata"
    $projectCacheDir = Join-Path $aarEnvRoot "project-cache-local"

    $defaultAndroidSdkRoot = Get-AndroidSdkRoot
    if ([string]::IsNullOrWhiteSpace($defaultAndroidSdkRoot)) {
        $defaultAndroidSdkRoot = "D:\AndroidDev\android-sdk"
    }
    $javaHome = Resolve-RequiredToolPath -EnvVarName "JAVA_HOME" -DefaultPath "D:\AndroidDev\jdk17" -ProbePath "bin\java.exe"
    $androidSdkRoot = Resolve-RequiredToolPath -EnvVarName "ANDROID_SDK_ROOT" -DefaultPath $defaultAndroidSdkRoot -ProbePath "platforms"

    $aapt2Executable = $null
    if (-not [string]::IsNullOrWhiteSpace($Aapt2)) {
        $aapt2Executable = [System.IO.Path]::GetFullPath($Aapt2)
        if (-not (Test-Path -LiteralPath $aapt2Executable)) {
            throw "AAPT2 executable not found: $aapt2Executable"
        }
    } else {
        $aapt2Executable = Resolve-AndroidAapt2Executable -AndroidSdkRoot $androidSdkRoot
    }

    New-Item -ItemType Directory -Force -Path $androidUserHome, $tmpRoot, $localAppData, $appData, $projectCacheDir | Out-Null
    Remove-StaleGradleTransformWorkspaces -GradleUserHome $resolvedGradleUserHome

    Push-Location $aarRoot
    $previousGradleUserHome = $env:GRADLE_USER_HOME
    $previousAndroidUserHome = $env:ANDROID_USER_HOME
    $previousAndroidSdkHome = $env:ANDROID_SDK_HOME
    $previousJavaHome = $env:JAVA_HOME
    $previousAndroidSdkRoot = $env:ANDROID_SDK_ROOT
    $previousTemp = $env:TEMP
    $previousTmp = $env:TMP
    $previousLocalAppData = $env:LOCALAPPDATA
    $previousAppData = $env:APPDATA
    $previousGradleOpts = $env:GRADLE_OPTS
    try {
        $env:JAVA_HOME = $javaHome
        $env:ANDROID_SDK_ROOT = $androidSdkRoot
        $env:ANDROID_USER_HOME = $androidUserHome
        Remove-Item Env:ANDROID_SDK_HOME -ErrorAction SilentlyContinue
        $env:TEMP = $tmpRoot
        $env:TMP = $tmpRoot
        $env:LOCALAPPDATA = $localAppData
        $env:APPDATA = $appData
        $env:GRADLE_USER_HOME = $resolvedGradleUserHome

        $gradleOptParts = New-Object System.Collections.Generic.List[string]
        if (-not [string]::IsNullOrWhiteSpace($previousGradleOpts)) {
            $gradleOptParts.Add($previousGradleOpts)
        }
        $gradleOptParts.Add("-Dkotlin.compiler.execution.strategy=in-process")
        $gradleOptParts.Add("-Dorg.gradle.workers.max=1")
        $env:GRADLE_OPTS = $gradleOptParts -join " "

        Write-Host "Using JAVA_HOME: $javaHome"
        Write-Host "Using ANDROID_SDK_ROOT: $androidSdkRoot"
        Write-Host "Using GRADLE_USER_HOME: $resolvedGradleUserHome"
        Write-Host "Using ANDROID_USER_HOME: $androidUserHome"

        $gradleArguments = @(
            "--no-daemon",
            "--project-cache-dir", $projectCacheDir,
            "-Dkotlin.compiler.execution.strategy=in-process",
            "-Dorg.gradle.workers.max=1"
        )
        if ($Offline) {
            $gradleArguments = @("--offline") + $gradleArguments
        }

        if ($null -ne $aapt2Executable) {
            $normalizedAapt2Path = $aapt2Executable -replace '\\', '/'
            $gradleArguments += "-Pandroid.aapt2FromMavenOverride=$normalizedAapt2Path"
            Write-Host "Using Android SDK AAPT2 override: $aapt2Executable"
        } else {
            Write-Warning "Android SDK AAPT2 executable was not found. Gradle will use its default AAPT2 dependency transform."
        }

        if ($ExtraGradleArgs.Count -gt 0) {
            $gradleArguments += $ExtraGradleArgs
        }

        $gradleArguments += ":orbble:assembleRelease"
        Invoke-External -FilePath $Gradle -Arguments $gradleArguments `
            -StepName "Android AAR build (:orbble:assembleRelease)" `
            -GradleUserHome $resolvedGradleUserHome `
            -Context "Gradle failure details are printed below and the full daemon log is copied into the failure report. Re-run with '--stacktrace' / '--info' via -ExtraGradleArgs for even more detail."
    } finally {
        Restore-EnvironmentVariable -Name "GRADLE_USER_HOME" -Value $previousGradleUserHome
        Restore-EnvironmentVariable -Name "ANDROID_USER_HOME" -Value $previousAndroidUserHome
        Restore-EnvironmentVariable -Name "ANDROID_SDK_HOME" -Value $previousAndroidSdkHome
        Restore-EnvironmentVariable -Name "JAVA_HOME" -Value $previousJavaHome
        Restore-EnvironmentVariable -Name "ANDROID_SDK_ROOT" -Value $previousAndroidSdkRoot
        Restore-EnvironmentVariable -Name "TEMP" -Value $previousTemp
        Restore-EnvironmentVariable -Name "TMP" -Value $previousTmp
        Restore-EnvironmentVariable -Name "LOCALAPPDATA" -Value $previousLocalAppData
        Restore-EnvironmentVariable -Name "APPDATA" -Value $previousAppData
        Restore-EnvironmentVariable -Name "GRADLE_OPTS" -Value $previousGradleOpts
        Pop-Location
    }

    # The library module publishes its release variant under its Gradle build
    # directory, which android-aar/build.gradle.kts pins to build/android-aar.
    $aarOutput = Join-Path $aarBuildRoot "orbble\outputs\aar\orbble-release.aar"
    if (-not (Test-Path -LiteralPath $aarOutput -PathType Leaf)) {
        throw "Android AAR was not generated: $aarOutput"
    }

    Write-Host "Android AAR build completed: $aarOutput"

    Write-Host "Package with: .\scripts\make_release.ps1 -Platform android"

    if (-not $SkipDemo) {
        # The Android demo builds the sample APK from source against the same
        # toolchain; -BuildAar produces the full set (AAR + demo APK) and
        # -SkipDemo opts out. The demo keeps its own repo-local Gradle cache
        # (build/gradle-user-home) populated by its own build_demo.ps1 runs.
        $demoScript = Join-Path $projectRoot "examples\android-studio\build_demo.ps1"
        # Splat a hashtable, not an array: array splats bind positionally, so
        # "-Gradle" would land inside $Gradle and the resolved gradle.bat path
        # inside $GradleUserHome. ExtraGradleArgs rides in GradleTasks after
        # the default task, matching build_demo.ps1's own argument handling.
        $demoSplat = @{
            Gradle      = $Gradle
            Offline     = [bool]$Offline
            GradleTasks = @("assembleDebug") + $ExtraGradleArgs
        }
        Write-Host "Building Android demo app: $demoScript"
        & $demoScript @demoSplat
        if ($LASTEXITCODE -ne 0) {
            Write-AndroidFailureReport -StepName "Android demo APK build (examples/android-studio)" `
                -Detail "Demo build failed with exit code $LASTEXITCODE; the demo's own Gradle user home (build/gradle-user-home) holds its daemon logs." `
                -GradleUserHome (Resolve-RepoPath -Path "build/gradle-user-home")
            throw "Android demo build failed with exit code $LASTEXITCODE"
        }
    }
}

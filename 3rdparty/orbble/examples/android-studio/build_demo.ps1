param(
    [string]$Gradle = "",
    [string]$GradleUserHome = "build/gradle-user-home",
    [switch]$Offline,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$GradleTasks
)

$ErrorActionPreference = "Stop"

if ($null -eq $GradleTasks -or $GradleTasks.Count -eq 0) {
    $GradleTasks = @("assembleDebug")
}

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $scriptDir "..\.."))
$buildRoot = Join-Path $repoRoot "build/android-example-env"
$projectCacheDir = Join-Path $buildRoot "project-cache-local"
$androidUserHome = Join-Path $buildRoot "android-user-home-local"
$tmpRoot = Join-Path $buildRoot "tmp-local"
$localAppData = Join-Path $buildRoot "localappdata"
$appData = Join-Path $buildRoot "appdata"
. (Join-Path $repoRoot "scripts\AndroidBuildCommon.ps1")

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

$gradle = Resolve-AndroidGradleExecutable -RequestedPath $Gradle -ProjectRoot $repoRoot
$gradleUserHome = if ([System.IO.Path]::IsPathRooted($GradleUserHome)) {
    [System.IO.Path]::GetFullPath($GradleUserHome)
} else {
    [System.IO.Path]::GetFullPath((Join-Path $repoRoot $GradleUserHome))
}
$javaHome = Resolve-RequiredToolPath -EnvVarName "JAVA_HOME" -DefaultPath "D:\AndroidDev\jdk17" -ProbePath "bin\java.exe"
$androidSdkRoot = Resolve-RequiredToolPath -EnvVarName "ANDROID_SDK_ROOT" -DefaultPath "D:\AndroidDev\android-sdk" -ProbePath "platforms"
$aapt2Executable = Resolve-AndroidAapt2Executable -AndroidSdkRoot $androidSdkRoot

Assert-AndroidDirectoryWritable -Path $buildRoot -Label "Android demo build root"
Assert-AndroidDirectoryWritable -Path $projectCacheDir -Label "Gradle project cache"
Assert-AndroidDirectoryWritable -Path $androidUserHome -Label "Android user home"
Assert-AndroidDirectoryWritable -Path $tmpRoot -Label "Android temporary directory"
Assert-AndroidDirectoryWritable -Path $localAppData -Label "Local app data directory"
Assert-AndroidDirectoryWritable -Path $appData -Label "App data directory"
# Plugin markers are never resolved (settings.gradle.kts maps the plugin ids
# straight to the implementation modules), so only the implementation artifacts
# and lint need to be in the offline cache.
Assert-AndroidGradleCache -GradleUserHome $gradleUserHome -Offline:$Offline -ArtifactDirectories @(
    "com.android.tools.build\gradle\8.7.3",
    "org.jetbrains.kotlin\kotlin-gradle-plugin\1.9.23",
    "com.android.tools.lint\lint-gradle\31.7.3"
)

New-Item -ItemType Directory -Force -Path $androidUserHome, $tmpRoot, $localAppData, $appData, $projectCacheDir | Out-Null
# The cache came over from the old workspace with old timestamps; Gradle's
# default cleanup would delete never-accessed entries during a build. Keep the
# switch file in place even if the cache directory is re-mirrored.
$gradlePropsPath = Join-Path $gradleUserHome "gradle.properties"
if (-not (Test-Path -LiteralPath $gradlePropsPath) -or
    -not (Select-String -LiteralPath $gradlePropsPath -Pattern 'org\.gradle\.cache\.cleanup' -Quiet)) {
    Add-Content -LiteralPath $gradlePropsPath -Value "org.gradle.cache.cleanup=false" -Encoding ascii
}

$env:JAVA_HOME = $javaHome
$env:ANDROID_SDK_ROOT = $androidSdkRoot
$env:ANDROID_USER_HOME = $androidUserHome
Remove-Item Env:ANDROID_SDK_HOME -ErrorAction SilentlyContinue
$env:TEMP = $tmpRoot
$env:TMP = $tmpRoot
$env:LOCALAPPDATA = $localAppData
$env:APPDATA = $appData
    $env:GRADLE_USER_HOME = $gradleUserHome

$gradleOptParts = New-Object System.Collections.Generic.List[string]
if (-not [string]::IsNullOrWhiteSpace($env:GRADLE_OPTS)) {
    $gradleOptParts.Add($env:GRADLE_OPTS)
}
$gradleOptParts.Add("-Dkotlin.compiler.execution.strategy=in-process")
$gradleOptParts.Add("-Dorg.gradle.workers.max=1")
$env:GRADLE_OPTS = $gradleOptParts -join " "

Write-Host "Using JAVA_HOME: $javaHome"
Write-Host "Using ANDROID_SDK_ROOT: $androidSdkRoot"
Write-Host "Using GRADLE_USER_HOME: $gradleUserHome"
Write-Host "Using ANDROID_USER_HOME: $androidUserHome"

Push-Location $scriptDir
try {
    $gradleCommand = @(
        "--no-daemon",
        "--project-cache-dir", $projectCacheDir
    )
    if ($Offline) {
        $gradleCommand = @("--offline") + $gradleCommand
    }
    if (-not [string]::IsNullOrWhiteSpace($aapt2Executable)) {
        $gradleCommand += "-Pandroid.aapt2FromMavenOverride=$($aapt2Executable -replace '\\', '/')"
    }
    $gradleCommand += $GradleTasks

    & $gradle @gradleCommand
    if ($LASTEXITCODE -ne 0) {
        # Print the daemon log's detailed failure section and archive it under
        # build/android-failure-logs before the APK search below runs.
        Write-AndroidFailureReport -StepName "Android demo APK build ($($GradleTasks -join ' '))" `
            -Detail "Gradle exited with code $LASTEXITCODE for the android-studio demo. The APK search below will not find app-debug.apk." `
            -GradleUserHome $gradleUserHome
        exit $LASTEXITCODE
    }
} finally {
    Pop-Location
}

$apkCandidates = @(
    (Join-Path $repoRoot "build\android-example\app\outputs\apk\debug\app-debug.apk"),
    (Join-Path $scriptDir "app\build\outputs\apk\debug\app-debug.apk")
)

foreach ($apkPath in $apkCandidates) {
    if (Test-Path -LiteralPath $apkPath) {
        Write-Host "APK: $apkPath"
        break
    }
}

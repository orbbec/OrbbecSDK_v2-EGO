param(
    [string]$Version,
    [ValidateSet("all", "windows", "linux", "android", "ios", "macos")]
    [string]$Platform = "all",
    [string]$ReleaseRoot = "release",
    [string]$WindowsBuildDir = "build\windows",
    [string]$LinuxBuildDir = "build/linux",
    [string]$LinuxArch = "x64",
    [string]$AndroidAarPath = "build\android-aar\orbble\outputs\aar\orbble-release.aar",
    [string]$IosDeviceBuildDir = "build\ios-iphoneos",
    [string]$IosSimulatorBuildDir = "build\ios-iphonesimulator",
    [string]$MacosBuildDir = "build\macos",
    [string]$MacosArch = "x64"
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "release_version.ps1")

$scriptRoot = $PSScriptRoot
$Version = Get-ReleaseVersion -Version $Version

& (Join-Path $scriptRoot "package_release.ps1") `
    -Version $Version `
    -Platform $Platform `
    -ReleaseRoot $ReleaseRoot `
    -WindowsBuildDir $WindowsBuildDir `
    -LinuxBuildDir $LinuxBuildDir `
    -LinuxArch $LinuxArch `
    -AndroidAarPath $AndroidAarPath `
    -IosDeviceBuildDir $IosDeviceBuildDir `
    -IosSimulatorBuildDir $IosSimulatorBuildDir `
    -MacosBuildDir $MacosBuildDir `
    -MacosArch $MacosArch

& (Join-Path $scriptRoot "zip_release.ps1") `
    -Version $Version `
    -Platform $Platform `
    -ReleaseRoot $ReleaseRoot `
    -LinuxArch $LinuxArch `
    -MacosArch $MacosArch

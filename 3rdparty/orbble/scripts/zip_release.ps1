param(
    [string]$Version,
    [ValidateSet("all", "windows", "linux", "android", "ios", "macos")]
    [string]$Platform = "all",
    [string]$ReleaseRoot = "release",
    [string]$LinuxArch = "x64",
    [string]$MacosArch = "x64"
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "release_version.ps1")
$Version = Get-ReleaseVersion -Version $Version

function Ensure-Directory {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path
    )

    if (-not (Test-Path -LiteralPath $Path -PathType Container)) {
        throw "Release directory not found: $Path"
    }
}

function New-ZipFromDirectory {
    param(
        [Parameter(Mandatory = $true)]
        [string]$DirectoryPath
    )

    Ensure-Directory -Path $DirectoryPath

    # Refuse to archive a package whose contents do not match its own name: a
    # stale release tree used to be zipped as OrbBle-*.zip while every entry
    # inside was still named EgoLowBle-*, so consumers unpacked the old API.
    $packageName = Split-Path -Leaf $DirectoryPath
    $legacyEntries = @(Get-ChildItem -LiteralPath $DirectoryPath -Recurse -Force |
        Where-Object { $_.Name -like '*EgoLowBle*' })
    if ($legacyEntries.Count -gt 0) {
        $sample = ($legacyEntries | Select-Object -First 3 | ForEach-Object { $_.Name }) -join ', '
        throw "Refusing to zip '$DirectoryPath': it contains legacy EgoLowBle artifacts ($sample). Repackage from the current source tree first."
    }
    if ($packageName -like 'OrbBle-*' -and -not (Test-Path -LiteralPath (Join-Path $DirectoryPath 'meta\VERSION.txt'))) {
        throw "Refusing to zip '$DirectoryPath': meta/VERSION.txt is missing, so the package version cannot be verified."
    }

    $zipPath = "$DirectoryPath.zip"
    if (Test-Path -LiteralPath $zipPath) {
        Remove-Item -LiteralPath $zipPath -Force
    }

    Compress-Archive -LiteralPath $DirectoryPath -DestinationPath $zipPath -CompressionLevel Optimal
    Write-Host "ZIP package created: $zipPath"
}

$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$releaseRootPath = Join-Path $projectRoot $ReleaseRoot

function Add-TargetIfExists {
    param(
        [Parameter(Mandatory = $true)][string]$Path
    )

    if (Test-Path -LiteralPath $Path -PathType Container) {
        $script:targets += $Path
    }
}

$targets = @()
switch ($Platform) {
    "all" {
        Add-TargetIfExists -Path (Join-Path $releaseRootPath "OrbBle-windows-x64-$Version")
        Add-TargetIfExists -Path (Join-Path $releaseRootPath "OrbBle-linux-$LinuxArch-$Version")
        Add-TargetIfExists -Path (Join-Path $releaseRootPath "OrbBle-android-$Version")
        Add-TargetIfExists -Path (Join-Path $releaseRootPath "OrbBle-ios-$Version")
        Add-TargetIfExists -Path (Join-Path $releaseRootPath "OrbBle-macos-$MacosArch-$Version")
    }
    "windows" {
        $targets += Join-Path $releaseRootPath "OrbBle-windows-x64-$Version"
    }
    "linux" {
        $targets += Join-Path $releaseRootPath "OrbBle-linux-$LinuxArch-$Version"
    }
    "android" {
        $targets += Join-Path $releaseRootPath "OrbBle-android-$Version"
    }
    "ios" {
        $targets += Join-Path $releaseRootPath "OrbBle-ios-$Version"
    }
    "macos" {
        $targets += Join-Path $releaseRootPath "OrbBle-macos-$MacosArch-$Version"
    }
}

if ($targets.Count -eq 0) {
    throw "No release directories were found to zip for platform selection: $Platform"
}

foreach ($target in $targets) {
    New-ZipFromDirectory -DirectoryPath $target
}

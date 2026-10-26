[CmdletBinding()]
param(
    [string]$BuildDir = "build/windows",
    [string]$Config = "Release",
    [string]$Generator = "Ninja",
    [string]$Platform = "x64",
    [string]$VendorRoot = "src/vendor/orbble",
    [string]$CMakePath = "",
    [string]$VsInstallation = "D:\Program Files (x86)\Microsoft Visual Studio\2019\Community",
    [switch]$Reconfigure,
    [switch]$RunChecks
)

$ErrorActionPreference = "Stop"

# Native tools legitimately write progress and diagnostics to stderr, and
# PowerShell 5.1 turns redirected native stderr into a terminating error under
# $ErrorActionPreference = 'Stop'. The exit code is what reports failure.
function Invoke-Native {
    param([Parameter(Mandatory)][string]$Command, [string[]]$Arguments = @())
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { & $Command @Arguments } finally { $ErrorActionPreference = $previous }
}

function Get-FullPath {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$BasePath
    )

    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }

    return [System.IO.Path]::GetFullPath((Join-Path $BasePath $Path))
}

function Test-IsSamePath {
    param(
        [Parameter(Mandatory = $true)][string]$Left,
        [Parameter(Mandatory = $true)][string]$Right
    )

    return [System.StringComparer]::OrdinalIgnoreCase.Equals(
        [System.IO.Path]::GetFullPath($Left).TrimEnd('\'),
        [System.IO.Path]::GetFullPath($Right).TrimEnd('\'))
}

function Test-IsPathUnderRoot {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$Root
    )

    $fullPath = [System.IO.Path]::GetFullPath($Path).TrimEnd('\')
    $fullRoot = [System.IO.Path]::GetFullPath($Root).TrimEnd('\')
    if ([System.StringComparer]::OrdinalIgnoreCase.Equals($fullPath, $fullRoot)) {
        return $true
    }
    return $fullPath.StartsWith($fullRoot + '\', [System.StringComparison]::OrdinalIgnoreCase)
}

function Get-CMakeCacheValue {
    param(
        [Parameter(Mandatory = $true)][string]$CachePath,
        [Parameter(Mandatory = $true)][string]$Key
    )

    $prefix = "$Key="
    foreach ($line in Get-Content -LiteralPath $CachePath) {
        if ($line.StartsWith($prefix, [System.StringComparison]::Ordinal)) {
            return $line.Substring($prefix.Length)
        }
    }

    return $null
}

function Reset-CMakeConfiguration {
    param(
        [Parameter(Mandatory = $true)][string]$BuildPath,
        [Parameter(Mandatory = $true)][string]$ProjectRoot
    )

    if (-not (Test-IsPathUnderRoot -Path $BuildPath -Root $ProjectRoot)) {
        throw "Refusing to reset a build directory outside the project root: $BuildPath"
    }

    $configurationItems = @(
        "CMakeCache.txt",
        "CMakeFiles",
        "cmake_install.cmake",
        "Makefile",
        "build.ninja",
        "rules.ninja",
        ".ninja_deps",
        ".ninja_log"
    )

    foreach ($item in $configurationItems) {
        $itemPath = Join-Path $BuildPath $item
        if (Test-Path -LiteralPath $itemPath) {
            Remove-Item -LiteralPath $itemPath -Recurse -Force
        }
    }

    Write-Host "Reset CMake configuration: $BuildPath"
}

function Get-CMakeVersion {
    param([Parameter(Mandatory = $true)][string]$ExecutablePath)

    $versionLine = (& $ExecutablePath --version | Select-Object -First 1)
    $match = [System.Text.RegularExpressions.Regex]::Match($versionLine, '([0-9]+\.[0-9]+\.[0-9]+)')
    if (-not $match.Success) {
        throw "Unable to determine CMake version from: $ExecutablePath"
    }

    return [version]$match.Groups[1].Value
}

function Get-CMakeExecutable {
    param([string]$RequestedPath)

    if ($RequestedPath) {
        $resolvedPath = (Resolve-Path -LiteralPath $RequestedPath).Path
        $version = Get-CMakeVersion -ExecutablePath $resolvedPath
        if ($version -lt [version]"3.21.0") {
            throw "Requested CMake version $version is lower than required 3.21.0: $resolvedPath"
        }
        Write-Host "Using CMake $version from $resolvedPath"
        return $resolvedPath
    }

    $candidates = @(& where.exe cmake 2>$null | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    foreach ($candidate in $candidates) {
        try {
            $version = Get-CMakeVersion -ExecutablePath $candidate
            if ($version -ge [version]"3.21.0") {
                Write-Host "Using CMake $version from $candidate"
                return $candidate
            }
        }
        catch {
            continue
        }
    }

    throw "No CMake version >= 3.21.0 was found in PATH"
}

function Test-IsMultiConfigGenerator {
    param([Parameter(Mandatory = $true)][string]$GeneratorName)

    return $GeneratorName.StartsWith("Visual Studio ", [System.StringComparison]::OrdinalIgnoreCase) -or
        $GeneratorName.Equals("Xcode", [System.StringComparison]::OrdinalIgnoreCase) -or
        $GeneratorName.Equals("Ninja Multi-Config", [System.StringComparison]::OrdinalIgnoreCase)
}

function Import-VisualStudioEnvironment {
    param(
        [Parameter(Mandatory = $true)][string]$VcVarsAll,
        [Parameter(Mandatory = $true)][string]$Architecture
    )

    $environmentLines = & cmd.exe /d /s /c "call `"$VcVarsAll`" $Architecture >nul && set"
    if ($LASTEXITCODE -ne 0) {
        throw "vcvarsall.bat failed with exit code ${LASTEXITCODE}: $VcVarsAll"
    }

    foreach ($line in $environmentLines) {
        $separatorIndex = $line.IndexOf('=')
        if ($separatorIndex -gt 0) {
            [Environment]::SetEnvironmentVariable(
                $line.Substring(0, $separatorIndex),
                $line.Substring($separatorIndex + 1),
                "Process")
        }
    }
}

$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$buildPath = Get-FullPath -Path $BuildDir -BasePath $projectRoot
$vendorPath = Get-FullPath -Path $VendorRoot -BasePath $projectRoot
$cmakeExecutable = Get-CMakeExecutable -RequestedPath $CMakePath
$isMultiConfigGenerator = Test-IsMultiConfigGenerator -GeneratorName $Generator

if (-not (Test-Path -LiteralPath (Join-Path $vendorPath "orbble\CMakeLists.txt") -PathType Leaf)) {
    throw "Vendor source tree was not found: $vendorPath"
}

$cachePath = Join-Path $buildPath "CMakeCache.txt"
if (Test-Path -LiteralPath $cachePath -PathType Leaf) {
    if ($Reconfigure) {
        Reset-CMakeConfiguration -BuildPath $buildPath -ProjectRoot $projectRoot
    }
    else {
        $cachedGenerator = Get-CMakeCacheValue -CachePath $cachePath -Key "CMAKE_GENERATOR:INTERNAL"
        $cachedProjectRoot = Get-CMakeCacheValue -CachePath $cachePath -Key "CMAKE_HOME_DIRECTORY:INTERNAL"
        $cachedVendorPath = Get-CMakeCacheValue -CachePath $cachePath -Key "ORBBLE_VENDOR_ROOT:PATH"
        $isGeneratorMismatch = $cachedGenerator -and -not [string]::Equals($cachedGenerator, $Generator, [System.StringComparison]::OrdinalIgnoreCase)
        $isProjectMismatch = $cachedProjectRoot -and -not (Test-IsSamePath -Left $cachedProjectRoot -Right $projectRoot)
        $isDependencyMismatch = $cachedVendorPath -and -not (Test-IsSamePath -Left $cachedVendorPath -Right $vendorPath)

        if ($isGeneratorMismatch -or $isProjectMismatch -or $isDependencyMismatch) {
            throw "Existing CMake configuration is incompatible with this build. Re-run with -Reconfigure to reset only CMake metadata, or use -BuildDir with a new directory."
        }
    }
}

$vcVarsAll = Join-Path $VsInstallation "VC\Auxiliary\Build\vcvarsall.bat"
if (-not (Test-Path -LiteralPath $vcVarsAll -PathType Leaf)) {
    throw "Could not find vcvarsall.bat under $VsInstallation. Install Visual Studio 2019 with the C++ workload or pass -VsInstallation."
}

$vcArchitecture = if ($Platform -eq "x64") { "amd64" } else { $Platform }
Import-VisualStudioEnvironment -VcVarsAll $vcVarsAll -Architecture $vcArchitecture
if ($Generator.Equals("Ninja", [System.StringComparison]::OrdinalIgnoreCase) -and -not (Get-Command ninja.exe -ErrorAction SilentlyContinue)) {
    throw "Ninja was not found after importing the Visual Studio environment. Install Ninja or pass -Generator with an available CMake generator."
}

Write-Host "Configuring: $buildPath ($Generator, $Platform)"
$configureArguments = @(
    "-S", $projectRoot,
    "-B", $buildPath,
    "-G", $Generator,
    "-DORBBLE_BACKEND=vendor",
    "-DORBBLE_VENDOR_ROOT=$vendorPath",
    # The artifact assertions below require the demo executables; they are
    # opt-in in the current CMake option set.
    "-DORBBLE_BUILD_DEMO=ON",
    # Match the windows preset so -RunChecks covers the Windows
    # provisioning regression as well.
    "-DORBBLE_BUILD_WINDOWS_CHECKS=ON"
)
if ($isMultiConfigGenerator) {
    $configureArguments += @("-A", $Platform)
}
else {
    $configureArguments += "-DCMAKE_BUILD_TYPE=$Config"
}
Invoke-Native $cmakeExecutable $configureArguments
if ($LASTEXITCODE -ne 0) {
    throw "CMake configure failed with exit code $LASTEXITCODE"
}

Write-Host "Building: $Config"
$buildArguments = @("--build", $buildPath)
if ($isMultiConfigGenerator) {
    $buildArguments += @("--config", $Config)
}
Invoke-Native $cmakeExecutable $buildArguments
if ($LASTEXITCODE -ne 0) {
    throw "CMake build failed with exit code $LASTEXITCODE"
}

if ($RunChecks) {
    Invoke-Native 'ctest' @('--test-dir', $buildPath, '-C', $Config, '--output-on-failure')
    if ($LASTEXITCODE -ne 0) { throw 'Offline checks failed.' }
}

# The CMake option set routes all runtime outputs into <build>/bin and all
# libraries into <build>/lib, with the config as an extra folder when the
# generator is multi-config.
$binaryDir = if ($isMultiConfigGenerator) {
    Join-Path (Join-Path $buildPath "bin") $Config
}
else {
    Join-Path $buildPath "bin"
}
$requiredArtifacts = @(
    "OrbBle.dll",
    "OrbBleDemo.exe",
    "OrbBleScanDemo.exe",
    "MultiDeviceWifiConfigDemo.exe"
)
foreach ($artifact in $requiredArtifacts) {
    $artifactPath = Join-Path $binaryDir $artifact
    if (-not (Test-Path -LiteralPath $artifactPath -PathType Leaf)) {
        throw "Required Windows build artifact was not generated: $artifactPath"
    }
}
$importLibPath = Join-Path (Join-Path $buildPath "lib") "OrbBle.lib"
if ($isMultiConfigGenerator) {
    $importLibPath = Join-Path (Join-Path (Join-Path $buildPath "lib") $Config) "OrbBle.lib"
}
if (-not (Test-Path -LiteralPath $importLibPath -PathType Leaf)) {
    throw "Required Windows build artifact was not generated: $importLibPath"
}

$packageBuildDir = if (Test-IsPathUnderRoot -Path $buildPath -Root $projectRoot) {
    $buildPath.Substring($projectRoot.TrimEnd('\').Length).TrimStart('\')
}
else {
    $buildPath
}
Write-Host "Windows build completed: $buildPath"
Write-Host "Package with: .\scripts\make_release.ps1 -Platform windows -WindowsBuildDir `"$packageBuildDir`""

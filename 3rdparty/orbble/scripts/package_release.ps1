param(
    [string]$Version,
    [ValidateSet("all", "windows", "linux", "android", "ios", "macos")]
    [string]$Platform = "all",
    [string]$WindowsBuildDir = "build\windows",
    [string]$LinuxBuildDir = "build/linux",
    [string]$LinuxArch = "x64",
    [string]$AndroidAarPath = "build\android-aar\orbble\outputs\aar\orbble-release.aar",
    [string]$IosDeviceBuildDir = "build\ios-iphoneos",
    [string]$IosSimulatorBuildDir = "build\ios-iphonesimulator",
    [string]$MacosBuildDir = "build\macos",
    [string]$MacosArch = "",
    [string]$ReleaseRoot = "release"
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "release_version.ps1")
$Version = Get-ReleaseVersion -Version $Version

function New-CleanDirectory {
    param([Parameter(Mandatory = $true)][string]$Path)
    if (Test-Path -LiteralPath $Path) {
        Remove-Item -LiteralPath $Path -Recurse -Force
    }
    New-Item -ItemType Directory -Path $Path -Force | Out-Null
}

function Ensure-File {
    param([Parameter(Mandatory = $true)][string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) {
        throw "Required file not found: $Path"
    }
}

function Copy-File {
    param(
        [Parameter(Mandatory = $true)][string]$Source,
        [Parameter(Mandatory = $true)][string]$Destination
    )

    Ensure-File -Path $Source
    $destinationDir = Split-Path -Parent $Destination
    if (-not [string]::IsNullOrWhiteSpace($destinationDir)) {
        New-Item -ItemType Directory -Path $destinationDir -Force | Out-Null
    }
    Copy-Item -LiteralPath $Source -Destination $Destination -Force
}

function Copy-FileOptional {
    param(
        [Parameter(Mandatory = $true)][string]$Source,
        [Parameter(Mandatory = $true)][string]$Destination
    )

    if (Test-Path -LiteralPath $Source) {
        Copy-File -Source $Source -Destination $Destination
    }
}

function Write-TextFile {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$Content
    )

    $destinationDir = Split-Path -Parent $Path
    if (-not [string]::IsNullOrWhiteSpace($destinationDir)) {
        New-Item -ItemType Directory -Path $destinationDir -Force | Out-Null
    }

    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($Path, $Content, $utf8NoBom)
}

# Guards against stale pre-rename artifacts: every packaged executable must
# import OrbBle.dll and must not still reference the legacy EgoLowBle.dll name.
# Parsing the PE import table is overkill here; the linker stores each import
# DLL name as plain ASCII inside the image, so a byte scan is sufficient.
function Assert-PeDllImports {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$RequiredDll,
        [Parameter(Mandatory = $true)][string[]]$ForbiddenDlls
    )

    Ensure-File -Path $Path
    $imageText = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($Path))
    foreach ($forbidden in $ForbiddenDlls) {
        if ($imageText.Contains($forbidden)) {
            throw "Stale artifact packaged at '$Path': it still references the legacy '$forbidden' instead of $RequiredDll. Rebuild the Windows build tree before packaging."
        }
    }
    if (-not $imageText.Contains($RequiredDll)) {
        throw "Artifact packaged at '$Path' does not import $RequiredDll; the build tree is out of date. Rebuild before packaging."
    }
}

# Guards against a renamed-but-stale build tree: the shipped DLL must export the
# public OrbBle_* symbols and must not still contain the legacy EgoLowBle_* ones.
function Assert-DllExports {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string[]]$RequiredExports,
        [Parameter(Mandatory = $true)][string[]]$ForbiddenExports
    )

    Ensure-File -Path $Path
    $imageText = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($Path))
    foreach ($symbol in $RequiredExports) {
        if (-not $imageText.Contains($symbol)) {
            throw "Artifact '$Path' does not export $symbol; the build tree is stale. Rebuild before packaging."
        }
    }
    foreach ($symbol in $ForbiddenExports) {
        if ($imageText.Contains($symbol)) {
            throw "Artifact '$Path' still contains the legacy symbol $symbol. Rebuild the Windows build tree before packaging."
        }
    }
}

# The packaged header must describe the packaged library. A header that still
# advertises the pre-rename API is worse than a missing one, because it compiles
# and then fails at link or run time.
function Assert-HeaderMatchesApi {
    param([Parameter(Mandatory = $true)][string]$Path)

    Ensure-File -Path $Path
    $headerText = Get-Content -LiteralPath $Path -Raw
    if ($headerText.Contains("EGOLOWBLE_") -or $headerText.Contains("EgoLowBle")) {
        throw "Header '$Path' still uses the legacy EgoLowBle naming. Copy include/OrbBle/orbble.h from the current source tree before packaging."
    }
    if (-not $headerText.Contains("ORBBLE_API") -or -not $headerText.Contains("OrbBle_Create")) {
        throw "Header '$Path' does not declare the current OrbBle C API. Copy include/OrbBle/orbble.h from the current source tree before packaging."
    }
}

# The AAR ships Kotlin plus two native libraries. A package built from an
# un-renamed tree still carries com/ego/egolowble and libEgoLowBle*.so, which
# loads on device but exposes the wrong API surface and JNI symbols.
function Assert-AarContents {
    param([Parameter(Mandatory = $true)][string]$Path)

    Ensure-File -Path $Path
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $Path).Path)
    try {
        $names = @($archive.Entries | ForEach-Object { $_.FullName })
        foreach ($required in @('classes.jar', 'jni/arm64-v8a/libOrbBle.so', 'jni/arm64-v8a/libOrbBleJni.so')) {
            if (-not ($names -contains $required)) {
                throw "AAR '$Path' is missing $required. Rebuild the AAR from the current source tree."
            }
        }
        $legacy = @($names | Where-Object { $_ -like '*EgoLowBle*' })
        if ($legacy.Count -gt 0) {
            throw "AAR '$Path' still contains legacy artifacts ($($legacy -join ', ')). Rebuild the AAR from the current source tree."
        }

        $classesEntry = $archive.GetEntry('classes.jar')
        $stream = $classesEntry.Open()
        try {
            $memory = New-Object System.IO.MemoryStream
            $stream.CopyTo($memory)
            $memory.Position = 0
            $jar = New-Object System.IO.Compression.ZipArchive($memory, [System.IO.Compression.ZipArchiveMode]::Read)
            try {
                $entries = @($jar.Entries | ForEach-Object { $_.FullName })
                if (-not ($entries -contains 'com/orb/orbble/OrbBleNative.class')) {
                    throw "AAR '$Path' classes.jar does not contain com/orb/orbble/OrbBleNative.class."
                }
                $legacyClasses = @($entries | Where-Object { $_ -like 'com/ego/*' })
                if ($legacyClasses.Count -gt 0) {
                    throw "AAR '$Path' classes.jar still contains legacy classes ($($legacyClasses -join ', '))."
                }
            } finally {
                $jar.Dispose()
            }
        } finally {
            $stream.Dispose()
        }
    } finally {
        $archive.Dispose()
    }
}

function Join-Lines {
    param(
        [Parameter(Mandatory = $true)]
        [AllowEmptyString()]
        [string[]]$Lines
    )
    return ($Lines -join "`r`n")
}

# The CMake option set routes runtime outputs into <build>/bin and libraries
# into <build>/lib; multi-config generators add the config as an extra folder.
# Flat build roots (older layouts) are accepted as a fallback.
function Get-BuildArtifact {
    param(
        [Parameter(Mandatory = $true)][string]$BuildPath,
        [Parameter(Mandatory = $true)][string[]]$RelativeCandidates
    )

    foreach ($relative in $RelativeCandidates) {
        $candidate = Join-Path $BuildPath $relative
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            return $candidate
        }
    }

    return $null
}

$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$releaseRootPath = Join-Path $projectRoot $ReleaseRoot

$windowsPackage = Join-Path $releaseRootPath "OrbBle-windows-x64-$Version"
$linuxPackage = Join-Path $releaseRootPath "OrbBle-linux-$LinuxArch-$Version"
$androidPackage = Join-Path $releaseRootPath "OrbBle-android-$Version"
$iosPackage = Join-Path $releaseRootPath "OrbBle-ios-$Version"
$macosPackage = Join-Path $releaseRootPath "OrbBle-macos-$(if ($MacosArch) { $MacosArch } else { "x64" })-$Version"

$headerFile = Join-Path $projectRoot "include\OrbBle\orbble.h"
$readmeFile = Join-Path $projectRoot "README.md"
$vendorRoot = Join-Path $projectRoot "src\vendor\orbble"
$vendorVersionFile = Join-Path $vendorRoot "VERSION"
$vendorVersion = "unknown"
if (Test-Path -LiteralPath $vendorVersionFile) {
    $vendorVersion = (Get-Content -LiteralPath $vendorVersionFile -Raw).Trim()
}

$windowsBuildPath = Join-Path $projectRoot $WindowsBuildDir

$linuxBuildPath = Join-Path $projectRoot $LinuxBuildDir

$iosDeviceBuildPath = Join-Path $projectRoot $IosDeviceBuildDir
$iosSimulatorBuildPath = Join-Path $projectRoot $IosSimulatorBuildDir
$macosBuildPath = Join-Path $projectRoot $MacosBuildDir

$androidAarFile = Join-Path $projectRoot $AndroidAarPath

$platformDocsRoot = Join-Path $projectRoot "docs\platform"
$windowsGuideFile = Join-Path $platformDocsRoot "windows\OrbBleWindows库开发指引.md"
$linuxGuideFile = Join-Path $platformDocsRoot "linux\OrbBleLinux开发指引.md"
$androidGuideFile = Join-Path $platformDocsRoot "android\OrbBle安卓蓝牙库开发指引.md"
$iosGuideFile = Join-Path $platformDocsRoot "ios\OrbBleiOS开发指引.md"
$macosGuideFile = Join-Path $platformDocsRoot "macos\OrbBleMacOS开发指引.md"
function Get-WindowsReleaseReadme {
    return (Join-Lines @(
        '# OrbBle Windows 发布包说明',
        '',
        '本发布包包含 `OrbBle` 的 Windows 预编译产物。',
        '',
        '内容如下：',
        '',
        '- bin/OrbBle.dll',
        '- lib/OrbBle.lib',
        '- bin/OrbBleDemo.exe',
        '- bin/OrbBleScanDemo.exe',
        '- bin/MultiDeviceWifiConfigDemo.exe',
        '- include/OrbBle/orbble.h',
        '- docs/README.md',
        '- docs/OrbBleWindows库开发指引.md',
        '- examples/OrbBleDemo.cpp',
        '- examples/OrbBleScanDemo.cpp',
        '- examples/MultiDeviceWifiConfigDemo.cpp',
        '',
        '随包 demo 支持扫描、连接、读取和写入等流程。',
        '扫描 demo 除了列出 BLE 设备外，在 Windows 上还会按类别展示经典蓝牙设备。',
        '',
        '快速开始：',
        '',
        '1. 将 `include/` 加入头文件搜索路径。',
        '2. 链接 `lib/OrbBle.lib`。',
        '3. 将 `bin/OrbBle.dll` 放到你的应用可执行文件旁边。'
    ))
}

function Get-WindowsRequiredArtifacts {
    return @(
        @{ Name = 'OrbBle.dll';      Candidates = @('bin\OrbBle.dll', 'bin\Release\OrbBle.dll') },
        @{ Name = 'OrbBle.lib';      Candidates = @('lib\OrbBle.lib', 'lib\Release\OrbBle.lib') },
        @{ Name = 'OrbBleDemo.exe';  Candidates = @('bin\OrbBleDemo.exe', 'bin\Release\OrbBleDemo.exe') },
        @{ Name = 'OrbBleScanDemo.exe'; Candidates = @('bin\OrbBleScanDemo.exe', 'bin\Release\OrbBleScanDemo.exe') },
        @{ Name = 'MultiDeviceWifiConfigDemo.exe'; Candidates = @('bin\MultiDeviceWifiConfigDemo.exe', 'bin\Release\MultiDeviceWifiConfigDemo.exe') }
    )
}

function Assert-WindowsBuildArtifacts {
    foreach ($artifact in (Get-WindowsRequiredArtifacts)) {
        $resolved = Get-BuildArtifact -BuildPath $windowsBuildPath -RelativeCandidates $artifact.Candidates
        if ($null -eq $resolved) {
            throw "Required file not found: $(Join-Path $windowsBuildPath $artifact.Candidates[0])"
        }
    }
}

function Get-LinuxReleaseReadme {
    param(
        [Parameter(Mandatory = $true)][string]$Version,
        [Parameter(Mandatory = $true)][string]$VendorVersion
    )

    return (Join-Lines @(
        '# OrbBle Linux 发布包说明',
        '',
        '本发布包包含 `OrbBle` 的 Linux 发布产物。',
        '',
        '内容如下：',
        '',
        '- lib/libOrbBle.so',
        '- include/OrbBle/orbble.h',
        '- docs/README.md',
        '- docs/LINUX_GUIDE.md',
        '- docs/OrbBleLinux开发指引.md',
        '- examples/OrbBleDemo.cpp',
        '- examples/OrbBleScanDemo.cpp',
        '- examples/MultiDeviceWifiConfigDemo.cpp',
        '- examples/build_linux.sh',
        '- examples/run_demo.sh',
        '- examples/run_scan_demo.sh',
        '- examples/run_multi_device_wifi_config_demo.sh',
        '',
        '可选内容：',
        '',
        '- bin/OrbBleDemo',
        '- bin/OrbBleScanDemo',
        '- bin/MultiDeviceWifiConfigDemo',
        '',
        '构建基线：',
        '',
        '- OrbBle __VERSION__',
        '- vendored OrbBle __VENDOR_VERSION__',
        '',
        '随包 demo 当前支持：',
        '',
        '- 按名称或地址扫描并连接设备',
        '- characteristic 枚举、读取与写入',
        '- 写入后轮询读取 / 延迟读取',
        '- 写入后等待 notification / indication',
        '- Wi-Fi 配网与 IP 请求',
        '- 基于扫描快照的多设备并行连接与配网',
        '',
        '只有在打包前已经构建过 demo 的情况下，才会携带 `bin/OrbBleDemo`。',
        '源码构建、发布打包和 demo 运行方法见 `docs/LINUX_GUIDE.md`。'
    )).Replace('__VERSION__', $Version).Replace('__VENDOR_VERSION__', $VendorVersion)
}

function Get-LinuxReleaseGuide {
    param(
        [Parameter(Mandatory = $true)][string]$Version,
        [Parameter(Mandatory = $true)][string]$LinuxArch,
        [Parameter(Mandatory = $true)][string]$VendorVersion
    )

    return (Join-Lines @(
        '# OrbBle Linux __VERSION__ 使用指引',
        '',
        '本文档对应发布包 `OrbBle-linux-__LINUX_ARCH__-__VERSION__`。',
        '本次 Linux 发布基于仓库当前 `OrbBle __VERSION__` 和 vendored `OrbBle __VENDOR_VERSION__` 生成。',
        '',
        '## 发布包内容',
        '',
        '- 共享库: `lib/libOrbBle.so`',
        '- C 接口头文件: `include/OrbBle/orbble.h`',
        '- 仓库说明: `docs/README.md`',
        '- Linux 发布说明: `docs/LINUX_GUIDE.md`',
        '- Linux 开发指引: `docs/OrbBleLinux开发指引.md`',
        '- demo 源码: `examples/OrbBleDemo.cpp`',
        '- 扫描 demo 源码: `examples/OrbBleScanDemo.cpp`',
        '- 多设备配网 demo 源码: `examples/MultiDeviceWifiConfigDemo.cpp`',
        '- demo 构建脚本: `examples/build_linux.sh`',
        '- demo 运行脚本: `examples/run_demo.sh`',
        '- 扫描 demo 运行脚本: `examples/run_scan_demo.sh`',
        '- 多设备配网 demo 运行脚本: `examples/run_multi_device_wifi_config_demo.sh`',
        '',
        '可选内容:',
        '',
        '- 预编译 demo: `bin/OrbBleDemo`',
        '- 预编译扫描 demo: `bin/OrbBleScanDemo`',
        '- 预编译多设备配网 demo: `bin/MultiDeviceWifiConfigDemo`',
        '',
        '说明:',
        '',
        '- 预编译 demo 只有在打包前已经完成 Linux demo 构建时才会带出',
        '- `examples/` 目录内的源码和脚本可直接在发布包内二次编译验证',
        '- 完整 C API、状态码和命令行参数说明见仓库根 `README.md` 与公开头文件',
        '',
        '## 当前 Linux 版能力',
        '',
        '库侧当前支持:',
        '',
        '- 扫描 BLE 设备',
        '- 按名称或地址连接',
        '- 枚举 characteristic 能力',
        '- `read` / `write-request` / `write-command`',
        '- 写后轮询读',
        '- 等待 notification / indication',
        '- Wi-Fi 配网 `OrbBle_ConfigureWifi()`',
        '- 请求设备 IP `OrbBle_RequestIp()`',
        '- 基于扫描快照的多设备并行连接与 Wi-Fi 配网 `OrbBle_ProvisionWifiBatch()`',
        '- 断开连接与错误查询',
        '',
        '随包 demo 当前支持:',
        '',
        '- `--scan`',
        '- `--read`',
        '- `--write-request`',
        '- `--write-command`',
        '- `--write-request-poll-read`',
        '- `--write-command-poll-read`',
        '- `--write-request-read`',
        '- `--write-command-read`',
        '- `--write-request-notify`',
        '- `--write-command-notify`',
        '- `--write-request-notify-late`',
        '- `--write-command-notify-late`',
        '- `--configure-wifi`',
        '- `--request-ip`',
        '',
        '## Linux 构建环境',
        '',
        '建议环境:',
        '',
        '- Ubuntu 20.04+ 或其他使用 BlueZ 的 Linux 发行版',
        '- CMake 3.21+',
        '- 支持 C++17 的 `g++`',
        '- `libdbus-1-dev`（libbluetooth-dev 可选）',
        '- 可用的系统 D-Bus / Bluetooth / BlueZ 服务',
        '',
        'APT 示例:',
        '',
        '```bash',
        'sudo apt update',
        'sudo apt install -y build-essential cmake libdbus-1-dev',
        '```',
        '',
        '## 从源码仓库构建',
        '',
        '推荐使用 CMake 预设:',
        '',
        '```bash',
        'cmake --preset linux',
        'cmake --build --preset linux',
        'ctest --preset linux',
        '```',
        '',
        '或使用构建脚本:',
        '',
        '```bash',
        './scripts/build_linux.sh build/linux Release',
        '```',
        '',
        '默认产物（构建目录内）:',
        '',
        '- `lib/libOrbBle.so`',
        '- `bin/OrbBleDemo`',
        '- `bin/OrbBleScanDemo`',
        '- `bin/MultiDeviceWifiConfigDemo`',
        '',
        '## Linux 发布打包',
        '',
        '仅生成发布目录:',
        '',
        '```bash',
        './scripts/package_release_linux.sh __VERSION__ build/linux __LINUX_ARCH__ release',
        '```',
        '',
        '仅生成 ZIP:',
        '',
        '```bash',
        './scripts/zip_release_linux.sh __VERSION__ __LINUX_ARCH__ release',
        '```',
        '',
        '一键完成目录和 ZIP:',
        '',
        '```bash',
        './scripts/make_release_linux.sh __VERSION__ build/linux __LINUX_ARCH__ release',
        '```',
        '',
        '默认输出:',
        '',
        '- `release/OrbBle-linux-__LINUX_ARCH__-__VERSION__/`',
        '- `release/OrbBle-linux-__LINUX_ARCH__-__VERSION__.zip`',
        '',
        '## 在发布包内验证 demo',
        '',
        '如果发布包中已带 `bin/OrbBleDemo`，可直接运行:',
        '',
        '```bash',
        'LD_LIBRARY_PATH="$(pwd)/lib:${LD_LIBRARY_PATH:-}" ./bin/OrbBleDemo --scan 3000',
        '```',
        '',
        '也可以直接使用发布包内源码重新编译 demo:',
        '',
        '```bash',
        'chmod +x examples/build_linux.sh examples/run_demo.sh',
        './examples/build_linux.sh',
        './examples/run_demo.sh --scan 3000',
        './examples/run_scan_demo.sh',
        './examples/run_multi_device_wifi_config_demo.sh MyWiFi MyPassword',
        '```',
        '',
        '命令示例:',
        '',
        '```bash',
        './examples/run_demo.sh --address AA:BB:CC:DD:EE:FF --read 0000fff0-0000-1000-8000-00805f9b34fb 0000fff1-0000-1000-8000-00805f9b34fb',
        './examples/run_demo.sh --address BE:EF:BE:EF:FC:84 --configure-wifi MyWiFi MyPassword 10000',
        './examples/run_demo.sh --address BE:EF:BE:EF:FC:84 --request-ip 10000',
        '```',
        '',
        '## 说明',
        '',
        '- demo 连接成功后会输出当前 MTU 和 characteristic 列表，便于确认服务 UUID / 特征 UUID',
        '- 如果扫描或连接失败，优先检查宿主机蓝牙状态、D-Bus / BlueZ 服务以及适配器权限'
    )).Replace('__VERSION__', $Version).Replace('__LINUX_ARCH__', $LinuxArch).Replace('__VENDOR_VERSION__', $VendorVersion)
}

function Get-AndroidReleaseReadme {
    param([Parameter(Mandatory = $true)][string]$Version)

    return (Join-Lines @(
        '# OrbBle Android 发布包说明',
        '',
        '本发布包包含 `OrbBle` 的 Android 发布产物。',
        '',
        '内容如下：',
        '',
        '- aar/OrbBle-__VERSION__.aar',
        '- include/OrbBle/orbble.h',
        '- docs/README.md',
        '- docs/ANDROID_GUIDE.md',
        '- docs/OrbBle安卓蓝牙库开发指引.md',
        '',
        '说明：',
        '',
        '- 打包后的 AAR 已包含 `OrbBleNative`、`OrbBleClient`、`OrbBlePermissions` 及配套回调和结果类',
        '- Kotlin / JNI API 支持扫描、连接、读取、写入、断开、Wi-Fi 配网和 IP 请求',
        '- Android 构建基线为 `compileSdk 36`、`minSdk 24`',
        '- 应用集成时应直接依赖打包后的 AAR'
    )).Replace('__VERSION__', $Version)
}

function Get-WindowsExampleBuildScript {
    return (Join-Lines @(
        '@echo off',
        'setlocal',
        '',
        'set SCRIPT_DIR=%~dp0',
        'set PACKAGE_ROOT=%SCRIPT_DIR%..',
        '',
        'if not exist "%PACKAGE_ROOT%\include\OrbBle\orbble.h" (',
        '  echo Missing header: %PACKAGE_ROOT%\include\OrbBle\orbble.h',
        '  exit /b 1',
        ')',
        '',
        'if not exist "%PACKAGE_ROOT%\lib\OrbBle.lib" (',
        '  echo Missing import library: %PACKAGE_ROOT%\lib\OrbBle.lib',
        '  exit /b 1',
        ')',
        '',
        'where cl >nul 2>nul',
        'if errorlevel 1 (',
        '  echo cl.exe was not found. Open a Visual Studio Developer Command Prompt first.',
        '  exit /b 1',
        ')',
        '',
        'if not exist "%SCRIPT_DIR%build" mkdir "%SCRIPT_DIR%build"',
        '',
        'cl /nologo /EHsc /std:c++17 /I"%PACKAGE_ROOT%\include" "%SCRIPT_DIR%OrbBleDemo.cpp" /link /OUT:"%SCRIPT_DIR%build\OrbBleDemo.exe" /LIBPATH:"%PACKAGE_ROOT%\lib" OrbBle.lib',
        'if errorlevel 1 exit /b 1',
        '',
        'copy /Y "%PACKAGE_ROOT%\bin\OrbBle.dll" "%SCRIPT_DIR%build\OrbBle.dll" >nul',
        'echo Demo build completed: %SCRIPT_DIR%build\OrbBleDemo.exe'
    ))
}

function Get-LinuxExampleBuildScript {
    return (Join-Lines @(
        '#!/usr/bin/env bash',
        'set -euo pipefail',
        '',
        'SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'PACKAGE_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"',
        'OUTPUT_DIR="${SCRIPT_DIR}/build"',
        '',
        'mkdir -p "${OUTPUT_DIR}"',
        '',
        'g++ "${SCRIPT_DIR}/OrbBleDemo.cpp" \\',
        '  -std=c++17 \\',
        '  -I"${PACKAGE_ROOT}/include" \\',
        '  -L"${PACKAGE_ROOT}/lib" \\',
        '  -Wl,-rpath,''$ORIGIN/../../lib'' \\',
        '  -lOrbBle \\',
        '  -o "${OUTPUT_DIR}/OrbBleDemo"',
        '',
        'g++ "${SCRIPT_DIR}/OrbBleScanDemo.cpp" \\',
        '  -std=c++17 \\',
        '  -I"${PACKAGE_ROOT}/include" \\',
        '  -L"${PACKAGE_ROOT}/lib" \\',
        '  -Wl,-rpath,''$ORIGIN/../../lib'' \\',
        '  -lOrbBle \\',
        '  -o "${OUTPUT_DIR}/OrbBleScanDemo"',
        '',
        'g++ "${SCRIPT_DIR}/MultiDeviceWifiConfigDemo.cpp" \\',
        '  -std=c++17 \\',
        '  -pthread \\',
        '  -I"${PACKAGE_ROOT}/include" \\',
        '  -L"${PACKAGE_ROOT}/lib" \\',
        '  -Wl,-rpath,''$ORIGIN/../../lib'' \\',
        '  -lOrbBle \\',
        '  -o "${OUTPUT_DIR}/MultiDeviceWifiConfigDemo"',
        '',
        'echo "Demo build completed: ${OUTPUT_DIR}/OrbBleDemo"',
        'echo "Scan demo build completed: ${OUTPUT_DIR}/OrbBleScanDemo"',
        'echo "Multi-device Wi-Fi configuration demo build completed: ${OUTPUT_DIR}/MultiDeviceWifiConfigDemo"'
    ))
}

function Get-LinuxExampleRunScript {
    return (Join-Lines @(
        '#!/usr/bin/env bash',
        'set -euo pipefail',
        '',
        'SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'export LD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${LD_LIBRARY_PATH:-}"',
        '"${SCRIPT_DIR}/build/OrbBleDemo" "$@"'
    ))
}

function Get-LinuxScanDemoRunScript {
    return (Join-Lines @(
        '#!/usr/bin/env bash',
        'set -euo pipefail',
        '',
        'SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'export LD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${LD_LIBRARY_PATH:-}"',
        '"${SCRIPT_DIR}/build/OrbBleScanDemo" "$@"'
    ))
}

function Get-LinuxMultiDeviceWifiConfigDemoRunScript {
    return (Join-Lines @(
        '#!/usr/bin/env bash',
        'set -euo pipefail',
        '',
        'SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'export LD_LIBRARY_PATH="${SCRIPT_DIR}/../lib:${LD_LIBRARY_PATH:-}"',
        '"${SCRIPT_DIR}/build/MultiDeviceWifiConfigDemo" "$@"'
    ))
}

function Package-WindowsRelease {
    Assert-WindowsBuildArtifacts
    New-CleanDirectory -Path $windowsPackage

    $windowsIncludeRoot = Join-Path $windowsPackage "include\OrbBle"
    $windowsDocsRoot = Join-Path $windowsPackage "docs"
    $windowsExamplesRoot = Join-Path $windowsPackage "examples"

    Copy-File -Source $headerFile -Destination (Join-Path $windowsIncludeRoot "orbble.h")
    Write-TextFile -Path (Join-Path $windowsDocsRoot "README.md") -Content (Get-WindowsReleaseReadme)
    Copy-File -Source $readmeFile -Destination (Join-Path $windowsDocsRoot "PROJECT_README.md")
    Copy-FileOptional -Source $windowsGuideFile -Destination (Join-Path $windowsDocsRoot "OrbBleWindows库开发指引.md")

    $windowsDll = Get-BuildArtifact -BuildPath $windowsBuildPath -RelativeCandidates @('bin\OrbBle.dll', 'bin\Release\OrbBle.dll')
    $windowsLib = Get-BuildArtifact -BuildPath $windowsBuildPath -RelativeCandidates @('lib\OrbBle.lib', 'lib\Release\OrbBle.lib')
    $windowsDemo = Get-BuildArtifact -BuildPath $windowsBuildPath -RelativeCandidates @('bin\OrbBleDemo.exe', 'bin\Release\OrbBleDemo.exe')
    $windowsScanDemo = Get-BuildArtifact -BuildPath $windowsBuildPath -RelativeCandidates @('bin\OrbBleScanDemo.exe', 'bin\Release\OrbBleScanDemo.exe')
    $windowsMultiDeviceWifiConfigDemo = Get-BuildArtifact -BuildPath $windowsBuildPath -RelativeCandidates @('bin\MultiDeviceWifiConfigDemo.exe', 'bin\Release\MultiDeviceWifiConfigDemo.exe')
    $windowsPdb = Get-BuildArtifact -BuildPath $windowsBuildPath -RelativeCandidates @('bin\OrbBle.pdb', 'bin\Release\OrbBle.pdb')

    Copy-File -Source $windowsDll -Destination (Join-Path $windowsPackage "bin\OrbBle.dll")
    Copy-File -Source $windowsLib -Destination (Join-Path $windowsPackage "lib\OrbBle.lib")
    Copy-File -Source $windowsDemo -Destination (Join-Path $windowsPackage "bin\OrbBleDemo.exe")
    Copy-File -Source $windowsScanDemo -Destination (Join-Path $windowsPackage "bin\OrbBleScanDemo.exe")
    Copy-File -Source $windowsMultiDeviceWifiConfigDemo -Destination (Join-Path $windowsPackage "bin\MultiDeviceWifiConfigDemo.exe")

    if ($null -ne $windowsPdb) {
        Copy-File -Source $windowsPdb -Destination (Join-Path $windowsPackage "symbols\OrbBle.pdb")
    }

    Copy-File -Source (Join-Path $projectRoot "examples\OrbBleDemo.cpp") -Destination (Join-Path $windowsExamplesRoot "OrbBleDemo.cpp")
    Copy-File -Source (Join-Path $projectRoot "examples\OrbBleScanDemo.cpp") -Destination (Join-Path $windowsExamplesRoot "OrbBleScanDemo.cpp")
    Copy-File -Source (Join-Path $projectRoot "examples\MultiDeviceWifiConfigDemo.cpp") -Destination (Join-Path $windowsExamplesRoot "MultiDeviceWifiConfigDemo.cpp")
    Write-TextFile -Path (Join-Path $windowsExamplesRoot "build_demo.bat") -Content (Get-WindowsExampleBuildScript)

    foreach ($windowsExecutableName in @('OrbBleDemo.exe', 'OrbBleScanDemo.exe', 'MultiDeviceWifiConfigDemo.exe')) {
        Assert-PeDllImports -Path (Join-Path $windowsPackage "bin\$windowsExecutableName") -RequiredDll 'OrbBle.dll' -ForbiddenDlls @('EgoLowBle.dll')
    }

    Assert-DllExports -Path (Join-Path $windowsPackage "bin\OrbBle.dll") `
        -RequiredExports @('OrbBle_Create', 'OrbBle_EnableDiagnostics', 'OrbBle_ScanDevices') `
        -ForbiddenExports @('EgoLowBle_Create', 'EgoLowBle_EnableDiagnostics')
    Assert-HeaderMatchesApi -Path (Join-Path $windowsPackage "include\OrbBle\orbble.h")

    Write-TextFile -Path (Join-Path $windowsPackage "meta\VERSION.txt") -Content $Version

    Write-Host "Windows release package created: $windowsPackage"
}

function Package-LinuxRelease {
    $linuxSharedLib = Get-BuildArtifact -BuildPath $linuxBuildPath -RelativeCandidates @('lib\libOrbBle.so', 'libOrbBle.so')
    if ($null -eq $linuxSharedLib) {
        throw "Required file not found: $(Join-Path $linuxBuildPath 'lib\libOrbBle.so')"
    }
    $linuxDemo = Get-BuildArtifact -BuildPath $linuxBuildPath -RelativeCandidates @('bin\OrbBleDemo', 'OrbBleDemo')
    $linuxScanDemo = Get-BuildArtifact -BuildPath $linuxBuildPath -RelativeCandidates @('bin\OrbBleScanDemo', 'OrbBleScanDemo')
    $linuxMultiDeviceWifiConfigDemo = Get-BuildArtifact -BuildPath $linuxBuildPath -RelativeCandidates @('bin\MultiDeviceWifiConfigDemo', 'MultiDeviceWifiConfigDemo')

    New-CleanDirectory -Path $linuxPackage

    $linuxIncludeRoot = Join-Path $linuxPackage "include\OrbBle"
    $linuxDocsRoot = Join-Path $linuxPackage "docs"
    $linuxExamplesRoot = Join-Path $linuxPackage "examples"

    Copy-File -Source $headerFile -Destination (Join-Path $linuxIncludeRoot "orbble.h")
    Write-TextFile -Path (Join-Path $linuxDocsRoot "README.md") -Content (Get-LinuxReleaseReadme -Version $Version -VendorVersion $vendorVersion)
    Copy-File -Source $readmeFile -Destination (Join-Path $linuxDocsRoot "PROJECT_README.md")
    Copy-FileOptional -Source $linuxGuideFile -Destination (Join-Path $linuxDocsRoot "OrbBleLinux开发指引.md")
    Copy-File -Source $linuxSharedLib -Destination (Join-Path $linuxPackage "lib\libOrbBle.so")

    if ($null -ne $linuxDemo) {
        Copy-File -Source $linuxDemo -Destination (Join-Path $linuxPackage "bin\OrbBleDemo")
    }
    if ($null -ne $linuxScanDemo) {
        Copy-File -Source $linuxScanDemo -Destination (Join-Path $linuxPackage "bin\OrbBleScanDemo")
    }
    if ($null -ne $linuxMultiDeviceWifiConfigDemo) {
        Copy-File -Source $linuxMultiDeviceWifiConfigDemo -Destination (Join-Path $linuxPackage "bin\MultiDeviceWifiConfigDemo")
    }

    Copy-File -Source (Join-Path $projectRoot "examples\OrbBleDemo.cpp") -Destination (Join-Path $linuxExamplesRoot "OrbBleDemo.cpp")
    Copy-File -Source (Join-Path $projectRoot "examples\OrbBleScanDemo.cpp") -Destination (Join-Path $linuxExamplesRoot "OrbBleScanDemo.cpp")
    Copy-File -Source (Join-Path $projectRoot "examples\MultiDeviceWifiConfigDemo.cpp") -Destination (Join-Path $linuxExamplesRoot "MultiDeviceWifiConfigDemo.cpp")
    Write-TextFile -Path (Join-Path $linuxExamplesRoot "build_linux.sh") -Content (Get-LinuxExampleBuildScript)
    Write-TextFile -Path (Join-Path $linuxExamplesRoot "run_demo.sh") -Content (Get-LinuxExampleRunScript)
    Write-TextFile -Path (Join-Path $linuxExamplesRoot "run_scan_demo.sh") -Content (Get-LinuxScanDemoRunScript)
    Write-TextFile -Path (Join-Path $linuxExamplesRoot "run_multi_device_wifi_config_demo.sh") -Content (Get-LinuxMultiDeviceWifiConfigDemoRunScript)

    Write-TextFile -Path (Join-Path $linuxDocsRoot 'LINUX_GUIDE.md') -Content (Get-LinuxReleaseGuide -Version $Version -LinuxArch $LinuxArch -VendorVersion $vendorVersion)

    Write-TextFile -Path (Join-Path $linuxPackage "meta\VERSION.txt") -Content $Version

    Write-Host "Linux release package created: $linuxPackage"
}

function Package-AndroidRelease {
    New-CleanDirectory -Path $androidPackage

    $androidDocsRoot = Join-Path $androidPackage "docs"
    $androidAarRoot = Join-Path $androidPackage "aar"
    $androidIncludeRoot = Join-Path $androidPackage "include\OrbBle"
    $androidMetadataRoot = Join-Path $androidPackage "meta"

    Write-TextFile -Path (Join-Path $androidDocsRoot "README.md") -Content (Get-AndroidReleaseReadme -Version $Version)
    Copy-File -Source $readmeFile -Destination (Join-Path $androidDocsRoot "PROJECT_README.md")
    Copy-FileOptional -Source $androidGuideFile -Destination (Join-Path $androidDocsRoot "OrbBle安卓蓝牙库开发指引.md")
    Copy-File -Source $androidAarFile -Destination (Join-Path $androidAarRoot "OrbBle-$Version.aar")
    Copy-File -Source $headerFile -Destination (Join-Path $androidIncludeRoot "orbble.h")

    Assert-AarContents -Path (Join-Path $androidAarRoot "OrbBle-$Version.aar")
    Assert-HeaderMatchesApi -Path (Join-Path $androidIncludeRoot "orbble.h")

    $androidGuide = Join-Lines @(
        '# OrbBle Android 发布指南',
        '',
        '本 Android 发布包包含：',
        '',
        '- 二进制库：aar/OrbBle-__VERSION__.aar',
        '- 对外头文件：include/OrbBle/orbble.h',
        '',
        '支持的 Android ABI：',
        '',
        '- arm64-v8a',
        '- armeabi-v7a',
        '',
        '## AAR 内容',
        '',
        'AAR 已经包含：',
        '',
        '- libOrbBle.so / libOrbBleJni.so（双 ABI）',
        '- com.orb.orbble.OrbBleNative',
        '- com.orb.orbble.OrbBleClient',
        '- com.orb.orbble.OrbBlePermissions',
        '- com.orb.orbble.OrbBleScanDevice',
        '- com.orb.orbble.OrbBleWifiConfigResponse',
        '- com.orb.orbble.OrbBleWifiScanResult',
        '- com.orb.orbble.OrbBleWifiScanResponse',
        '- com.orb.orbble.OrbBleIpResponse',
        '- com.orb.orbble.OrbBleBatchProvisionResponse',
        '- OrbBle 运行所需的 Android BLE 桥接类',
        '',
        '构建基线：',
        '',
        '- compileSdk 36',
        '- minSdk 24',
        '',
        'Kotlin / JNI 层当前支持：',
        '',
        '- 扫描设备',
        '- 按名称或地址连接',
        '- 获取 MTU',
        '- 读取特征值',
        '- 写入特征值',
        '- Wi-Fi 配网',
        '- 请求 IP',
        '- 基于扫描快照并发连接与多设备 Wi-Fi 配网',
        '- 断开连接',
        '',
        '## 推荐接入方式',
        '',
        '将 AAR 作为本地依赖加入 Android 应用：',
        '',
        '```kotlin',
        'dependencies {',
        '    implementation(files("libs/OrbBle-__VERSION__.aar"))',
        '}',
        '```',
        '',
        '## 从源码构建 AAR',
        '',
        '```powershell',
        './scripts/build_android.ps1 -BuildAar',
        '```',
        '',
        '默认输出：`build/android-aar/orbble/outputs/aar/orbble-release.aar`'
    )
    Write-TextFile -Path (Join-Path $androidDocsRoot 'ANDROID_GUIDE.md') -Content ($androidGuide.Replace('__VERSION__', $Version))

    Write-TextFile -Path (Join-Path $androidMetadataRoot 'VERSION.txt') -Content $Version

    Write-Host "Android release package created: $androidPackage"
}

function Package-IosRelease {
    if (-not (Test-Path -LiteralPath $iosDeviceBuildPath -PathType Container)) {
        throw "iOS device build directory not found: $iosDeviceBuildPath"
    }
    if (-not (Test-Path -LiteralPath $iosSimulatorBuildPath -PathType Container)) {
        throw "iOS simulator build directory not found: $iosSimulatorBuildPath"
    }

    New-CleanDirectory -Path $iosPackage

    $iosIncludeRoot = Join-Path $iosPackage "include\OrbBle"
    $iosDocsRoot = Join-Path $iosPackage "docs"
    $iosMetadataRoot = Join-Path $iosPackage "meta"

    New-Item -ItemType Directory -Path (Join-Path $iosPackage "xcframework") -Force | Out-Null
    New-Item -ItemType Directory -Path $iosIncludeRoot -Force | Out-Null

    Copy-File -Source $headerFile -Destination (Join-Path $iosIncludeRoot "orbble.h")
    $objcHeader = Join-Path $projectRoot "include\OrbBle\OrbBleObjC.h"
    if (Test-Path -LiteralPath $objcHeader) {
        Copy-File -Source $objcHeader -Destination (Join-Path $iosIncludeRoot "OrbBleObjC.h")
    }

    Copy-FileOptional -Source $iosGuideFile -Destination (Join-Path $iosDocsRoot "OrbBleiOS开发指引.md")
    Copy-FileOptional -Source $readmeFile -Destination (Join-Path $iosDocsRoot "PROJECT_README.md")
    $moduleMap = @"
module OrbBle {
  header "OrbBle/orbble.h"
  export *
  explicit module ObjC {
    requires objc
    header "OrbBle/OrbBleObjC.h"
    export *
  }
}
"@
    Write-TextFile -Path (Join-Path (Join-Path $iosPackage "include") "module.modulemap") -Content $moduleMap

    $iosGuide = @"
# OrbBle iOS Release Guide

Package contents:
- XCFramework: xcframework/OrbBle.xcframework
- C API header: include/OrbBle/orbble.h
- Objective-C header: include/OrbBle/OrbBleObjC.h
- module map: include/module.modulemap

Requirements:
- macOS with Xcode
- XCFramework supports iOS 13.0+

Integration:
1. Drag xcframework/OrbBle.xcframework into your Xcode project.
2. Link Foundation.framework and CoreBluetooth.framework.
3. Add NSBluetoothAlwaysUsageDescription to Info.plist.

Build entry: scripts/package_release_ios.sh (run on macOS).
"@
    Write-TextFile -Path (Join-Path $iosDocsRoot "IOS_GUIDE.md") -Content $iosGuide

    Write-TextFile -Path (Join-Path $iosMetadataRoot "VERSION.txt") -Content $Version

    Write-Host "iOS release package created: $iosPackage"
    Write-Host "Note: XCFramework must be built separately on macOS via scripts/package_release_ios.sh"
}

function Package-MacosRelease {
    if (-not (Test-Path -LiteralPath $macosBuildPath -PathType Container)) {
        throw "macOS build directory not found: $macosBuildPath"
    }

    $macosArchResolved = if ($MacosArch) { $MacosArch } else { "x64" }
    $macosPackageResolved = Join-Path $releaseRootPath "OrbBle-macos-$macosArchResolved-$Version"

    New-CleanDirectory -Path $macosPackageResolved

    $macosLibDir = Join-Path $macosPackageResolved "lib"
    $macosIncludeRoot = Join-Path $macosPackageResolved "include\OrbBle"
    $macosDocsRoot = Join-Path $macosPackageResolved "docs"
    $macosExamplesRoot = Join-Path $macosPackageResolved "examples"
    $macosMetadataRoot = Join-Path $macosPackageResolved "meta"

    New-Item -ItemType Directory -Path $macosLibDir -Force | Out-Null
    New-Item -ItemType Directory -Path $macosIncludeRoot -Force | Out-Null
    New-Item -ItemType Directory -Path $macosDocsRoot -Force | Out-Null
    New-Item -ItemType Directory -Path $macosExamplesRoot -Force | Out-Null

    $dylibPath = Get-BuildArtifact -BuildPath $macosBuildPath -RelativeCandidates @('lib\libOrbBle.dylib', 'libOrbBle.dylib')
    if ($null -eq $dylibPath) {
        throw "Required macOS build artifact was not generated: libOrbBle.dylib in $macosBuildPath"
    }
    Copy-File -Source $dylibPath -Destination (Join-Path $macosLibDir "libOrbBle.dylib")

    Copy-File -Source $headerFile -Destination (Join-Path $macosIncludeRoot "orbble.h")
    $objcHeader = Join-Path $projectRoot "include\OrbBle\OrbBleObjC.h"
    if (Test-Path -LiteralPath $objcHeader) {
        Copy-File -Source $objcHeader -Destination (Join-Path $macosIncludeRoot "OrbBleObjC.h")
    }

    Copy-FileOptional -Source $macosGuideFile -Destination (Join-Path $macosDocsRoot "OrbBleMacOS开发指引.md")
    Copy-FileOptional -Source $readmeFile -Destination (Join-Path $macosDocsRoot "PROJECT_README.md")

    foreach ($demo in @('OrbBleDemo.cpp', 'OrbBleScanDemo.cpp', 'MultiDeviceWifiConfigDemo.cpp')) {
        $demoSrc = Join-Path $projectRoot "examples\$demo"
        if (Test-Path -LiteralPath $demoSrc) {
            Copy-File -Source $demoSrc -Destination (Join-Path $macosExamplesRoot $demo)
        }
    }

    $macosAppBundle = $null
    foreach ($appCandidate in @('OrbBleMacOSDemo.app', 'Release\OrbBleMacOSDemo.app')) {
        $appPath = Join-Path $macosBuildPath $appCandidate
        if (Test-Path -LiteralPath $appPath -PathType Container) {
            $macosAppBundle = $appPath
            break
        }
    }
    if ($null -ne $macosAppBundle) {
        Copy-Item -LiteralPath $macosAppBundle -Destination $macosPackageResolved -Recurse -Force
    }

    Write-TextFile -Path (Join-Path $macosMetadataRoot "VERSION.txt") -Content $Version
    Write-TextFile -Path (Join-Path $macosMetadataRoot "ARCHITECTURE.txt") -Content $macosArchResolved

    Write-Host "macOS release package created: $macosPackageResolved"
}

function Invoke-PackageIfAvailable {
    param(
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][string]$RequiredPath,
        [Parameter(Mandatory = $true)][scriptblock]$Action
    )

    if (-not [string]::IsNullOrEmpty($RequiredPath) -and (Test-Path -LiteralPath $RequiredPath)) {
        & $Action
        return $true
    }

    Write-Host "Skipped $Name release package: required artifact not found: $RequiredPath"
    return $false
}

Ensure-File -Path $headerFile
Ensure-File -Path $readmeFile

switch ($Platform) {
    'all' {
        $packagedCount = 0
        if (Invoke-PackageIfAvailable -Name 'Windows' -RequiredPath (Get-BuildArtifact -BuildPath $windowsBuildPath -RelativeCandidates @('bin\OrbBle.dll', 'bin\Release\OrbBle.dll')) -Action ${function:Package-WindowsRelease}) {
            $packagedCount += 1
        }
        if (Invoke-PackageIfAvailable -Name 'Linux' -RequiredPath (Get-BuildArtifact -BuildPath $linuxBuildPath -RelativeCandidates @('lib\libOrbBle.so', 'libOrbBle.so')) -Action ${function:Package-LinuxRelease}) {
            $packagedCount += 1
        }
        if (Invoke-PackageIfAvailable -Name 'Android' -RequiredPath $androidAarFile -Action ${function:Package-AndroidRelease}) {
            $packagedCount += 1
        }
        if (Invoke-PackageIfAvailable -Name 'iOS' -RequiredPath (Join-Path $iosDeviceBuildPath 'libOrbBle-iphoneos.a') -Action ${function:Package-IosRelease}) {
            $packagedCount += 1
        }
        if (Invoke-PackageIfAvailable -Name 'macOS' -RequiredPath (Get-BuildArtifact -BuildPath $macosBuildPath -RelativeCandidates @('lib\libOrbBle.dylib', 'libOrbBle.dylib')) -Action ${function:Package-MacosRelease}) {
            $packagedCount += 1
        }

        if ($packagedCount -eq 0) {
            throw "No release package was created because no platform build artifacts were found."
        }
    }
    'windows' {
        Package-WindowsRelease
    }
    'linux' {
        Package-LinuxRelease
    }
    'android' {
        Package-AndroidRelease
    }
    'ios' {
        Package-IosRelease
    }
    'macos' {
        Package-MacosRelease
    }
}

# Checks that self-developed sources stay inside the C++11 language level.
#
# MSVC 2019 has no /std:c++11 switch, so the compiler silently accepts C++14
# constructs. This scan is the actual gate: it fails the build when a C++14/17
# feature appears in a file that belongs to a C++11 target.
#
# Usage: cxx11_compliance.ps1 -SourceRoot <repo> [-Standard 11]
param(
    [Parameter(Mandatory = $true)][string]$SourceRoot,
    [int]$Standard = 11
)

$ErrorActionPreference = "Stop"
$SourceRoot = [System.IO.Path]::GetFullPath($SourceRoot)

# Files owned by C++11 targets. Targets that must use C++17 are excluded on
# purpose (see $excludeDirs below).
$roots = @(
    "src/platform",
    "src/session",
    "src/protocol",
    "src/diagnostics",
    "src/platform/windows",
    "src/bindings/c",
    "checks/ArchitectureChecks.cpp",
    "checks/windows",
    "checks/linux",
    "checks/android",
    "checks/apple",
    "examples/OrbBleDemo.cpp",
    "examples/OrbBleScanDemo.cpp",
    "examples/MultiDeviceWifiConfigDemo.cpp"
)
$excludeDirs = @("src/session/compat/cpp17")

function Get-Files {
    $files = @()
    foreach ($root in $roots) {
        $path = Join-Path $SourceRoot $root
        if (Test-Path -LiteralPath $path -PathType Leaf) {
            $files += Get-Item -LiteralPath $path
            continue
        }
        if (-not (Test-Path -LiteralPath $path)) { continue }
        $files += Get-ChildItem -LiteralPath $path -Recurse -File -Include *.h, *.hpp, *.cpp, *.mm
    }
    $files | Where-Object {
        $relative = $_.FullName.Substring($SourceRoot.Length + 1) -replace '\\', '/'
        $skip = $false
        foreach ($dir in $excludeDirs) { if ($relative.StartsWith($dir + '/')) { $skip = $true } }
        -not $skip
    }
}

# Each rule is a C++14 or later feature that must not appear in C++11 code.
$rules11 = @(
    @{ Name = "nested namespace definition (orb::ble {)"; Pattern = 'namespace\s+\w+::\w+\s*\{' },
    @{ Name = "generic lambda (auto parameter)";          Pattern = '\[\s*\]\s*\(\s*auto\b' },
    @{ Name = "init capture ([x = ...])";                 Pattern = '\[\s*\w+\s*=\s*[^,\]]+[,\]]' },
    @{ Name = "std::optional";                            Pattern = 'std::optional|std::nullopt' },
    @{ Name = "std::make_unique";                         Pattern = 'std::make_unique' },
    @{ Name = "if constexpr";                             Pattern = 'if\s+constexpr' },
    @{ Name = "std::string_view";                         Pattern = 'std::string_view' },
    @{ Name = "std::shared_mutex / shared_timed_mutex";    Pattern = 'std::shared_mutex|std::shared_timed_mutex' },
    @{ Name = "std::filesystem";                          Pattern = 'std::filesystem' },
    @{ Name = "std::variant / std::any";                  Pattern = 'std::variant|std::any_cast' },
    @{ Name = "fold expression ((... op))";               Pattern = '\(\s*\.\.\.\s*[+\-*/&|]' },
    @{ Name = "structured binding (auto [a, b])";         Pattern = 'auto\s*\[[^\]]+\]\s*=' },
    @{ Name = "_v / _t variable template traits";         Pattern = 'std::is_\w+_v\b|std::enable_if_t\b|std::decay_t\b' },
    @{ Name = "std::chrono_literals";                     Pattern = 'using namespace std::chrono_literals' },
    # C++/WinRT headers require C++17; the Windows backend and the C API must use
    # WRL plus the raw ABI projections instead.
    @{ Name = "C++/WinRT include";                        Pattern = '#include\s*[<"]winrt/' },
    @{ Name = "leftover WinRT fallback";                  Pattern = 'TryWindows(Read|Write|Wait)' }
)

$violations = @()
foreach ($file in Get-Files) {
    $lines = Get-Content -LiteralPath $file.FullName
    for ($index = 0; $index -lt $lines.Count; $index++) {
        foreach ($rule in $rules11) {
            if ($lines[$index] -match $rule.Pattern) {
                $relative = $file.FullName.Substring($SourceRoot.Length + 1)
                $violations += "{0}:{1}: {2}: {3}" -f $relative, ($index + 1), $rule.Name, $lines[$index].Trim()
            }
        }
    }
}

if ($violations.Count -gt 0) {
    Write-Output "C++11 compliance check failed ($($violations.Count) violation(s)):"
    $violations | ForEach-Object { Write-Output "  $_" }
    exit 1
}

Write-Output "C++11 compliance check passed: self-developed sources use C++11 features only."
exit 0

$ErrorActionPreference = "Stop"

function Resolve-AndroidGradleExecutable {
    param(
        [string]$RequestedPath = "",
        [Parameter(Mandatory = $true)]
        [string]$ProjectRoot
    )

    $candidates = New-Object System.Collections.Generic.List[string]
    if (-not [string]::IsNullOrWhiteSpace($RequestedPath)) {
        $candidates.Add($RequestedPath)
    }

    if (-not [string]::IsNullOrWhiteSpace($env:ANDROID_GRADLE_HOME)) {
        $candidates.Add((Join-Path $env:ANDROID_GRADLE_HOME "bin\gradle.bat"))
    }
    $candidates.Add("D:\AndroidDev\gradle-8.9\bin\gradle.bat")

    $pathGradle = Get-Command gradle.bat -ErrorAction SilentlyContinue
    if ($null -ne $pathGradle) {
        $candidates.Add($pathGradle.Source)
    }

    $candidates.Add((Join-Path $ProjectRoot "android-aar\gradlew.bat"))

    foreach ($candidate in $candidates) {
        if ([string]::IsNullOrWhiteSpace($candidate)) {
            continue
        }
        $resolved = [System.IO.Path]::GetFullPath($candidate)
        if (Test-Path -LiteralPath $resolved) {
            Write-Host "Using Gradle executable: $resolved"
            return $resolved
        }
    }

    throw "Gradle 8.9 was not found. Install it at D:\AndroidDev\gradle-8.9 or set ANDROID_GRADLE_HOME / -Gradle."
}

function Assert-AndroidDirectoryWritable {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path,
        [Parameter(Mandatory = $true)]
        [string]$Label
    )

    New-Item -ItemType Directory -Path $Path -Force | Out-Null
    $probe = Join-Path $Path (".android-build-write-test-{0}-{1}.tmp" -f $PID, ([guid]::NewGuid().ToString("N")))
    try {
        [System.IO.File]::WriteAllText($probe, "android-build-write-test")
    } catch {
        throw "$Label is not writable: $Path. Build as the current user or choose a writable workspace. Details: $($_.Exception.Message)"
    } finally {
        Remove-Item -LiteralPath $probe -Force -ErrorAction SilentlyContinue
    }
}

function Get-AndroidGradleCacheMissingArtifacts {
    param(
        [Parameter(Mandatory = $true)]
        [string]$GradleUserHome,
        [Parameter(Mandatory = $true)]
        [string[]]$ArtifactDirectories
    )

    $missing = New-Object System.Collections.Generic.List[string]
    foreach ($relativePath in $ArtifactDirectories) {
        $path = Join-Path $GradleUserHome (Join-Path "caches\modules-2\files-2.1" $relativePath)
        if (-not (Test-Path -LiteralPath $path)) {
            $missing.Add($relativePath)
        }
    }
    return $missing
}

function Assert-AndroidGradleCache {
    param(
        [Parameter(Mandatory = $true)]
        [string]$GradleUserHome,
        [Parameter(Mandatory = $true)]
        [string[]]$ArtifactDirectories,
        [switch]$Offline
    )

    Assert-AndroidDirectoryWritable -Path $GradleUserHome -Label "Gradle cache"
    $missing = @(Get-AndroidGradleCacheMissingArtifacts -GradleUserHome $GradleUserHome -ArtifactDirectories $ArtifactDirectories)
    if ($missing.Count -eq 0) {
        Write-Host "Gradle cache preflight: required Android plugin artifacts are present."
        return
    }

    $message = "Gradle cache is missing: " + ($missing -join ", ")
    if ($Offline) {
        throw "$message Offline mode cannot resolve missing dependencies. Run once without -Offline to populate the current-user cache."
    }
    Write-Warning "$message Gradle will resolve them using the configured repositories."
}

function Resolve-AndroidAapt2Executable {
    param(
        [Parameter(Mandatory = $true)]
        [string]$AndroidSdkRoot
    )

    $buildToolsRoot = Join-Path $AndroidSdkRoot "build-tools"
    if (-not (Test-Path -LiteralPath $buildToolsRoot)) {
        return $null
    }

    $directories = Get-ChildItem -LiteralPath $buildToolsRoot -Directory | Sort-Object `
        @{ Expression = {
                try { [Version]$_.Name } catch { [Version]"0.0.0.0" }
            }
        } -Descending
    foreach ($directory in $directories) {
        $candidate = Join-Path $directory.FullName "aapt2.exe"
        if (Test-Path -LiteralPath $candidate) {
            return [System.IO.Path]::GetFullPath($candidate)
        }
    }
    return $null
}

function Get-NewestGradleDaemonLog {
    param(
        [Parameter(Mandatory = $true)]
        [string]$GradleUserHome,
        [int]$MaxAgeMinutes = 60
    )

    # Even --no-daemon builds run as a single-use daemon and write the full
    # build output (including the failure block and stack traces) to a daemon
    # log, so that file is the detailed record the console only summarizes.
    $daemonRoot = Join-Path $GradleUserHome "daemon"
    if (-not (Test-Path -LiteralPath $daemonRoot)) {
        return $null
    }

    $cutoff = (Get-Date).AddMinutes(-$MaxAgeMinutes)
    return @(Get-ChildItem -LiteralPath $daemonRoot -Recurse -Filter "daemon-*.out.log" -File -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -ge $cutoff } |
        Sort-Object LastWriteTime -Descending)[0]
}

function Get-AndroidGradleFailureSection {
    param(
        [Parameter(Mandatory = $true)]
        [string]$LogPath,
        [int]$TailLines = 60,
        [int]$MaxSectionLines = 400
    )

    $lines = Get-Content -LiteralPath $LogPath -Encoding UTF8 -ErrorAction SilentlyContinue
    if ($null -eq $lines -or $lines.Count -eq 0) {
        return @()
    }

    # Scan from the end so a reused daemon log reports its most recent build.
    $start = -1
    for ($i = $lines.Count - 1; $i -ge 0; $i--) {
        if ($lines[$i] -like "FAILURE: Build failed with an exception*") {
            $start = $i
            break
        }
    }
    if ($start -lt 0) {
        return @($lines | Select-Object -Last $TailLines)
    }

    $end = [Math]::Min($lines.Count - 1, $start + $MaxSectionLines)
    $section = New-Object System.Collections.Generic.List[string]
    for ($i = $start; $i -le $end; $i++) {
        $section.Add([string]$lines[$i])
        if ($lines[$i] -like "BUILD FAILED*") {
            break
        }
    }
    return $section
}

function Write-AndroidFailureReport {
    # Prints a detailed failure report to the console and saves it under
    # build/android-failure-logs so a failed Android step can be diagnosed or
    # shared without scrolling back through the console transcript.
    param(
        [Parameter(Mandatory = $true)]
        [string]$StepName,
        [Parameter(Mandatory = $true)]
        [string]$Detail,
        [string]$GradleUserHome = ""
    )

    $reportDir = Join-Path (Join-Path $PSScriptRoot "..") "build/android-failure-logs"
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $safeStep = [regex]::Replace($StepName, "[^A-Za-z0-9._-]+", "-").Trim("-")
    $reportPath = Join-Path $reportDir ("failure-{0}-{1}.log" -f $safeStep, $stamp)

    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add(("Time : {0}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss")))
    $lines.Add(("Step : {0}" -f $StepName))
    $lines.Add(("Error: {0}" -f $Detail))

    if (-not [string]::IsNullOrWhiteSpace($GradleUserHome)) {
        $daemonLog = Get-NewestGradleDaemonLog -GradleUserHome $GradleUserHome
        if ($null -ne $daemonLog) {
            try {
                $copiedPath = Join-Path $reportDir ("{0}-{1}" -f $stamp, $daemonLog.Name)
                New-Item -ItemType Directory -Path $reportDir -Force | Out-Null
                Copy-Item -LiteralPath $daemonLog.FullName -Destination $copiedPath -Force
                $lines.Add("")
                $lines.Add("Gradle daemon log (full copy): $copiedPath")
            } catch {
                $lines.Add("")
                $lines.Add(("Gradle daemon log (could not copy: {0}): {1}" -f $_.Exception.Message, $daemonLog.FullName))
            }
            $lines.Add("Gradle failure section:")
            $lines.AddRange([string[]](Get-AndroidGradleFailureSection -LogPath $daemonLog.FullName))
        } else {
            $lines.Add("Gradle daemon log: no daemon-*.out.log written in the last 60 minutes under " + (Join-Path $GradleUserHome "daemon"))
        }
    }

    $lines.Add("")
    $lines.Add("Full report: $reportPath")

    Write-Host ""
    Write-Host "==================== Android build failure report ===================="
    foreach ($line in $lines) {
        Write-Host $line
    }
    Write-Host "======================================================================="
    Write-Host ""

    try {
        New-Item -ItemType Directory -Path $reportDir -Force | Out-Null
        $utf8Bom = New-Object System.Text.UTF8Encoding($true)
        [System.IO.File]::WriteAllText($reportPath, (($lines -join "`r`n") + "`r`n"), $utf8Bom)
    } catch {
        Write-Warning ("Could not write the Android failure report file: " + $_.Exception.Message)
    }
}

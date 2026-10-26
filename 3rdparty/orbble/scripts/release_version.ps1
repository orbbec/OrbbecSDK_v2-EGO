function Get-ReleaseVersion {
    param(
        [string]$Version,
        [string]$VersionFile = (Join-Path (Resolve-Path (Join-Path $PSScriptRoot "..")).Path "VERSION")
    )

    if (-not [string]::IsNullOrWhiteSpace($Version)) {
        return $Version.Trim()
    }

    if (-not (Test-Path -LiteralPath $VersionFile)) {
        throw "Release version file not found: $VersionFile"
    }

    $resolvedVersion = (Get-Content -LiteralPath $VersionFile -Raw).Trim()
    if ([string]::IsNullOrWhiteSpace($resolvedVersion)) {
        throw "Release version file is empty: $VersionFile"
    }

    return $resolvedVersion
}

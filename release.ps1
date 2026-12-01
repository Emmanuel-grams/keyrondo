# Makes an installer: releases\Keyrondo-Setup-<version>.exe, and releases\latest.json with its SHA-256.
# Only local files; nothing is published by this. Both files belong on the GitHub release: the app looks for them there.
#
# Usage:  powershell -ExecutionPolicy Bypass -File release.ps1 -Version 1.0.0 -Notes "What changed"
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [string]$Notes = "",
    [string]$UpdateSource = "",   # bake another default update source into the app; standard: this repository
    [int]$Keep = 3,               # how many installers to keep in releases\
    [string]$Tools = "D:\EGBuildTools"
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "Version must look like 1.2.0" }

$cm = "$root\CMakeLists.txt"
$text = [IO.File]::ReadAllText($cm)
$new = [regex]::Replace($text, '(project\(Keyrondo VERSION )[\d.]+', "`${1}$Version")
if ($new -ne $text) { [IO.File]::WriteAllText($cm, $new, (New-Object Text.UTF8Encoding($false))) }

& powershell -ExecutionPolicy Bypass -File "$root\build.ps1" -Test -Tools $Tools $(if ($UpdateSource) { "-UpdateSource"; $UpdateSource })
if ($LASTEXITCODE -ne 0) { throw "build.ps1 failed" }

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 7\ISCC.exe", "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
          "${env:ProgramFiles(x86)}\Inno Setup 7\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
          "$env:ProgramFiles\Inno Setup 7\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup (ISCC.exe) not found" }
New-Item -ItemType Directory -Force "$root\releases" | Out-Null
& $iscc /Qp "/DAppVersion=$Version" "$root\installer\Keyrondo.iss"
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed" }
$setup = "$root\releases\Keyrondo-Setup-$Version.exe"
$manifest = [ordered]@{
    version   = $Version
    installer = "Keyrondo-Setup-$Version.exe"
    sha256    = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLower()
    size      = (Get-Item $setup).Length
    date      = (Get-Date -Format "yyyy-MM-dd")
    notes     = $Notes
}
[IO.File]::WriteAllText("$root\releases\latest.json", ($manifest | ConvertTo-Json), (New-Object Text.UTF8Encoding($false)))
Get-ChildItem "$root\releases" -Filter "Keyrondo-Setup-*.exe" |
    Where-Object { $_.Name -match '^Keyrondo-Setup-(\d+\.\d+\.\d+)\.exe$' } |
    Sort-Object { [version]($_.Name -replace '^Keyrondo-Setup-|\.exe$', '') } -Descending |
    Select-Object -Skip ([Math]::Max(1, $Keep)) |
    ForEach-Object { Remove-Item $_.FullName; Write-Host "  removed old installer $($_.Name)" }
Write-Host ("{0}  ({1:N1} MB)" -f $setup, ($manifest.size / 1MB))

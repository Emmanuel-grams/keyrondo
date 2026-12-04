# Builds dist\Keyrondo\Keyrondo.exe with everything it needs beside it.
# Usage:  powershell -ExecutionPolicy Bypass -File build.ps1            (add -Test to run the tests as well)
# To make an installer too, use release.ps1 instead.
param(
    [switch]$Test,
    [string]$UpdateSource = "",             # where the built app looks for updates; empty: as before
    [string]$Tools = "D:\EGBuildTools"      # Qt 6.10 (MinGW), CMake and Ninja, shared with Freepad
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$qt = Get-ChildItem "$Tools\Qt" -Directory -Filter "6.*" | Sort-Object { [version]$_.Name } | Select-Object -Last 1 -ExpandProperty FullName
$qt = "$qt\mingw_64"
$mingw = Get-ChildItem "$Tools\Qt\Tools" -Directory -Filter "mingw*_64" | Select-Object -Last 1 -ExpandProperty FullName
$cmake = "$Tools\py\Scripts\cmake.exe"
foreach ($p in "$qt\bin\qmake.exe", "$mingw\bin\g++.exe", $cmake, "$Tools\py\Scripts\ninja.exe") {
    if (-not (Test-Path $p)) { throw "$p is missing (pass -Tools <folder>)" }
}
$oldPath = $env:Path
try {
    $env:Path = "$mingw\bin;$qt\bin;$Tools\py\Scripts;$env:SystemRoot\System32;$env:SystemRoot"
    $extra = @()
    if ($UpdateSource) { $extra += "-DEG_UPDATE_SOURCE=$($UpdateSource -replace '\\','/')" }
    & $cmake -S $root -B "$root\build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$($qt -replace '\\','/')" @extra | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "CMake failed" }
    & $cmake --build "$root\build"
    if ($LASTEXITCODE -ne 0) { throw "the build failed" }
    if ($Test) {
        & "$root\build\egtests.exe" -silent -o "$root\build\tests.txt,txt"
        $code = $LASTEXITCODE
        Get-Content "$root\build\tests.txt" -Encoding utf8 | Select-String "^(FAIL|Totals)"
        if ($code -ne 0) { throw "$code tests failed" }
        & "$root\build\egshots.exe" "$root\build\shots" "$root\assets\examples.keyrondo"
        if ($LASTEXITCODE -ne 0) { throw "the UI checks failed" }
    }
    $out = "$root\dist\Keyrondo"
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    New-Item -ItemType Directory -Force "$out\assets" | Out-Null
    Copy-Item "$root\build\Keyrondo.exe" $out
    & "$qt\bin\windeployqt.exe" --release --no-translations --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler --compiler-runtime `
        --skip-plugin-types generic,networkinformation --dir $out "$out\Keyrondo.exe" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "windeployqt failed" }
    # only what is used: pictures (png, jpg, ico, gif) and Windows' own TLS
    Remove-Item "$out\imageformats\qsvg.dll", "$out\tls\qopensslbackend.dll", "$out\Qt6Svg.dll" -ErrorAction SilentlyContinue
    Copy-Item "$root\assets\*.ico", "$root\assets\keyrondo.png", "$root\assets\title-*.png", "$root\assets\examples.keyrondo", "$root\assets\library.json" "$out\assets"
    New-Item -ItemType Directory -Force "$out\assets\pads" | Out-Null
    Copy-Item "$root\assets\pads\*" "$out\assets\pads"
    Copy-Item "$root\README.md", "$root\LICENSE" $out
    Copy-Item "$root\assets\fonts\OFL.txt" $out  # the licence of EG Tessel, which is inside Keyrondo.exe
    New-Item -ItemType Directory -Force "$out\docs" | Out-Null
    Copy-Item "$root\docs\*" "$out\docs" -Exclude "film.*"  # the film is for the page on the internet
    $size = (Get-ChildItem -Recurse $out | Measure-Object Length -Sum).Sum / 1MB
    Write-Host ("Built {0}\Keyrondo.exe  ({1:N0} MB folder)" -f $out, $size)
} finally {
    $env:Path = $oldPath
}

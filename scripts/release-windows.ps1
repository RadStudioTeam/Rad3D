param(
    [string]$Version = "1.0.0",
    [switch]$SkipBuild,
    [switch]$SkipTests
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root "build\windows-x64"
$dist = Join-Path $root "dist"
$stage = Join-Path $dist "Rad3D-$Version-windows-x64"
$occt = Join-Path $root ".deps\occt\Library\bin"
$bin = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"

if (-not (Test-Path (Join-Path $bin "cmake.exe"))) {
    throw "CMake from Visual Studio 2022 Build Tools was not found at $bin"
}
if (-not (Test-Path $occt)) {
    throw "OCCT runtime directory not found: $occt. Run scripts\windows.ps1 first."
}
if (-not $SkipBuild) {
    & (Join-Path $bin "cmake.exe") --preset windows-x64
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }
    & (Join-Path $bin "cmake.exe") --build --preset windows-release
    if ($LASTEXITCODE -ne 0) { throw "Release build failed ($LASTEXITCODE)" }
}
if (-not $SkipTests) {
    & (Join-Path $bin "ctest.exe") --preset windows-release
    if ($LASTEXITCODE -ne 0) { throw "CTest failed ($LASTEXITCODE)" }
}

$exe = Join-Path $build "app\$Version\Release\Rad3D.exe"
$plugin = Join-Path $build "Release\rad3d_example_plugin.dll"
if (-not (Test-Path $exe)) { throw "Viewer executable not found: $exe" }
if (-not (Test-Path $plugin)) { throw "Example plugin not found: $plugin" }

if (Test-Path $stage) {
    $resolved = (Resolve-Path $stage).Path
    $distResolved = (Resolve-Path $dist).Path
    if (-not $resolved.StartsWith($distResolved, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to remove unexpected staging path: $resolved"
    }
    Remove-Item -Recurse -Force $resolved
}
New-Item -ItemType Directory -Force -Path $stage | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $stage "samples") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $stage "docs\reports") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $stage "plugins\example") | Out-Null

Copy-Item $exe (Join-Path $stage "Rad3D.exe")
Copy-Item $plugin (Join-Path $stage "rad3d_example_plugin.dll")
foreach ($dll in Get-ChildItem $occt -Filter "*.dll") {
    Copy-Item $dll.FullName (Join-Path $stage $dll.Name)
}
Copy-Item (Join-Path $root "README.md") $stage
foreach ($relative in @(
    "LICENSE",
    "DEVELOPMENT.md",
    "STATUS.md",
    "AGENTS.md",
    "docs/vision.md",
    "docs/01-product.md",
    "docs/02-architecture.md",
    "docs/04-development-plan.md",
    "docs/references/device-workspace.png",
    "docs/references/device-constraints.png",
    "docs/references/device-library.png",
    "docs/reports/ipad-general-modeling-a.md",
    "docs/reports/ipad-independent-readback.md",
    "docs/reports/ipad-independent-step.md",
    "docs/05-ipad-plan.md",
    "apps/android/README.md",
    "docs/reports/m4-shared-picking-interop.md",
    "docs/06-interaction-rules.md",
    "docs/07-mobile-delivery-plan.md"
)) {
    $destination = Join-Path $stage $relative
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destination) | Out-Null
    Copy-Item (Join-Path $root $relative) $destination
}
Copy-Item (Join-Path $root "CHANGELOG.md") $stage
Copy-Item (Join-Path $root "docs\brand") (Join-Path $stage "docs") -Recurse
Copy-Item (Join-Path $root "docs\i18n-glossary.md") (Join-Path $stage "docs")
Copy-Item (Join-Path $root "docs\releases\1.0.0.md") (Join-Path $stage "docs\releases-1.0.0.md")
foreach ($name in "s9-windows.md", "s8-windows.md", "s7-windows.md", "s9-prelim.md") {
    $source = Join-Path $root "docs\reports\$name"
    if (Test-Path $source) { Copy-Item $source (Join-Path $stage "docs\reports") }
}
Copy-Item (Join-Path $root "plugins\example\README.md") (Join-Path $stage "plugins\example")
Copy-Item (Join-Path $root "plugins\example\example_plugin.cpp") (Join-Path $stage "plugins\example")
$sample = Join-Path $build "test-3mf\sample.3mf"
if (Test-Path $sample) { Copy-Item $sample (Join-Path $stage "samples\example-bracket.3mf") }
$thumb = Join-Path $build "s3-sample-a.rad3d.thumb.bmp"
if (Test-Path $thumb) { Copy-Item $thumb (Join-Path $stage "samples\thumbnail-sample.bmp") }
$project = Join-Path $build "s3-sample-a.rad3d"
if (Test-Path $project) { Copy-Item $project (Join-Path $stage "samples\sample-mounting-plate.rad3d") }

$launcher = @"
@echo off
setlocal
set "PATH=%~dp0;%PATH%"
start "" "%~dp0Rad3D.exe"
"@
Set-Content -Path (Join-Path $stage "Rad3D.cmd") -Value $launcher -Encoding ASCII

$hashLines = Get-ChildItem $stage -File | Sort-Object Name | ForEach-Object {
    $hash = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $($_.Name)"
}
Set-Content -Path (Join-Path $stage "SHA256SUMS.txt") -Value $hashLines -Encoding ASCII

$zip = Join-Path $dist "Rad3D-$Version-windows-x64.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Push-Location $dist
try {
    & tar.exe -a -c -f $zip "Rad3D-$Version-windows-x64"
    if ($LASTEXITCODE -ne 0) { throw "Archive creation failed ($LASTEXITCODE)" }
} finally {
    Pop-Location
}
$zipHash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -Path "$zip.sha256" -Value "$zipHash  $(Split-Path -Leaf $zip)" -Encoding ASCII
Write-Output "Staged: $stage"
Write-Output "Archive: $zip"
Write-Output "SHA256: $zipHash"

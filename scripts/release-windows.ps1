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

Copy-Item $exe (Join-Path $stage "Rad3D.exe")
Copy-Item $plugin (Join-Path $stage "rad3d_example_plugin.dll")
foreach ($dll in Get-ChildItem $occt -Filter "*.dll") {
    Copy-Item $dll.FullName (Join-Path $stage $dll.Name)
}

$licenseFile = Join-Path $root "LICENSE"
if (-not (Test-Path $licenseFile)) { throw "License file not found: $licenseFile" }
Copy-Item $licenseFile (Join-Path $stage "LICENSE")
$licensesDir = Join-Path $root "licenses"
if (-not (Test-Path $licensesDir)) { throw "Third-party licenses directory not found: $licensesDir" }
Copy-Item $licensesDir (Join-Path $stage "licenses") -Recurse

$sample = Join-Path $build "test-3mf\sample.3mf"
$thumb = Join-Path $build "s3-sample-a.rad3d.thumb.bmp"
$project = Join-Path $build "s3-sample-a.rad3d"
$copiedSamples = @()
$sampleSources = @(
    @($sample, "samples\example-bracket.3mf", "samples/example-bracket.3mf"),
    @($thumb, "samples\thumbnail-sample.bmp", "samples/thumbnail-sample.bmp"),
    @($project, "samples\sample-mounting-plate.rad3d", "samples/sample-mounting-plate.rad3d")
)
foreach ($entry in $sampleSources) {
    if (Test-Path $entry[0]) {
        $destination = Join-Path $stage $entry[1]
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destination) | Out-Null
        Copy-Item $entry[0] $destination
        $copiedSamples += $entry[2]
    }
}

$launcher = @"
@echo off
setlocal
set "PATH=%~dp0;%PATH%"
start "" "%~dp0Rad3D.exe"
"@
Set-Content -Path (Join-Path $stage "Rad3D.cmd") -Value $launcher -Encoding ASCII

$readmeLines = @(
    "Rad3D $Version (Windows x64 portable development baseline)",
    "",
    "How to run:",
    "  Double-click Rad3D.cmd (or Rad3D.exe) in this folder. Required OCCT runtime DLLs",
    "  are placed next to the executable; no repository checkout is needed.",
    "",
    "Contents:",
    "  Rad3D.exe                    Main executable",
    "  rad3d_example_plugin.dll     Example plugin",
    "  *.dll                        OCCT runtime libraries (including TK*.dll)",
    "  Rad3D.cmd                    Launcher that prepends this folder to PATH",
    "  LICENSE                      Mozilla Public License 2.0 (Rad3D source license)",
    "  licenses/                    Third-party notices and license texts",
    "  SHA256SUMS.txt               SHA256 hashes of all packaged files (except itself)"
)
if ($copiedSamples.Count -gt 0) {
    $readmeLines += "  samples/                     Sample files included in this build:"
    foreach ($item in $copiedSamples) {
        $readmeLines += "    - $item"
    }
}
$readmeLines += @(
    "",
    "Third-party software and licenses:",
    "  This package uses Open CASCADE Technology (OCCT) 8.0.2 and other third-party",
    "  components. Read licenses/THIRD_PARTY_NOTICES.md for prominent notices, versions,",
    "  copyright holders, license terms, and source code download locations.",
    "  License texts are in licenses/OCCT-LGPL-2.1.txt, licenses/OCCT_LGPL_EXCEPTION.txt,",
    "  and licenses/rapidjson.txt.",
    "",
    "License compliance reminder:",
    "  Review licenses/THIRD_PARTY_NOTICES.md and confirm third-party redistribution",
    "  obligations before any public redistribution."
)
Set-Content -Path (Join-Path $stage "README.txt") -Value $readmeLines -Encoding ASCII

$linkPattern = [regex]'\]\(([^)\s]+)(?:\s+"[^"]*")?\)'
foreach ($md in Get-ChildItem $stage -Recurse -Filter "*.md" -File) {
    $content = Get-Content $md.FullName -Raw -Encoding UTF8
    foreach ($match in $linkPattern.Matches($content)) {
        $target = $match.Groups[1].Value
        if ($target.StartsWith("http://") -or $target.StartsWith("https://") -or $target.StartsWith("mailto:")) { continue }
        if ($target.StartsWith("#")) { continue }
        $hashIndex = $target.IndexOf("#")
        if ($hashIndex -ge 0) { $target = $target.Substring(0, $hashIndex) }
        if ([string]::IsNullOrWhiteSpace($target)) { continue }
        $relPath = $target.Replace("/", [IO.Path]::DirectorySeparatorChar)
        $candidate = Join-Path $md.DirectoryName $relPath
        if (-not (Test-Path $candidate)) {
            throw "Broken relative link in staged $($md.Name): $($match.Groups[1].Value)"
        }
    }
}

$hashFile = Join-Path $stage "SHA256SUMS.txt"
$stageFiles = Get-ChildItem $stage -Recurse -File | Where-Object { $_.FullName -ne $hashFile }
$sortedFiles = $stageFiles | Sort-Object { $_.FullName.Substring($stage.Length + 1).Replace("\", "/") }
$hashLines = foreach ($file in $sortedFiles) {
    $rel = $file.FullName.Substring($stage.Length + 1).Replace("\", "/")
    $hash = (Get-FileHash $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $rel"
}
Set-Content -Path $hashFile -Value $hashLines -Encoding ASCII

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

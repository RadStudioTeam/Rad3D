# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
param([switch]$Offline)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$deps = Join-Path $root '.deps'
$lock = Join-Path $PSScriptRoot 'occt-win-64.lock'
$prefix = Join-Path $deps 'occt'
$stamp = Join-Path $prefix '.rad3d-lock'
$hash = (Get-FileHash $lock).Hash
function Invoke-RadCommand {
    param($Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program exited with $LASTEXITCODE" }
}

Push-Location $root
try {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Visual Studio 2022 x64 C++ tools required' }
    $bin = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
    if (!(Test-Path "$bin\cmake.exe")) { $bin = Split-Path (Get-Command cmake.exe).Source }

    if (!(Test-Path $stamp) -or (Get-Content $stamp -Raw).Trim() -ne $hash) {
        if (Test-Path $prefix) { throw "Existing unmanaged or outdated environment. Move $prefix aside and retry." }
        New-Item -ItemType Directory -Force $deps | Out-Null
        $archive = Join-Path $deps 'mm.tar.bz2'
        $tool = Join-Path $deps 'Library\bin\micromamba.exe'
        if (!(Test-Path $archive)) {
            if ($Offline) { throw 'No cached micromamba archive' }
            Invoke-RadCommand curl.exe @('-fsSL','--retry','2','https://conda.anaconda.org/conda-forge/win-64/micromamba-2.10.0-0.tar.bz2','-o',$archive)
        }
        if ((Get-FileHash $archive).Hash -ne '6283f25f8142606d86e81a43c7103b5d4f1d5c2027e3f9d7326eff23b33930d8') {
            throw 'Unexpected micromamba checksum'
        }
        Invoke-RadCommand tar.exe @('-xf',$archive,'-C',$deps,'Library/bin/micromamba.exe')
        $options = @('create','--no-rc','-y','-r',"$deps\cache",'-p',$prefix,'-f',$lock)
        if ($Offline) { $options += '--offline' }
        $oldCache = $env:CONDA_PKGS_DIRS
        try {
            $env:CONDA_PKGS_DIRS = "$deps\cache\pkgs"
            Invoke-RadCommand $tool $options
        } finally {
            $env:CONDA_PKGS_DIRS = $oldCache
        }
        Set-Content $stamp $hash -Encoding ascii
    }

    Invoke-RadCommand "$bin\cmake.exe" @('--fresh','--preset','windows-x64')
    Invoke-RadCommand "$bin\cmake.exe" @('--build','--preset','windows-release','--clean-first')
    Invoke-RadCommand "$bin\ctest.exe" @('--preset','windows-release','-V')
} finally {
    Pop-Location
}

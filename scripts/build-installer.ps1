# This file is part of Likyu — https://github.com/pob31/likyu
#
# Copyright (C) 2026 Pierre-Olivier Boulant
#
# Likyu is free software: you can redistribute it and/or modify it under the
# terms of the GNU General Public License as published by the Free Software
# Foundation, either version 3 of the License, or (at your option) any later
# version. Likyu is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
# or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License
# (LICENSE, at the repository root) for more details.
#
# SPDX-License-Identifier: GPL-3.0-or-later

<#
    The Windows installer, from a clean checkout to installer\Output\ (devplan, Phase 7):
    configure the release-windows preset, build the plugins and lib/dsp's suite in
    Release, run the suite, check that the binaries import no DLL that neither Windows nor the
    installer brings, compile installer\likyu.iss with Inno Setup 6 around Visual Studio's own
    vc_redist.x64.exe, and write the installer's SHA-256 beside it. The same script runs in .github/workflows/release.yml.

      scripts\build-installer.ps1              everything
      scripts\build-installer.ps1 -SkipBuild   repackage the tree already built
      scripts\build-installer.ps1 -SkipTests   no suite (not for a release)

    Needs CMake (on PATH, or Visual Studio's own, found as CLAUDE.md describes) and Inno
    Setup 6 (`choco install innosetup`, or jrsoftware.org).

    Origin: WFS-DIY Plugin/Scripts/build-all.ps1 and the Windows job of
    .github/workflows/plugins-release.yml, on Likyu's presets.
#>

[CmdletBinding()]
param(
    [switch] $SkipBuild,
    [switch] $SkipTests
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo

function Invoke-Checked {
    param([string] $Exe, [string[]] $Arguments)
    Write-Host "==> $Exe $($Arguments -join ' ')"
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe failed with exit code $LASTEXITCODE" }
}

# The version: project(likyu VERSION x.y.z) in CMakeLists.txt, and nowhere else.
$match = Select-String -Path (Join-Path $repo 'CMakeLists.txt') -Pattern 'project\(likyu VERSION ([0-9]+\.[0-9]+\.[0-9]+)'
if (-not $match) { throw 'could not read project(likyu VERSION ...) from CMakeLists.txt' }
$version = $match.Matches[0].Groups[1].Value
Write-Host "==> Likyu $version"

# CMake: PATH first (CI), then the one Visual Studio installs (this machine, CLAUDE.md).
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
$ctest = (Get-Command ctest -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = if (Test-Path $vswhere) { & $vswhere -latest -property installationPath } else { $null }
    $bin = if ($vs) { Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin' } else { $null }
    if (-not $bin -or -not (Test-Path (Join-Path $bin 'cmake.exe'))) { throw 'cmake is neither on PATH nor in Visual Studio' }
    $cmake = Join-Path $bin 'cmake.exe'
    $ctest = Join-Path $bin 'ctest.exe'
}

if (-not $SkipBuild) {
    Invoke-Checked $cmake @('--preset', 'release-windows')
    Invoke-Checked $cmake @('--build', '--preset', 'release-windows-release', '--parallel',
        '--target', 'likyu_plugin_All', 'likyu_plugin_lv2_mono_All', 'likyu_dsp_tests', 'likyu_bench')
}

if (-not $SkipTests) {
    Invoke-Checked $ctest @('--preset', 'release-windows-release')
}

$iscc = (Get-Command iscc -ErrorAction SilentlyContinue).Source
if (-not $iscc) { $iscc = Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe' }
if (-not (Test-Path $iscc)) { throw 'ISCC.exe not found: install Inno Setup 6 (choco install innosetup)' }

$buildDir = Join-Path $repo 'build\release-windows\src\shims\juce'
foreach ($bundle in @('likyu_plugin_artefacts\Release\VST3\Likyu.vst3',
                      'likyu_plugin_artefacts\Release\LV2\Likyu.lv2',
                      'likyu_plugin_lv2_mono_artefacts\Release\LV2\Likyu-mono.lv2')) {
    if (-not (Test-Path (Join-Path $buildDir $bundle))) { throw "not built: $bundle" }
}

# The Visual C++ runtime of the toolset, and dumpbin, from the newest Visual Studio, which is
# the one CMake builds with.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -property installationPath
$redist = Get-ChildItem (Join-Path $vs 'VC\Redist\MSVC') -Directory |
    Where-Object { $_.Name -match '^\d+(\.\d+)+$' -and (Test-Path (Join-Path $_.FullName 'vc_redist.x64.exe')) } |
    Sort-Object { [version] $_.Name } | Select-Object -Last 1
if (-not $redist) { throw "no vc_redist.x64.exe under $vs\VC\Redist\MSVC" }
$vc = [version] $redist.Name
$vcRedist = Join-Path $redist.FullName 'vc_redist.x64.exe'
if ((Get-AuthenticodeSignature $vcRedist).SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') { throw "not signed by Microsoft: $vcRedist" }
Write-Host "==> Visual C++ runtime $vc"

# What the plugins import: Windows's own, by name, and the runtime the installer carries. This
# machine has everything, so a load here proves nothing about a clean one.
$fromWindows = @('advapi32', 'comctl32', 'comdlg32', 'd2d1', 'd3d11', 'dbghelp', 'dcomp', 'dwmapi', 'dwrite', 'dxgi',
                 'gdi32', 'imm32', 'kernel32', 'ole32', 'oleaut32', 'shell32', 'shlwapi', 'user32', 'version',
                 'wininet', 'winmm', 'ws2_32')
$fromRedist = @('msvcp140', 'vcruntime140', 'vcruntime140_1')
$dumpbin = Get-ChildItem (Join-Path $vs 'VC\Tools\MSVC') -Directory | Sort-Object { [version] $_.Name } |
    Select-Object -Last 1 | ForEach-Object { Join-Path $_.FullName 'bin\Hostx64\x64\dumpbin.exe' }
foreach ($binary in @('likyu_plugin_artefacts\Release\VST3\Likyu.vst3\Contents\x86_64-win\Likyu.vst3',
                      'likyu_plugin_artefacts\Release\LV2\Likyu.lv2\Likyu.dll',
                      'likyu_plugin_lv2_mono_artefacts\Release\LV2\Likyu-mono.lv2\Likyu-mono.dll')) {
    $imports = & $dumpbin /nologo /dependents (Join-Path $buildDir $binary) |
        ForEach-Object { if ($_ -match '^\s+(\S+)\.dll\s*$') { $Matches[1].ToLower() } }
    if ($LASTEXITCODE -ne 0 -or -not $imports) { throw "dumpbin said nothing of $binary" }
    $unknown = $imports | Where-Object { $_ -notlike 'api-ms-win-*' -and $_ -notin $fromWindows -and $_ -notin $fromRedist }
    if ($unknown) { throw "$binary imports $($unknown -join ', '), which neither Windows nor the installer brings" }
    Write-Host "    $(Split-Path -Leaf $binary): $($imports.Count) imports, all of Windows or the runtime"
}

Invoke-Checked $iscc @('/Q', "/DLikyuVersion=$version", "/DBuildDir=$buildDir", "/DVcRedist=$vcRedist",
    "/DVcMajor=$($vc.Major)", "/DVcMinor=$($vc.Minor)", "/DVcBuild=$($vc.Build)", (Join-Path $repo 'installer\likyu.iss'))

$exe = Join-Path $repo "installer\Output\Likyu-$version-Windows-x64-Setup.exe"
if (-not (Test-Path $exe)) { throw "ISCC produced no $exe" }
$hash = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
"$hash  $(Split-Path -Leaf $exe)" | Out-File -FilePath "$exe.sha256" -Encoding ascii -NoNewline
Write-Host "==> $exe"
Write-Host "    sha256 $hash"

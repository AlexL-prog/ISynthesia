[CmdletBinding()]
param(
    [switch]$ForceSfizz,
    [switch]$ForceSalamander,
    [switch]$SkipSfizz,
    [switch]$SkipSalamander
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ThirdPartySfizz = Join-Path $RepoRoot 'third_party\sfizz'
$SalamanderDir = Join-Path $RepoRoot 'assets\salamander'
$ManifestPath = Join-Path $RepoRoot 'src\app\ISynthesia.manifest'

function Write-Info([string]$Msg) {
    Write-Host "[fetch_deps] $Msg"
}

function Find-VsDevCmd {
    $candidates = @()
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $found = & $vswhere -products * -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        if ($found) {
            $candidates += (Join-Path $found 'VC\Auxiliary\Build\vcvars64.bat')
        }
    }
    $candidates += @(
        'C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
        'C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat',
        'C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
        'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
    )
    foreach ($c in $candidates) {
        if ($c -and (Test-Path $c)) {
            return $c
        }
    }
    throw "Could not locate vcvars64.bat"
}

function Download-Resumable {
    param(
        [Parameter(Mandatory = $true)][string]$Url,
        [Parameter(Mandatory = $true)][string]$DestPath
    )
    $destDir = Split-Path -Parent $DestPath
    if (-not (Test-Path $destDir)) {
        New-Item -ItemType Directory -Path $destDir -Force | Out-Null
    }
    if (Test-Path $DestPath) {
        Write-Info "Using existing archive: $DestPath"
        return
    }

    $partPath = "$DestPath.part"
    Write-Info "Downloading $Url -> $DestPath"
    $args = @('-L', '--retry', '5', '--retry-delay', '3', '--fail', '-o', $partPath)
    if (Test-Path $partPath) {
        $args += @('-C', '-')
    }
    $args += $Url

    & curl.exe @args
    if ($LASTEXITCODE -ne 0) {
        if (Test-Path $partPath) {
            Write-Info "Resumed curl exited with $LASTEXITCODE; retrying clean download..."
            Remove-Item -Force $partPath
            & curl.exe -L --retry 5 --retry-delay 3 --fail -o $partPath $Url
            if ($LASTEXITCODE -ne 0) {
                throw "Download failed for $Url (curl exit $LASTEXITCODE)"
            }
        } else {
            throw "Download failed for $Url (curl exit $LASTEXITCODE)"
        }
    }
    Move-Item -Force $partPath $DestPath
}

function Test-SfizzMsvcLink {
    param(
        [Parameter(Mandatory = $true)][string]$IncludeDir,
        [Parameter(Mandatory = $true)][string]$LibPath,
        [Parameter(Mandatory = $true)][string]$BinDir
    )
    $header = Join-Path $IncludeDir 'sfizz.h'
    if (-not (Test-Path $header) -or -not (Test-Path $LibPath) -or -not (Test-Path (Join-Path $BinDir 'sfizz.dll'))) {
        return $false
    }

    $vcvars = Find-VsDevCmd
    $probeDir = Join-Path $env:TEMP ("sfizz_link_probe_" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Path $probeDir -Force | Out-Null
    try {
        $srcFile = Join-Path $probeDir 'probe.cpp'
        $exeFile = Join-Path $probeDir 'probe.exe'
        $objFile = Join-Path $probeDir 'probe.obj'
        @'
#include "sfizz.h"
int main() {
    sfizz_synth_t* s = sfizz_create_synth();
    if (s) sfizz_free(s);
    return 0;
}
'@ | Set-Content -Path $srcFile -Encoding UTF8

        $cmd = "call `"$vcvars`" >nul && cl.exe /nologo /std:c++17 /utf-8 /I`"$IncludeDir`" `"$srcFile`" /Fo:`"$objFile`" /Fe:`"$exeFile`" /link `"$LibPath`""
        $out = cmd.exe /c $cmd 2>&1
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path $exeFile)) {
            Write-Info "MSVC link check failed: $($out -join ' ')"
            return $false
        }
        Get-ChildItem -Path $BinDir -Filter '*.dll' | ForEach-Object {
            Copy-Item -Force $_.FullName $probeDir
        }
        & $exeFile
        if ($LASTEXITCODE -ne 0) {
            Write-Info "MSVC probe execution failed with exit $LASTEXITCODE"
            return $false
        }
        return $true
    } finally {
        Remove-Item -Recurse -Force $probeDir -ErrorAction SilentlyContinue
    }
}

function Install-SfizzFromSource {
    Write-Info "Building sfizz 1.2.3 from source in ASCII temp directory..."
    $vcvars = Find-VsDevCmd
    $buildRoot = Join-Path $env:TEMP 'sfizz_build'
    $srcDir = Join-Path $buildRoot 'src'
    $cmakeBuildDir = Join-Path $buildRoot 'build'
    $installDir = Join-Path $buildRoot 'install'

    if (-not (Test-Path (Join-Path $srcDir 'CMakeLists.txt'))) {
        if (Test-Path $srcDir) {
            Remove-Item -Recurse -Force $srcDir
        }
        New-Item -ItemType Directory -Path $buildRoot -Force | Out-Null
        Write-Info "Cloning sfztools/sfizz tag 1.2.3..."
        & git.exe clone --branch 1.2.3 --depth 1 --recurse-submodules --shallow-submodules https://github.com/sfztools/sfizz.git $srcDir
        if ($LASTEXITCODE -ne 0) {
            throw "git clone sfizz failed with exit $LASTEXITCODE"
        }
    } else {
        Write-Info "Reusing existing sfizz source checkout at $srcDir"
        & git.exe -C $srcDir submodule update --init --recursive
        if ($LASTEXITCODE -ne 0) {
            throw "git submodule update failed with exit $LASTEXITCODE"
        }
    }

    if (Test-Path $cmakeBuildDir) { Remove-Item -Recurse -Force $cmakeBuildDir }
    if (Test-Path $installDir) { Remove-Item -Recurse -Force $installDir }

    $cmakeExe = 'C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    $ninjaExe = 'C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    $cmakeArg = if (Test-Path $cmakeExe) { "`"$cmakeExe`"" } else { 'cmake' }
    $ninjaOpt = if (Test-Path $ninjaExe) { "-DCMAKE_MAKE_PROGRAM=`"$ninjaExe`"" } else { '' }

    $cfgCmd = "call `"$vcvars`" >nul && $cmakeArg -S `"$srcDir`" -B `"$cmakeBuildDir`" -G Ninja $ninjaOpt -DCMAKE_BUILD_TYPE=Release -DSFIZZ_SHARED=ON -DSFIZZ_JACK=OFF -DSFIZZ_RENDER=OFF -DSFIZZ_TESTS=OFF -DSFIZZ_DEMOS=OFF -DSFIZZ_BENCHMARKS=OFF -DSFIZZ_USE_SNDFILE=OFF -DCMAKE_INSTALL_PREFIX=`"$installDir`""
    Write-Info "Configuring sfizz with CMake + Ninja..."
    cmd.exe /c $cfgCmd
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed with exit $LASTEXITCODE"
    }

    $bldCmd = "call `"$vcvars`" >nul && $cmakeArg --build `"$cmakeBuildDir`" --config Release"
    Write-Info "Compiling sfizz..."
    cmd.exe /c $bldCmd
    if ($LASTEXITCODE -ne 0) {
        throw "CMake build failed with exit $LASTEXITCODE"
    }

    $instCmd = "call `"$vcvars`" >nul && $cmakeArg --install `"$cmakeBuildDir`" --config Release"
    Write-Info "Installing sfizz to staging..."
    cmd.exe /c $instCmd
    if ($LASTEXITCODE -ne 0) {
        throw "CMake install failed with exit $LASTEXITCODE"
    }

    $incOut = Join-Path $ThirdPartySfizz 'include'
    $libOut = Join-Path $ThirdPartySfizz 'lib'
    $binOut = Join-Path $ThirdPartySfizz 'bin'
    New-Item -ItemType Directory -Path $incOut, $libOut, $binOut -Force | Out-Null

    $hdr = Get-ChildItem -Path $installDir, $srcDir -Recurse -Filter 'sfizz.h' | Select-Object -First 1
    if (-not $hdr) { throw "Built sfizz.h not found" }
    Copy-Item -Force $hdr.FullName (Join-Path $incOut 'sfizz.h')
    $msgHdr = Get-ChildItem -Path $installDir, $srcDir -Recurse -Filter 'sfizz_message.h' | Select-Object -First 1
    if (-not $msgHdr) { throw "Built sfizz_message.h not found" }
    Copy-Item -Force $msgHdr.FullName (Join-Path $incOut 'sfizz_message.h')
    $hpp = Get-ChildItem -Path $installDir, $srcDir -Recurse -Filter 'sfizz.hpp' | Select-Object -First 1
    if ($hpp) {
        Copy-Item -Force $hpp.FullName (Join-Path $incOut 'sfizz.hpp')
    }

    $lib = Get-ChildItem -Path $installDir, $cmakeBuildDir -Recurse -Filter 'sfizz.lib' | Select-Object -First 1
    if (-not $lib) { throw "Built sfizz.lib not found" }
    Copy-Item -Force $lib.FullName (Join-Path $libOut 'sfizz.lib')

    $dlls = Get-ChildItem -Path $installDir, $cmakeBuildDir -Recurse -Filter '*.dll' | Where-Object { $_.Name -notmatch 'vcruntime|msvcp|concrt|ucrtbase' }
    if (-not ($dlls | Where-Object { $_.Name -ieq 'sfizz.dll' })) {
        throw "Built sfizz.dll not found"
    }
    foreach ($d in $dlls) {
        Copy-Item -Force $d.FullName (Join-Path $binOut $d.Name)
    }
}

function Ensure-Sfizz {
    $incOut = Join-Path $ThirdPartySfizz 'include'
    $libOut = Join-Path $ThirdPartySfizz 'lib'
    $binOut = Join-Path $ThirdPartySfizz 'bin'

    if (-not $ForceSfizz) {
        if (Test-SfizzMsvcLink -IncludeDir $incOut -LibPath (Join-Path $libOut 'sfizz.lib') -BinDir $binOut) {
            Write-Info "third_party/sfizz already present and verified with MSVC x64."
            return
        }
    }

    New-Item -ItemType Directory -Path $incOut, $libOut, $binOut -Force | Out-Null
    $fetchRoot = Join-Path $env:TEMP 'sfizz_fetch'
    $zipPath = Join-Path $fetchRoot 'sfizz-1.2.3-win64.zip'
    $extractDir = Join-Path $fetchRoot 'extracted'

    $prebuiltWorked = $false
    try {
        Download-Resumable -Url 'https://github.com/sfztools/sfizz/releases/download/1.2.3/sfizz-1.2.3-win64.zip' -DestPath $zipPath
        if (Test-Path $extractDir) { Remove-Item -Recurse -Force $extractDir }
        New-Item -ItemType Directory -Path $extractDir -Force | Out-Null
        Expand-Archive -Path $zipPath -DestinationPath $extractDir -Force

        $dll = Get-ChildItem -Path $extractDir -Recurse -Filter 'sfizz.dll' | Select-Object -First 1
        $lib = Get-ChildItem -Path $extractDir -Recurse -Filter 'sfizz.lib' | Select-Object -First 1
        $hdr = Get-ChildItem -Path $extractDir -Recurse -Filter 'sfizz.h' | Select-Object -First 1
        $msgHdr = Get-ChildItem -Path $extractDir -Recurse -Filter 'sfizz_message.h' | Select-Object -First 1
        $hpp = Get-ChildItem -Path $extractDir -Recurse -Filter 'sfizz.hpp' | Select-Object -First 1

        if ($dll -and $lib) {
            if (-not $hdr) {
                $hdrDest = Join-Path $incOut 'sfizz.h'
                Download-Resumable -Url 'https://raw.githubusercontent.com/sfztools/sfizz/1.2.3/src/sfizz.h' -DestPath $hdrDest
            } else {
                Copy-Item -Force $hdr.FullName (Join-Path $incOut 'sfizz.h')
            }
            if (-not $msgHdr) {
                $msgDest = Join-Path $incOut 'sfizz_message.h'
                Download-Resumable -Url 'https://raw.githubusercontent.com/sfztools/sfizz/1.2.3/src/sfizz_message.h' -DestPath $msgDest
            } else {
                Copy-Item -Force $msgHdr.FullName (Join-Path $incOut 'sfizz_message.h')
            }
            if (-not $hpp) {
                $hppDest = Join-Path $incOut 'sfizz.hpp'
                Download-Resumable -Url 'https://raw.githubusercontent.com/sfztools/sfizz/1.2.3/src/sfizz.hpp' -DestPath $hppDest
            } else {
                Copy-Item -Force $hpp.FullName (Join-Path $incOut 'sfizz.hpp')
            }
            Copy-Item -Force $lib.FullName (Join-Path $libOut 'sfizz.lib')
            Get-ChildItem -Path $dll.DirectoryName -Filter '*.dll' | ForEach-Object {
                Copy-Item -Force $_.FullName (Join-Path $binOut $_.Name)
            }
            if (Test-SfizzMsvcLink -IncludeDir $incOut -LibPath (Join-Path $libOut 'sfizz.lib') -BinDir $binOut) {
                Write-Info "Installed prebuilt sfizz 1.2.3 from release archive and verified MSVC x64 link."
                $prebuiltWorked = $true
            } else {
                Write-Info "Prebuilt sfizz.lib is not compatible with MSVC x64; falling back to source build."
            }
        } else {
            Write-Info "Prebuilt archive lacks sfizz.lib ($($lib -ne $null)) or sfizz.dll ($($dll -ne $null)); falling back to source build."
        }
    } catch {
        Write-Info "Prebuilt sfizz acquisition/verification failed ($($_.Exception.Message)); falling back to source build."
    }

    if (-not $prebuiltWorked) {
        Install-SfizzFromSource
        if (-not (Test-SfizzMsvcLink -IncludeDir $incOut -LibPath (Join-Path $libOut 'sfizz.lib') -BinDir $binOut)) {
            throw "sfizz built from source failed MSVC x64 verification"
        }
        Write-Info "Built and verified sfizz 1.2.3 from source for MSVC x64."
    }
}

function Get-SfzReferencedSamples {
    param(
        [Parameter(Mandatory = $true)][string]$SfzPath
    )
    $sfzDir = Split-Path -Parent $SfzPath
    $lines = Get-Content -Path $SfzPath -Encoding UTF8
    $defaultPath = ''
    $samples = New-Object System.Collections.Generic.List[string]
    $visited = @{}

    function Parse-Lines([string[]]$FileLines, [string]$BaseDir) {
        foreach ($rawLine in $FileLines) {
            $line = ($rawLine -replace '//.*$', '').Trim()
            if (-not $line) { continue }

            if ($line -match '^\s*#include\s+"([^"]+)"') {
                $incRel = $Matches[1].Replace('/', '\')
                $incFull = [System.IO.Path]::GetFullPath((Join-Path $BaseDir $incRel))
                if ((Test-Path $incFull) -and (-not $visited.ContainsKey($incFull))) {
                    $visited[$incFull] = $true
                    Parse-Lines (Get-Content -Path $incFull -Encoding UTF8) (Split-Path -Parent $incFull)
                }
                continue
            }

            if ($line -match '(?:^|\s|>)default_path=([^\r\n]+)') {
                $dp = $Matches[1].Trim()
                if ($dp -match '^(.+?)\s*<') {
                    $dp = $Matches[1].Trim()
                }
                if ($dp -match '^(.+?)\s+[a-zA-Z0-9_#]+\s*=') {
                    $dp = $Matches[1].Trim()
                }
                $script:currentDefaultPath = $dp
            }

            if ($line -match '(?:^|\s|>)sample=([^\r\n]+)') {
                $sp = $Matches[1].Trim()
                if ($sp -match '^(.+?)\s*<') {
                    $sp = $Matches[1].Trim()
                }
                if ($sp -match '^(.+?)\s+[a-zA-Z0-9_#]+\s*=') {
                    $sp = $Matches[1].Trim()
                }
                if ($sp -and ($sp -notmatch '^\*')) {
                    $rel = if ($script:currentDefaultPath) {
                        Join-Path ($script:currentDefaultPath.Replace('/', '\')) ($sp.Replace('/', '\'))
                    } else {
                        $sp.Replace('/', '\')
                    }
                    $samples.Add($rel)
                }
            }
        }
    }

    $script:currentDefaultPath = ''
    $visited[$SfzPath] = $true
    Parse-Lines $lines $sfzDir

    return @{
        SfzPath = $SfzPath
        Samples = ($samples | Select-Object -Unique)
    }
}

function Verify-SalamanderDir {
    param(
        [Parameter(Mandatory = $true)][string]$DirPath
    )
    if (-not (Test-Path $DirPath)) {
        return $null
    }

    $sfzFiles = @(Get-ChildItem -Path $DirPath -Filter '*.sfz' -File | Sort-Object Name)
    if ($sfzFiles.Count -eq 0) {
        $sfzFiles = @(Get-ChildItem -Path $DirPath -Filter '*.sfz' -Recurse -File | Sort-Object FullName)
    }
    if ($sfzFiles.Count -eq 0) {
        return $null
    }

    $primary = $sfzFiles | Where-Object { $_.Name -ieq 'SalamanderGrandPianoV3.sfz' } | Select-Object -First 1
    if (-not $primary) {
        $primary = $sfzFiles | Where-Object { $_.Name -notmatch 'Retuned' } | Select-Object -First 1
    }
    if (-not $primary) {
        $primary = $sfzFiles | Select-Object -First 1
    }

    $parsed = Get-SfzReferencedSamples -SfzPath $primary.FullName
    $sampleList = @($parsed.Samples)
    if ($sampleList.Count -eq 0) {
        throw "No sample= directives found in $($primary.FullName)"
    }

    $sfzParent = Split-Path -Parent $primary.FullName
    $missing = New-Object System.Collections.Generic.List[string]
    foreach ($rel in $sampleList) {
        $full = Join-Path $sfzParent $rel
        if (-not (Test-Path -LiteralPath $full)) {
            $missing.Add($rel)
        }
    }

    if ($missing.Count -gt 0) {
        throw "Missing $($missing.Count) of $($sampleList.Count) samples referenced by $($primary.Name). First missing: $($missing[0])"
    }

    $allUniqueWavs = @(Get-ChildItem -LiteralPath $DirPath -Filter '*.wav' -Recurse -File)
    $licenseFiles = @(Get-ChildItem -LiteralPath $DirPath -Recurse -File | Where-Object { $_.Name -match 'readme|license|copying|cc-by|attribution|\.txt$' })

    return @{
        SfzFiles = @($sfzFiles | ForEach-Object { $_.Name })
        PrimarySfz = $primary.FullName
        PrimarySfzName = $primary.Name
        ReferencedSampleCount = $sampleList.Count
        TotalWavFilesOnDisk = $allUniqueWavs.Count
        LicenseFiles = @($licenseFiles | ForEach-Object { $_.Name })
    }
}

function Ensure-Salamander {
    $stampPath = Join-Path $SalamanderDir '.salamander_verified'
    if (-not $ForceSalamander -and (Test-Path $stampPath)) {
        try {
            $v = Verify-SalamanderDir -DirPath $SalamanderDir
            if ($v) {
                Write-Info "assets/salamander already verified: $($v.PrimarySfzName) ($($v.ReferencedSampleCount) referenced samples, $($v.TotalWavFilesOnDisk) total WAVs)."
                return $v
            }
        } catch {
            Write-Info "Existing Salamander verification failed ($($_.Exception.Message)); re-fetching..."
        }
    }

    $fetchRoot = Join-Path $env:TEMP 'salamander_fetch'
    $stagingDir = Join-Path $env:TEMP 'salamander_staging'
    New-Item -ItemType Directory -Path $fetchRoot -Force | Out-Null

    $sources = @(
        @{
            Name = 'SalamanderGrandPianoV3_48khz24bit.tar.bz2'
            Url  = 'https://archive.org/download/SalamanderGrandPianoV3/SalamanderGrandPianoV3_48khz24bit.tar.bz2'
        },
        @{
            Name = 'SalamanderGrandPianoV3_44.1khz16bit.tar.bz2'
            Url  = 'https://archive.org/download/SalamanderGrandPianoV3/SalamanderGrandPianoV3_44.1khz16bit.tar.bz2'
        }
    )

    $archivePath = $null
    $sourceName = $null
    foreach ($src in $sources) {
        $candidate = Join-Path $fetchRoot $src.Name
        try {
            Download-Resumable -Url $src.Url -DestPath $candidate
            $archivePath = $candidate
            $sourceName = $src.Name
            break
        } catch {
            Write-Info "Failed downloading $($src.Name): $($_.Exception.Message)"
        }
    }
    if (-not $archivePath) {
        throw "Could not download Salamander Grand Piano V3 from any configured URL"
    }

    if (Test-Path $stagingDir) {
        Remove-Item -Recurse -Force $stagingDir
    }
    New-Item -ItemType Directory -Path $stagingDir -Force | Out-Null

    Write-Info "Extracting $sourceName into staging ($stagingDir)..."
    & tar.exe -xjf $archivePath -C $stagingDir
    if ($LASTEXITCODE -ne 0) {
        throw "tar.exe extraction failed with exit $LASTEXITCODE"
    }

    # Normalize single top-level directory if present
    $topItems = @(Get-ChildItem -Path $stagingDir -Force)
    if ($topItems.Count -eq 1 -and $topItems[0].PSIsContainer) {
        $innerDir = $topItems[0].FullName
        Write-Info "Flattening top-level archive folder: $($topItems[0].Name)"
        Get-ChildItem -Path $innerDir -Force | ForEach-Object {
            Move-Item -Force $_.FullName $stagingDir
        }
        Remove-Item -Force $innerDir
    }

    # Verify 100% of referenced .wav samples before moving to assets/salamander
    $verified = Verify-SalamanderDir -DirPath $stagingDir
    if (-not $verified) {
        throw "Extracted archive in $stagingDir did not contain any valid .sfz files"
    }
    Write-Info "Staging verification passed: $($verified.PrimarySfzName), $($verified.ReferencedSampleCount) samples verified."

    # Ensure CC-BY 3.0 attribution/license file is preserved
    if ($verified.LicenseFiles.Count -eq 0) {
        @'
Salamander Grand Piano V3
Author: Alexander Holm
License: Creative Commons Attribution 3.0 Unported (CC-BY 3.0)
https://creativecommons.org/licenses/by/3.0/
Source: https://archive.org/details/SalamanderGrandPianoV3
'@ | Set-Content -Path (Join-Path $stagingDir 'LICENSE_CC-BY-3.0.txt') -Encoding UTF8
    }

    if (Test-Path $SalamanderDir) {
        Remove-Item -Recurse -Force $SalamanderDir
    }
    $assetsParent = Split-Path -Parent $SalamanderDir
    if (-not (Test-Path $assetsParent)) {
        New-Item -ItemType Directory -Path $assetsParent -Force | Out-Null
    }
    Write-Info "Installing verified Salamander assets to $SalamanderDir..."
    Copy-Item -Recurse -Force $stagingDir $SalamanderDir
    Remove-Item -Recurse -Force $stagingDir

    $finalVerified = Verify-SalamanderDir -DirPath $SalamanderDir
    $stampContent = @(
        "verified_utc=$([DateTime]::UtcNow.ToString('o'))"
        "source_archive=$sourceName"
        "primary_sfz=$($finalVerified.PrimarySfzName)"
        "all_sfz=$($finalVerified.SfzFiles -join ',')"
        "verified_sample_count=$($finalVerified.ReferencedSampleCount)"
        "total_wav_count=$($finalVerified.TotalWavFilesOnDisk)"
    ) -join "`r`n"
    Set-Content -Path $stampPath -Value $stampContent -Encoding UTF8

    Write-Info "Salamander Grand Piano V3 ready at $SalamanderDir ($($finalVerified.ReferencedSampleCount) samples verified)."
    Remove-Item -Recurse -Force $fetchRoot -ErrorAction SilentlyContinue
    return $finalVerified
}

if (-not $SkipSfizz) {
    Ensure-Sfizz
}
if (-not $SkipSalamander) {
    $null = Ensure-Salamander
}

Write-Info "All requested dependencies and assets are ready."

<#
.SYNOPSIS
    Packages TrikeRacersRecomp for Windows 10/11 testers into a ready-to-share .zip.

.PARAMETER Version
    Label used in the output zip name (default: yyyyMMdd-HHmm).

.PARAMETER Build
    Reconfigure/build with CMake + Ninja (-DBB_ENABLE_EOS=ON if SDK present) before zipping.

.PARAMETER IncludeGameFiles
    Bundle game_files\ into the zip (for private friend playtests only — do NOT
    distribute copyrighted retail game assets publicly).

.EXAMPLE
    .\recomp\tools\package_release.ps1
    .\recomp\tools\package_release.ps1 -Version "v0.1-playtest" -Build -IncludeGameFiles
#>
param(
    [string]$Version = (Get-Date -Format "yyyyMMdd-HHmm"),
    [switch]$Build,
    [switch]$IncludeGameFiles
)

$ErrorActionPreference = "Stop"

$RepoRoot  = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$RecompDir = Join-Path $RepoRoot "recomp"
$BuildDir  = Join-Path $RecompDir "build"
$DistDir   = Join-Path $RecompDir "dist"
$StageName = "TrikeRacersRecomp"
$StageDir  = Join-Path $DistDir $StageName
$ZipPath   = Join-Path $DistDir "$StageName-$Version.zip"

if ($Build) {
    $VcVars = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    $CMake  = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    if (-not (Test-Path $VcVars) -or -not (Test-Path $CMake)) {
        throw "MSVC BuildTools / CMake not found at expected path."
    }
    $EosFlag = if (Test-Path (Join-Path $RecompDir "third_party\eos\SDK\Include\eos_sdk.h")) { "ON" } else { "OFF" }
    Write-Host "[pack] Building TrikeRacersRecomp (BB_ENABLE_EOS=$EosFlag, /MT)..."
    cmd /c "call `"$VcVars`" >nul && `"$CMake`" -S `"$RecompDir`" -B `"$BuildDir`" -G Ninja -DBB_ENABLE_EOS=$EosFlag -DCMAKE_POLICY_DEFAULT_CMP0141=NEW -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded && `"$CMake`" --build `"$BuildDir`" --parallel"
    if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }
}

$ExePath = Join-Path $BuildDir "TrikeRacersRecomp.exe"
if (-not (Test-Path $ExePath)) {
    throw "Missing $ExePath. Run with -Build or build recomp\build first."
}

if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
if (Test-Path $ZipPath)  { Remove-Item $ZipPath -Force }
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

# Core binaries
Copy-Item $ExePath (Join-Path $StageDir "TrikeRacersRecomp.exe") -Force

$EosDll = Join-Path $BuildDir "EOSSDK-Win64-Shipping.dll"
if (Test-Path $EosDll) {
    Copy-Item $EosDll (Join-Path $StageDir "EOSSDK-Win64-Shipping.dll") -Force
}

# Optional game_files\ (private playtests only) or include the zero-dependency extractor
if ($IncludeGameFiles) {
    $GameFiles = Join-Path $RepoRoot "game_files"
    if (-not (Test-Path $GameFiles)) {
        throw "Missing $GameFiles required by -IncludeGameFiles."
    }
    Write-Host "[pack] Copying game_files\ (private playtest build)..."
    Copy-Item $GameFiles (Join-Path $StageDir "game_files") -Recurse -Force
} else {
    $Extractor = Join-Path $PSScriptRoot "extract_game_files.py"
    if (Test-Path $Extractor) {
        Copy-Item $Extractor (Join-Path $StageDir "extract_game_files.py") -Force
    }
}

# Tester README
$ReadmeGameNote = if ($IncludeGameFiles) {
    "- All required game files are already included in game_files\."
} else {
    "- Put your original 'Tricycle Racers (Europe).bin' next to this folder (or pass its path) and run:`r`n    python extract_game_files.py `"Tricycle Racers (Europe).bin`" -o game_files"
}

$ReadmeText = @"
Trike Racers Recomp ($Version) - Windows 10/11 Playtest
=======================================================

How to Run
----------
1. Unzip this entire folder anywhere (do NOT run directly from inside the zip).
$ReadmeGameNote
2. Double-click TrikeRacersRecomp.exe.
3. If Windows SmartScreen appears: click "More info" -> "Run anyway".
4. If Windows Firewall appears: click "Allow" (no port forwarding needed for EOS online play).

Multiplayer Lobby
-----------------
- Press F2 from the main menu (or launch with --lobby) to open the 8-player Lobby Browser.
- Online (EOS) is selected automatically when connected; switch to LAN ONLY in Host Setup for local play.
- Controls (Player 1 default): Arrow Keys (or Numpad 8/6/2/4) to drive, Right Ctrl for item/fire.
- Saves and options are stored automatically in recomp_save\.
"@
Set-Content -Path (Join-Path $StageDir "README_PLAYTEST.txt") -Value $ReadmeText -Encoding ascii

# Create zip archive (uses .NET ZipFile to avoid PowerShell Write-Progress issues and run faster)
Write-Host "[pack] Creating $ZipPath ..."
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory(
    $StageDir,
    $ZipPath,
    [System.IO.Compression.CompressionLevel]::Optimal,
    $true
)

# Clean staging folder so only the zip remains in dist\
Remove-Item $StageDir -Recurse -Force

$Info = Get-Item $ZipPath
$Hash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash
$SizeMB = [math]::Round($Info.Length / 1MB, 2)
Write-Host ""
Write-Host "[pack] Done!"
Write-Host "  Zip:    $($Info.FullName)"
Write-Host "  Size:   $SizeMB MB"
Write-Host "  SHA256: $Hash"

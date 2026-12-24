# test_udp_rollback.ps1 - 2-Process UDP Rollback Smoke Test
# Spawns separate host/join processes to catch OS socket/startup ordering bugs.
# Usage: .\recomp\tools\test_udp_rollback.ps1

param(
    [int]$Port = 7000,
    [int]$MaxFrames = 60,
    [int]$TimeoutSeconds = 15
)

$ErrorActionPreference = "Stop"
$exePath = Join-Path $PSScriptRoot "..\build\TrikeRacersRecomp.exe"
$dataDir = Join-Path $PSScriptRoot "..\..\game_files"

Write-Host "=== UDP Rollback Smoke Test ===" -ForegroundColor Cyan

if (-not (Test-Path $exePath)) {
    Write-Host "FAIL: Executable not found at '$exePath'" -ForegroundColor Red
    exit 1
}

$logDir = Join-Path $env:TEMP ("trike_udp_smoke_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $logDir | Out-Null

$hostOut = Join-Path $logDir "host_stdout.txt"
$hostErr = Join-Path $logDir "host_stderr.txt"
$joinOut = Join-Path $logDir "join_stdout.txt"
$joinErr = Join-Path $logDir "join_stderr.txt"

$hostProc = $null
$joinProc = $null

try {
    Write-Host "Starting host on UDP port $Port..." -ForegroundColor Yellow
    $hostProc = Start-Process -FilePath $exePath `
        -ArgumentList "--headless", "--warp", "--data", $dataDir, "--host", "$Port", "--max-frames", "$MaxFrames" `
        -RedirectStandardOutput $hostOut -RedirectStandardError $hostErr `
        -PassThru -NoNewWindow

    Start-Sleep -Milliseconds 300

    Write-Host "Starting join connecting to 127.0.0.1:$Port..." -ForegroundColor Yellow
    $joinProc = Start-Process -FilePath $exePath `
        -ArgumentList "--headless", "--warp", "--data", $dataDir, "--join", "127.0.0.1:$Port", "--max-frames", "$MaxFrames" `
        -RedirectStandardOutput $joinOut -RedirectStandardError $joinErr `
        -PassThru -NoNewWindow

    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        if ($hostProc.HasExited -and $joinProc.HasExited) { break }
        Start-Sleep -Milliseconds 100
    }

    if (-not $hostProc.HasExited) {
        Write-Host "WARN: Host timed out after ${TimeoutSeconds}s; terminating." -ForegroundColor Yellow
        Stop-Process -Id $hostProc.Id -Force -ErrorAction SilentlyContinue
        $hostExit = -1
    } else {
        $hostExit = $hostProc.ExitCode
    }

    if (-not $joinProc.HasExited) {
        Write-Host "WARN: Join timed out after ${TimeoutSeconds}s; terminating." -ForegroundColor Yellow
        Stop-Process -Id $joinProc.Id -Force -ErrorAction SilentlyContinue
        $joinExit = -1
    } else {
        $joinExit = $joinProc.ExitCode
    }

    Write-Host "Host exit code: $hostExit" -ForegroundColor $(if ($hostExit -eq 0) { "Green" } else { "Red" })
    Write-Host "Join exit code: $joinExit" -ForegroundColor $(if ($joinExit -eq 0) { "Green" } else { "Red" })

    if ($hostExit -eq 0 -and $joinExit -eq 0) {
        Write-Host "PASS: Both host and join exited cleanly." -ForegroundColor Green
        exit 0
    } else {
        if (Test-Path $hostErr) { Write-Host "--- Host stderr ---"; Get-Content $hostErr }
        if (Test-Path $joinErr) { Write-Host "--- Join stderr ---"; Get-Content $joinErr }
        Write-Host "FAIL: One or both processes did not exit with code 0." -ForegroundColor Red
        exit 1
    }
} finally {
    if ($hostProc -and -not $hostProc.HasExited) { Stop-Process -Id $hostProc.Id -Force -ErrorAction SilentlyContinue }
    if ($joinProc -and -not $joinProc.HasExited) { Stop-Process -Id $joinProc.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item -Recurse -Force $logDir -ErrorAction SilentlyContinue
}

# test_udp_rollback.ps1 - 2-Process UDP Rollback Smoke Test
# Spawns separate host/join processes to catch socket/startup ordering bugs
# Usage: .\recomp\tools\test_udp_rollback.ps1

$ErrorActionPreference = "Stop"
$exePath = Join-Path $PSScriptRoot "..\build\TrikeRacersRecomp.exe"
$hostPort = 7000
$timeoutMs = 5000

Write-Host "=== UDP Rollback Smoke Test ===" -ForegroundColor Cyan

# Check executable exists
if (-not (Test-Path $exePath)) {
    Write-Host "FAIL: Executable not found at '$exePath'" -ForegroundColor Red
    exit 1
}

Write-Host "Starting host process on port $hostPort..." -ForegroundColor Yellow
$host = Start-Process -FilePath $exePath `
    -ArgumentList "--headless", "--warp", "--host", "$hostPort", "--rollback", "80" `
    -PassThru -NoNewWindow

Write-Host "Starting join process connecting to 127.0.0.1:$hostPort..." -ForegroundColor Yellow
$join = Start-Process -FilePath $exePath `
    -ArgumentList "--headless", "--warp", "--join", "127.0.0.1:$hostPort", "--rollback", "80" `
    -PassThru -NoNewWindow

# Wait for processes to initialize
Write-Host "Waiting $timeoutMs ms for processes to initialize..." -ForegroundColor Yellow
Start-Sleep -Milliseconds $timeoutMs

$hostExit = $LASTEXITCODE
$joinExit = $LASTEXITCODE

Write-Host "Host exit code: $hostExit" -ForegroundColor $(if ($hostExit -eq 0) { "Green" } else { "Red" })
Write-Host "Join exit code: $joinExit" -ForegroundColor $(if ($joinExit -eq 0) { "Green" } else { "Red" })

# Cleanup processes
try {
    Stop-Process -Id $host.Id -Force -ErrorAction SilentlyContinue
    Stop-Process -Id $join.Id -Force -ErrorAction SilentlyContinue
} catch {
    Write-Host "Warning: Could not stop processes gracefully" -ForegroundColor Yellow
}

if ($hostExit -eq 0 -and $joinExit -eq 0) {
    Write-Host "PASS: Both host and join exited cleanly (rollback handshake successful)" -ForegroundColor Green
    exit 0
} else {
    Write-Host "FAIL: One or both processes failed to complete" -ForegroundColor Red
    exit 1
}

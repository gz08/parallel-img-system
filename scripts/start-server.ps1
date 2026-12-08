$ErrorActionPreference = 'Stop'
$projectDir = Split-Path $PSScriptRoot -Parent
Push-Location $projectDir
try {
    if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
        throw 'Docker Desktop is required. Install it, then run Start.cmd again.'
    }
    # PowerShell 5.1 treats redirected native stderr as an error record.
    # Keep Docker's exit code as the signal while the engine is starting.
    $savedErrorPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & docker info --format '{{.ServerVersion}}' 2>$null
    $engineReady = $LASTEXITCODE -eq 0
    $ErrorActionPreference = $savedErrorPreference
    if (-not $engineReady) {
        $desktopPath = Join-Path $env:ProgramFiles 'Docker/Docker/Docker Desktop.exe'
        if (-not (Test-Path -LiteralPath $desktopPath)) {
            throw 'Open Docker Desktop with Linux containers, then run Start.cmd again.'
        }
        Write-Host 'Starting Docker Desktop. Waiting for the Linux engine...'
        Start-Process -FilePath $desktopPath -WindowStyle Hidden
        $deadline = [DateTime]::UtcNow.AddMinutes(2)
        do {
            Start-Sleep -Seconds 2
            $ErrorActionPreference = 'Continue'
            & docker info --format '{{.ServerVersion}}' 2>$null
            $engineReady = $LASTEXITCODE -eq 0
            $ErrorActionPreference = $savedErrorPreference
        } while (-not $engineReady -and [DateTime]::UtcNow -lt $deadline)
        if (-not $engineReady) { throw 'Docker is not ready. Check Docker Desktop, then run Start.cmd again.' }
    }
    & docker compose up -d --build
    if ($LASTEXITCODE -ne 0) { throw 'Server startup failed.' }
    $ready = $false
    for ($attempt = 0; $attempt -lt 20; $attempt++) {
        try {
            $response = Invoke-WebRequest -Uri 'http://127.0.0.1:8080/' -UseBasicParsing -TimeoutSec 2
            if ($response.StatusCode -eq 200) { $ready = $true; break }
        } catch { Start-Sleep -Milliseconds 500 }
    }
    if (-not $ready) { throw 'Server is not responding. Run: docker compose logs server' }
    Write-Host 'Local admin dashboard: http://127.0.0.1:8080 (admin / admin123)'
    $addresses = Get-NetIPConfiguration | Where-Object { $_.IPv4DefaultGateway } | ForEach-Object { $_.IPv4Address.IPAddress }
    foreach ($address in $addresses) {
        Write-Host "LAN dashboard: http://${address}:8080"
        if (Test-Path -LiteralPath web/downloads/teacher-client-windows.zip) {
            Write-Host "Optional terminal client: http://${address}:8080/downloads/teacher-client-windows.zip"
        }
    }
    Write-Host 'Both computers must share a LAN that permits device-to-device connections.'
    Write-Host 'If Windows blocks inbound traffic, run scripts/allow-lan.ps1 in an administrator PowerShell.'
    Write-Host 'Stop: docker compose stop   Resume: docker compose start   Data is stored in the osfs-data volume.'
    Start-Process -FilePath 'http://127.0.0.1:8080'
} catch {
    Write-Host "Startup failed: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
} finally {
    Pop-Location
}

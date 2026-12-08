$ErrorActionPreference = 'Stop'
$projectDir = Split-Path $PSScriptRoot -Parent
Push-Location $projectDir
try {
    New-Item -ItemType Directory -Force -Path dist/windows | Out-Null
    # Relative source paths also work when the project directory contains Chinese characters.
    & g++ -std=c++17 -O2 -Wall -Wextra -Iinclude src/client/main.cpp src/common/json.cpp -o dist/windows/imgclient.exe -static -static-libgcc -static-libstdc++ -lws2_32
    if ($LASTEXITCODE -ne 0) { throw 'Windows client compilation failed (MinGW g++ required).' }
    Copy-Item -LiteralPath docs/assets/sample_input.png -Destination dist/windows/sample_input.png -Force
    Copy-Item -LiteralPath scripts/windows-client.cmd -Destination dist/windows/start-client.cmd -Force
    Copy-Item -LiteralPath scripts/windows-demo.cmd -Destination dist/windows/run-demo.cmd -Force
    New-Item -ItemType Directory -Force -Path web/downloads | Out-Null
    Compress-Archive -Path dist/windows/* -DestinationPath web/downloads/teacher-client-windows.zip -Force
    Write-Host 'Built dist/windows/imgclient.exe and web/downloads/teacher-client-windows.zip'
} finally {
    Pop-Location
}

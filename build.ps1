$ErrorActionPreference = "Stop"

Write-Host "[CutZero] Compiling standalone C++20 binary (zero external dependencies)..." -ForegroundColor Cyan

$sources = @(
    "src/main.cpp",
    "src/core/guillotine.cpp",
    "src/core/maxrects.cpp",
    "src/core/optimizer.cpp",
    "src/core/vision.cpp",
    "src/core/impact.cpp",
    "src/data/presets.cpp",
    "src/server/http_server.cpp"
)

& g++ -std=c++20 -O3 -Wall -Wextra -static @sources -lws2_32 -lpthread -o cutzero.exe
if ($LASTEXITCODE -ne 0) {
    Write-Host "[CutZero] Build failed with exit code $LASTEXITCODE" -ForegroundColor Red
    exit $LASTEXITCODE
}

$sizeMb = [Math]::Round((Get-Item "cutzero.exe").Length / 1MB, 2)
Write-Host "[CutZero] Build succeeded -> cutzero.exe ($sizeMb MB)" -ForegroundColor Green

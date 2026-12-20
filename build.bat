@echo off
echo [CutZero] Compiling standalone C++20 binary...
g++ -std=c++20 -O3 -Wall -Wextra -static src/main.cpp src/core/guillotine.cpp src/core/maxrects.cpp src/core/optimizer.cpp src/core/vision.cpp src/core/impact.cpp src/data/presets.cpp src/server/http_server.cpp -lws2_32 -lpthread -o cutzero.exe
if %ERRORLEVEL% NEQ 0 (
    echo [CutZero] Build failed!
    exit /b %ERRORLEVEL%
)
echo [CutZero] Build succeeded: cutzero.exe

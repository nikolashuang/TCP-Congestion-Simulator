@echo off
REM Compiles the C++ simulation engine to WebAssembly for the website (Windows).
REM Requires the Emscripten SDK. In a terminal, first run:  emsdk_env.bat
REM Then run this script from the project folder. Produces web\sim.js and web\sim.wasm.
cd /d "%~dp0"

call emcc -std=c++17 -O2 -Iinclude ^
  src/Sender.cpp src/Receiver.cpp src/Network.cpp src/Simulation.cpp src/Scenarios.cpp src/Event.cpp ^
  src/wasm_api.cpp ^
  -o web/sim.js ^
  -sMODULARIZE=1 -sEXPORT_NAME=createSimModule ^
  -sALLOW_MEMORY_GROWTH=1 -sENVIRONMENT=web ^
  -sEXPORTED_FUNCTIONS=@wasm_exports.txt ^
  -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,UTF8ToString

if errorlevel 1 (
  echo WebAssembly build failed.
  exit /b 1
)
echo Built web\sim.js and web\sim.wasm

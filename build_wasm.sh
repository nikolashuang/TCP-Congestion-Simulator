#!/usr/bin/env bash
# Compiles the C++ simulation engine to WebAssembly for the website.
# Requires the Emscripten SDK: https://emscripten.org/docs/getting_started/downloads.html
#   source /path/to/emsdk/emsdk_env.sh   (once per shell)
#   ./build_wasm.sh
# Produces web/sim.js and web/sim.wasm.
set -euo pipefail
cd "$(dirname "$0")"

emcc -std=c++17 -O2 -Iinclude \
  src/Sender.cpp src/Receiver.cpp src/Network.cpp src/Simulation.cpp src/Scenarios.cpp src/Event.cpp \
  src/wasm_api.cpp \
  -o web/sim.js \
  -sMODULARIZE=1 -sEXPORT_NAME=createSimModule \
  -sALLOW_MEMORY_GROWTH=1 -sENVIRONMENT=web \
  -sEXPORTED_FUNCTIONS=@wasm_exports.txt \
  -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,UTF8ToString

echo "Built web/sim.js and web/sim.wasm"

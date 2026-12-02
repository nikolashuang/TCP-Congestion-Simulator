# Native build (Linux, macOS, or Windows with MSYS2 / MinGW `make`).
#   make          build ./simulator
#   make test     build and run the test suite
#   make wasm     build web/sim.js + web/sim.wasm (requires Emscripten's emcc on PATH)
#   make tools/native_bridge   dev-only native engine for tools/dev_server.js --native

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
INCLUDES  = -Iinclude

CORE_SRC  = src/Sender.cpp src/Receiver.cpp src/Network.cpp src/Simulation.cpp src/Scenarios.cpp src/Event.cpp
CORE_HDR  = $(wildcard include/*.h)

all: simulator

simulator: $(CORE_SRC) src/main.cpp $(CORE_HDR)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(CORE_SRC) src/main.cpp -o $@

tests/run_tests: $(CORE_SRC) tests/test_simulation.cpp src/wasm_api.cpp $(CORE_HDR)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(CORE_SRC) src/wasm_api.cpp tests/test_simulation.cpp -o $@

test: tests/run_tests
	./tests/run_tests

# Dev-only: native engine behind the website (node tools/dev_server.js --native)
tools/native_bridge: $(CORE_SRC) src/wasm_api.cpp tools/native_bridge.cpp $(CORE_HDR)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(CORE_SRC) src/wasm_api.cpp tools/native_bridge.cpp -o $@

wasm:
	emcc -std=c++17 -O2 $(INCLUDES) $(CORE_SRC) src/wasm_api.cpp -o web/sim.js \
		-sMODULARIZE=1 -sEXPORT_NAME=createSimModule -sALLOW_MEMORY_GROWTH=1 -sENVIRONMENT=web \
		-sEXPORTED_FUNCTIONS=@wasm_exports.txt -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,UTF8ToString

clean:
	rm -f simulator simulator.exe tests/run_tests tests/run_tests.exe tools/native_bridge tools/native_bridge.exe

.PHONY: all test wasm clean

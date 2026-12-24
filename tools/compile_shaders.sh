#!/bin/sh
# Compiles src/shaders/slow.hlsl into slow_ps.h with wine's d3dcompiler_47. Run from anywhere.
set -e
cd "$(dirname "$0")/.."
mkdir -p build-tests
i686-w64-mingw32-g++ -std=c++20 -O1 -static tools/compile_shader.cpp -o build-tests/compile_shader.exe -ld3dcompiler_47
WINEDEBUG=-all wine build-tests/compile_shader.exe src/shaders/slow.hlsl src/shaders/slow_ps.h kSlowPixelShader

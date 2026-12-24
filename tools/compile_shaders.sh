#!/bin/sh
# Compiles src/shaders/*.hlsl into *_ps.h with wine's d3dcompiler_47. Run from anywhere.
set -e
cd "$(dirname "$0")/.."
mkdir -p build-tests
i686-w64-mingw32-g++ -std=c++20 -O1 -static tools/compile_shader.cpp -o build-tests/compile_shader.exe -ld3dcompiler_47
compile() { WINEDEBUG=-all wine build-tests/compile_shader.exe "src/shaders/$1.hlsl" "src/shaders/$1_ps.h" "$2" "$3"; }
compile slow kSlowPixelShader ps_2_0
compile ripple kRipplePixelShader ps_2_0
# Not ps_2_b: wine gives it a version no device takes.
compile smear kSmearPixelShader ps_2_a
compile gauge kGaugePixelShader ps_2_a

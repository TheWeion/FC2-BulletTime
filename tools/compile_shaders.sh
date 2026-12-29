#!/bin/sh
# Compiles src/shaders/*.hlsl into *_ps.h. FC2_D3DX names Microsoft's 32-bit d3dx9_36.dll, which the game's
# installers/DirectX/Nov2007_d3dx9_36_x86.cab holds: wine's own compiler writes shaders that Windows refuses.
# Not 37 or 38: they get the ripple wrong for ps_2_0.
set -e
cd "$(dirname "$0")/.."
[ -f "${FC2_D3DX:-}" ] || { echo "FC2_D3DX is not set to Microsoft's d3dx9_36.dll" >&2; exit 1; }
mkdir -p build-tests
cp "$FC2_D3DX" build-tests/d3dx9_36.dll
i686-w64-mingw32-g++ -std=c++20 -O1 -static tools/compile_shader.cpp -o build-tests/compile_shader.exe
compile() {
  WINEDLLOVERRIDES=d3dx9_36=n WINEDEBUG=-all \
    wine build-tests/compile_shader.exe "src/shaders/$1.hlsl" "src/shaders/$1_ps.h" "$2" "$3"
}
compile slow kSlowPixelShader ps_2_0
compile ripple kRipplePixelShader ps_2_0
# Too long for ps_2_0's 64 instructions, or nearly.
compile smear kSmearPixelShader ps_2_a
compile gauge kGaugePixelShader ps_2_a

#!/bin/sh
# Runs the logic tests on this machine and, where FC2_DUNIA names the Steam build's Dunia.dll, the whole
# plugin on the game's image under wine. Run from anywhere.
set -e
cd "$(dirname "$0")/.."
mkdir -p build-tests
g++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -Isrc tests/flight.cpp -o build-tests/flight
build-tests/flight
[ -n "${FC2_DUNIA:-}" ] || { echo "FC2_DUNIA is not set to the game's Dunia.dll, so the plugin itself was not run"; exit 0; }
[ -f "$FC2_DUNIA" ] || { echo "FC2_DUNIA: no such file: $FC2_DUNIA" >&2; exit 1; }
i686-w64-mingw32-g++ -std=c++20 -O1 -g -Wall -Wextra -mstackrealign -static -Isrc -Iexternal/fcse tests/host.cpp src/*.cpp \
  -o build-tests/host.exe -lwinmm
WINEDEBUG=-all wine build-tests/host.exe "$(WINEDEBUG=-all winepath -w "$FC2_DUNIA")"

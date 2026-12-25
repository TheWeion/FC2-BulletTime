#!/bin/sh
# Runs the logic tests on this machine and, where the Steam build's Dunia.dll is found, the whole plugin on
# the game's image under wine. Run from anywhere; FC2_DUNIA names another Dunia.dll.
set -e
cd "$(dirname "$0")/.."
mkdir -p build-tests
g++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -Isrc tests/flight.cpp -o build-tests/flight
build-tests/flight
DUNIA="${FC2_DUNIA:-/mnt/data/Games/Steam/steamapps/common/Far Cry 2/bin/Dunia.dll}"
[ -f "$DUNIA" ] || { echo "no Dunia.dll, so the plugin itself was not run"; exit 0; }
i686-w64-mingw32-g++ -std=c++20 -O1 -g -Wall -Wextra -mstackrealign -static -Isrc -Iexternal/fcse tests/host.cpp src/*.cpp \
  -o build-tests/host.exe -lwinmm
WINEDEBUG=-all wine build-tests/host.exe "Z:$DUNIA"

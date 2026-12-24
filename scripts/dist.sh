#!/bin/sh
# Builds the plugin and packs it as dist/FC2-BulletTime-<version>.zip, laid out to unpack into the game's folder.
# Only the plugin goes in: the FCSE header's licence does not allow it on mod sites.
set -eu
cd "$(dirname "$0")/.."
version=${1:?usage: scripts/dist.sh <version>}
rm -rf dist
mkdir -p dist/pack/bin/plugins
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-i686.cmake
ninja -C build
cp build/BulletTime.dll dist/pack/bin/plugins/
i686-w64-mingw32-strip dist/pack/bin/plugins/BulletTime.dll
(cd dist/pack && zip -qr "../FC2-BulletTime-$version.zip" bin)
rm -r dist/pack
(cd dist && sha256sum ./*.zip | sed 's# \./# #' > SHA256SUMS && cat SHA256SUMS)

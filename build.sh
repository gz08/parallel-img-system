#!/usr/bin/env bash
set -euo pipefail

mkdir -p build data
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
echo "Build complete. Binaries in ./build:"
ls -lh build/imgserver build/imgclient build/test_osfs build/test_filters

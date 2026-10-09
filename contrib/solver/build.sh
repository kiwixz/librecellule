#!/bin/sh
set -e
cd "$(dirname "$0")"
../../node_modules/llvm-runtime/bin/clang --target=wasm32 -O3 -msimd128 -ffreestanding -nostdlib -Wall -Wextra -s \
  -Wl,--no-entry -Wl,--max-memory=4294967296 solver.c -o solver.wasm

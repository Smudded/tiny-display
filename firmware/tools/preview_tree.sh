#!/bin/sh
# Makes a web page of the tree, to watch it without a display. It runs src/tree.h, src/tree_view.h and
# src/tree_scene.h themselves.
# Needs clang and lld. Usage: tools/preview_tree.sh page.html
set -e
here=$(dirname "$0")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# What they need of the C library: the browser has the mathematics, and the compiler the rest.
cat > "$work/math.h" <<'H'
extern "C" { float sinf(float); float cosf(float); float expf(float); float powf(float, float); }
#define sqrtf __builtin_sqrtf
#define fabsf __builtin_fabsf
#define ceilf __builtin_ceilf
#define floorf __builtin_floorf
H
echo 'extern "C" void *memset(void *, int, __SIZE_TYPE__); extern "C" void *memcpy(void *, const void *, __SIZE_TYPE__);' > "$work/string.h"

clang++ --target=wasm32 -std=c++17 -O3 -mbulk-memory -ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wno-unknown-pragmas \
  -nostdlib -isystem "$work" -Wl,--no-entry -Wl,--allow-undefined -Wl,--strip-all -Wl,-z,stack-size=262144 -o "$work/tree.wasm" "$here/preview_tree.cpp"
base64 < "$work/tree.wasm" | tr -d '\n' > "$work/tree.txt"
awk -v file="$work/tree.txt" '/@TREE@/ { getline code < file; i = index($0, "@TREE@"); $0 = substr($0, 1, i - 1) code substr($0, i + 6) } { print }' \
  "$here/preview_tree.html" > "$1"

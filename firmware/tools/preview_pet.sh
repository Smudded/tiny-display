#!/bin/sh
# Makes a web page of the pet, to try him without a display. It runs src/pet.h itself.
# Needs clang and lld. Usage: tools/preview_pet.sh page.html
set -e
here=$(dirname "$0")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# What pet.h needs of the C library: the browser has the mathematics, and the compiler the rest.
cat > "$work/math.h" <<'H'
extern "C" { float sinf(float); float cosf(float); float atan2f(float, float); }
#define sqrtf __builtin_sqrtf
#define fabsf __builtin_fabsf
#define ceilf __builtin_ceilf
#define floorf __builtin_floorf
H
echo 'extern "C" void *memset(void *, int, __SIZE_TYPE__); extern "C" void *memcpy(void *, const void *, __SIZE_TYPE__);' > "$work/string.h"

clang++ --target=wasm32 -std=c++17 -O2 -ffreestanding -fno-builtin -fno-exceptions -fno-rtti -fno-threadsafe-statics \
  -nostdlib -isystem "$work" -Wl,--no-entry -Wl,--allow-undefined -Wl,--strip-all -o "$work/pet.wasm" "$here/preview_pet.cpp"
base64 < "$work/pet.wasm" | tr -d '\n' > "$work/pet.txt"
awk -v file="$work/pet.txt" '/@PET@/ { getline code < file; i = index($0, "@PET@"); $0 = substr($0, 1, i - 1) code substr($0, i + 5) } { print }' \
  "$here/preview_pet.html" > "$1"

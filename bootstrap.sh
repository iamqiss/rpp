#!/bin/sh
# Build the R++ compiler using only a C compiler, then let it rebuild itself.
set -e
cd "$(dirname "$0")"
mkdir -p build
cc=${CC:-$(command -v clang || command -v gcc || command -v cc)}
"$cc" -std=c11 -O1 -w -o build/rpp bootstrap/rpp.c
build/rpp examples/compile.rpp
cmp build/out.c bootstrap/rpp.c && echo "fixed point: R++ rebuilt itself exactly"

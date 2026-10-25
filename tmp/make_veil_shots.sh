#!/bin/sh
# Rebuild and run the VampireVeilDemo host screen harness, then compose the
# contact sheets. The action2d and graphics objects only depend on coremre, so
# they are compiled once and kept between runs.
set -e
cd "$(dirname "$0")/.."
INC="-Iengine/coremre/sdk/mre/include -Iengine/coremre/include -Iexamples/VampireVeilDemo/src"
GCC=/c/msys64/mingw64/bin/gcc.exe
GXX=/c/msys64/mingw64/bin/g++.exe
mkdir -p tmp/vshots
$GCC -std=gnu99 -c -O1 -w $INC -o tmp/vshots/main.o examples/VampireVeilDemo/src/main.c
$GCC -std=gnu99 -c -O1 -w $INC -o tmp/vshots/shim.o tmp/veil_shim.c
$GCC -std=gnu99 -c -O1 -w $INC -o tmp/vshots/shots.o tmp/veil_shots.c
for f in graphics/VxpRender2D graphics/VxpPixelFont \
         action2d/VxpTilemap2D action2d/VxpCamera2D action2d/VxpBody2D \
         action2d/VxpCombat2D action2d/VxpHud2D action2d/VxpInputMap2D; do
    o="tmp/vshots/$(basename $f).o"
    [ -f "$o" ] || $GXX -c -O1 -w $INC -o "$o" "engine/coremre/src/$f.cpp"
done
$GXX -O1 -w -o tmp/vshots/veil_shots.exe tmp/vshots/main.o tmp/vshots/shim.o \
    tmp/vshots/shots.o \
    tmp/vshots/VxpRender2D.o tmp/vshots/VxpPixelFont.o \
    tmp/vshots/VxpTilemap2D.o tmp/vshots/VxpCamera2D.o tmp/vshots/VxpBody2D.o \
    tmp/vshots/VxpCombat2D.o tmp/vshots/VxpHud2D.o tmp/vshots/VxpInputMap2D.o
rm -f tmp/vshots/*.565
tmp/vshots/veil_shots.exe
# The msys python on PATH has no Pillow, so name the install that does.
/d/Program/Python/python.exe tmp/veil_sheet.py

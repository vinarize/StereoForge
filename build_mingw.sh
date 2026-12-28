#!/bin/sh
# How the included StereoForge.exe was built (MinGW-w64 GCC 13 on Linux).
# ORT_INCLUDE: ONNX Runtime 1.22.0's include/onnxruntime/core/session folder.
set -e
ORT_INCLUDE=${ORT_INCLUDE:?set ORT_INCLUDE}
CXX="x86_64-w64-mingw32-g++-posix -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-unknown-pragmas -Wno-cast-function-type"
DEFS="-DUNICODE -D_UNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00"
mkdir -p obj
for f in config renderer depth main capture sr_direct gamedepth sliders stats tvmenu tvlang audio mic lyrics mt translate ocr study download metric crop gputimer train; do
  $CXX $DEFS -Isrc -isystem "$ORT_INCLUDE" -c src/$f.cpp -o obj/$f.o
done
# MeCab (Japanese word splitter for learning mode; BSD licence), built as it comes.
for f in src/mecab/*.cpp; do
  n=$(basename $f .cpp)
  x86_64-w64-mingw32-g++-posix -std=c++11 -O2 -w -DHAVE_CONFIG_H -DMECAB_STATIC -Isrc/mecab -c $f -o obj/mecab_$n.o
done
x86_64-w64-mingw32-windres src/app.rc -O coff -o obj/app.res.o
x86_64-w64-mingw32-g++-posix -o StereoForge.exe obj/*.o -municode -mwindows -static -static-libgcc -static-libstdc++ \
  -ld3d11 -ldxgi -ld3dcompiler_47 -ldcomp -lruntimeobject -lole32 -luuid -luser32 -lshell32 -ldwmapi -lcomctl32 -lversion -lwindowscodecs -lcomdlg32 -lwinhttp -lbcrypt -loleaut32 -lwinmm -lcrypt32 -lnormaliz

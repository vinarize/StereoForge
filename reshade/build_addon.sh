#!/bin/sh
# How StereoForgeDepth.addon64 was built (MinGW-w64 GCC 13 on Linux).
# RESHADE_INCLUDE: the include folder of ReShade 6.9.1's source (github.com/crosire/reshade, tag v6.9.1).
# (ReShade's headers include <Windows.h>; on Linux, make a Windows.h link to MinGW's windows.h in INCFIX.)
set -e
x86_64-w64-mingw32-g++-posix -std=c++20 -O2 -DWIN32_LEAN_AND_MEAN -DNOMINMAX -I"$INCFIX" -isystem "$RESHADE_INCLUDE" \
  -shared -static -static-libgcc -static-libstdc++ -o StereoForgeDepth.addon64 stereoforge_depth_addon.cpp
x86_64-w64-mingw32-strip StereoForgeDepth.addon64

# The borderless add-on, 64-bit and 32-bit (32-bit games need 32-bit ReShade and the .addon32).
x86_64-w64-mingw32-g++-posix -std=c++20 -O2 -DWIN32_LEAN_AND_MEAN -DNOMINMAX -I"$INCFIX" -isystem "$RESHADE_INCLUDE" \
  -shared -static -static-libgcc -static-libstdc++ -o StereoForgeBorderless.addon64 stereoforge_borderless_addon.cpp
x86_64-w64-mingw32-strip StereoForgeBorderless.addon64
i686-w64-mingw32-g++-posix -std=c++20 -O2 -DWIN32_LEAN_AND_MEAN -DNOMINMAX -I"$INCFIX32" -isystem "$RESHADE_INCLUDE" \
  -shared -static -static-libgcc -static-libstdc++ -Wl,--kill-at -o StereoForgeBorderless.addon32 stereoforge_borderless_addon.cpp
i686-w64-mingw32-strip StereoForgeBorderless.addon32

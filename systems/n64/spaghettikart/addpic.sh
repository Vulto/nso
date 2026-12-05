#!/bin/sh
# Compiler launcher: -fPIC last, so it wins over CMake's -fPIE for the port's executable
# objects and over projects (Torch) that ignore CMAKE_*_FLAGS. Everything ends up in .so files.
# C++ files also get nso_noextern.h first (see there).
d=$(cd "$(dirname "$0")" && pwd)
# ccache, when installed, caches the compiles (a rebuild of the same sources is then quick)
command -v ccache >/dev/null 2>&1 && set -- ccache "$@"
for a; do
    case $a in *.cpp|*.cc|*.cxx) exec "$@" -fPIC -include "$d/nso_noextern.h" ;; esac
done
exec "$@" -fPIC

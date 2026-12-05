# systems/n64/sm64/nso-build.sh - Super Mario 64 (sm64ex) recipe for the PC Ports tab's build (portget.h).
# Sourced by NSO's build script (src/main.c PortGet_BuildScript), which gives: $tmp (scratch,
# deleted after), $tmp/src (sm64ex's official source at its pin, sha256 checked), $tmp/nso (these
# files), $tmp/out (what to keep), $rom (the user's ROM, only read), $jobs, and the helpers
# have/chk/fetch. nso_need adds missing tools to $need; nso_build leaves $outs in $tmp/out.
outs='libsm64game.so libsm64mod.so'   # installed in this order: the module last

nso_need() {
    for c in cc c++ make python3 hexdump sdl2-config; do have "$c"; done
    if command -v cc >/dev/null 2>&1; then
        if command -v sdl2-config >/dev/null 2>&1; then chk SDL.h "$(sdl2-config --cflags)" "$(sdl2-config --libs)" SDL2-dev; fi
        chk GL/gl.h '' -lGL OpenGL-dev
        chk GL/glx.h '' -lGL GLX-dev
        chk X11/Xlib.h '' -lX11 X11-dev
        chk zlib.h '' -lz zlib-dev
    fi
}

nso_build() {
    ln -s "$rom" "$tmp/baserom.z64"
    nice -n 10 make -C "$tmp/nso/systems/n64/sm64" -j"$jobs" SM64="$tmp/src" SM64_ROM="$tmp/baserom.z64"
    for f in $outs; do /bin/cp -f "$tmp/nso/systems/n64/sm64/build/$f" "$tmp/out/$f"; done
}

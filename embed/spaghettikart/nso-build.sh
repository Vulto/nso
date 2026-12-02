# embed/spaghettikart/nso-build.sh - Mario Kart 64 (SpaghettiKart) recipe for the PC Ports tab's build
# (portget.h). Sourced by NSO's build script (src/main.c PortGet_BuildScript), which gives: $tmp
# (scratch, deleted after), $tmp/src (SpaghettiKart's nso-dev source at its pin, sha256 checked),
# $tmp/nso (these files), $tmp/out (what to keep), $rom (the user's US ROM, only read: Torch reads it
# into memory), $jobs, and the helpers have/chk/fetch. nso_need adds missing tools to $need;
# nso_build leaves $outs in $tmp/out.
#
# libultraship comes from nso-dev at branch nso-mk64-m2 (pinned by commit below; SpaghettiKart's own pin is in portget.h; the NSO hooks are already in that tree);
# Torch stays at HarbourMasters at the commit SpaghettiKart pins. SpaghettiKart's CMake build
# fetches its other libraries itself (git) at the commits it pins. mk64.o2r (the game's assets)
# is made from the ROM and spaghetti.o2r from SpaghettiKart's own files, both by its ExtractAssets
# (Torch).
outs='mk64.o2r spaghetti.o2r libmk64game.so libspaghettikartmod.so'   # installed in this order: the module last
# nso-mk64-m2 (47a638bf; pinned by commit: the branch has no tag yet. Move to tag nso-mk64-m2c + new sha once pushed)
lus_url=https://github.com/nso-dev/libultraship/archive/47a638bf689a4a06ac0d31a6c15280e3988ac691.tar.gz
lus_sha=b21afa3a092fd1a4bc9e58c3839e389fe6332604bada3774a97c043833c1d173
torch_url=https://github.com/HarbourMasters/Torch/archive/2d474ddb8da8b213fbdbb49d0273ce31fa955f35.tar.gz
torch_sha=5d57aac6d7051485207a049eb385c9eeb71d013240720fbd17a35522e0ae4aa0
# dr_libs at the commit SpaghettiKart's CMake pins, as one archive: CMake's own git clone of it also
# pulls its test submodules' whole history (miniaudio, ~100 MB)
drlibs_url=https://github.com/mackron/dr_libs/archive/da35f9d6c7374a95353fd1df1d394d44ab66cf01.tar.gz
drlibs_sha=2704d347f480ca1bc92233fb01747e4550cc8031735b6ea62ca9990ebb8851ae

nso_need() {
    for c in cc c++ make cmake ninja git pkg-config python3; do have "$c"; done
    if command -v pkg-config >/dev/null 2>&1; then
        for m in sdl2 libzip nlohmann_json tinyxml2 spdlog ogg vorbis; do
            pkg-config --exists "$m" || need="$need $m-dev"
        done
    fi
    if command -v cc >/dev/null 2>&1; then
        chk GL/gl.h '' -lGL OpenGL-dev
        chk GL/glx.h '' -lGL GLX-dev
        chk X11/Xlib.h '' -lX11 X11-dev
        chk zlib.h '' -lz zlib-dev
    fi
}

nso_build() {
    fetch "$lus_url" "$lus_sha" "$tmp/src/libultraship"
    fetch "$torch_url" "$torch_sha" "$tmp/src/torch"
    fetch "$drlibs_url" "$drlibs_sha" "$tmp/dr_libs"
    chmod +x "$tmp/nso/embed/spaghettikart/addpic.sh"
    ln -s "$rom" "$tmp/src/baserom.us.z64"
    nice -n 10 make -C "$tmp/nso/embed/spaghettikart" SS="$tmp/src" JOBS="$jobs" \
        CMAKE_EXTRA="-DFETCHCONTENT_SOURCE_DIR_DR_LIBS=$tmp/dr_libs" configure
    nice -n 10 ninja -C "$tmp/src/build-nso" -j"$jobs" ExtractAssets
    rm -f "$tmp/src/baserom.us.z64"
    nice -n 10 make -C "$tmp/nso/embed/spaghettikart" SS="$tmp/src" JOBS="$jobs"
    /bin/cp -f "$tmp/src/mk64.o2r" "$tmp/src/spaghetti.o2r" "$tmp/out/"
    /bin/cp -f "$tmp/nso/embed/spaghettikart/build/libmk64game.so" \
        "$tmp/nso/embed/spaghettikart/build/libspaghettikartmod.so" "$tmp/out/"
}

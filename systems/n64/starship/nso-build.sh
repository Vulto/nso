# systems/n64/starship/nso-build.sh - Star Fox 64 (Starship) recipe for the PC Ports tab's build (portget.h).
# Sourced by NSO's build script (src/main.c PortGet_BuildScript), which gives: $tmp (scratch,
# deleted after), $tmp/src (Starship's nso-dev source at its pin, sha256 checked), $tmp/nso (these
# files), $tmp/out (what to keep), $rom (the user's US 1.0 or 1.1 ROM, only read: Torch reads it
# into memory), $jobs, and the helpers have/chk/fetch. nso_need adds missing tools to $need;
# nso_build leaves $outs in $tmp/out.
#
# libultraship comes from nso-dev at tag nso-20261201c (nso-starship; the NSO hooks are already in that tree);
# Torch stays at HarbourMasters at the commit Starship pins. Starship's CMake build fetches its
# other libraries itself (git) at the commits it pins. sf64.o2r (the game's assets) is made from
# the ROM by Starship's own ExtractAssets (Torch), starship.o2r by its GeneratePortO2R.
outs='sf64.o2r starship.o2r libsf64game.so libstarshipmod.so'   # installed in this order: the module last
lus_url=https://github.com/nso-dev/libultraship/archive/refs/tags/nso-20261201c.tar.gz
lus_sha=375324489c1e5240f7fd9d2e812ca6e0f779b4647329e43f25eb86586cf5cca8
torch_url=https://github.com/HarbourMasters/Torch/archive/cd92cc0f161c5e79e36f5dda0d0029edd3fc8d50.tar.gz
torch_sha=060c1456811196b7069fe4a4455b234d05968970f43ce2917954465df0b88af1
# dr_libs at the commit Starship's CMakeLists pins, as one archive: CMake's own git clone of it also
# pulls its test submodules' whole history (miniaudio, ~100 MB)
drlibs_url=https://github.com/mackron/dr_libs/archive/da35f9d6c7374a95353fd1df1d394d44ab66cf01.tar.gz
drlibs_sha=2704d347f480ca1bc92233fb01747e4550cc8031735b6ea62ca9990ebb8851ae

nso_need() {
    for c in cc c++ make cmake ninja git pkg-config; do have "$c"; done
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
    fetch "$torch_url" "$torch_sha" "$tmp/src/tools/Torch"
    fetch "$drlibs_url" "$drlibs_sha" "$tmp/dr_libs"
    chmod +x "$tmp/nso/systems/n64/starship/addpic.sh"
    ln -s "$rom" "$tmp/src/baserom.z64"
    nice -n 10 make -C "$tmp/nso/systems/n64/starship" SS="$tmp/src" JOBS="$jobs" \
        CMAKE_EXTRA="-DFETCHCONTENT_SOURCE_DIR_DR_LIBS=$tmp/dr_libs"
    nice -n 10 ninja -C "$tmp/src/build-nso" -j"$jobs" ExtractAssets GeneratePortO2R
    rm -f "$tmp/src/baserom.z64"
    /bin/cp -f "$tmp/src/sf64.o2r" "$tmp/src/starship.o2r" "$tmp/out/"
    /bin/cp -f "$tmp/nso/systems/n64/starship/build/libsf64game.so" "$tmp/nso/systems/n64/starship/build/libstarshipmod.so" "$tmp/out/"
}

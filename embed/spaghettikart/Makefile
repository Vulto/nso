# embed/spaghettikart/Makefile - builds build/libspaghettikartmod.so + build/libmk64game.so
# (SpaghettiKart, Mario Kart 64) from a SpaghettiKart tree with NSO's patches applied
# (patches/, applied by nso-build.sh; a dev checkout must carry them as local changes): the
# port's own CMake build (build-nso, -fPIC) compiles everything, then its objects are re-linked
# here in two libraries, as embed/starship does:
#   libmk64game.so           the game: every decompiled C object and SpaghettiKart's own C++ game
#                            code (world, actors, objects, tracks, editor ...), its allocation calls
#                            sent to NSO's heap (heap.syms, nsoheap.cpp) so that a copy of this
#                            library's data and of that heap is a copy of the race (rewind)
#   libspaghettikartmod.so   the engine: libultraship, SpaghettiKart's engine files (ENGINE below:
#                            window, menus, resources, audio, mods), nsoheap.cpp and spaghettimod.cpp
#
#   make          configure + build the port (build-nso), then both libraries
#   make install  both libraries into ports/N64/spaghettikart (NSO's install folder for the
#                 port, the Mario Kart 64 card), for a dev tree; mk64.o2r and spaghetti.o2r
#                 go beside them or in the save folder (saves/n64/spaghettikart)
#   make clean
RAYLIB_INC ?= /usr/local/include
SS  ?= ../../repos/n64/spaghettikart-src
NSO := $(abspath ../..)
SSA := $(abspath $(SS))
# The default renderer is libultraship's rlgl backend (NSO_RLGL). GL=1 (the old NSO_CORE_GL path: OpenGL
# backend, SDL audio thread) builds beside it in its own folders (build, build-nso), so both stay incremental.
# (RLGL=1 is accepted and is the default.)
GL ?=
B   := build$(if $(GL),,-rlgl)
BN  := $(SSA)/build-nso$(if $(GL),,-rlgl)
OD  := $(BN)/CMakeFiles/Spaghettify.dir
CXX ?= c++
CMAKE_ARGS := -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=OFF \
  -DCMAKE_C_COMPILER_LAUNCHER=$(abspath addpic.sh) -DCMAKE_CXX_COMPILER_LAUNCHER=$(abspath addpic.sh) -DNSO_BUILD=ON -DBUILD_TESTING=OFF
# A dev checkout reuses the sources its own build-cmake already fetched (no network); a fresh tree
# (the Ports tab build) lets CMake fetch them at the commits SpaghettiKart pins.
# (not named FC: that is make's Fortran compiler variable, so ?= never took effect)
NSO_DEPS ?= $(SSA)/build-cmake/_deps
CMAKE_ARGS += $(foreach d,DR_LIBS:dr_libs IMGUI:imgui MONOCYPHER:monocypher PRISM:prism THREADPOOL:threadpool TINYXML2:tinyxml2 TOMLPLUSPLUS:tomlplusplus YAML-CPP:yaml-cpp,\
  $(if $(wildcard $(NSO_DEPS)/$(word 2,$(subst :, ,$(d)))-src),-DFETCHCONTENT_SOURCE_DIR_$(word 1,$(subst :, ,$(d)))=$(NSO_DEPS)/$(word 2,$(subst :, ,$(d)))-src))
# NSO_CORE_GL: the renderer runs in raylib's OpenGL 3.3 core context (a vertex array object, ...): always.
# Default (also NSO_RLGL): libultraship's rlgl backend (gfx_rlgl) and NSO's audio_pull path (no SDL, no raw GL,
# no audio thread). GL=1: its OpenGL/SDL ones instead.
SK_DEFS := -DNSO_CORE_GL
ifeq ($(GL),)
SK_DEFS += -DNSO_RLGL
endif
CMAKE_ARGS += -DCMAKE_CXX_FLAGS="$(SK_DEFS) -I$(RAYLIB_INC)" -DCMAKE_C_FLAGS="$(SK_DEFS)"
# more -D options (nso-build.sh: dr_libs from its pinned archive)
CMAKE_EXTRA ?=
CMAKE_ARGS += $(CMAKE_EXTRA)
JOBS ?=

.PHONY: all port configure install clean
all: port
	@$(MAKE) --no-print-directory $(B)/libspaghettikartmod.so

configure:
	@test -f "$(SS)/CMakeLists.txt" || { echo "spaghettikart: missing $(SS)"; exit 1; }
	@test -f $(BN)/build.ninja || cmake -S $(SSA) -B $(BN) $(CMAKE_ARGS)

port: configure
	ninja -C $(BN) $(if $(JOBS),-j$(JOBS)) Spaghettify

# The port's own compile flags for its C++ files, minus the per-file parts.
FLAGS = $(shell ninja -C $(BN) -t commands Spaghettify | grep 'src/port/Game.cpp' | head -1 \
        | sed 's/^[^ ]*addpic\.sh //; s/^[^ ]* //; s/ -MD .*//; s/ -o [^ ]*//; s/ -c [^ ]*//')
# The port's link line, minus its objects and output: libraries and system flags.
LIBS = $(shell ninja -C $(BN) -t commands Spaghettify | tail -1 | sed 's/ && cd .*//' | tr ' ' '\n' \
        | grep -E '^(/|_deps|torch|-l|libultraship)' | grep -v 'CMakeFiles/Spaghettify.dir\|/usr/bin/c++' | sed 's#^\(_deps\|torch\|libultraship\)#$(BN)/\1#' | tr '\n' ' ')

# SpaghettiKart's C++ files that belong to the engine (they keep the normal heap); every other
# object is the game's.
ENGINE = src/port/Engine.cpp src/port/SpaghettiGui.cpp src/port/GameExtractor.cpp \
         src/port/ui/% src/port/resource/% src/port/audio/% src/engine/mods/%
ALL_O    = $(shell cd $(OD) 2>/dev/null && find . -name '*.o' | sed 's#^\./##' | sort)
ENGINE_O = $(addprefix $(OD)/,$(filter $(addsuffix .o,$(ENGINE)),$(ALL_O)))
GAME_SRC = $(filter-out $(addsuffix .o,$(ENGINE)),$(ALL_O))
GAME_O   = $(addprefix $(OD)/,$(GAME_SRC))

# This file is built with -O3 -Wall -Werror; the port's headers count as system headers
# (-isystem), so their own warnings do not stop the build.
$(B)/spaghettimod.o: spaghettimod.cpp ../nsomod.h nsoheap.h
	@mkdir -p $(B)
	$(CXX) $(subst -I,-isystem ,$(FLAGS)) -I$(NSO) -fPIC -O3 -Wall -Werror -c $< -o $@

# The raylib.h the module is built against (RAYLIB_INC, default /usr/local/include: NSO's), on its own
# because raylib.h's Image clashes with the game's. (RAYLIB_INC itself is set at the top.)
$(B)/nsorlver.o: nsorlver.c
	@mkdir -p $(B)
	$(CC) -std=gnu11 -fPIC -O2 -Wall -Wextra -Werror -I$(RAYLIB_INC) -c $< -o $@

# nsofps.o (overlay into the module's texture) is not linked any more; nsofps.c stays for reference.
$(B)/nsofps.o: nsofps.c
	@mkdir -p $(B)
	$(CC) -std=gnu11 -fPIC -O2 -Wall -Wextra -Werror -I$(RAYLIB_INC) -c $< -o $@

$(B)/nsoheap.o: nsoheap.cpp nsoheap.h
	@mkdir -p $(B)
	$(CXX) -std=gnu++20 -fPIC -O3 -Wall -Wextra -Werror -c $< -o $@

# -Bsymbolic-functions: the game calls its own functions, while data both libraries carry (C++
# inline and template statics) is one copy, the engine's. --wrap (heap.syms): the game's
# malloc / free / operator new / delete ... calls go to nsoheap.cpp's __wrap_ functions, and its
# osGetCount to spaghettimod.cpp's (a clock that counts game updates, so replays repeat).
$(B)/libmk64game.so: $(GAME_O) heap.syms
	@mkdir -p $(B)
	@printf '%s\n' $(GAME_O) >$(B)/game.rsp
	@awk 'NF {print "-Wl,--wrap=" $$1}' heap.syms >$(B)/wrap.rsp
	$(CXX) -shared -o $@ @$(B)/game.rsp @$(B)/wrap.rsp -Wl,-soname,libmk64game.so -Wl,-z,relro -Wl,-z,now \
	    -Wl,-Bsymbolic-functions -Wl,--build-id=sha1 -lm

# Everything the game library uses from libultraship's static archives is kept in the engine
# library (--undefined), which exports it.
# (the static archives are prerequisites too: a libultraship-only change relinks the module)
$(B)/libspaghettikartmod.so: $(B)/spaghettimod.o $(B)/nsoheap.o $(B)/nsorlver.o  $(ENGINE_O) $(B)/libmk64game.so $(filter %.a,$(LIBS))
	@nm -D --undefined-only $(B)/libmk64game.so | awk '$$1 == "U" && $$2 !~ /@/ {print "-Wl,--undefined=" $$2}' >$(B)/undef.rsp
	@printf '%s\n' $(ENGINE_O) >$(B)/engine.rsp
	$(CXX) -shared -o $@ $(B)/spaghettimod.o $(B)/nsoheap.o $(B)/nsorlver.o  @$(B)/engine.rsp @$(B)/undef.rsp \
	    -L$(B) -lmk64game -Wl,-rpath,'$$ORIGIN' -Wl,-Bsymbolic -Wl,-z,nodelete -Wl,--build-id=sha1 \
	    -pthread $(LIBS) -lGL -lX11 -lz -ldl

install: all
	mkdir -p ../../ports/N64/spaghettikart
	/bin/cp -f $(B)/libmk64game.so ../../ports/N64/spaghettikart/libmk64game.so
	/bin/cp -f $(B)/libspaghettikartmod.so ../../ports/N64/spaghettikart/libspaghettikartmod.so

clean:
	rm -rf $(B)

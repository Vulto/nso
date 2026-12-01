# embed/spaghettikart/Makefile - builds build/libspaghettikartmod.so + build/libmk64game.so
# (SpaghettiKart, Mario Kart 64) from a SpaghettiKart tree with NSO's patches applied
# (patches/, applied by nso-build.sh; a dev checkout must carry them as local changes): the
# port's own CMake build (build-nso, -fPIC) compiles everything, then its objects are re-linked
# here in two libraries, as embed/starship does:
#   libmk64game.so           every decompiled C object
#   libspaghettikartmod.so   SpaghettiKart's C++ engine, libultraship, the port glue and
#                            spaghettimod.cpp
#
#   make          configure + build the port (build-nso), then both libraries
#   make install  both libraries into ports/N64/spaghettikart (NSO's install folder for the
#                 port, the Mario Kart 64 card), for a dev tree; mk64.o2r and spaghetti.o2r
#                 go beside them or in the save folder (saves/n64/spaghettikart)
#   make clean
SS  ?= ../../repos/n64/spaghettikart-src
NSO := $(abspath ../..)
SSA := $(abspath $(SS))
B   := build
BN  := $(SSA)/build-nso
OD  := $(BN)/CMakeFiles/Spaghettify.dir
CXX ?= c++
CMAKE_ARGS := -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=OFF \
  -DCMAKE_C_COMPILER_LAUNCHER=$(abspath addpic.sh) -DCMAKE_CXX_COMPILER_LAUNCHER=$(abspath addpic.sh) -DNSO_BUILD=ON -DBUILD_TESTING=OFF
# A dev checkout reuses the sources its own build-cmake already fetched (no network); a fresh tree
# (the Ports tab build) lets CMake fetch them at the commits SpaghettiKart pins.
FC ?= $(SSA)/build-cmake/_deps
CMAKE_ARGS += $(foreach d,DR_LIBS:dr_libs IMGUI:imgui MONOCYPHER:monocypher PRISM:prism THREADPOOL:threadpool TINYXML2:tinyxml2 TOMLPLUSPLUS:tomlplusplus YAML-CPP:yaml-cpp,\
  $(if $(wildcard $(FC)/$(word 2,$(subst :, ,$(d)))-src/.),-DFETCHCONTENT_SOURCE_DIR_$(word 1,$(subst :, ,$(d)))=$(FC)/$(word 2,$(subst :, ,$(d)))-src))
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
        | sed 's/^[^ ]* //; s/ -MD .*//; s/ -o [^ ]*//; s/ -c [^ ]*//')
# The port's link line, minus its objects and output: libraries and system flags.
LIBS = $(shell ninja -C $(BN) -t commands Spaghettify | tail -1 | sed 's/ && cd .*//' | tr ' ' '\n' \
        | grep -E '^(/|_deps|torch|-l|libultraship)' | grep -v 'CMakeFiles/Spaghettify.dir\|/usr/bin/c++' | sed 's#^\(_deps\|torch\|libultraship\)#$(BN)/\1#' | tr '\n' ' ')

GAME_O = $(shell find $(OD) -name '*.c.o' 2>/dev/null)
PORT_O = $(shell find $(OD) -name '*.cpp.o' 2>/dev/null)

# This file is built with -O3 -Wall -Werror; the port's headers count as system headers
# (-isystem), so their own warnings do not stop the build.
$(B)/spaghettimod.o: spaghettimod.cpp ../nsomod.h
	@mkdir -p $(B)
	$(CXX) $(subst -I,-isystem ,$(FLAGS)) -I$(NSO) -fPIC -O3 -Wall -Werror -c $< -o $@

$(B)/libmk64game.so: $(GAME_O)
	@mkdir -p $(B)
	$(CXX) -shared -o $@ $^ -Wl,-soname,libmk64game.so -Wl,-z,relro -Wl,-Bsymbolic -Wl,--build-id=sha1 -lm

$(B)/libspaghettikartmod.so: $(B)/spaghettimod.o $(PORT_O) $(B)/libmk64game.so
	$(CXX) -shared -o $@ $(B)/spaghettimod.o $(PORT_O) -L$(B) -lmk64game -Wl,-rpath,'$$ORIGIN' \
	    -Wl,-Bsymbolic -Wl,-z,nodelete -Wl,--build-id=sha1 -pthread $(LIBS) -lGL -lX11 -lz

install: all
	mkdir -p ../../ports/N64/spaghettikart
	/bin/cp -f $(B)/libmk64game.so ../../ports/N64/spaghettikart/libmk64game.so
	/bin/cp -f $(B)/libspaghettikartmod.so ../../ports/N64/spaghettikart/libspaghettikartmod.so

clean:
	rm -rf $(B)

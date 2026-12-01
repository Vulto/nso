# embed/starship/Makefile - builds build/libstarshipmod.so + build/libsf64game.so
# (Starship, Star Fox 64) from a Starship tree with NSO's patches applied
# (patches/, applied by nso-build.sh; a dev checkout carries them as local
# changes): the port's own CMake build (build-nso, -fPIC) compiles everything,
# then its objects are re-linked here in two libraries:
#   libsf64game.so   every decompiled C object (the game's variables: a suspend
#                    point is this library's .data/.bss)
#   libstarshipmod.so libultraship, the port glue and starshipmod.cpp
#
#   make          configure + build the port (build-nso), then both libraries
#   make install  both libraries into ports/N64/starship (NSO's install folder for
#                 the port, the Star Fox 64 card), for a dev tree; sf64.o2r and
#                 starship.o2r stay in the save folder (n64.starship_dir)
#   make clean
SS  ?= ../../repos/n64/starship-src
NSO := $(abspath ../..)
SSA := $(abspath $(SS))
B   := build
BN  := $(SSA)/build-nso
OD  := $(BN)/CMakeFiles/Starship.dir
CXX ?= c++
DEPS := $(BN)/_deps
CMAKE_ARGS := -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=OFF \
  -DCMAKE_C_COMPILER_LAUNCHER=$(abspath addpic.sh) -DCMAKE_CXX_COMPILER_LAUNCHER=$(abspath addpic.sh) -DNSO_BUILD=ON -DBUILD_TESTING=OFF
# A dev checkout reuses the sources its own build-cmake already fetched (no network); a fresh tree
# (the Ports tab build) lets CMake fetch them at the commits Starship pins.
FC := $(SSA)/build-cmake/_deps
CMAKE_ARGS += $(foreach d,DR_LIBS:dr_libs IMGUI:imgui PRISM:prism THREADPOOL:threadpool TINYXML2:tinyxml2 YAML-CPP:yaml-cpp,\
  $(if $(wildcard $(FC)/$(word 2,$(subst :, ,$(d)))-src/.),-DFETCHCONTENT_SOURCE_DIR_$(word 1,$(subst :, ,$(d)))=$(FC)/$(word 2,$(subst :, ,$(d)))-src))
# more -D options (nso-build.sh: dr_libs from its pinned archive)
CMAKE_EXTRA ?=
CMAKE_ARGS += $(CMAKE_EXTRA)
JOBS ?=

.PHONY: all port install clean
all: port
	@$(MAKE) --no-print-directory $(B)/libstarshipmod.so

port:
	@test -f "$(SS)/CMakeLists.txt" || { echo "starship: missing $(SS)"; exit 1; }
	@test -f $(BN)/build.ninja || cmake -S $(SSA) -B $(BN) $(CMAKE_ARGS)
	ninja -C $(BN) $(if $(JOBS),-j$(JOBS)) Starship

# The port's own compile flags for its C++ files, minus the per-file parts.
FLAGS = $(shell ninja -C $(BN) -t commands Starship | grep 'src/port/Game.cpp' | head -1 \
        | sed 's/^[^ ]* //; s/ -MD .*//; s/ -o [^ ]*//; s/ -c [^ ]*//')
# The port's link line, minus its objects and output: libraries and system flags.
LIBS = $(shell ninja -C $(BN) -t commands Starship | tail -1 | sed 's/ && cd .*//' | tr ' ' '\n' \
        | grep -E '^(/|_deps|tools|-l|libultraship)' | grep -v 'CMakeFiles/Starship.dir\|/usr/bin/c++' | sed 's#^\(_deps\|tools\|libultraship\)#$(BN)/\1#' | tr '\n' ' ')

GAME_O = $(shell find $(OD) -name '*.c.o' 2>/dev/null)
PORT_O = $(shell find $(OD) -name '*.cpp.o' 2>/dev/null)

$(B)/starshipmod.o: starshipmod.cpp ../nsomod.h
	@mkdir -p $(B)
	$(CXX) $(FLAGS) -I$(NSO) -fPIC -c $< -o $@

$(B)/libsf64game.so: $(GAME_O)
	@mkdir -p $(B)
	$(CXX) -shared -o $@ $^ -Wl,-soname,libsf64game.so -Wl,-z,relro -Wl,-Bsymbolic -Wl,--build-id=sha1 -lm \
	    -Wl,--wrap=GameEngine_Malloc -Wl,--wrap=__osMotorAccess

$(B)/libstarshipmod.so: $(B)/starshipmod.o $(PORT_O) $(B)/libsf64game.so
	$(CXX) -shared -o $@ $(B)/starshipmod.o $(PORT_O) -L$(B) -lsf64game -Wl,-rpath,'$$ORIGIN' \
	    -Wl,-Bsymbolic -Wl,-z,nodelete -Wl,--build-id=sha1 -pthread $(LIBS) -lGL -lX11 -lz

install: all
	mkdir -p ../../ports/N64/starship
	/bin/cp -f $(B)/libsf64game.so ../../ports/N64/starship/libsf64game.so
	/bin/cp -f $(B)/libstarshipmod.so ../../ports/N64/starship/libstarshipmod.so

clean:
	rm -rf $(B)

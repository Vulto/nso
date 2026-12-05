# Build Lighthouse (Banjo-Kazooie) as an in-process NSO module.
# Produces build/libbkmemod.so from repos/n64/Lighthouse with NSO hooks.
#
# Usage:
#   make            # configure/build module (requires bk.o2r + libultraship)
#   make clean      # remove local build artifacts
#
# Prereqs (one-time, in repos/n64/Lighthouse):
#   git submodule update --init --recursive
#   # generate bk.o2r from roms/N64/Banjo-Kazooie (U) [!].z64 via Torch/extractor
LH ?= ../../../repos/n64/Lighthouse
B  := build
JOBS ?= $(shell nproc 2>/dev/null || echo 4)

.PHONY: all clean

all:
	@test -f "$(LH)/CMakeLists.txt" || { echo "bk: missing $(LH) (checkout Lighthouse source)"; exit 1; }
	@test -d "$(LH)/libultraship/src" || { echo "bk: run 'git -C $(LH) submodule update --init --recursive'"; exit 1; }
	cmake -S "$(LH)" -B "$(B)" -DCMAKE_BUILD_TYPE=Release -DENABLE_ASAN=OFF \
		-DDISABLE_LTO=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DENABLE_NETWORKING=OFF 2>&1 | tail -40
	cmake --build "$(B)" --target bkmemod_nsomod -j$(JOBS) 2>&1 | tail -120
	@test -f "$(B)/libbkmemod.so" || test -f ../../../systems/n64/bk/build/libbkmemod.so || { echo "bk: module not produced"; exit 1; }
	@echo "built libbkmemod.so"

clean:
	rm -rf "$(B)"

CC ?= cc
CFLAGS := -std=c23 -Wall -Wextra -Isrc -Wextra -Werror -O3
SRC := src/main.c src/menu_launcher.c src/n64pad.c src/jspad.c
HDRS := src/nso.h src/launch.h src/scrape.h src/systems/nes.h src/systems/snes.h \
	src/systems/n64.h src/systems/gamecube.h src/systems/megadrive.h src/savestate.h src/repos.h src/lang.h src/order.h \
	src/embed.h src/sfx.h src/menu_launcher.h embed/nsomod.h src/sort.h src/sortpanel.h src/gridlayout.h
HDRS += src/gamesel.h src/gamesel_ui.h src/hide.h src/fav.h src/covers.h src/sneslist.h src/syslist.h
HDRS += src/status.h src/statuspanel.h src/enteranim.h src/rewindanim.h src/rewind.h src/crtgeom.h src/crtparams.h src/n64pad.h
HDRS += src/update.h src/padmap.h src/padui.h src/jspad.h src/version.h src/version_ui.h src/sysstatus.h
HDRS += src/romid.h src/catpick.h src/portget.h src/portsrc.h src/portset.h
# built into nso (portsrc.h): the PC Ports tab builds SM64 and Star Fox 64 from them on the user's machine
HDRS += embed/nsomod.h embed/sm64/Makefile embed/sm64/sm64mod.c embed/sm64/sm64glue.c embed/sm64/reloc.h embed/sm64/nso-build.sh
HDRS += embed/starship/Makefile embed/starship/starshipmod.cpp embed/starship/addpic.sh embed/starship/nso-build.sh
HDRS += embed/spaghettikart/Makefile embed/spaghettikart/spaghettimod.cpp embed/spaghettikart/addpic.sh
HDRS += embed/spaghettikart/nsoheap.cpp embed/spaghettikart/nsoheap.h embed/spaghettikart/heap.syms
HDRS += embed/spaghettikart/nso_noextern.h
HDRS += embed/spaghettikart/nso-build.sh

ifeq ($(OS),Windows_NT)
WINCC := $(CC)
else
WINCC := x86_64-w64-mingw32-gcc
endif
# `make windows CC=...` overrides the cross compiler.
ifeq ($(origin CC),command line)
WINCC := $(CC)
endif

.PHONY: all linux windows embed check test clean release port-assets

all: linux

linux: nso nso-norumble.so

# Shared raylib (embed/nsomod.h): nso links raylib whole and exports raylib's API (and only it), so
# a port module calls NSO's own raylib / rlgl in NSO's GL context without linking raylib itself.
RAYLIB_INC ?= /usr/local/include
RAYLIB_DYNLIST := build-release/raylib.dynlist
RAYLIB_WHOLE := -Wl,--whole-archive -lraylib -Wl,--no-whole-archive
RAYLIB_EXPORT := -Wl,--dynamic-list=$(RAYLIB_DYNLIST)

$(RAYLIB_DYNLIST): tools/raylib-dynlist.sh $(RAYLIB_INC)/raylib.h $(RAYLIB_INC)/rlgl.h
	mkdir -p build-release
	sh tools/raylib-dynlist.sh $@ $(RAYLIB_INC)/raylib.h $(RAYLIB_INC)/rlgl.h

nso: $(SRC) $(HDRS) $(RAYLIB_DYNLIST)
	$(CC) $(CFLAGS) -pthread -o nso $(SRC) $(RAYLIB_WHOLE) $(RAYLIB_EXPORT) -lm -ldl -lX11 -lXtst -lXext

# Self-contained binary: NSO UI assets (fonts, system cards, icons, UI
# sounds) are embedded; scrapable game box arts/covers are not. raylib is
# linked statically. glibc, OpenGL and X11 stay dynamic. Dev `nso` is unchanged.
RELEASE_ASSETS := 	assets/fonts/NotoSansCJKkr-Regular.otf 	assets/fonts/SymbolsNerdFont-Regular.ttf 	assets/fonts/LICENSE-NotoSansCJK.txt 	assets/fonts/LICENSE-NerdFonts.txt 	assets/images/n64_controller.png 	assets/images/ui/download.png 	assets/images/ui/gamecube-lines.png 	assets/images/ui/gear.png 	assets/images/ui/gear1.png 	assets/images/ui/pad-gamecube.png 	assets/images/ui/pad-n64.png 	assets/images/ui/pad-nes.png 	assets/images/ui/pad-snes.png 	assets/images/systems/nes/nes.png 	assets/images/systems/snes/snes.png 	assets/images/systems/n64/n64.png 	assets/images/systems/gamecube/gamecube.png 	assets/images/systems/megadrive/megadrive.png 	assets/data/snes-titles.txt 	assets/data/gamecube-titles.txt 	assets/data/megadrive-titles.txt 	assets/sounds/navigate.ogg 	assets/sounds/click.ogg 	assets/sounds/pluck.ogg 	assets/sounds/coin.ogg 	assets/sounds/audio.ogg 	assets/sounds/snes_open.wav 	assets/sounds/nes_open.wav 	shaders/crtgeom.glsl

RELEASE_LIBS := -L/usr/local/lib -Wl,-Bstatic $(RAYLIB_WHOLE) -Wl,-Bdynamic $(RAYLIB_EXPORT) -lGL -lX11 -lXtst -lXext -lm -ldl -lpthread

build-release/assets.pack: Makefile tools/pack-assets.py $(RELEASE_ASSETS)
	mkdir -p build-release
	python3 tools/pack-assets.py $@ $(RELEASE_ASSETS)

build-release/assets-pack.o: tools/assets-pack.S build-release/assets.pack
	$(CC) -c -o $@ tools/assets-pack.S

VERSION ?= 0.2.1
RELEASE_NAME := nso-$(VERSION)-linux-x86_64

release: dist/$(RELEASE_NAME).tar.gz

dist/nso: $(SRC) $(HDRS) src/assetpack.c src/assetpack.h build-release/assets-pack.o $(RAYLIB_DYNLIST)
	mkdir -p dist
	$(CC) $(CFLAGS) -DNSO_RELEASE -DNSO_VERSION=\"$(VERSION)\" -pthread -o dist/nso $(SRC) src/assetpack.c 		build-release/assets-pack.o $(RELEASE_LIBS)

# Layout: nso, the bundled Mednafen, and nso-norumble.so (LD_PRELOAD when
# Rumble is off). Mednafen is built out-of-tree; copy the binary to
# build-release/mednafen first (see the release notes).
dist/$(RELEASE_NAME).tar.gz: dist/nso nso-norumble.so README.md CHANGELOG.md
	@test -x build-release/mednafen || { echo "make release: missing build-release/mednafen"; exit 1; }
	mkdir -p dist/$(RELEASE_NAME)
	cp -f dist/nso nso-norumble.so build-release/mednafen README.md CHANGELOG.md dist/$(RELEASE_NAME)/
	chmod +x dist/$(RELEASE_NAME)/nso dist/$(RELEASE_NAME)/mednafen
	tar -C dist -czf $@ $(RELEASE_NAME)
	@echo "Wrote $@"

# PC ports NSO gets ready by itself (src/portget.h). NSO never ships a port: the user's NSO downloads
# the port's official release from its own project, plus this asset, attached to the NSO release
# (vVERSION) next to the NSO tarball. It holds only NSO's own compatibility module (embed/<id>).
# SM64 and Star Fox 64 have no asset: NSO's module sources are built into nso (src/portsrc.h) and
# the user's NSO builds them with the port's official source (sm64ex, Starship) against the user's
# own ROM (portget.h "build" ports).
PORT_ASSETS := dist/ports/nso-compat-smb-linux-x86_64.tar.gz
port-assets: $(PORT_ASSETS)

dist/ports/nso-compat-smb-linux-x86_64.tar.gz: embed/smb/Makefile embed/smb/smbcompat.c embed/nsomod.h
	$(MAKE) -C embed/smb clean
	$(MAKE) -C embed/smb
	rm -rf dist/ports/smb && mkdir -p dist/ports/smb
	cp -f embed/smb/build/libnsosmb.so dist/ports/smb/
	tar -C dist/ports -czf $@ smb
	cd dist/ports && sha256sum $(notdir $@) > $(notdir $@).sha256
	@echo "Wrote $@"

# Preloaded into external games when Rumble is off (src/norumble.c).
nso-norumble.so: src/norumble.c
	$(CC) $(CFLAGS) -shared -fPIC -o $@ $<

# In-process modules: SMB Vanilla's compatibility module (embed/smb), Mega Man 3
# (repos/nes/mm3-recomp), SMW, Star Fox SNES recomp, sm64ex, and AeroGauge
# (repos/n64/aerogauge-recomp, which carries its NSO adapter), and Star Fox 64
# (Starship, embed/starship). Mario Kart 64 (embed/spaghettikart) is built only by its
# nso-build.sh (PC Ports tab), which patches a clean pinned source first.
embed:
	$(MAKE) -C embed/smb
	$(MAKE) -C embed/mm3
	$(MAKE) -C embed/smw
	cmake -S repos/snes/starfox-recomp -B repos/snes/starfox-recomp/build -DCMAKE_BUILD_TYPE=Release
	cmake --build repos/snes/starfox-recomp/build --target StarFoxNSOMod --parallel
	$(MAKE) -C embed/sm64 install
	$(MAKE) -C embed/starship install
	cmake -S repos/n64/aerogauge-recomp -B repos/n64/aerogauge-recomp/build -DCMAKE_BUILD_TYPE=Release
	cmake --build repos/n64/aerogauge-recomp/build --target aerogauge_nso --parallel

# Build SoH from source so Zelda's NSO save-state bridge is present.
soh-nso:
	cmake -S repos/n64/soh-src -B repos/n64/soh-src/build-cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
	cmake --build repos/n64/soh-src/build-cmake --target soh GenerateSohOtr --parallel 4
	cmake -E copy_if_different repos/n64/soh-src/build-cmake/soh/soh.o2r repos/n64/soh/soh.o2r

windows:
	$(WINCC) $(CFLAGS) -o nso.exe $(SRC) -lraylib -lopengl32 -lgdi32 -lwinmm -lpthread

# Unit tests only: headless, audio muted (no sound device is opened).
check: export SDL_AUDIODRIVER = dummy
check: export PULSE_SERVER = none
check: export ALSA_CONFIG_PATH = /dev/null
check: src/scrape_test.c src/scrape.h src/savestate_test.c src/savestate.h \
		src/repos_test.c src/repos.h tools/repo_sync.sh src/lang_test.c src/lang.h \
		src/launch_test.c src/launch.h src/input_test.c src/nso.h src/n64pad.h \
		src/order_test.c src/order.h src/gridlayout_test.c src/gridlayout.h src/embed_test.c src/embed.h embed/nsomod.h \
		src/sfx_test.c src/sfx.h src/sort_test.c src/sort.h src/catalog_test.c src/systems/nes.h \
		src/systems/snes.h src/systems/n64.h src/systems/gamecube.h src/systems/megadrive.h \
		embed/sm64/reloc_test.c embed/sm64/reloc.h src/padmap_test.c src/padmap.h \
		src/version_test.c src/version.h src/version_scan_test.c src/sysstatus_test.c src/sysstatus.h \
		src/update_test.c src/update.h
	$(CC) $(CFLAGS) -o scrape_test src/scrape_test.c
	./scrape_test
	$(CC) $(CFLAGS) -o romid_test src/romid_test.c
	./romid_test
	$(CC) $(CFLAGS) -o update_test src/update_test.c
	./update_test
	$(CC) $(CFLAGS) -o savestate_test src/savestate_test.c
	./savestate_test
	$(CC) $(CFLAGS) -o repos_test src/repos_test.c
	./repos_test
	$(CC) $(CFLAGS) -o portget_test src/portget_test.c
	./portget_test
	$(CC) $(CFLAGS) -o lang_test src/lang_test.c
	./lang_test
	$(CC) $(CFLAGS) -o launch_test src/launch_test.c -lm
	./launch_test
	$(CC) $(CFLAGS) -o input_test src/input_test.c
	./input_test
	$(CC) $(CFLAGS) -o order_test src/order_test.c
	./order_test
	$(CC) $(CFLAGS) -o gridlayout_test src/gridlayout_test.c -lm
	./gridlayout_test
	$(CC) $(CFLAGS) -o sort_test src/sort_test.c
	./sort_test
	$(CC) $(CFLAGS) -o catalog_test src/catalog_test.c
	./catalog_test
	$(CC) $(CFLAGS) -o gamesel_test src/gamesel_test.c
	./gamesel_test
	$(CC) $(CFLAGS) -o sneslist_test src/sneslist_test.c
	./sneslist_test
	$(CC) $(CFLAGS) -o hide_test src/hide_test.c
	./hide_test
	$(CC) $(CFLAGS) -o fav_test src/fav_test.c
	./fav_test
	$(CC) $(CFLAGS) -o covers_test src/covers_test.c
	./covers_test
	$(CC) $(CFLAGS) -o coverreveal_test src/coverreveal_test.c
	./coverreveal_test
	$(CC) $(CFLAGS) -o status_test src/status_test.c
	./status_test
	$(CC) $(CFLAGS) -o sysstatus_test src/sysstatus_test.c
	./sysstatus_test
	$(CC) $(CFLAGS) -o enteranim_test src/enteranim_test.c -lm
	./enteranim_test
	$(CC) $(CFLAGS) -o rewindanim_test src/rewindanim_test.c -lm
	./rewindanim_test
	$(CC) $(CFLAGS) -o hideanim_test src/hideanim_test.c -lm
	./hideanim_test
	$(CC) $(CFLAGS) -o embed_test src/embed_test.c -lm
	./embed_test
	$(CC) $(CFLAGS) -fPIC -shared -o sharedrl_testmod.so src/sharedrl_testmod.c
	# linked as dist/nso is (static raylib, its API exported); the dev nso uses libraylib.so if there is one
	$(CC) $(CFLAGS) -pthread -o sharedrl_test src/sharedrl_test.c $(RELEASE_LIBS)
	./sharedrl_test ./sharedrl_testmod.so
	nm -D --defined-only sharedrl_test | grep -qw rlDrawRenderBatchActive   # exports rlgl
	nm -D --defined-only sharedrl_test | grep -qw LoadRenderTexture         # and raylib
	! nm -D --defined-only sharedrl_test | grep -qw main                    # and nothing of its own
	$(CC) $(CFLAGS) -o sfx_test src/sfx_test.c -lraylib -lm
	./sfx_test
	$(CC) $(CFLAGS) -o sm64reloc_test embed/sm64/reloc_test.c
	./sm64reloc_test
	$(CC) $(CFLAGS) -o padmap_test src/padmap_test.c
	./padmap_test
	$(CC) $(CFLAGS) -o crtparams_test src/crtparams_test.c -lm
	./crtparams_test
	$(CC) $(CFLAGS) -o portset_test src/portset_test.c
	./portset_test
	$(CC) $(CFLAGS) -o version_test src/version_test.c
	./version_test
	$(CC) $(CFLAGS) -o version_scan_test src/version_scan_test.c
	./version_scan_test

check: src/gamesel_test.c src/gamesel.h tools/game_install.sh src/sneslist_test.c src/sneslist.h src/syslist.h assets/data/snes-titles.txt assets/data/gamecube-titles.txt assets/data/megadrive-titles.txt src/hide_test.c src/hide.h src/fav_test.c src/fav.h src/covers_test.c src/covers.h src/coverreveal_test.c src/coverreveal.h
check: src/romid_test.c src/romid.h src/catpick.h src/portget_test.c src/portget.h
check: $(RAYLIB_DYNLIST) src/sharedrl_test.c src/sharedrl_testmod.c
check: src/crtparams_test.c src/crtparams.h src/portset_test.c src/portset.h src/status_test.c src/status.h src/sysstatus_test.c src/sysstatus.h src/enteranim_test.c src/enteranim.h src/rewindanim_test.c src/rewindanim.h src/hideanim_test.c src/hideanim.h

# Tests, then build and open NSO on DISPLAY=:1 (a copy already open there is closed first).
test: check nso nso-norumble.so
	@for p in $$(pgrep -x nso); do \
		if tr '\0' '\n' < /proc/$$p/environ 2>/dev/null | grep -qx 'DISPLAY=:1'; then kill $$p; fi; \
	done; sleep 1
	DISPLAY=:1 setsid nohup ./nso >/dev/null 2>&1 </dev/null &

clean:
	rm -f nso nso.exe nso-norumble.so scrape_test romid_test update_test savestate_test repos_test portget_test lang_test launch_test input_test order_test gridlayout_test embed_test sfx_test sm64reloc_test sort_test catalog_test gamesel_test sneslist_test hide_test fav_test covers_test coverreveal_test status_test enteranim_test rewindanim_test hideanim_test padmap_test crtparams_test portset_test version_test version_scan_test sysstatus_test sharedrl_test sharedrl_testmod.so
	rm -rf build-release dist/nso

.PHONY: embed soh-nso windows test clean release

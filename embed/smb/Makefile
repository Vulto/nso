# embed/smb/Makefile - builds build/libnsosmb.so, NSO's compatibility layer for the official
# SMB Vanilla Linux release (smbcompat.c: NSO's own code only; nothing of SMB Vanilla is
# compiled in or shipped). NSO downloads that release itself (src/portget.h).
#
#   make          build/libnsosmb.so
#   make install  copy it into ports/NES/smb (NSO's install folder for the port), for a dev tree
#   make clean
CC ?= cc
B  := build
CFLAGS_SMB := -std=gnu17 -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden

all: $(B)/libnsosmb.so

$(B):
	mkdir -p $(B)

# SDL3 headers only (types and declarations); the library is the game's, not linked here.
$(B)/libnsosmb.so: smbcompat.c ../nsomod.h | $(B)
	$(CC) $(CFLAGS_SMB) -shared -s -o $@ smbcompat.c -ldl

install: $(B)/libnsosmb.so
	mkdir -p ../../ports/NES/smb
	cp -f $(B)/libnsosmb.so ../../ports/NES/smb/libnsosmb.so

clean:
	rm -rf $(B)

.PHONY: all install clean

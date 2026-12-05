# systems/nes/smb - NSO's compatibility module for SMB Vanilla

`build/libnsosmb.so` (from `smbcompat.c`, NSO's own code) lets NSO play the
**official SMB Vanilla 0.1.0 Linux release**
(<https://codeberg.org/dannysp/SMB-Vanilla/releases>, `smb-vanilla-linux-x64_0.1.0.tar.gz`,
by Danny Spencer) inside NSO's window. NSO never ships SMB Vanilla, in source or
compiled form: when the user gets the port ready (PC Ports tab, A, or
"Play as: PC port"), NSO downloads that release from Codeberg (sha256
`f049617a31d111c24c25e6012e018f50445d57b4518411d2142ab5ee4ca5a6ef`), unpacks it
unchanged into `systems/nes/smb/`, and downloads this module next to it
(`src/portget.h`). The release needs SDL3 on the system.

## How it works

One file, two roles:

- **In NSO** it is a nsomod module (`systems/nsomod.h`). `init()` writes
  `systems/nes/smb/run/smbvanilla.ini` (software renderer, scale 1, NSO's sample rate,
  fixed keys) and starts `smbvanilla <the user's ROM>` with this file in
  `LD_PRELOAD`, SDL's dummy video and audio drivers, and a shared memory block.
- **In smbvanilla** it replaces the SDL3 calls of the game's software path:
  `SDL_PollEvent` (NSO's pad as key presses), `SDL_BlitSurfaceScaled` (the
  256x240 frame is copied out), `SDL_UpdateWindowSurface` (end of a frame: the
  game waits there for NSO's next request), `SDL_PutAudioStreamData` /
  `SDL_GetAudioStreamQueued` (samples go to NSO), `SDL_Delay` (NSO paces the
  frames), `SDL_CreateWindow` (hidden) and `SDL_GL_CreateContext` (none).
  Between two frames NSO can also save or load the game's state: CPU RAM
  0x800, PPU RAM 0x4000 and the PPU flags of the game's `SMB_STATE`, found
  through the binary's own symbol table; the layout is that of the 0.1.0 build,
  which the module checks by its GNU build ID
  (`c44d6fc5c765da4746367b12c7558373aadfd051`) before attaching.

That gives NSO's Suspend Menu, suspend points (`saves/nes/smb`), CRT Geometry,
and the rewind / fast-forward screen (one snapshot per frame, `nsomod_snapshot`).

## ROM

Never copied or committed. NSO finds it under `roms/NES/` by its SHA-1
(ea343f4e445a9050d4b4fbac2c77d0693b1d0922, 40976 bytes; `src/portget.h`) and
passes its path to the game, which only reads it. Otherwise `config/nso.cfg`
may name it, if it is that file: `nes.smb_rom=...`.

## Build and release asset

    make -C systems/nes/smb            # build/libnsosmb.so (SDL3 headers needed to build)
    make -C systems/nes/smb install    # copy it into systems/nes/smb (dev tree)
    make port-assets             # dist/ports/nso-compat-smb-linux-x86_64.tar.gz (+ .sha256)

Attach the asset to the NSO release vX.Y.Z; NSO fetches it from
`https://github.com/Vulto/nso/releases/download/vX.Y.Z/`
(`NSO_PORTS_URL` overrides that prefix, e.g. a `file://` tree for tests).
A new SMB Vanilla release means a new URL, sha256, build ID and, if its
`struct SMB_state` changed, new offsets in `smbcompat.c`.

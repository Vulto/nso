# systems/n64/bk — Banjo-Kazooie (Lighthouse) inside NSO

`libbkmemod.so` runs the Lighthouse (Banjo-Kazooie PC port, `repos/n64/Lighthouse`)
recomp in NSO's window through `systems/nsomod.h`. The port's source is adapted
in-place under `repos/n64/Lighthouse` (nsomod hooks/target), similar to 2Ship2Harkinian.

- **ROM / data:** `config/nso.cfg` key `n64.bk_data` points to a directory
  containing `bk.o2r` (and optionally game assets/config). The base game ROM
  `roms/N64/Banjo-Kazooie (U) [!].z64` must be extracted to `bk.o2r`
  (Torch) before first run.
- **Build:** `make` builds `systems/n64/bk/build/libbkmemod.so` via the Lighthouse
  CMake tree (nsomod target).
- **Suspend states:** saved in `saves/n64/bk` via NSO's shared overlay when the
  module provides state callbacks.

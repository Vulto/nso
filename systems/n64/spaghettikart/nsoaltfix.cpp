/* NSO: Mario Kart 64 module. When AlternateAssets is on, NsoRes::SetAltAssets sets the
 * internal gAlt flag, and NsoRes::RawPointer / NsoRes::LoadResource then ask the
 * ResourceManager before reading the resource themselves. The raylib ResourceLoader has
 * no factory for Texture (0x4F544558), DisplayList (0x4F444C54) or Vertex (0x4F565458),
 * so it logs "NsoRes: no factory" and returns null; NsoRes reads the file afterwards.
 * The failed lookup is not cached, so the log repeats every frame and drops the game to
 * about 10 FPS.
 *
 * This link wrapper ignores the request to set gAlt, so it stays false. NsoRes then reads
 * those binaries itself first, including XML display lists, and does not ask the manager.
 * There are no alt/ files in mk64.o2r or spaghetti.o2r, and the mods folder is empty, so
 * the normal file is the one that should load. Linked with:
 *   -Wl,--wrap=_ZN6NsoRes12SetAltAssetsEb
 */
extern "C" void nso_keep_own_resource_reader(bool enabled)
    asm("__wrap__ZN6NsoRes12SetAltAssetsEb");

extern "C" void nso_keep_own_resource_reader(bool enabled) {
    (void)enabled;
}

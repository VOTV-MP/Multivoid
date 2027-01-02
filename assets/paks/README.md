# assets/paks: the starter-skin paks and the walkie-talkie

The release zip's `pak\` route is filled from here by `.github/ci/package.ps1` (included
automatically when the directory is non-empty). The contents are committed; see Tracking below
for why. Expected contents: one bundle pak carrying the four starter scientists the mod assigns
randomly to a new identity:

```
scientists.pak     (walter_v1sc + sci_v1sc + rvi_scientist_v1sc + luther_v1sc)
```

Beside it `walkie.pak` holds the meshes of the walkie-talkie, switched on, switched off, empty and open with either battery, with
their textures and material instances, a display for each level of the gauge among them (`coop/items/walkie_rows`); they are static
meshes, which the skin list passes over. Where the model comes from is in `THIRD-PARTY-NOTICES.md`, and the scripts that draw them are in `source/` (below).

`signal_module.pak` holds the mesh of the signal module and the two materials of its lamp, all of our own making.

The mod lists the skins the game's asset list holds under `/Game/Mods/VOTVCoop` and never keys on a pak's
file name, since assets resolve by their internal paths; the one place the name `scientists.pak` is read is the
starter roll of a new identity (`skin_registry.cpp`). Rebuild the bundle from the four single-skin paks with repak
(UE4 pak V11, mount `../../../`, Zlib):

```
repak unpack -o un_<name> <name>.pak      # each source pak
# merge the four trees into one directory
repak pack -m "../../../" --version V11 -p 0 --compression Zlib <dir> scientists.pak
```

**Compress it.** The uncompressed pak is 5.2x larger for nothing: 14 338 232 bytes uncompressed
against 2 762 849 with Zlib, unpack-compare byte-identical, and both peers load skins from the
compressed pak. UE mounts a Zlib pak natively; nothing in the mod's code
sees the difference.

**Why it was that large, and the deeper fix, not done.** The meshes are 90-200 KB each; the whole
cost is the textures, stored as uncompressed BGRA8. Three are exactly 4 MiB (1024x1024x4) and one
is 1 MiB (512x512x4), for Half-Life-era art. The skin converter should emit a
block-compressed format (BC1/DXT1 is 8:1 on an opaque diffuse, BC7 4:1); that would cut the
payload again and cut GPU memory at runtime, which Zlib does not, since a compressed pak still
decompresses to 4 MiB per texture in VRAM. Zlib is the packaging fix; the texture format is the
asset fix.

## The sources of walkie.pak and signal_module.pak

The meshes and textures of the walkie-talkie and the tower module are drawn by these Python scripts (NumPy and Pillow).
`radio.py` builds the walkie-talkie and its screens, `relay.py` the module; `cook_radio.py` and `cook_relay.py` write the
paks. The writers (`cooklib.py`, `pkg.py`, `ua.py`, `smesh.py`, `pak.py`) take the game's own cooked assets as format
templates, read out of the game's pak (`pakx.py`, `pakls.py`), and replace the mesh and pixel data.

```
export VOTV_PAK=".../VotV/Content/Paks/VotV-WindowsNoEditor.pak"   # the game, 0.9.0n
python3 assets/paks/source/cook_radio.py <empty dir> assets/paks/walkie.pak
python3 assets/paks/source/cook_relay.py <another empty dir> assets/paks/signal_module.pak
```

On the machine they were made on, these two commands give the committed paks byte for byte.

## Tracking

The binaries are tracked. They were untracked once as public-repo caution for game-derived
meshes, and the caution bought less than it appeared to: these exact bytes are in every public
release archive already. What the ignore actually cost was the automated release. The release
workflow publishes from a GitHub runner whose fresh checkout had no paks, so the packaging step,
which fails closed on a missing pak, made the lane unusable. Tracking them is what makes a tagged
release publishable without a human assembling the zip on a stocked machine.

Worth stating once: git history is permanent. A release asset can be replaced or deleted; a
committed blob stays reachable.

If this directory is ever emptied, restock from any dev install
(`Game_0.9.0n_HOST/WindowsNoEditor/VotV/Content/Paks/LogicMods/multivoid/`) or rebuild from the
model sources with the converter.

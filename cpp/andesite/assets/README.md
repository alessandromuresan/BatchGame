# Andesite Sun assets

- `characters/SK_*.glb` come from the original project's `SourceArt/Generated`. Its
  `Scripts/Tools/generate_characters.py` builds them on the Quaternius rig: low-poly segmented
  parts, each rigidly bound to one bone, with vertex colours. These are the PC's models.
  The recipes are in `../art/characters`; `tools/psx_models.py` builds the PlayStation's
  coarser variants from them.
- `textures/*.ppm` are the floors and walls, made by `tools/psx_scenery.py` for both versions.
- `animations/UAL1_Standard.glb` and `UAL2_Standard.glb` are the Quaternius Universal Animation
  Library 1 and 2, CC0 (see `Quaternius-License.txt`). They supply the shared 65-joint skeleton
  and every clip named in `data/characters.json`.

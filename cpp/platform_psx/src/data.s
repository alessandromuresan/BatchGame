# The tuning data, inside the executable. In GameData::FileNames order.
.macro file name, path
    .global \name\()_begin
    .global \name\()_end
\name\()_begin:
    .incbin "\path"
\name\()_end:
.endm

.section .rodata.tuning, "a"
file data_characters, "characters.json"
file data_abilities, "abilities.json"
file data_levels, "levels.json"
file data_items, "items.json"
file data_progression, "progression.json"
file data_npcs, "npcs.json"
file data_demo, "demo.json"
file data_sounds, "sounds.json"

# The low-poly characters and their animations (tools/psx_models.py).
.section .rodata.models, "a"
.balign 4
file data_models, "characters.bin"

# The props and the textures (tools/psx_scenery.py).
.balign 4
file data_scenery, "scenery.bin"
.balign 4
file data_textures, "textures.bin"

# The letters (tools/psx_font.py).
.balign 4
file data_font, "font.bin"

# Sound

`sfx/` holds the original game's sound effects: CC0 packs from OpenGameArt, credited in
`sfx/CREDITS.md`. The file name says when a sound plays: event `Hero.Attack` plays
`Hero_Attack.wav`, or one of its variants `Hero_Attack_2.wav` .. `_8.wav` at random.
`andesite/data/sounds.json` sets each event's volume and pitch range.

`music/` is not in git. Put `Music.wav` there (it plays everywhere). More specific tracks win
where they apply: `Music_Hub.wav`, `Music_<Level>.wav`, `Music_<Level>_Dungeon.wav`,
`Music_Boss.wav` and `Music_Boss_Humbaba.wav`. Loops cross-fade over 2 s.

Only PCM or float `.wav` files are read (8/16/24/32-bit, mono or stereo, any rate).

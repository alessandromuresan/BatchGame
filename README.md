# BatchGame

A prototype of a Quake 3-style event-driven engine in .NET 10. Every input (keys, pointer,
network packets, and time itself) enters through one choke point, the **ledger**, so any machine
can be recorded to a **journal** and replayed exactly. The test game is a top-down shooter made of circles,
played over UDP with an authoritative server and client-side prediction.

## Layers

```
CLIENT                                                SERVER
 SdlPlatform / BotInput ─┐                             UdpTransport ─┐
 UdpTransport ───────────┤ IEventProducer              (packets)     │ IEventProducer
                         ▼                                           ▼
             LiveEventSource ─(journal)          LiveEventSource ─(journal)
                         ▼ FrameEventBuffer (ledger)                 ▼
     ICommandMapper ─→ GameClient<TCommand> ──commands──→ GameServer<TCommand>
     (bindings)          │ predict / reconcile             │ fixed ticks, queues
                         ▼                                 ▼
            IClientGame + IGameView ←──────snapshots── IServerSimulation
                         ▼
                    IRenderer (SdlPlatform)
```

| Project | Role | May use OS / SDL? |
|---|---|---|
| `BatchGame.Engine` | Ledger, journal, generic client/server, interfaces | No (banned-API analyzer) |
| `BatchGame.Shooter` | Commands, mapper, simulation, snapshot format, view, bot | No (banned-API analyzer) |
| `BatchGame.Platform.Sdl` | Window, input → engine `Key`s, renderer | SDL only, never exposed |
| `BatchGame.Platform.Os` | `SystemClock`, `UdpTransport` | Yes |
| `BatchGame.App` | Composition root: wires concrete types to interfaces | Yes |
| `tests/BatchGame.Tests` | Headless sessions over `LoopbackNetwork` with a manual clock | No |

The engine is generic over `TCommand : unmanaged` and treats snapshots as opaque bytes, so nothing in
it is shooter-specific. `BannedSymbols.txt` turns any use of `Stopwatch`, `DateTime.Now`,
`Environment.TickCount`, `Random` or `Guid.NewGuid` in the engine or game into a build error.

## Running

```sh
dotnet run --project src/BatchGame.App -- host --bots 3          # play: WASD/arrows move, mouse aims, click/space fires, Esc quits
dotnet run --project src/BatchGame.App -- server --port 27960    # dedicated, headless
dotnet run --project src/BatchGame.App -- client --connect 192.168.1.10:27960

dotnet run --project src/BatchGame.App -- host --bots 3 --record match   # writes match.server.bgj + match.client.bgj
dotnet run --project src/BatchGame.App -- replay-server match.server.bgj # headless, prints the same final hash
dotnet run --project src/BatchGame.App -- replay-client match.client.bgj # rewatch from the client's own ledger

dotnet test
```

## C++ port (`cpp/`)

The same architecture in C++20, with the simulation written as templates over its scalar type.
The game ships with `Fixed<12>` (20.12 fixed point in an `int32`) and **no floating point anywhere
in the simulation**. The tests also instantiate everything with `float`.

- `bg::Fixed<F>` and `bg::FixedWide<F>`: squared lengths and distances use the 64-bit wide type,
  because 960² already overflows 20.12. Overflow and division by zero throw in debug builds.
  `ScalarOps<S>` holds the few operations that differ per type: `sqrt`, quarter-pixel snapping,
  wire quantization, and conversion to float for rendering only.
- `ShooterSimulation<S>`, `stepPlayer<S>`, `ShooterSnapshot<S>`, `ShooterClientGame<S>` and `BotInput<S>`
  are all templated. Prediction runs in `S`, so the client predicts with exactly the server's integer math.
- Every gameplay test runs on both `Fixed12` and `float` (`TEST_CASE_TEMPLATE`), and `test_cross.cpp`
  runs identical sessions on both and compares them: movement within 1 px, identical kills,
  distinct state hashes.
- `cmake/DeterminismLint.cmake` (a CTest test) fails the build if engine or simulation files mention
  `float`, `double`, clocks, `rand` or exceptions. It replaces the .NET banned-API analyzer.
- **No exceptions in portable code** (it is meant to run on the PlayStation 1 too). Functions that can
  fail return a `bg::Error` and fill a result the caller provides: `Error load(Input, Thing* result)`.
  Bugs are `BG_ASSERT`s. The platform layers, the executables and the journal reader still throw.
- `bg::FixedVector<T, N>` is a vector with inline storage and a fixed capacity. Items, bags, belts and
  vendor stock use it; `DataLimits` has the capacities, and loading refuses tuning beyond them.
- **Solo play without a server.** `andesite solo` runs the simulation in the same process and calls it
  directly: no packets, no prediction, one copy of the world. This is how the PlayStation 1 build will
  work. The controller, view, UI and sound read a `GameState`, which either `ClientGame` (network) or
  `LocalGame` (solo) provides. A test checks that the same commands give the same game, tick by tick,
  both ways. Only the region the hero is in is loaded: the others are generated again from the seed,
  and remember what changed (24 bytes per living enemy, everything about a boss, items on the ground).
  `--record NAME` writes `NAME.solo.bgj`, and `andesite replay-solo` replays it.
- **3D.** The engine's `IRenderer` is a 3D renderer: upload meshes once (`bg::gfx::meshes` has box,
  cylinder and sphere), then draw them each frame with a model matrix, colour and emissive amount,
  under an orthographic or perspective `bg::gfx::Camera`, with depth testing and one directional light.
  It also draws x-ray silhouettes for things hidden behind walls, and a 2D overlay in screen pixels
  for the HUD. `bg_platform_sdl` implements it with OpenGL 3.3 core and loads its own GL functions
  through SDL, so there are no extra dependencies. `bg::Vec3<S>` is the simulation-side 3D vector,
  on the same scalar template as `Vec2<S>`.
- **The shooter in 3D.** Players are cylinders on an isometric checkerboard arena with walls.
  The simulation stays 2D on the ground plane. Walls are level data in `rules.hpp`, shared by the
  server and client prediction: players slide along them, bullets stop at them, spawns avoid them
  and bots only fire when they have line of sight.
- **Input through the camera.** `IsoProjection` is presentation code and does the float math.
  It converts the pointer pixel to the world point where shots fly, and screen-relative WASD to world
  directions. The mapper sees it only through the integer `IViewProjection` interface, so commands
  are still plain world integers and the server is unchanged. Bots aim through the same projection.
- **Networking.** Every snapshot is XOR-delta encoded against the newest one the client has
  acknowledged, then run-length encoded, so unchanged state costs almost nothing. Snapshots can be
  up to 64 KB and are split across packets. The game sets how often they are sent.
  Each connection also has a reliable, ordered message stream in both directions, carried inside
  the regular packets. Receivers keep segments that arrive early and report gaps, so only missing
  bytes are resent. It is for one-shot actions (buy, equip, spend a point) and large transfers
  (a character save, inventory contents) that must arrive exactly once. Clients and servers check
  a protocol version. The loopback test network can simulate seeded latency, jitter, loss and
  duplication.
- **ARPG building blocks.** Fixed-point `sin`, `cos` and `atan2` use pure integer maths.
  `bg/grid.hpp` has 8-way A* on an occupancy grid with a fixed tie-break order, no corner cutting,
  and partial paths to the closest reachable cell, plus line of sight, path smoothing and
  nearest-open-cell search. `bg::SpatialGrid<S>` answers "who is near here" queries in id order.
- SDL2 2.30.9 and doctest are downloaded at configure time. SDL stays private to `bg_platform_sdl`.
  The window paces itself to the display's refresh rate instead of relying on SDL vsync, which
  behaved differently on every Windows backend.

```sh
cmake -S cpp -B cpp/build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBATCHGAME_BUILD_SHOOTER=ON
cmake --build cpp/build
ctest --test-dir cpp/build --output-on-failure
cpp/build/batchgame host --bots 3                       # same modes and flags as the .NET app
cpp/build/batchgame host --bots 3 --record match
cpp/build/batchgame replay-server match.server.bgj
```

Or run `powershell -ExecutionPolicy Bypass -File cpp/build.ps1 [-Config Release] [-Test]`. It deletes
`cpp/build` entirely (keeping `saves/` and `settings.ini`, which the game stores beside the program),
then configures and builds with GCC and Ninja. If cmake or ninja are missing, it installs them into `cpp/.tools`.
The shooter executable, `batchgame`, is only built on request (`-DBATCHGAME_BUILD_SHOOTER=ON`, or
`-Shooter` for the script); the shooter library and its tests are always built, since they exercise the engine.

Tested with MinGW-w64 GCC 12.2 (everything) and MSVC 19.52 (engine, game and tests).

### PlayStation 1 (`cpp/platform_psx/`)

A test disc that runs the real Andesite simulation on a PlayStation 1, with low-poly animated
characters and scenery, and can show how long a tick takes and how much memory is used. It needs [PSn00bSDK](https://github.com/Lameguy64/PSn00bSDK)
0.24 (its release includes the compiler), and makes `andesite.bin` and `andesite.cue`:

```sh
cmake -S cpp/platform_psx -B cpp/build-psx -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=<PSn00bSDK>/lib/libpsn00b/cmake/sdk.cmake
cmake --build cpp/build-psx
```

D-pad: walk. Cross: attack the nearest enemy, walking up to it (hold to go on). Square, Circle, Triangle: skills.
R1: pick up, talk, walking there. Select: the map. L1 and one of the four: drink from the belt. Start: items, character, saving and leaving.
For testing, L2: timings and memory on the screen; L2 held and Select: the next region.
Until a button is pressed the hero cannot die. `-DANDESITE_TOUR=ON` makes a disc that plays by itself,
three seconds in every region, and logs the timings to the debug console.

- `std/` is the part of the C++ standard library the simulation needs (the SDK has no containers).
- `src/gte.hpp` drives the geometry coprocessor directly. The SDK's own library for it (`psxgte`) is
  not linked, because parts of it come from Sony's.
- **Characters.** `tools/psx_models.py` builds coarser variants (90 to 200 faces) of the same recipes the
  PC's models came from (`andesite/art/characters`), and samples the animation clips they use, into
  `models/characters.bin`. The PC keeps drawing its own `assets/characters/*.glb`. Run it (plain Python,
  no packages) after changing a recipe, a clip name or a mesh in `characters.json`; a test compares the
  result with the data and with the PC's animation code. `"low": {...}` on a recipe's part says how to
  treat it: `"keep": true`, `"drop": true`, or a field to replace.
- `src/characters.cpp` picks the clips by the PC's rules, blends between keys, and draws with the
  geometry coprocessor: one matrix and one light direction per bone, flat-shaded quads and triangles.
- **Scenery.** `tools/psx_scenery.py` builds the props (5 to 40 faces each) and four 128x128 4-bit
  textures into `models/scenery.bin` and `models/textures.bin`; the PC still builds its props from basic
  shapes, but shares the textures (`andesite/assets/textures/*.ppm`). `src/scenery.cpp` draws them, tinted with each region's theme. Floors and walls are tiles of
  500 uu, lit at their corners by the hero's light, the torches and the portals. As the camera looks
  one way only, the two walls nearest to it are left out: they would hide the hero.
- **Effects.** `src/effects.cpp` draws projectiles, spells, impacts and the boss's charge warning as light:
  untextured primitives that the GPU adds to what is behind them. Kinds, sizes and timing are the PC's;
  the charge lane also fills up to show how much time is left.
- **Display.** `src/hud.cpp` shows what the PC's does, by its rules: life, mana, experience, the skills with
  their cooldowns, the boss's life or that of the enemy an attack would go to, and messages. Wounded
  enemies also have a small bar over them, as a pad has no pointer to ask with. `tools/psx_font.py`
  turns the engine's font (`engine/src/font.cpp`) into `models/font.bin`; run it after changing a letter.
- **Menus.** `src/menus.cpp` has the inventory, the character and the shop, with a cursor in place of the
  pointer. The game stands still while one is open; what they ask for goes to the simulation as the same
  requests (`ClientRequest`) the PC sends.
- **Controls.** `src/controls.cpp` steers by hand and walks up to a target by the PC controller's rules.
  It looks for a way around obstacles on a small piece of the navigation grid: the whole region would
  take longer than a frame.
- **Map.** `src/automap.cpp` draws the walls of what the hero has seen, the portals and the people.
- **Saving.** `src/card.cpp` keeps three characters on the memory card in slot 1, in the PC's save format.
  Each has two copies with checksums and a save replaces the older, so a card pulled out while it is
  written loses one save at most. The game saves on travelling, on leaving and from the menu.
- **Sound.** All effects lie in the sound chip's memory from the start (`tools/psx_sounds.py` makes
  `models/sounds.bin`; run it after changing one), and `src/director.cpp` plays them by the PC's rules.
  The song is an audio track of the disc.
- **Light.** Lamps (the hero's, torches, portals, spells, the boss's glow) light the corners of floors and
  walls, and each character as a whole. Shadows are soft spots on the ground, away from the hero's lamp;
  the biome's fog is a haze over the far half of the picture. No bloom and no cast shadows.
- **Reports.** `src/report.cpp` keeps a log in memory and shows it as QR codes: from the menu (Start, Game,
  Log), and by itself when a check fails, at a CPU exception, or after 20 seconds without a frame. X: next
  code, Square: larger squares, Triangle: as plain text. The codes hold plain text; paste them one after
  the other into a file and `tools/psx_where.py` turns the addresses into lines of source, given the
  `.elf` of the commit in the report's first line (+ = with uncommitted changes, so commit before burning).
  To try it, open the log and press L2 + Triangle (crash) or L2 + Square (freeze).
- The disc runs at 60 frames a second, or at a steady 30 (two ticks each) when a frame needs longer.
- The tuning JSON is embedded in the executable; `GameData::parse` reads it without a file system.

## Andesite Sun port (`cpp/andesite/`)

Andesite Sun is an isometric action RPG first written in Unreal Engine 5. This is a port of its
gameplay onto this engine, built as the `andesite` executable. Its simulation is written on the
same scalar template as the shooter, so it runs in fixed point and contains no floats.

- **Data.** `andesite/data/` holds the original's tuning JSON, unchanged. `bg/json.hpp` reads
  numbers as exact decimals, and the simulation converts them to its scalar with
  `ScalarOps::ratio`. As a result, `0.35` is the same value on every machine. The server sends a
  hash of the data in its Welcome message, so a client running different data notices.
- **World.** The original's area generator is ported to integer-only code:
  - random-walk outdoor caves with entrances and set dressing;
  - dungeons of rooms joined by 2-wide corridors, with pillars, clutter, torches and a boss room;
  - enemy groups placed at least `GroupSpacing` apart.

  Its UE automation tests are ported too (100 seeds each). `World` lays out the hub and every
  level's outdoor area and dungeons, with the same portals as the original. Every machine builds it
  from the world seed, which arrives in the reliable Welcome message; it never crosses the network
  itself. Positions are region-local, so fixed point keeps its full precision.
- **Movement.** Each region has an integer nav grid (100 uu cells) with obstacles grown by the
  character radius, plus collision circles for props. As in the original, the client-side
  controller does the work:
  - click or hold to walk, with A* on the nav grid and the path smoothed;
  - corners rounded (90 uu) and the walking direction smoothed;
  - it sends a direction each tick.

  Server and prediction share `stepHero<S>`: they walk the hero, then push it out of walls and
  props, so it slides along them. A travel counter in each command makes moves sent before a
  teleport harmless. Stepping into a portal travels like the original's trigger volumes.
- **Combat.** `simulation.hpp` and `combat.hpp` replace the original's GAS setup:
  - attributes (life, mana, mana regen, bonus damage, armor);
  - the hero's primary attack and the Firebolt, Heal and Nova skills, with mana costs, cooldowns,
    rank scaling and armor mitigation (`ArmorScale`);
  - no combat in town.

  Enemies are placed from each level's weighted table in packs, as the original did. Their AI is
  ported from its AI controllers:
  - they think every 0.2 s and pick the nearest hero in aggro range;
  - they keep it within a 1.5x leash;
  - they attack when in range and in sight, and otherwise chase along A* paths.

  The boss telegraphs and runs its charge down a lane, throwing heroes aside. It also summons
  minions. Killing it opens a portal home. Regions without heroes sleep after 4 s. Dead heroes
  respawn in town after 3 s.

  Commands carry ability requests: a sequence number, a slot, and a target point or entity. Each
  command repeats the latest request, so a lost packet only delays it. The controller ports the
  original's input:
  - click an enemy to walk up and attack it; hold to keep attacking;
  - right click casts the selected skill; F1-F8 select one.

  The snapshot carries the enemies, projectiles and effects in the viewer's region, everyone's
  life and mana, and the viewer's own cooldowns.
- **View.** `andesite/view.hpp` rebuilds each region from UE basic shapes, as the original's
  region actor did, and uses the original's camera (1600 uu boom, pitch -55, yaw 45, 45 degree FOV).
  Ground items are small blocks in their base's colour. Ciotin and his helper stand in town.
- **Characters.** `andesite/assets/` holds the original's generated characters and the Quaternius
  animation libraries (CC0). The engine reads them with its own `.glb` loader (`bg/gltf.hpp`) and
  plays them with `bg/skeleton.hpp`: a skeleton, clips bound to it by joint name, and joint
  matrices.
  - The renderer skins each vertex to one joint (`drawSkinned`), as the generated parts are rigid.
  - `andesite/character_art.hpp` ports the original's animation rules. Clips switch at once.
    Locomotion follows the speed: Idle, Move scaled by `MoveAnimSpeed`, and Run. One-shot actions
    come from the snapshot's action sequence. Death holds its last frame.
- **Lighting.** `IRenderer::setLighting` lights a frame the way UE does:
  - UE's default lit shading: Lambert diffuse and GGX specular, set per draw with
    `setSurface` (roughness, specular, metallic, whether it casts shadows);
  - inverse-square candela point lights and a directional light;
  - shadows from the sun (one orthographic map around the camera) and from up to four point
    lights that ask for one (a cube map each, filtered);
  - exponential height fog;
  - bloom in UE's manner: a 7-level downsample and upsample chain, weighted like UE's six bloom
    tints, at UE's default intensity;
  - a fixed exposure, UE's cos⁴ vignette and UE's filmic tone curve (default settings, in
    ACES AP1; its glow and red tweaks are left out), all in linear HDR.

  The renderer records a frame's draws and plays them back in `endFrame`, as the shadow maps need
  every caster before shading starts. The view sets up the original's lights and materials:
  - dim moonlight outdoors only;
  - the hero light, 70 cd, 450 uu above the capsule's centre, and the only point light that casts
    shadows, as in the original;
  - torches, the town light and the boss glow, all unshadowed;
  - lights for projectiles, bursts and the charge telegraph;
  - every surface as the original's M_PSXBase (roughness 0.95, specular 0.2); ground items and
    floor effects cast no shadow.

  The original also used Lumen global illumination. To stand in for it, the falloff near each
  light is softened and portals get a small light of their own.
- **Items and progression.** `andesite/items.hpp` ports the original's item generator. Rolls use
  integer thousandths, so every machine gets the same item:
  - rarities, implicit stats, magic prefixes and suffixes, rare names and uniques;
  - potions, gold and prices.

  Enemies drop loot and share experience with the heroes near them, as in the original. Levels
  give stat and skill points. The hero has a bag, nine equipment slots (two rings), a potion belt
  that heals over the potion's duration, and gold. Unlike the original, picked-up gear goes
  straight into its slot when that slot is empty, potions overflow from a full belt into the
  bag, and gold is collected by walking over it. Equipment and stats feed the attributes. Ciotin
  sells a restocking stock and potions, and buys items back. Slaying every level's boss completes
  the game and shows the ending.

  All of this is server side. The client asks for things with reliable messages (pick up, equip,
  drink, buy, spend a point), and the server checks range, gold and room before doing them.
- **Saves.** The client keeps the character in `saves/NAME.sav` beside the program
  (`--character NAME`). It writes the file every 5 s when something changed, and on exit. On
  joining it sends the save, and the server sanitizes it the way the original did: levels,
  points, stats, gold and items are clamped to what is possible. Automated runs and `--no-save`
  write nothing.
- **UI.** `andesite/ui.hpp` ports the original's widgets. They are drawn with the engine's
  built-in pixel font (`bg/font.hpp`) through the renderer's new textured overlay:
  - the life and mana globes, skill icons with a skill picker, the belt, the XP bar and a
    target bar;
  - item labels on the ground (they stack, and clicking one walks there and picks it up);
  - the inventory (I), character panel (C), shop (click Ciotin), automap (Tab), menu (Esc) and
    ending screen;
  - tooltips, banners and messages.

  The UI takes input before the world, so a click on a panel never walks the hero. The belt
  keys are 1-4.
- **Sound.** The engine has a WAV decoder and a software mixer (`bg/audio.hpp`): voices with
  volume, pitch, equal-power pan, loops and fades, a voice cap, and a soft limiter. The SDL layer
  only opens the device and pulls frames from it (`bg/sdl/sdl_audio.hpp`).
  `andesite/audio.hpp` ports the original's named sound events, which are tuned in
  `sounds.json`:
  - `Hero.Attack` plays `Hero_Attack.wav` or a random `_2` .. `_8` variant;
  - character actions try `<Id>.<Action>` first, then `Hero.` / `Enemy.`;
  - 3D sounds fade with distance from the local hero and pan across the screen.

  The director turns what the client sees into those events: actions, footsteps, loot falling,
  bolt impacts, the charge warning, pickups, trading, levels, portals, the boss's death and UI
  panels. It also picks the music loop for where you are, and cross-fades it.
  `andesite/assets/audio/sfx/` holds the original's CC0 effects. The music is in
  `assets/audio/music/` (see `assets/audio/README.md`).
- **Menus.** Run with no mode, `andesite` opens the original's main menu (`andesite/menu.hpp`):
  - Start hosts a game on `--port` with a new world seed. Join Game connects to a typed
    address. New Character puts the save aside.
  - Options has a Video page (window mode, resolution, VSync, the PlayStation look) and an Audio
    page (master, music and effects volume).
  - In a game, Esc opens Resume, Options, Leave Game (back to the menu) and Exit Game. On the
    host it also shows the addresses others can join at.

  Settings are kept in `settings.ini` beside the program.
- **The PlayStation look.** Four switches on the Video page, all on by default
  (`bg::gfx::RasterStyle`): textures on floors and walls (the PlayStation version's, tinted by the
  region), no texture filtering, affine texture mapping, and corners snapped to the whole pixels of
  a 240-line screen. Models, lighting and shadows are the same either way.

```sh
cpp/build/andesite                               # the main menu: Start, Join Game, Options
cpp/build/andesite host --bots 2                 # click to walk; the portals lead to the levels
cpp/build/andesite host --record run --seed 7
cpp/build/andesite replay-server run.server.bgj --seed 7
cpp/build/andesite host --start-region 6 --autoplay 5   # watch a bot fight in a dungeon
cpp/build/andesite host --start-region 6 --spawn Husk,Brute,Slinger   # an arena
cpp/build/andesite host --character Zalmo        # play (and save) the character "Zalmo"
cpp/build/andesite host --no-save --ui shop      # walk to Ciotin and open his shop
cpp/build/andesite host --music-volume 0.4       # quieter music (--no-audio: none)
```

## Known simplifications

- Each server tick consumes one command per player and repeats the last one when none has arrived.
  Under jitter this can cost a one-step prediction correction. Q3 avoids this by letting each command
  carry its own duration.
- Bullets are not predicted, so they appear one round trip after firing.
- The shooter sends a snapshot every tick and has no interest management (the engine supports both).
- There's no lag compensation, authentication or encryption. A peer is identified by its UDP endpoint.
- Time has millisecond resolution.

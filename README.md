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
  `float`, `double`, clocks or `rand`. It replaces the .NET banned-API analyzer.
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
cmake -S cpp -B cpp/build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build cpp/build
ctest --test-dir cpp/build --output-on-failure
cpp/build/batchgame host --bots 3                       # same modes and flags as the .NET app
cpp/build/batchgame host --bots 3 --record match
cpp/build/batchgame replay-server match.server.bgj
```

Tested with MinGW-w64 GCC 12.2 (everything) and MSVC 19.52 (engine, game and tests).

The next step is porting Andesite Sun, an isometric action RPG written in Unreal Engine 5, onto this engine.

## Known simplifications

- Each server tick consumes one command per player and repeats the last one when none has arrived.
  Under jitter this can cost a one-step prediction correction. Q3 avoids this by letting each command
  carry its own duration.
- Bullets are not predicted, so they appear one round trip after firing.
- The shooter sends a snapshot every tick and has no interest management (the engine supports both).
- There's no lag compensation, authentication or encryption. A peer is identified by its UDP endpoint.
- Time has millisecond resolution.

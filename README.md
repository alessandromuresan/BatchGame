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

## Known simplifications

- Each server tick consumes one command per player and repeats the last one when none has arrived.
  Under jitter this can cost a one-step prediction correction. Q3 avoids this by letting each command
  carry its own duration.
- Bullets are not predicted, so they appear one round trip after firing.
- Snapshots are full state every tick (≤ 750 bytes), with no delta compression or interest management.
- There's no lag compensation, authentication or encryption. A peer is identified by its UDP endpoint.
- Time has millisecond resolution.

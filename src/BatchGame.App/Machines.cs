using BatchGame.Engine.Client;
using BatchGame.Engine.Input;
using BatchGame.Engine.Ledger;
using BatchGame.Engine.Net;
using BatchGame.Engine.Server;
using BatchGame.Platform.Sdl;
using BatchGame.Shooter;
using BatchGame.Shooter.Client;
using BatchGame.Shooter.Simulation;

namespace BatchGame.App;

/// <summary>One server: ledger → generic server → shooter simulation.</summary>
internal sealed class ServerMachine : IDisposable
{
    private readonly FrameEventBuffer _frame = new(maxEvents: 1024, maxPayloadBytes: 256 * 1024);
    private readonly IEventSource _source;
    private readonly IDisposable[] _owned;

    public ServerMachine(IEventSource source, IPacketSender sender, bool verbose, params IDisposable[] owned)
    {
        _source = source;
        _owned = owned;
        Server = new GameServer<ShooterCommand>(sender, Simulation);
        if (verbose)
        {
            Server.Log = message => Console.WriteLine($"[server] {message}");
            Simulation.TickCompleted += (tick, events) =>
            {
                foreach (var kill in events.Kills.All)
                    Console.WriteLine($"[server] tick {tick}: player {kill.Killer} fragged player {kill.Victim}");
            };
        }
    }

    public ShooterSimulation Simulation { get; } = new();
    public GameServer<ShooterCommand> Server { get; }

    public bool Step()
    {
        _frame.Reset();
        if (!_source.FillFrame(_frame)) return false;
        Server.ProcessFrame(_frame);
        return true;
    }

    public string Summary() =>
        $"ticks={Server.CurrentTick} players={Server.PlayerCount} hash={Simulation.ComputeStateHash():X16}";

    public void Dispose()
    {
        foreach (var d in _owned) d.Dispose();
    }
}

/// <summary>
/// One client: ledger → mapper → generic client → shooter client game → (optional) window.
/// Human clients, bots and replays differ only in which producers and sender they are given.
/// </summary>
internal sealed class ClientMachine : IDisposable
{
    private readonly FrameEventBuffer _frame = new();
    private readonly FrameEventBuffer _windowEvents = new(64, 1024);
    private readonly IEventSource _source;
    private readonly IClock _clock;
    private readonly SdlPlatform? _window;
    private readonly bool _replay;
    private readonly IDisposable[] _owned;
    private uint? _replayRealStart;
    private uint _replayRecordedStart;

    public ClientMachine(ShooterClientGame game, IClock clock, IEventSource source, IPacketSender sender,
                         SdlPlatform? window, bool replay, params IDisposable[] owned)
    {
        Game = game;
        _clock = clock;
        _source = source;
        _window = window;
        _replay = replay;
        _owned = owned;
        Client = new GameClient<ShooterCommand>(sender, new ShooterCommandMapper(), game, ShooterRules.TicksPerSecond);
    }

    public ShooterClientGame Game { get; }
    public GameClient<ShooterCommand> Client { get; }

    public void RequestScreenshot(string path) => _window?.RequestScreenshot(path);

    /// <summary>Runs one frame. Returns false when the client should stop.</summary>
    public bool Step()
    {
        _frame.Reset();
        if (!_source.FillFrame(_frame)) return false;

        bool quit = WantsToQuit(_frame.Events);

        if (_replay)
        {
            // The window still needs pumping during a replay, but those events are not part of the recording.
            if (_window is not null)
            {
                _windowEvents.Reset();
                _window.Poll(_windowEvents, 0);
                quit |= WantsToQuit(_windowEvents.Events);
            }
            PaceToRecording(_frame.FrameTime);
        }

        Client.ProcessFrame(_frame);
        if (_window is not null) Game.Render(_window, _frame.FrameTime);
        return !quit && Client.State != ConnectionState.Rejected;
    }

    public void Dispose()
    {
        Client.Disconnect();
        foreach (var d in _owned) d.Dispose();
    }

    private static bool WantsToQuit(ReadOnlySpan<Event> events)
    {
        foreach (ref readonly var e in events)
        {
            if (e.Type == EventType.Quit) return true;
            if (e.Type == EventType.Key && e.AsKey() is (Key.Escape, true)) return true;
        }
        return false;
    }

    private void PaceToRecording(uint recordedTime)
    {
        if (_replayRealStart is null)
        {
            _replayRealStart = _clock.NowMs;
            _replayRecordedStart = recordedTime;
        }
        uint target = recordedTime - _replayRecordedStart;
        while (_clock.NowMs - _replayRealStart.Value < target) Thread.Sleep(1);
    }
}

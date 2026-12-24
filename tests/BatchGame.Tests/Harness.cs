using BatchGame.Engine.Client;
using BatchGame.Engine.Input;
using BatchGame.Engine.Ledger;
using BatchGame.Engine.Net;
using BatchGame.Engine.Server;
using BatchGame.Shooter;
using BatchGame.Shooter.Client;
using BatchGame.Shooter.Simulation;

namespace BatchGame.Tests;

internal sealed class ManualClock : IClock
{
    public uint NowMs { get; set; }
}

/// <summary>A scripted input device: queue key and pointer changes, they appear in the next frame.</summary>
internal sealed class ScriptedInput : IEventProducer
{
    private readonly List<Action<FrameEventBuffer, uint>> _pending = new();

    /// <summary>Runs every frame, after the queued one-shot events (for example "keep aiming at X").</summary>
    public Action<FrameEventBuffer, uint>? EveryFrame { get; set; }

    public void Press(Key key) => _pending.Add((f, t) => f.PushKey(t, key, down: true));
    public void Release(Key key) => _pending.Add((f, t) => f.PushKey(t, key, down: false));
    public void PointAt(int x, int y) => _pending.Add((f, t) => f.PushPointer(t, x, y));

    public void Poll(FrameEventBuffer frame, uint now)
    {
        foreach (var action in _pending) action(frame, now);
        _pending.Clear();
        EveryFrame?.Invoke(frame, now);
    }
}

internal sealed class TestServer
{
    private readonly FrameEventBuffer _frame = new(1024, 256 * 1024);
    private readonly IEventSource _source;

    public TestServer(IEventSource source, IPacketSender sender)
    {
        _source = source;
        Server = new GameServer<ShooterCommand>(sender, Simulation);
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
}

internal sealed class TestClient
{
    private readonly FrameEventBuffer _frame = new();
    private readonly IEventSource _source;

    public TestClient(IClock clock, ITransport transport)
    {
        _source = new LiveEventSource(clock, [Input, transport]);
        Client = new GameClient<ShooterCommand>(transport, new ShooterCommandMapper(), Game, ShooterRules.TicksPerSecond);
    }

    public ScriptedInput Input { get; } = new();
    public ShooterClientGame Game { get; } = new();
    public GameClient<ShooterCommand> Client { get; }

    public void Step()
    {
        _frame.Reset();
        _source.FillFrame(_frame);
        Client.ProcessFrame(_frame);
    }
}

/// <summary>A whole session in one process: a server and N clients on a loopback network, one shared manual clock.</summary>
internal sealed class Session
{
    public Session(int clients, uint latencyMs = 0, Stream? serverJournal = null)
    {
        Network = new LoopbackNetwork(Clock, latencyMs);
        var serverSource = new LiveEventSource(Clock, [Network.Server], serverJournal);
        Server = new TestServer(serverSource, Network.Server);
        for (int i = 0; i < clients; i++) Clients.Add(new TestClient(Clock, Network.CreateClient()));
    }

    public ManualClock Clock { get; } = new() { NowMs = 1000 };
    public LoopbackNetwork Network { get; }
    public TestServer Server { get; }
    public List<TestClient> Clients { get; } = new();

    public ShooterSimulation Sim => Server.Simulation;

    /// <summary>Advance by <paramref name="ms"/> in frames of <paramref name="frameMs"/> (deliberately not a multiple of a tick).</summary>
    public void Run(uint ms, uint frameMs = 7)
    {
        for (uint elapsed = 0; elapsed < ms; elapsed += frameMs)
        {
            Clock.NowMs += frameMs;
            Server.Step();
            foreach (var client in Clients) client.Step();
        }
    }
}

using BatchGame.App;
using BatchGame.Engine.Ledger;
using BatchGame.Engine.Net;
using BatchGame.Platform.Os;
using BatchGame.Platform.Sdl;
using BatchGame.Shooter;
using BatchGame.Shooter.Client;

// Composition root: the only place that knows every concrete type. SDL and sockets are
// created here and handed to the engine as interfaces.

Options options;
try
{
    options = Options.Parse(args);
}
catch (ArgumentException e)
{
    Console.Error.WriteLine(e.Message);
    Console.Error.WriteLine(Options.Usage);
    return 1;
}

return options.Mode switch
{
    "host" => RunHost(options),
    "server" => RunServer(options),
    "client" => RunClient(options),
    "replay-server" => ReplayServer(options),
    "replay-client" => ReplayClient(options),
    _ => Fail(),
};

static int Fail()
{
    Console.Error.WriteLine(Options.Usage);
    return 1;
}

static int RunHost(Options o)
{
    var clock = new SystemClock();
    using var server = LiveServer(clock, o.Port, o.JournalPath("server"));
    using var window = new SdlPlatform($"BatchGame - host :{o.Port}", ShooterRules.WorldWidth, ShooterRules.WorldHeight, o.VSync);
    using var client = LiveClient(clock, "127.0.0.1", o.Port, window, o.JournalPath("client"));
    var bots = Enumerable.Range(1, o.Bots).Select(i => Bot(clock, "127.0.0.1", o.Port, (uint)i)).ToList();

    RunFrames(o, client, () =>
    {
        server.Step();
        foreach (var bot in bots) bot.Step();
    });

    foreach (var bot in bots) bot.Dispose();
    server.Step(); // let the server see the goodbyes
    Console.WriteLine($"[server] final: {server.Summary()}");
    return 0;
}

static int RunServer(Options o)
{
    var clock = new SystemClock();
    using var server = LiveServer(clock, o.Port, o.JournalPath("server"));
    var bots = Enumerable.Range(1, o.Bots).Select(i => Bot(clock, "127.0.0.1", o.Port, (uint)i)).ToList();

    bool stop = false;
    Console.CancelKeyPress += (_, e) =>
    {
        e.Cancel = true;
        stop = true;
    };
    Console.WriteLine($"[server] listening on UDP {o.Port}, Ctrl+C to stop");

    for (int frame = 0; !stop && (o.Frames == 0 || frame < o.Frames); frame++)
    {
        server.Step();
        foreach (var bot in bots) bot.Step();
        Thread.Sleep(1);
    }

    foreach (var bot in bots) bot.Dispose();
    Console.WriteLine($"[server] final: {server.Summary()}");
    return 0;
}

static int RunClient(Options o)
{
    var clock = new SystemClock();
    using var window = new SdlPlatform($"BatchGame - {o.Host}:{o.Port}", ShooterRules.WorldWidth, ShooterRules.WorldHeight, o.VSync);
    using var client = LiveClient(clock, o.Host, o.Port, window, o.JournalPath("client"));
    RunFrames(o, client, () => { });
    return 0;
}

static int ReplayServer(Options o)
{
    // Same machine, but its ledger comes from a file and its output goes nowhere.
    using var server = new ServerMachine(new ReplayEventSource(File.OpenRead(o.RequireFile())), NullPacketSender.Instance, verbose: true);
    while (server.Step()) { }
    Console.WriteLine($"[server] final: {server.Summary()}");
    return 0;
}

static int ReplayClient(Options o)
{
    var clock = new SystemClock();
    using var window = new SdlPlatform("BatchGame - replay", ShooterRules.WorldWidth, ShooterRules.WorldHeight, o.VSync);
    var source = new ReplayEventSource(File.OpenRead(o.RequireFile()));
    using var client = new ClientMachine(new ShooterClientGame(), clock, source, NullPacketSender.Instance, window, replay: true, source);
    RunFrames(o, client, () => { });
    return 0;
}

static void RunFrames(Options o, ClientMachine client, Action beforeClient)
{
    for (int frame = 0; o.Frames == 0 || frame < o.Frames; frame++)
    {
        beforeClient();
        if (o.Screenshot is not null && o.Frames > 0 && frame == o.Frames - 1) client.RequestScreenshot(o.Screenshot);
        if (!client.Step()) break;
    }
}

static ServerMachine LiveServer(IClock clock, int port, string? journalPath)
{
    var transport = UdpTransport.Listen(port);
    var source = new LiveEventSource(clock, [transport], OpenJournal(journalPath));
    return new ServerMachine(source, transport, verbose: true, transport, source);
}

static ClientMachine LiveClient(IClock clock, string host, int port, SdlPlatform window, string? journalPath)
{
    var transport = UdpTransport.Connect(host, port);
    var source = new LiveEventSource(clock, [window, transport], OpenJournal(journalPath));
    return new ClientMachine(new ShooterClientGame(), clock, source, transport, window, replay: false, transport, source);
}

static ClientMachine Bot(IClock clock, string host, int port, uint seed)
{
    var game = new ShooterClientGame();
    var transport = UdpTransport.Connect(host, port);
    var source = new LiveEventSource(clock, [new BotInput(game, seed), transport]);
    return new ClientMachine(game, clock, source, transport, window: null, replay: false, transport, source);
}

static Stream? OpenJournal(string? path)
    => path is null ? null : new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.Read, 64 * 1024);

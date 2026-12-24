namespace BatchGame.App;

internal sealed class Options
{
    public const string Usage = """
        usage:
          BatchGame.App host          [--port 27960] [--bots N] [--record NAME]
          BatchGame.App server        [--port 27960] [--bots N] [--record NAME]
          BatchGame.App client        [--connect HOST:PORT] [--record NAME]
          BatchGame.App replay-server FILE
          BatchGame.App replay-client FILE
        debugging:
          --frames N          stop after N frames
          --screenshot FILE   save the last frame as PNG (with --frames)
          --no-vsync          present without waiting for the display
        --record NAME writes NAME.server.bgj and/or NAME.client.bgj
        """;

    public string Mode { get; private set; } = "host";
    public int Port { get; private set; } = 27960;
    public string Host { get; private set; } = "127.0.0.1";
    public int Bots { get; private set; }
    public string? Record { get; private set; }
    public string? File { get; private set; }
    public int Frames { get; private set; }
    public string? Screenshot { get; private set; }
    public bool VSync { get; private set; } = true;

    public string? JournalPath(string role) => Record is null ? null : $"{Record}.{role}.bgj";

    public string RequireFile() => File ?? throw new ArgumentException($"{Mode} needs a journal file.");

    public static Options Parse(string[] args)
    {
        var o = new Options();
        int i = 0;
        if (args.Length > 0 && !args[0].StartsWith("--", StringComparison.Ordinal)) o.Mode = args[i++];

        while (i < args.Length)
        {
            string arg = args[i++];
            switch (arg)
            {
                case "--port": o.Port = int.Parse(Value()); break;
                case "--bots": o.Bots = int.Parse(Value()); break;
                case "--record": o.Record = Value(); break;
                case "--frames": o.Frames = int.Parse(Value()); break;
                case "--screenshot": o.Screenshot = Value(); break;
                case "--no-vsync": o.VSync = false; break;
                case "--connect":
                    var parts = Value().Split(':');
                    o.Host = parts[0];
                    if (parts.Length > 1) o.Port = int.Parse(parts[1]);
                    break;
                default:
                    if (arg.StartsWith("--", StringComparison.Ordinal) || o.File is not null)
                        throw new ArgumentException($"Unknown argument '{arg}'.");
                    o.File = arg;
                    break;
            }
        }
        return o;

        string Value() => i < args.Length ? args[i++] : throw new ArgumentException("Missing value after the last option.");
    }
}

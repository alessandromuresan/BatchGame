namespace BatchGame.Engine.Ledger;

/// <summary>
/// One raw input event: "event Type with parameters A, B (and a payload) happened at Time".
/// A flat, fixed-size struct, so a frame's events sit in one array and every event
/// serializes to the same journal header.
/// </summary>
public readonly struct Event
{
    public readonly uint Time;
    public readonly EventType Type;
    public readonly int A;
    public readonly int B;

    /// <summary>Payload size in bytes; read the bytes with <see cref="FrameEventBuffer.Payload"/>.</summary>
    public readonly int Length;

    internal readonly int Offset;
    internal readonly uint Epoch;

    internal Event(uint time, EventType type, int a, int b, int offset, int length, uint epoch)
    {
        Time = time;
        Type = type;
        A = a;
        B = b;
        Offset = offset;
        Length = length;
        Epoch = epoch;
    }
}

namespace BatchGame.Engine.Ledger;

/// <summary>
/// The ledger: one frame's worth of input events plus an arena for their payloads.
/// Everything is preallocated; <see cref="Reset"/> empties both in O(1).
/// </summary>
public sealed class FrameEventBuffer
{
    public const int DefaultEventCapacity = 256;
    public const int DefaultPayloadCapacity = 64 * 1024;

    private readonly Event[] _events;
    private readonly byte[] _payload;
    private int _count;
    private int _payloadTop;
    private uint _epoch;

    public FrameEventBuffer(int maxEvents = DefaultEventCapacity, int maxPayloadBytes = DefaultPayloadCapacity)
    {
        ArgumentOutOfRangeException.ThrowIfLessThan(maxEvents, 2);
        _events = new Event[maxEvents];
        _payload = new byte[maxPayloadBytes];
    }

    public int PayloadCapacity => _payload.Length;

    /// <summary>Events refused this frame because the buffer was full.</summary>
    public int DroppedEvents { get; private set; }

    public ReadOnlySpan<Event> Events => _events.AsSpan(0, _count);

    /// <summary>The time of the frame's closing <see cref="EventType.Tick"/> event.</summary>
    public uint FrameTime =>
        _count > 0 && _events[_count - 1].Type == EventType.Tick
            ? _events[_count - 1].Time
            : throw new InvalidOperationException("Frame has no closing Tick event.");

    public bool Push(EventType type, uint time, int a = 0, int b = 0)
        => PushWithPayload(type, time, ReadOnlySpan<byte>.Empty, a, b);

    public bool PushWithPayload(EventType type, uint time, ReadOnlySpan<byte> payload, int a = 0, int b = 0)
    {
        // The last slot is reserved for Tick, so a flood of input can never leave a frame without a time.
        int limit = type == EventType.Tick ? _events.Length : _events.Length - 1;
        if (_count >= limit || payload.Length > _payload.Length - _payloadTop)
        {
            DroppedEvents++;
            return false;
        }

        int offset = _payloadTop;
        payload.CopyTo(_payload.AsSpan(offset));
        _payloadTop += payload.Length;

        _events[_count++] = new Event(time, type, a, b, offset, payload.Length, _epoch);
        return true;
    }

    /// <summary>The event's payload. Valid only until the next <see cref="Reset"/>.</summary>
    public ReadOnlySpan<byte> Payload(in Event e)
    {
        if (e.Epoch != _epoch)
            throw new InvalidOperationException("Event payload used after its frame was reset.");
        return _payload.AsSpan(e.Offset, e.Length);
    }

    public void Reset()
    {
        _count = 0;
        _payloadTop = 0;
        _epoch++;
        DroppedEvents = 0;
    }
}

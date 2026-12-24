namespace BatchGame.Engine.Sim;

/// <summary>
/// Converts ledger time into fixed simulation ticks. Purely a function of the times it is
/// given, so a replay produces exactly the same tick sequence.
/// </summary>
public sealed class FixedTicker(int ticksPerSecond, int maxCatchUp = 8)
{
    private bool _started;
    private uint _origin;
    private long _executed;

    public int TicksPerSecond { get; } = ticksPerSecond;

    /// <summary>The last tick handed out by <see cref="Next"/> (0 before the first).</summary>
    public int CurrentTick => (int)_executed;

    /// <summary>How many ticks are due at <paramref name="now"/>. Skips ahead instead of spiralling after a long stall.</summary>
    public int Due(uint now)
    {
        if (!_started)
        {
            _started = true;
            _origin = now;
        }

        long target = (long)(now - _origin) * TicksPerSecond / 1000;
        long due = target - _executed;
        if (due > maxCatchUp)
        {
            _executed = target - maxCatchUp;
            due = maxCatchUp;
        }
        return (int)Math.Max(0, due);
    }

    public int Next() => (int)++_executed;
}

/// <summary>A typed, growable per-tick buffer of simulation events (facts the simulation produced).</summary>
public sealed class EventStream<T> where T : struct
{
    private T[] _items = new T[16];
    private int _count;

    public ReadOnlySpan<T> All => _items.AsSpan(0, _count);

    public void Emit(in T e)
    {
        if (_count == _items.Length) Array.Resize(ref _items, _count * 2); // only while warming up
        _items[_count++] = e;
    }

    public void Clear() => _count = 0;
}

/// <summary>FNV-1a over simulation state, for checking that two runs ended identically.</summary>
public struct StateHasher()
{
    private ulong _hash = 14695981039346656037UL;

    public readonly ulong Value => _hash;

    public void Add(uint v)
    {
        for (int i = 0; i < 4; i++)
        {
            _hash ^= (byte)(v >> (i * 8));
            _hash *= 1099511628211UL;
        }
    }

    public void Add(int v) => Add(unchecked((uint)v));
    public void Add(bool v) => Add(v ? 1u : 0u);
    public void Add(float v) => Add(BitConverter.SingleToInt32Bits(v));
}

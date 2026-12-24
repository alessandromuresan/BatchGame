namespace BatchGame.Engine.Ledger;

/// <summary>A wall clock. Implemented by the platform layer; only event sources read it.</summary>
public interface IClock
{
    uint NowMs { get; }
}

/// <summary>Anything that turns the outside world into ledger events: an input device, a network transport, a bot.</summary>
public interface IEventProducer
{
    void Poll(FrameEventBuffer frame, uint now);
}

/// <summary>
/// The single choke point. Fills a (freshly reset) frame with every input event, closed by a Tick.
/// Returns false when there are no more frames (end of a replay).
/// </summary>
public interface IEventSource
{
    bool FillFrame(FrameEventBuffer frame);
}

/// <summary>Polls live producers, closes the frame with the current time, and optionally journals it.</summary>
public sealed class LiveEventSource : IEventSource, IDisposable
{
    private readonly IClock _clock;
    private readonly IEventProducer[] _producers;
    private readonly Stream? _journal;

    public LiveEventSource(IClock clock, IEnumerable<IEventProducer> producers, Stream? journal = null)
    {
        _clock = clock;
        _producers = producers.ToArray();
        _journal = journal;
        if (_journal is not null) Journal.WriteHeader(_journal);
    }

    public bool FillFrame(FrameEventBuffer frame)
    {
        uint now = _clock.NowMs;
        foreach (var producer in _producers) producer.Poll(frame, now);
        frame.Push(EventType.Tick, now);
        if (_journal is not null) Journal.WriteFrame(_journal, frame);
        return true;
    }

    public void Dispose()
    {
        _journal?.Flush();
        _journal?.Dispose();
    }
}

/// <summary>Reads frames back from a journal. The consumer cannot tell it apart from a live source.</summary>
public sealed class ReplayEventSource : IEventSource, IDisposable
{
    private readonly Stream _stream;
    private readonly byte[] _scratch;

    public ReplayEventSource(Stream stream, int maxPayloadBytes = FrameEventBuffer.DefaultPayloadCapacity)
    {
        _stream = stream;
        _scratch = new byte[maxPayloadBytes];
        Journal.ReadHeader(stream);
    }

    public bool FillFrame(FrameEventBuffer frame) => Journal.ReadFrame(_stream, frame, _scratch);

    public void Dispose() => _stream.Dispose();
}

using BatchGame.Engine.Input;
using BatchGame.Engine.Ledger;

namespace BatchGame.Tests;

public class LedgerTests
{
    [Fact]
    public void Payload_is_readable_during_its_frame_and_rejected_after_reset()
    {
        var frame = new FrameEventBuffer();
        frame.PushWithPayload(EventType.Packet, 5, [1, 2, 3], a: 7);
        var e = frame.Events[0];

        Assert.Equal([1, 2, 3], frame.Payload(e).ToArray());

        frame.Reset();
        Assert.Throws<InvalidOperationException>(() => frame.Payload(e).ToArray());
    }

    [Fact]
    public void Last_slot_is_reserved_for_the_tick()
    {
        var frame = new FrameEventBuffer(maxEvents: 4, maxPayloadBytes: 16);
        for (int i = 0; i < 10; i++) frame.PushKey(1, Key.A, down: true);

        Assert.Equal(3, frame.Events.Length);
        Assert.Equal(7, frame.DroppedEvents);
        Assert.True(frame.Push(EventType.Tick, 42));
        Assert.Equal(42u, frame.FrameTime);
    }

    [Fact]
    public void Journal_round_trips_frames_exactly()
    {
        var stream = new MemoryStream();
        Journal.WriteHeader(stream);

        var frame = new FrameEventBuffer();
        frame.PushKey(10, Key.W, down: true);
        frame.PushWithPayload(EventType.Packet, 11, [9, 8, 7, 6], a: 3);
        frame.Push(EventType.Tick, 12);
        Journal.WriteFrame(stream, frame);

        frame.Reset();
        frame.PushPointer(20, 100, 200);
        frame.Push(EventType.Tick, 21);
        Journal.WriteFrame(stream, frame);

        stream.Position = 0;
        var replay = new ReplayEventSource(stream);
        var read = new FrameEventBuffer();

        Assert.True(replay.FillFrame(read));
        Assert.Equal(3, read.Events.Length);
        Assert.Equal((Key.W, true), read.Events[0].AsKey());
        Assert.Equal(3, read.Events[1].A);
        Assert.Equal([9, 8, 7, 6], read.Payload(read.Events[1]).ToArray());
        Assert.Equal(12u, read.FrameTime);

        read.Reset();
        Assert.True(replay.FillFrame(read));
        Assert.Equal((100, 200), read.Events[0].AsPointer());
        Assert.Equal(21u, read.FrameTime);

        read.Reset();
        Assert.False(replay.FillFrame(read));
    }
}

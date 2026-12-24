using System.Buffers.Binary;

namespace BatchGame.Engine.Ledger;

/// <summary>
/// The ledger persisted to a stream. Format: a 4-byte magic, then per event a fixed
/// 17-byte little-endian header (time u32, type u8, a i32, b i32, length i32) followed
/// by the payload bytes. Frames end at their Tick event.
/// </summary>
public static class Journal
{
    private const int HeaderSize = 17;
    private static ReadOnlySpan<byte> Magic => "BGJ1"u8;

    public static void WriteHeader(Stream s) => s.Write(Magic);

    public static void ReadHeader(Stream s)
    {
        Span<byte> magic = stackalloc byte[4];
        s.ReadExactly(magic);
        if (!magic.SequenceEqual(Magic))
            throw new InvalidDataException("Not a BatchGame journal.");
    }

    public static void WriteFrame(Stream s, FrameEventBuffer frame)
    {
        Span<byte> h = stackalloc byte[HeaderSize];
        foreach (ref readonly Event e in frame.Events)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(h, e.Time);
            h[4] = (byte)e.Type;
            BinaryPrimitives.WriteInt32LittleEndian(h[5..], e.A);
            BinaryPrimitives.WriteInt32LittleEndian(h[9..], e.B);
            BinaryPrimitives.WriteInt32LittleEndian(h[13..], e.Length);
            s.Write(h);
            s.Write(frame.Payload(e));
        }
    }

    /// <summary>Reads events up to and including the next Tick. Returns false at the end of the journal.</summary>
    public static bool ReadFrame(Stream s, FrameEventBuffer frame, byte[] scratch)
    {
        Span<byte> h = stackalloc byte[HeaderSize];
        while (true)
        {
            int n = s.ReadAtLeast(h, HeaderSize, throwOnEndOfStream: false);
            if (n == 0) return false;
            if (n < HeaderSize) throw new EndOfStreamException("Truncated journal.");

            uint time = BinaryPrimitives.ReadUInt32LittleEndian(h);
            var type = (EventType)h[4];
            int a = BinaryPrimitives.ReadInt32LittleEndian(h[5..]);
            int b = BinaryPrimitives.ReadInt32LittleEndian(h[9..]);
            int len = BinaryPrimitives.ReadInt32LittleEndian(h[13..]);
            if ((uint)len > (uint)scratch.Length)
                throw new InvalidDataException($"Journal payload of {len} bytes exceeds the replay buffer.");

            Span<byte> payload = scratch.AsSpan(0, len);
            s.ReadExactly(payload);

            if (!frame.PushWithPayload(type, time, payload, a, b))
                throw new InvalidOperationException("Replay frame buffer is smaller than the recording's.");

            if (type == EventType.Tick) return true;
        }
    }
}

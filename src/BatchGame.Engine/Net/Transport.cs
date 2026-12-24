using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using BatchGame.Engine.Ledger;

namespace BatchGame.Engine.Net;

/// <summary>Outbound side of a transport. Output is never journaled: replays use <see cref="NullPacketSender"/>.</summary>
public interface IPacketSender
{
    /// <summary>Sends a datagram to a peer. On a client, the server is peer 0.</summary>
    void Send(int peer, ReadOnlySpan<byte> data);
}

/// <summary>
/// A datagram transport. Inbound packets enter the ledger as <see cref="EventType.Packet"/>
/// events (A = peer id), so they are journaled like any other input.
/// </summary>
public interface ITransport : IEventProducer, IPacketSender, IDisposable
{
}

public sealed class NullPacketSender : IPacketSender
{
    public static readonly NullPacketSender Instance = new();
    public void Send(int peer, ReadOnlySpan<byte> data) { }
}

public enum MessageType : byte
{
    Hello = 1,       // client → server: [type]
    Welcome = 2,     // server → client: [type][player id u8]
    Commands = 3,    // client → server: [type][count u8] then count × ([tick i32][command bytes])
    Snapshot = 4,    // server → client: [type][server tick i32][acked command tick i32][game payload]
    Bye = 5,         // client → server: [type]
    ServerFull = 6,  // server → client: [type]
}

public static class Protocol
{
    /// <summary>Stay under a typical MTU so datagrams are never fragmented.</summary>
    public const int MaxPacketSize = 1200;
    public const int SnapshotHeaderSize = 9;
    public const int MaxSnapshotPayload = MaxPacketSize - SnapshotHeaderSize;
}

/// <summary>Serializes any unmanaged command type as raw bytes. Give command structs Pack = 1.</summary>
public static class CommandCodec<T> where T : unmanaged
{
    public static readonly int Size = Unsafe.SizeOf<T>();

    public static void Write(Span<byte> destination, in T value) => MemoryMarshal.Write(destination, in value);

    public static T Read(ReadOnlySpan<byte> source) => MemoryMarshal.Read<T>(source);
}

using System.Buffers.Binary;
using BatchGame.Engine.Ledger;
using BatchGame.Engine.Net;
using BatchGame.Engine.Sim;

namespace BatchGame.Engine.Client;

public readonly record struct TickCommand<TCommand>(int Tick, TCommand Command) where TCommand : unmanaged;

/// <summary>
/// The translation layer: raw input events in, game commands out. Bindings, sensitivity and
/// anything else per-user live here, on the client only.
/// </summary>
public interface ICommandMapper<TCommand> where TCommand : unmanaged
{
    /// <summary>Called once per frame with that frame's events.</summary>
    void Consume(FrameEventBuffer frame);

    /// <summary>Called once per client tick (possibly several times per frame).</summary>
    TCommand Build(int tick);
}

/// <summary>The game's client side: what it does with snapshots and how it predicts.</summary>
public interface IClientGame<TCommand> where TCommand : unmanaged
{
    void OnConnected(int playerId);

    /// <summary>
    /// A newer authoritative snapshot arrived. <paramref name="unackedCommands"/> are the commands
    /// the server had not applied yet, oldest first: re-apply them on top of the snapshot to reconcile.
    /// </summary>
    void OnSnapshot(int serverTick, ReadOnlySpan<byte> payload, ReadOnlySpan<TickCommand<TCommand>> unackedCommands, uint nowMs);

    /// <summary>Apply a just-issued command locally, before the server confirms it.</summary>
    void Predict(int tick, in TCommand command);
}

public enum ConnectionState
{
    Connecting,
    Connected,
    Rejected,
    Disconnected,
}

/// <summary>
/// Generic client: handshake, a command per fixed tick, redundant sends, and the command
/// history needed for prediction and reconciliation.
/// </summary>
public sealed class GameClient<TCommand> where TCommand : unmanaged
{
    private const int ServerPeer = 0;
    private const int HistorySize = 128;
    private const int MinRedundancy = 3; // every packet repeats the last few commands, so one lost packet loses nothing
    private const uint HelloIntervalMs = 250;

    private readonly IPacketSender _sender;
    private readonly ICommandMapper<TCommand> _mapper;
    private readonly IClientGame<TCommand> _game;
    private readonly FixedTicker _ticker;
    private readonly TickCommand<TCommand>[] _history = new TickCommand<TCommand>[HistorySize];
    private readonly TickCommand<TCommand>[] _unacked = new TickCommand<TCommand>[HistorySize];
    private readonly byte[] _sendBuffer = new byte[Protocol.MaxPacketSize];
    private int _newestTick;
    private int _lastSnapshotTick = int.MinValue;
    private uint _lastHelloMs;
    private bool _helloSent;

    public GameClient(IPacketSender sender, ICommandMapper<TCommand> mapper, IClientGame<TCommand> game, int ticksPerSecond)
    {
        _sender = sender;
        _mapper = mapper;
        _game = game;
        _ticker = new FixedTicker(ticksPerSecond);
    }

    public ConnectionState State { get; private set; } = ConnectionState.Connecting;
    public int PlayerId { get; private set; } = -1;
    public int LastAckedTick { get; private set; }

    public void ProcessFrame(FrameEventBuffer frame)
    {
        uint now = frame.FrameTime;

        // Packets first, so prediction for this frame's ticks starts from the freshest snapshot.
        foreach (ref readonly Event e in frame.Events)
            if (e.Type == EventType.Packet && e.A == ServerPeer) HandlePacket(frame.Payload(e), now);

        _mapper.Consume(frame);

        if (State == ConnectionState.Connecting && (!_helloSent || now - _lastHelloMs >= HelloIntervalMs))
        {
            _helloSent = true;
            _lastHelloMs = now;
            SendSingle(MessageType.Hello);
        }
        if (State != ConnectionState.Connected) return;

        int due = _ticker.Due(now);
        if (due == 0) return;
        for (int i = 0; i < due; i++)
        {
            int tick = _ticker.Next();
            var command = _mapper.Build(tick);
            _history[tick % HistorySize] = new TickCommand<TCommand>(tick, command);
            _newestTick = tick;
            _game.Predict(tick, command);
        }
        SendCommands(Math.Max(MinRedundancy, due));
    }

    public void Disconnect()
    {
        if (State != ConnectionState.Connected) return;
        SendSingle(MessageType.Bye);
        State = ConnectionState.Disconnected;
    }

    private void HandlePacket(ReadOnlySpan<byte> data, uint now)
    {
        if (data.IsEmpty) return;
        switch ((MessageType)data[0])
        {
            case MessageType.Welcome when State == ConnectionState.Connecting && data.Length >= 2:
                State = ConnectionState.Connected;
                PlayerId = data[1];
                _game.OnConnected(PlayerId);
                break;

            case MessageType.ServerFull when State == ConnectionState.Connecting:
                State = ConnectionState.Rejected;
                break;

            case MessageType.Snapshot when State == ConnectionState.Connected && data.Length >= Protocol.SnapshotHeaderSize:
                int serverTick = BinaryPrimitives.ReadInt32LittleEndian(data[1..]);
                if (serverTick <= _lastSnapshotTick) return; // stale or reordered
                _lastSnapshotTick = serverTick;
                LastAckedTick = BinaryPrimitives.ReadInt32LittleEndian(data[5..]);
                int unacked = CollectUnacked(LastAckedTick);
                _game.OnSnapshot(serverTick, data[Protocol.SnapshotHeaderSize..], _unacked.AsSpan(0, unacked), now);
                break;
        }
    }

    private int CollectUnacked(int ackedTick)
    {
        int n = 0;
        for (int t = Math.Max(ackedTick + 1, _newestTick - HistorySize + 1); t <= _newestTick; t++)
        {
            ref readonly var entry = ref _history[t % HistorySize];
            if (entry.Tick == t) _unacked[n++] = entry;
        }
        return n;
    }

    private void SendCommands(int count)
    {
        int size = CommandCodec<TCommand>.Size;
        count = Math.Min(count, Math.Min(HistorySize, (Protocol.MaxPacketSize - 2) / (4 + size)));

        var buffer = _sendBuffer.AsSpan();
        buffer[0] = (byte)MessageType.Commands;
        int offset = 2, written = 0;
        for (int t = Math.Max(1, _newestTick - count + 1); t <= _newestTick; t++)
        {
            ref readonly var entry = ref _history[t % HistorySize];
            if (entry.Tick != t) continue;
            BinaryPrimitives.WriteInt32LittleEndian(buffer[offset..], t);
            CommandCodec<TCommand>.Write(buffer.Slice(offset + 4, size), entry.Command);
            offset += 4 + size;
            written++;
        }
        buffer[1] = (byte)written;
        _sender.Send(ServerPeer, buffer[..offset]);
    }

    private void SendSingle(MessageType type)
    {
        _sendBuffer[0] = (byte)type;
        _sender.Send(ServerPeer, _sendBuffer.AsSpan(0, 1));
    }
}

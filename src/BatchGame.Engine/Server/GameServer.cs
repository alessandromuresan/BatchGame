using System.Buffers.Binary;
using BatchGame.Engine.Ledger;
using BatchGame.Engine.Net;
using BatchGame.Engine.Sim;

namespace BatchGame.Engine.Server;

public readonly record struct PlayerInput<TCommand>(int PlayerId, TCommand Command) where TCommand : unmanaged;

/// <summary>The game's authoritative simulation, as the generic server sees it.</summary>
public interface IServerSimulation<TCommand> where TCommand : unmanaged
{
    int MaxPlayers { get; }
    int TicksPerSecond { get; }

    void OnPlayerJoined(int playerId);
    void OnPlayerLeft(int playerId);

    /// <summary>Clamp or reject anything a legitimate client could not have sent.</summary>
    TCommand Sanitize(in TCommand command);

    /// <summary>Advance one tick. Every connected player has exactly one input.</summary>
    void Tick(int tick, ReadOnlySpan<PlayerInput<TCommand>> inputs);

    /// <summary>Serialize the state <paramref name="forPlayer"/> may see. Returns bytes written.</summary>
    int WriteSnapshot(int forPlayer, Span<byte> destination);

    ulong ComputeStateHash();
}

/// <summary>
/// Generic authoritative server: connections, per-player command queues, fixed ticks, snapshots.
/// It moves commands as opaque <typeparamref name="TCommand"/> values and never looks inside them.
/// Its only input is the ledger, so a journaled server replays exactly.
/// </summary>
public sealed class GameServer<TCommand> where TCommand : unmanaged
{
    private const int QueueCapacity = 16;
    private const int QueueHighWater = 4; // more than this queued: the client is ahead, drop the backlog
    private const int QueueTarget = 2;

    private readonly IPacketSender _sender;
    private readonly IServerSimulation<TCommand> _sim;
    private readonly FixedTicker _ticker;
    private readonly uint _timeoutMs;
    private readonly Slot[] _slots;
    private readonly Dictionary<int, int> _peerToPlayer = new(); // lookups only, never iterated
    private readonly PlayerInput<TCommand>[] _inputs;
    private readonly byte[] _sendBuffer = new byte[Protocol.MaxPacketSize];

    public GameServer(IPacketSender sender, IServerSimulation<TCommand> simulation, uint timeoutMs = 5000)
    {
        _sender = sender;
        _sim = simulation;
        _timeoutMs = timeoutMs;
        _ticker = new FixedTicker(simulation.TicksPerSecond);
        _slots = new Slot[simulation.MaxPlayers];
        for (int i = 0; i < _slots.Length; i++) _slots[i] = new Slot();
        _inputs = new PlayerInput<TCommand>[simulation.MaxPlayers];
    }

    public Action<string>? Log { get; set; }
    public int CurrentTick => _ticker.CurrentTick;
    public int PlayerCount => _peerToPlayer.Count;

    public void ProcessFrame(FrameEventBuffer frame)
    {
        uint now = frame.FrameTime;

        foreach (ref readonly Event e in frame.Events)
            if (e.Type == EventType.Packet) HandlePacket(e.A, frame.Payload(e), now);

        DropTimedOut(now);

        int due = _ticker.Due(now);
        for (int i = 0; i < due; i++) RunTick(_ticker.Next());
        if (due > 0) SendSnapshots();
    }

    private void HandlePacket(int peer, ReadOnlySpan<byte> data, uint now)
    {
        if (data.IsEmpty) return;
        var type = (MessageType)data[0];
        bool known = _peerToPlayer.TryGetValue(peer, out int player);

        if (type == MessageType.Hello)
        {
            if (!known)
            {
                player = FindFreeSlot();
                if (player < 0)
                {
                    SendSingle(peer, MessageType.ServerFull);
                    return;
                }
                Join(peer, player, now);
            }
            _slots[player].LastHeardMs = now;
            _sendBuffer[0] = (byte)MessageType.Welcome;
            _sendBuffer[1] = (byte)player;
            _sender.Send(peer, _sendBuffer.AsSpan(0, 2));
            return;
        }

        if (!known) return;
        var slot = _slots[player];
        slot.LastHeardMs = now;

        switch (type)
        {
            case MessageType.Commands:
                ReceiveCommands(slot, data);
                break;
            case MessageType.Bye:
                Remove(player, "left");
                break;
        }
    }

    private void ReceiveCommands(Slot slot, ReadOnlySpan<byte> data)
    {
        if (data.Length < 2) return;
        int count = data[1];
        int size = CommandCodec<TCommand>.Size;
        int offset = 2;

        for (int i = 0; i < count && offset + 4 + size <= data.Length; i++, offset += 4 + size)
        {
            int tick = BinaryPrimitives.ReadInt32LittleEndian(data[offset..]);
            if (tick <= slot.LastReceivedTick) continue; // redundant copy we already have
            slot.LastReceivedTick = tick;
            var command = CommandCodec<TCommand>.Read(data.Slice(offset + 4, size));
            slot.Enqueue(tick, _sim.Sanitize(command));
        }
    }

    private void RunTick(int tick)
    {
        int n = 0;
        for (int id = 0; id < _slots.Length; id++)
        {
            var slot = _slots[id];
            if (!slot.InUse) continue;

            if (slot.Count > QueueHighWater)
                while (slot.Count > QueueTarget) slot.Dequeue();

            // No command arrived in time: repeat the last one, as if the input were still held.
            if (slot.Count > 0)
            {
                var (commandTick, command) = slot.Dequeue();
                slot.LastConsumedTick = commandTick;
                slot.LastCommand = command;
            }
            _inputs[n++] = new PlayerInput<TCommand>(id, slot.LastCommand);
        }
        _sim.Tick(tick, _inputs.AsSpan(0, n));
    }

    private void SendSnapshots()
    {
        var buffer = _sendBuffer.AsSpan();
        for (int id = 0; id < _slots.Length; id++)
        {
            var slot = _slots[id];
            if (!slot.InUse) continue;

            buffer[0] = (byte)MessageType.Snapshot;
            BinaryPrimitives.WriteInt32LittleEndian(buffer[1..], CurrentTick);
            BinaryPrimitives.WriteInt32LittleEndian(buffer[5..], slot.LastConsumedTick);
            int length = _sim.WriteSnapshot(id, buffer[Protocol.SnapshotHeaderSize..]);
            _sender.Send(slot.Peer, buffer[..(Protocol.SnapshotHeaderSize + length)]);
        }
    }

    private void Join(int peer, int player, uint now)
    {
        var slot = _slots[player];
        slot.Reset();
        slot.Peer = peer;
        slot.LastHeardMs = now;
        _peerToPlayer[peer] = player;
        _sim.OnPlayerJoined(player);
        Log?.Invoke($"player {player} joined (peer {peer})");
    }

    private void Remove(int player, string reason)
    {
        var slot = _slots[player];
        _peerToPlayer.Remove(slot.Peer);
        slot.Reset();
        _sim.OnPlayerLeft(player);
        Log?.Invoke($"player {player} {reason}");
    }

    private void DropTimedOut(uint now)
    {
        for (int id = 0; id < _slots.Length; id++)
        {
            var slot = _slots[id];
            if (slot.InUse && now - slot.LastHeardMs > _timeoutMs) Remove(id, "timed out");
        }
    }

    private int FindFreeSlot()
    {
        for (int id = 0; id < _slots.Length; id++)
            if (!_slots[id].InUse) return id;
        return -1;
    }

    private void SendSingle(int peer, MessageType type)
    {
        _sendBuffer[0] = (byte)type;
        _sender.Send(peer, _sendBuffer.AsSpan(0, 1));
    }

    private sealed class Slot
    {
        private readonly (int Tick, TCommand Command)[] _queue = new (int, TCommand)[QueueCapacity];
        private int _head;

        public int Peer = -1;
        public uint LastHeardMs;
        public int LastReceivedTick;
        public int LastConsumedTick;
        public TCommand LastCommand;
        public int Count;

        public bool InUse => Peer >= 0;

        public void Enqueue(int tick, TCommand command)
        {
            if (Count == QueueCapacity) Dequeue();
            _queue[(_head + Count) % QueueCapacity] = (tick, command);
            Count++;
        }

        public (int Tick, TCommand Command) Dequeue()
        {
            var item = _queue[_head];
            _head = (_head + 1) % QueueCapacity;
            Count--;
            return item;
        }

        public void Reset()
        {
            Peer = -1;
            _head = 0;
            Count = 0;
            LastHeardMs = 0;
            LastReceivedTick = 0;
            LastConsumedTick = 0;
            LastCommand = default;
        }
    }
}

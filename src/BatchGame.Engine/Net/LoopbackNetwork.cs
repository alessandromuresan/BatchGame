using BatchGame.Engine.Ledger;

namespace BatchGame.Engine.Net;

/// <summary>
/// An in-memory network for tests: one server endpoint, any number of client endpoints,
/// optional fixed latency. On the server, client N is peer N (starting at 1).
/// </summary>
public sealed class LoopbackNetwork
{
    private readonly IClock _clock;
    private readonly uint _latencyMs;
    private readonly ServerEndpoint _server;
    private readonly List<ClientEndpoint> _clients = new();

    public LoopbackNetwork(IClock clock, uint latencyMs = 0)
    {
        _clock = clock;
        _latencyMs = latencyMs;
        _server = new ServerEndpoint(this);
    }

    public ITransport Server => _server;

    public ITransport CreateClient()
    {
        var client = new ClientEndpoint(this, _clients.Count + 1);
        _clients.Add(client);
        return client;
    }

    private readonly record struct InFlight(uint DeliverAt, int FromPeer, byte[] Data);

    private abstract class Endpoint(LoopbackNetwork net) : ITransport
    {
        private readonly Queue<InFlight> _inbox = new();
        protected LoopbackNetwork Net { get; } = net;
        public bool Closed { get; private set; }

        public void Deliver(int fromPeer, ReadOnlySpan<byte> data)
        {
            if (!Closed) _inbox.Enqueue(new InFlight(Net._clock.NowMs + Net._latencyMs, fromPeer, data.ToArray()));
        }

        public void Poll(FrameEventBuffer frame, uint now)
        {
            while (_inbox.Count > 0 && _inbox.Peek().DeliverAt <= now)
            {
                var message = _inbox.Dequeue();
                frame.PushWithPayload(EventType.Packet, now, message.Data, message.FromPeer);
            }
        }

        public abstract void Send(int peer, ReadOnlySpan<byte> data);

        public void Dispose() => Closed = true;
    }

    private sealed class ServerEndpoint(LoopbackNetwork net) : Endpoint(net)
    {
        public override void Send(int peer, ReadOnlySpan<byte> data)
        {
            if (peer >= 1 && peer <= Net._clients.Count) Net._clients[peer - 1].Deliver(0, data);
        }
    }

    private sealed class ClientEndpoint(LoopbackNetwork net, int peerId) : Endpoint(net)
    {
        public override void Send(int peer, ReadOnlySpan<byte> data)
        {
            if (!Closed) Net._server.Deliver(peerId, data);
        }
    }
}

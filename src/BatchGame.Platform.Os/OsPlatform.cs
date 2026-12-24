using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using BatchGame.Engine.Ledger;
using BatchGame.Engine.Net;

namespace BatchGame.Platform.Os;

/// <summary>The only place that reads the OS clock. Everything else gets time from the ledger.</summary>
public sealed class SystemClock : IClock
{
    private readonly Stopwatch _stopwatch = Stopwatch.StartNew();
    public uint NowMs => (uint)_stopwatch.ElapsedMilliseconds;
}

/// <summary>
/// Non-blocking UDP. As a server, each new remote endpoint gets a peer id (1, 2, ...).
/// As a client, only datagrams from the server are accepted, as peer 0.
/// </summary>
public sealed class UdpTransport : ITransport
{
    private const int SioUdpConnReset = unchecked((int)0x9800000C);

    private readonly Socket _socket;
    private readonly IPEndPoint? _server;
    private readonly Dictionary<IPEndPoint, int> _peerIds = new();
    private readonly List<IPEndPoint> _peers = new();
    private readonly byte[] _receiveBuffer = new byte[2048];

    private UdpTransport(Socket socket, IPEndPoint? server)
    {
        _socket = socket;
        _server = server;
        _socket.Blocking = false;
        // Windows reports an earlier send to a closed port as an error on the next receive; turn that off.
        if (OperatingSystem.IsWindows()) _socket.IOControl(SioUdpConnReset, [0, 0, 0, 0], null);
    }

    public static UdpTransport Listen(int port)
    {
        var socket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
        socket.Bind(new IPEndPoint(IPAddress.Any, port));
        return new UdpTransport(socket, server: null);
    }

    public static UdpTransport Connect(string host, int port)
    {
        var address = Dns.GetHostAddresses(host).First(a => a.AddressFamily == AddressFamily.InterNetwork);
        var socket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
        socket.Bind(new IPEndPoint(IPAddress.Any, 0));
        return new UdpTransport(socket, new IPEndPoint(address, port));
    }

    public void Poll(FrameEventBuffer frame, uint now)
    {
        while (_socket.Available > 0)
        {
            EndPoint from = new IPEndPoint(IPAddress.Any, 0);
            int length;
            try
            {
                length = _socket.ReceiveFrom(_receiveBuffer, SocketFlags.None, ref from);
            }
            catch (SocketException e) when (e.SocketErrorCode is SocketError.WouldBlock)
            {
                return;
            }
            catch (SocketException e) when (e.SocketErrorCode is SocketError.ConnectionReset or SocketError.MessageSize)
            {
                continue;
            }

            int peer = PeerOf((IPEndPoint)from);
            if (peer >= 0)
                frame.PushWithPayload(EventType.Packet, now, _receiveBuffer.AsSpan(0, length), peer);
        }
    }

    public void Send(int peer, ReadOnlySpan<byte> data)
    {
        EndPoint? target = _server ?? (peer >= 1 && peer <= _peers.Count ? _peers[peer - 1] : null);
        if (target is null) return;
        try
        {
            _socket.SendTo(data, SocketFlags.None, target);
        }
        catch (SocketException)
        {
            // UDP is best-effort; the protocol already tolerates loss.
        }
    }

    public void Dispose() => _socket.Dispose();

    private int PeerOf(IPEndPoint from)
    {
        if (_server is not null) return from.Equals(_server) ? 0 : -1;
        if (_peerIds.TryGetValue(from, out int id)) return id;

        var key = new IPEndPoint(from.Address, from.Port);
        _peers.Add(key);
        id = _peers.Count;
        _peerIds[key] = id;
        return id;
    }
}

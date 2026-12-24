using System.Buffers.Binary;
using System.Numerics;
using BatchGame.Shooter.Simulation;

namespace BatchGame.Shooter;

public struct SnapshotPlayer
{
    public int Id;
    public bool Alive;
    public Vector2 Position;
    public int Health;
    public int Score;
    public Vector2 Aim;
}

public struct SnapshotBullet
{
    public Vector2 Position;
    public int Owner;
}

/// <summary>
/// The shooter's snapshot wire format (game-defined; the engine only carries the bytes).
/// [player count u8] then per player: id u8, flags u8, x u16, y u16, health u8, score u16, aimX u16, aimY u16
/// [bullet count u8] then per bullet: x u16, y u16, owner u8. Positions in 1/4 pixels.
/// Worst case 1 + 8*13 + 1 + 128*5 = 746 bytes: one datagram.
/// </summary>
public sealed class ShooterSnapshot
{
    private const int PlayerBytes = 13;
    private const int BulletBytes = 5;

    public int ServerTick { get; private set; }
    public SnapshotPlayer[] Players { get; } = new SnapshotPlayer[ShooterRules.MaxPlayers];
    public int PlayerCount { get; private set; }
    public SnapshotBullet[] Bullets { get; } = new SnapshotBullet[ShooterRules.MaxBullets];
    public int BulletCount { get; private set; }

    public bool TryFind(int playerId, out SnapshotPlayer player)
    {
        for (int i = 0; i < PlayerCount; i++)
        {
            if (Players[i].Id != playerId) continue;
            player = Players[i];
            return true;
        }
        player = default;
        return false;
    }

    public static int Encode(ReadOnlySpan<PlayerState> players, ReadOnlySpan<BulletState> bullets, Span<byte> dest)
    {
        int at = 0;
        int countAt = at++;
        int count = 0;
        for (int id = 0; id < players.Length; id++)
        {
            ref readonly var p = ref players[id];
            if (!p.Connected) continue;
            dest[at++] = (byte)id;
            dest[at++] = (byte)(p.Alive ? 1 : 0);
            WriteU16(dest, ref at, Quantize(p.Position.X));
            WriteU16(dest, ref at, Quantize(p.Position.Y));
            dest[at++] = (byte)Math.Clamp(p.Health, 0, 255);
            WriteU16(dest, ref at, (ushort)Math.Clamp(p.Score, 0, ushort.MaxValue));
            WriteU16(dest, ref at, (ushort)Math.Clamp((int)p.Command.AimX, 0, ushort.MaxValue));
            WriteU16(dest, ref at, (ushort)Math.Clamp((int)p.Command.AimY, 0, ushort.MaxValue));
            count++;
        }
        dest[countAt] = (byte)count;

        countAt = at++;
        count = 0;
        for (int i = 0; i < bullets.Length && at + BulletBytes <= dest.Length; i++)
        {
            ref readonly var b = ref bullets[i];
            if (!b.Active) continue;
            WriteU16(dest, ref at, Quantize(b.Position.X));
            WriteU16(dest, ref at, Quantize(b.Position.Y));
            dest[at++] = (byte)b.Owner;
            count++;
        }
        dest[countAt] = (byte)count;
        return at;
    }

    public bool TryDecode(int serverTick, ReadOnlySpan<byte> src)
    {
        int at = 0;
        if (src.Length < 1) return false;
        int players = src[at++];
        if (players > Players.Length || src.Length < at + players * PlayerBytes + 1) return false;
        for (int i = 0; i < players; i++)
        {
            ref var p = ref Players[i];
            p.Id = src[at++];
            p.Alive = (src[at++] & 1) != 0;
            p.Position = new Vector2(Dequantize(ReadU16(src, ref at)), Dequantize(ReadU16(src, ref at)));
            p.Health = src[at++];
            p.Score = ReadU16(src, ref at);
            p.Aim = new Vector2(ReadU16(src, ref at), ReadU16(src, ref at));
        }

        int bullets = src[at++];
        if (bullets > Bullets.Length || src.Length < at + bullets * BulletBytes) return false;
        for (int i = 0; i < bullets; i++)
        {
            ref var b = ref Bullets[i];
            b.Position = new Vector2(Dequantize(ReadU16(src, ref at)), Dequantize(ReadU16(src, ref at)));
            b.Owner = src[at++];
        }

        ServerTick = serverTick;
        PlayerCount = players;
        BulletCount = bullets;
        return true;
    }

    private static ushort Quantize(float v) => (ushort)Math.Clamp(MathF.Round(v * ShooterRules.PositionScale), 0, ushort.MaxValue);
    private static float Dequantize(ushort v) => v / ShooterRules.PositionScale;

    private static void WriteU16(Span<byte> dest, ref int at, ushort value)
    {
        BinaryPrimitives.WriteUInt16LittleEndian(dest[at..], value);
        at += 2;
    }

    private static ushort ReadU16(ReadOnlySpan<byte> src, ref int at)
    {
        ushort value = BinaryPrimitives.ReadUInt16LittleEndian(src[at..]);
        at += 2;
        return value;
    }
}

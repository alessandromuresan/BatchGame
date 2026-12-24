using System.Numerics;
using System.Runtime.InteropServices;

namespace BatchGame.Shooter;

[Flags]
public enum ShooterButtons : byte
{
    None = 0,
    Fire = 1,
}

/// <summary>
/// What a player could physically do this tick: move direction, aim point, buttons.
/// Never outcomes ("I moved to P"): the server decides those.
/// </summary>
[StructLayout(LayoutKind.Sequential, Pack = 1)]
public struct ShooterCommand
{
    public sbyte MoveX;  // -127..127
    public sbyte MoveY;  // -127..127
    public short AimX;   // world pixels
    public short AimY;
    public ShooterButtons Buttons;
}

public static class ShooterRules
{
    public const int TicksPerSecond = 60;
    public const int WorldWidth = 960;
    public const int WorldHeight = 640;
    public const int MaxPlayers = 8;
    public const int MaxBullets = 128;

    public const float PlayerRadius = 16f;
    public const float PlayerSpeed = 220f;          // pixels per second
    public const int MaxHealth = 100;
    public const int RespawnTicks = 2 * TicksPerSecond;

    public const float BulletRadius = 4f;
    public const float BulletSpeed = 600f;          // pixels per second
    public const int BulletLifetimeTicks = 90;
    public const int BulletDamage = 25;
    public const int FireCooldownTicks = 10;

    public const float SpawnMargin = 48f;
    public const float MinSpawnDistance = 200f;

    /// <summary>
    /// Positions live on a 1/4-pixel grid, exactly what snapshots can carry. Server and client
    /// therefore start prediction from bit-identical values (Q3 does the same with SnapVector).
    /// </summary>
    public const float PositionScale = 4f;

    public static float Snap(float v) => MathF.Round(v * PositionScale) / PositionScale;
    public static Vector2 Snap(Vector2 v) => new(Snap(v.X), Snap(v.Y));
}

/// <summary>
/// Player movement, shared by the server (authoritative) and the client (prediction).
/// Both must run exactly this code on exactly the same inputs.
/// </summary>
public static class PlayerMovement
{
    private static readonly Vector2 Min = new(ShooterRules.PlayerRadius, ShooterRules.PlayerRadius);
    private static readonly Vector2 Max = new(ShooterRules.WorldWidth - ShooterRules.PlayerRadius, ShooterRules.WorldHeight - ShooterRules.PlayerRadius);

    public static void Step(ref Vector2 position, in ShooterCommand command)
    {
        var direction = new Vector2(command.MoveX, command.MoveY) / 127f;
        float lengthSquared = direction.LengthSquared();
        if (lengthSquared > 1f) direction /= MathF.Sqrt(lengthSquared); // diagonals are not faster

        var next = position + direction * (ShooterRules.PlayerSpeed / ShooterRules.TicksPerSecond);
        position = ShooterRules.Snap(Vector2.Clamp(next, Min, Max));
    }
}

/// <summary>xorshift32. Seeded, and part of the simulation state (it is hashed and would be snapshotted).</summary>
public struct GameRng(uint seed)
{
    private uint _state = seed == 0 ? 0x9E3779B9u : seed;

    public readonly uint State => _state;

    public uint NextUInt()
    {
        uint x = _state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        return _state = x;
    }

    /// <summary>Uniform in [0, 1).</summary>
    public float NextFloat() => (NextUInt() >> 8) * (1f / 16777216f);

    public float Range(float min, float max) => min + (max - min) * NextFloat();
}

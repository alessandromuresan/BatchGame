using System.Numerics;
using BatchGame.Engine.Server;
using BatchGame.Engine.Sim;

namespace BatchGame.Shooter.Simulation;

public struct PlayerState
{
    public bool Connected;
    public bool Alive;
    public Vector2 Position;
    public int Health;
    public int FireCooldown;
    public int RespawnTimer;
    public int Score;
    public int Deaths;
    public ShooterCommand Command;
}

public struct BulletState
{
    public bool Active;
    public Vector2 Position;
    public Vector2 Velocity;   // pixels per tick
    public int Owner;
    public int TicksLeft;
}

// Simulation events: facts the simulation produced. Outputs, never journaled.
public readonly record struct PlayerSpawned(int PlayerId, Vector2 Position);
public readonly record struct ShotFired(int PlayerId);
public readonly record struct PlayerHit(int Target, int Shooter, int Damage);
public readonly record struct PlayerKilled(int Victim, int Killer);

public sealed class ShooterEvents
{
    public readonly EventStream<PlayerSpawned> Spawned = new();
    public readonly EventStream<ShotFired> Fired = new();
    public readonly EventStream<PlayerHit> Hits = new();
    public readonly EventStream<PlayerKilled> Kills = new();

    public void Clear()
    {
        Spawned.Clear();
        Fired.Clear();
        Hits.Clear();
        Kills.Clear();
    }
}

/// <summary>The authoritative top-down shooter. Runs on the server only.</summary>
public sealed class ShooterSimulation(uint seed = 0x5EED1234u) : IServerSimulation<ShooterCommand>
{
    private readonly PlayerState[] _players = new PlayerState[ShooterRules.MaxPlayers];
    private readonly BulletState[] _bullets = new BulletState[ShooterRules.MaxBullets];
    private GameRng _rng = new(seed);

    public int MaxPlayers => ShooterRules.MaxPlayers;
    public int TicksPerSecond => ShooterRules.TicksPerSecond;
    public int CurrentTick { get; private set; }

    public ReadOnlySpan<PlayerState> Players => _players;
    public ReadOnlySpan<BulletState> Bullets => _bullets;

    /// <summary>This tick's events. Valid inside <see cref="TickCompleted"/> handlers.</summary>
    public ShooterEvents Events { get; } = new();

    /// <summary>Read-only observers (logging, stats). They must not change simulation state.</summary>
    public event Action<int, ShooterEvents>? TickCompleted;

    public void OnPlayerJoined(int playerId)
    {
        _players[playerId] = new PlayerState { Connected = true };
        Spawn(playerId);
    }

    public void OnPlayerLeft(int playerId) => _players[playerId] = default;

    public ShooterCommand Sanitize(in ShooterCommand command) => new()
    {
        MoveX = Math.Max(command.MoveX, (sbyte)-127),
        MoveY = Math.Max(command.MoveY, (sbyte)-127),
        AimX = (short)Math.Clamp((int)command.AimX, 0, ShooterRules.WorldWidth),
        AimY = (short)Math.Clamp((int)command.AimY, 0, ShooterRules.WorldHeight),
        Buttons = command.Buttons & ShooterButtons.Fire,
    };

    public void Tick(int tick, ReadOnlySpan<PlayerInput<ShooterCommand>> inputs)
    {
        CurrentTick = tick;

        foreach (ref readonly var input in inputs)
            if ((uint)input.PlayerId < (uint)_players.Length && _players[input.PlayerId].Connected)
                _players[input.PlayerId].Command = input.Command;

        for (int id = 0; id < _players.Length; id++)
        {
            ref var player = ref _players[id];
            if (!player.Connected) continue;

            if (!player.Alive)
            {
                if (--player.RespawnTimer <= 0) Spawn(id);
                continue;
            }

            PlayerMovement.Step(ref player.Position, player.Command);

            if (player.FireCooldown > 0) player.FireCooldown--;
            if ((player.Command.Buttons & ShooterButtons.Fire) != 0 && player.FireCooldown == 0)
                Fire(id, ref player);
        }

        StepBullets();

        TickCompleted?.Invoke(tick, Events);
        Events.Clear();
    }

    public int WriteSnapshot(int forPlayer, Span<byte> destination)
        => ShooterSnapshot.Encode(_players, _bullets, destination);

    public ulong ComputeStateHash()
    {
        var h = new StateHasher();
        h.Add(CurrentTick);
        h.Add(_rng.State);
        foreach (ref readonly var p in _players.AsSpan())
        {
            h.Add(p.Connected); h.Add(p.Alive);
            h.Add(p.Position.X); h.Add(p.Position.Y);
            h.Add(p.Health); h.Add(p.FireCooldown); h.Add(p.RespawnTimer);
            h.Add(p.Score); h.Add(p.Deaths);
        }
        foreach (ref readonly var b in _bullets.AsSpan())
        {
            h.Add(b.Active);
            h.Add(b.Position.X); h.Add(b.Position.Y);
            h.Add(b.Velocity.X); h.Add(b.Velocity.Y);
            h.Add(b.Owner); h.Add(b.TicksLeft);
        }
        return h.Value;
    }

    private void Spawn(int id)
    {
        // Pick the candidate farthest from everyone else, stopping early once one is far enough.
        var best = Vector2.Zero;
        float bestNearest = -1f;
        for (int attempt = 0; attempt < 12; attempt++)
        {
            var candidate = ShooterRules.Snap(new Vector2(
                _rng.Range(ShooterRules.SpawnMargin, ShooterRules.WorldWidth - ShooterRules.SpawnMargin),
                _rng.Range(ShooterRules.SpawnMargin, ShooterRules.WorldHeight - ShooterRules.SpawnMargin)));

            float nearest = float.MaxValue;
            for (int other = 0; other < _players.Length; other++)
                if (other != id && _players[other].Alive)
                    nearest = MathF.Min(nearest, Vector2.DistanceSquared(candidate, _players[other].Position));

            if (nearest > bestNearest)
            {
                best = candidate;
                bestNearest = nearest;
            }
            if (nearest >= ShooterRules.MinSpawnDistance * ShooterRules.MinSpawnDistance) break;
        }

        ref var player = ref _players[id];
        player.Alive = true;
        player.Position = best;
        player.Health = ShooterRules.MaxHealth;
        player.FireCooldown = 0;
        player.RespawnTimer = 0;
        Events.Spawned.Emit(new PlayerSpawned(id, best));
    }

    private void Fire(int id, ref PlayerState player)
    {
        int slot = Array.FindIndex(_bullets, b => !b.Active);
        if (slot < 0) return;

        var toAim = new Vector2(player.Command.AimX, player.Command.AimY) - player.Position;
        float lengthSquared = toAim.LengthSquared();
        var direction = lengthSquared > 1e-4f ? toAim / MathF.Sqrt(lengthSquared) : Vector2.UnitX;

        _bullets[slot] = new BulletState
        {
            Active = true,
            Position = player.Position + direction * (ShooterRules.PlayerRadius + ShooterRules.BulletRadius + 1f),
            Velocity = direction * (ShooterRules.BulletSpeed / ShooterRules.TicksPerSecond),
            Owner = id,
            TicksLeft = ShooterRules.BulletLifetimeTicks,
        };
        player.FireCooldown = ShooterRules.FireCooldownTicks;
        Events.Fired.Emit(new ShotFired(id));
    }

    private void StepBullets()
    {
        const float hitRadius = ShooterRules.PlayerRadius + ShooterRules.BulletRadius;
        for (int i = 0; i < _bullets.Length; i++)
        {
            ref var bullet = ref _bullets[i];
            if (!bullet.Active) continue;

            bullet.Position += bullet.Velocity;
            if (--bullet.TicksLeft <= 0 || !InsideWorld(bullet.Position))
            {
                bullet.Active = false;
                continue;
            }

            for (int target = 0; target < _players.Length; target++)
            {
                if (target == bullet.Owner || !_players[target].Alive) continue;
                if (Vector2.DistanceSquared(bullet.Position, _players[target].Position) > hitRadius * hitRadius) continue;

                bullet.Active = false;
                Damage(target, bullet.Owner);
                break;
            }
        }
    }

    private void Damage(int target, int shooter)
    {
        ref var victim = ref _players[target];
        victim.Health -= ShooterRules.BulletDamage;
        Events.Hits.Emit(new PlayerHit(target, shooter, ShooterRules.BulletDamage));
        if (victim.Health > 0) return;

        victim.Alive = false;
        victim.Deaths++;
        victim.RespawnTimer = ShooterRules.RespawnTicks;
        if (_players[shooter].Connected) _players[shooter].Score++;
        Events.Kills.Emit(new PlayerKilled(target, shooter));
    }

    private static bool InsideWorld(Vector2 p)
        => p.X >= 0 && p.Y >= 0 && p.X <= ShooterRules.WorldWidth && p.Y <= ShooterRules.WorldHeight;
}

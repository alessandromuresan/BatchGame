using System.Numerics;
using BatchGame.Engine.Client;
using BatchGame.Engine.Rendering;

namespace BatchGame.Shooter.Client;

/// <summary>
/// Client side of the shooter: keeps the last two snapshots, predicts the local player with the
/// same <see cref="PlayerMovement"/> code the server runs, and draws everything.
/// </summary>
public sealed class ShooterClientGame : IClientGame<ShooterCommand>, IGameView
{
    private const float TickMs = 1000f / ShooterRules.TicksPerSecond;

    private static readonly Color[] Palette =
    [
        new(235, 87, 87), new(86, 156, 245), new(98, 205, 112), new(242, 201, 76),
        new(187, 107, 217), new(80, 214, 204), new(247, 141, 62), new(225, 225, 225),
    ];

    private ShooterSnapshot _previous = new();
    private ShooterSnapshot _latest = new();
    private bool _hasPrevious;
    private bool _hasLatest;
    private uint _latestReceivedAt;
    private Vector2 _predicted;
    private Vector2 _localAim;

    public int LocalPlayerId { get; private set; } = -1;
    public bool HasPrediction { get; private set; }
    public Vector2 PredictedPosition => _predicted;
    public ShooterSnapshot? Latest => _hasLatest ? _latest : null;

    public void OnConnected(int playerId) => LocalPlayerId = playerId;

    public void OnSnapshot(int serverTick, ReadOnlySpan<byte> payload, ReadOnlySpan<TickCommand<ShooterCommand>> unackedCommands, uint nowMs)
    {
        if (!_previous.TryDecode(serverTick, payload)) return; // decode into the spare buffer, then swap
        (_previous, _latest) = (_latest, _previous);
        _hasPrevious = _hasLatest;
        _hasLatest = true;
        _latestReceivedAt = nowMs;

        // Reconcile: start from the authoritative position, re-apply what the server hasn't seen yet.
        if (_latest.TryFind(LocalPlayerId, out var me) && me.Alive)
        {
            var position = me.Position;
            foreach (ref readonly var pending in unackedCommands)
                PlayerMovement.Step(ref position, pending.Command);
            _predicted = position;
            HasPrediction = true;
        }
        else
        {
            HasPrediction = false;
        }
    }

    public void Predict(int tick, in ShooterCommand command)
    {
        _localAim = new Vector2(command.AimX, command.AimY);
        if (HasPrediction) PlayerMovement.Step(ref _predicted, command);
    }

    public void Render(IRenderer r, uint nowMs)
    {
        r.BeginFrame(new Color(16, 18, 26));
        DrawArena(r);

        if (!_hasLatest)
        {
            float pulse = 8f + 6f * MathF.Abs(MathF.Sin(nowMs / 300f));
            r.FillCircle(ShooterRules.WorldWidth / 2f, ShooterRules.WorldHeight / 2f, pulse, new Color(120, 120, 150));
            r.EndFrame();
            return;
        }

        // Remote entities are drawn between the last two snapshots: one tick in the past, but smooth.
        float alpha = Math.Clamp((nowMs - _latestReceivedAt) / TickMs, 0f, 1f);

        for (int i = 0; i < _latest.BulletCount; i++)
        {
            ref readonly var b = ref _latest.Bullets[i];
            r.FillCircle(b.Position.X, b.Position.Y, ShooterRules.BulletRadius, ColorOf(b.Owner).Scale(1.25f));
        }

        for (int i = 0; i < _latest.PlayerCount; i++)
        {
            ref readonly var p = ref _latest.Players[i];
            if (!p.Alive) continue;

            bool local = p.Id == LocalPlayerId;
            var position = local && HasPrediction ? _predicted : Interpolate(p, alpha);
            var aim = local ? _localAim : p.Aim;
            DrawPlayer(r, position, aim, p.Health, ColorOf(p.Id), local);
        }

        DrawScores(r);
        r.EndFrame();
    }

    private Vector2 Interpolate(in SnapshotPlayer current, float alpha)
        => _hasPrevious && _previous.TryFind(current.Id, out var before) && before.Alive
            ? Vector2.Lerp(before.Position, current.Position, alpha)
            : current.Position;

    private static void DrawArena(IRenderer r)
    {
        var border = new Color(48, 52, 70);
        r.FillRect(0, 0, ShooterRules.WorldWidth, 2, border);
        r.FillRect(0, ShooterRules.WorldHeight - 2, ShooterRules.WorldWidth, 2, border);
        r.FillRect(0, 0, 2, ShooterRules.WorldHeight, border);
        r.FillRect(ShooterRules.WorldWidth - 2, 0, 2, ShooterRules.WorldHeight, border);
    }

    private static void DrawPlayer(IRenderer r, Vector2 position, Vector2 aim, int health, Color color, bool local)
    {
        const float radius = ShooterRules.PlayerRadius;
        if (local) r.FillCircle(position.X, position.Y, radius + 3, new Color(250, 250, 250));
        r.FillCircle(position.X, position.Y, radius, color);

        var toAim = aim - position;
        var direction = toAim.LengthSquared() > 1f ? Vector2.Normalize(toAim) : Vector2.UnitX;
        var barrel = position + direction * (radius - 1);
        r.FillCircle(barrel.X, barrel.Y, 6, color.Scale(0.55f));

        float width = radius * 2;
        float fraction = Math.Clamp(health / (float)ShooterRules.MaxHealth, 0f, 1f);
        r.FillRect(position.X - radius, position.Y - radius - 10, width, 4, new Color(70, 20, 20));
        r.FillRect(position.X - radius, position.Y - radius - 10, width * fraction, 4, new Color(110, 220, 110));
    }

    private void DrawScores(IRenderer r)
    {
        for (int i = 0; i < _latest.PlayerCount; i++)
        {
            ref readonly var p = ref _latest.Players[i];
            float y = 16 + i * 14;
            var color = ColorOf(p.Id);
            r.FillCircle(14, y, 5, p.Id == LocalPlayerId ? new Color(250, 250, 250) : color);
            for (int s = 0; s < Math.Min(p.Score, 60); s++)
                r.FillRect(26 + s * 7, y - 3, 5, 6, color);
        }
    }

    private static Color ColorOf(int playerId) => Palette[playerId % Palette.Length];
}

using System.Numerics;
using BatchGame.Engine.Input;
using BatchGame.Engine.Ledger;

namespace BatchGame.Shooter.Client;

/// <summary>
/// A fake input device: it "looks at the screen" (the client's latest snapshot) and produces the
/// same raw key and pointer events a human would. It plugs in where SDL would, so a bot is just a
/// client with a different platform layer.
/// </summary>
public sealed class BotInput(ShooterClientGame view, uint seed) : IEventProducer
{
    private static readonly Key[] Horizontal = [Key.None, Key.A, Key.D];
    private static readonly Key[] Vertical = [Key.None, Key.W, Key.S];

    private GameRng _rng = new(seed);
    private uint _nextDecisionAt;
    private Key _horizontal = Key.None;
    private Key _vertical = Key.None;
    private bool _firing;

    public void Poll(FrameEventBuffer frame, uint now)
    {
        if (now >= _nextDecisionAt)
        {
            _nextDecisionAt = now + 300 + _rng.NextUInt() % 700;
            Switch(frame, now, ref _horizontal, Horizontal[_rng.NextUInt() % 3]);
            Switch(frame, now, ref _vertical, Vertical[_rng.NextUInt() % 3]);
        }

        if (TryFindTarget(out var target))
        {
            var jitter = new Vector2(_rng.Range(-14, 14), _rng.Range(-14, 14));
            frame.PushPointer(now, (int)(target.X + jitter.X), (int)(target.Y + jitter.Y));
            if (!_firing) frame.PushKey(now, Key.MouseLeft, down: true);
            _firing = true;
        }
        else if (_firing)
        {
            frame.PushKey(now, Key.MouseLeft, down: false);
            _firing = false;
        }
    }

    private bool TryFindTarget(out Vector2 target)
    {
        target = default;
        var snapshot = view.Latest;
        if (snapshot is null || !view.HasPrediction) return false;

        float best = float.MaxValue;
        for (int i = 0; i < snapshot.PlayerCount; i++)
        {
            ref readonly var p = ref snapshot.Players[i];
            if (!p.Alive || p.Id == view.LocalPlayerId) continue;
            float distance = Vector2.DistanceSquared(p.Position, view.PredictedPosition);
            if (distance >= best) continue;
            best = distance;
            target = p.Position;
        }
        return best < float.MaxValue;
    }

    private static void Switch(FrameEventBuffer frame, uint now, ref Key current, Key next)
    {
        if (current == next) return;
        if (current != Key.None) frame.PushKey(now, current, down: false);
        if (next != Key.None) frame.PushKey(now, next, down: true);
        current = next;
    }
}

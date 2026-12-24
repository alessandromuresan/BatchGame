using BatchGame.Engine.Client;
using BatchGame.Engine.Input;
using BatchGame.Engine.Ledger;

namespace BatchGame.Shooter.Client;

public enum ShooterAction
{
    MoveUp,
    MoveDown,
    MoveLeft,
    MoveRight,
    Fire,
}

/// <summary>
/// Raw keys and pointer → <see cref="ShooterCommand"/>. Bindings are per-user configuration and
/// never leave the client; the server only ever sees commands.
/// </summary>
public sealed class ShooterCommandMapper(IReadOnlyDictionary<Key, ShooterAction> bindings) : ICommandMapper<ShooterCommand>
{
    private readonly HashSet<Key> _held = new();
    private readonly HashSet<Key> _tapped = new(); // pressed during the frame, even if already released
    private int _pointerX = ShooterRules.WorldWidth / 2;
    private int _pointerY = ShooterRules.WorldHeight / 2;

    public ShooterCommandMapper() : this(DefaultBindings()) { }

    public static Dictionary<Key, ShooterAction> DefaultBindings() => new()
    {
        [Key.W] = ShooterAction.MoveUp,
        [Key.Up] = ShooterAction.MoveUp,
        [Key.S] = ShooterAction.MoveDown,
        [Key.Down] = ShooterAction.MoveDown,
        [Key.A] = ShooterAction.MoveLeft,
        [Key.Left] = ShooterAction.MoveLeft,
        [Key.D] = ShooterAction.MoveRight,
        [Key.Right] = ShooterAction.MoveRight,
        [Key.MouseLeft] = ShooterAction.Fire,
        [Key.Space] = ShooterAction.Fire,
    };

    public void Consume(FrameEventBuffer frame)
    {
        foreach (ref readonly Event e in frame.Events)
        {
            switch (e.Type)
            {
                case EventType.Key:
                    var (key, down) = e.AsKey();
                    if (down)
                    {
                        _held.Add(key);
                        _tapped.Add(key);
                    }
                    else
                    {
                        _held.Remove(key);
                    }
                    break;

                case EventType.PointerPosition:
                    (_pointerX, _pointerY) = e.AsPointer();
                    break;
            }
        }
    }

    public ShooterCommand Build(int tick)
    {
        Span<bool> active = stackalloc bool[5];
        foreach (var key in _held) Mark(key, active);
        foreach (var key in _tapped) Mark(key, active);
        _tapped.Clear(); // a quick tap counts for one tick, not for every tick in the frame

        return new ShooterCommand
        {
            MoveX = Axis(active[(int)ShooterAction.MoveLeft], active[(int)ShooterAction.MoveRight]),
            MoveY = Axis(active[(int)ShooterAction.MoveUp], active[(int)ShooterAction.MoveDown]),
            AimX = (short)Math.Clamp(_pointerX, 0, ShooterRules.WorldWidth),
            AimY = (short)Math.Clamp(_pointerY, 0, ShooterRules.WorldHeight),
            Buttons = active[(int)ShooterAction.Fire] ? ShooterButtons.Fire : ShooterButtons.None,
        };
    }

    private void Mark(Key key, Span<bool> active)
    {
        if (bindings.TryGetValue(key, out var action)) active[(int)action] = true;
    }

    private static sbyte Axis(bool negative, bool positive) => (sbyte)((positive ? 127 : 0) - (negative ? 127 : 0));
}

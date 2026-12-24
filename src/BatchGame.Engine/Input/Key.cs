using BatchGame.Engine.Ledger;

namespace BatchGame.Engine.Input;

/// <summary>Engine-owned key and button codes. Platform layers map their native codes to these.</summary>
public enum Key
{
    None = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    D0, D1, D2, D3, D4, D5, D6, D7, D8, D9,
    Space, Enter, Escape, Tab, Backspace,
    LeftShift, RightShift, LeftControl, RightControl,
    Up, Down, Left, Right,
    MouseLeft, MouseMiddle, MouseRight,
}

/// <summary>Typed constructors and accessors, so nobody reads raw A/B slots.</summary>
public static class InputEvents
{
    public static bool PushKey(this FrameEventBuffer frame, uint time, Key key, bool down)
        => frame.Push(EventType.Key, time, (int)key, down ? 1 : 0);

    public static bool PushPointer(this FrameEventBuffer frame, uint time, int x, int y)
        => frame.Push(EventType.PointerPosition, time, x, y);

    public static (Key Key, bool Down) AsKey(in this Event e)
    {
        if (e.Type != EventType.Key) throw new InvalidOperationException($"Expected a Key event, got {e.Type}.");
        return ((Key)e.A, e.B != 0);
    }

    public static (int X, int Y) AsPointer(in this Event e)
    {
        if (e.Type != EventType.PointerPosition) throw new InvalidOperationException($"Expected a PointerPosition event, got {e.Type}.");
        return (e.A, e.B);
    }
}

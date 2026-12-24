namespace BatchGame.Engine.Ledger;

/// <summary>
/// Kinds of raw input event. The meaning of <see cref="Event.A"/> and <see cref="Event.B"/>
/// is documented on each value; use the typed helpers in <c>BatchGame.Engine.Input.InputEvents</c>
/// instead of reading A/B directly.
/// </summary>
public enum EventType : byte
{
    /// <summary>Closes a frame: "it is now <see cref="Event.Time"/>". No A, B or payload.</summary>
    Tick = 0,

    /// <summary>A = (int)<see cref="Input.Key"/>, B = 1 pressed / 0 released.</summary>
    Key = 1,

    /// <summary>Absolute pointer position in window pixels: A = x, B = y.</summary>
    PointerPosition = 2,

    /// <summary>A network packet arrived. A = transport-specific peer id, payload = packet bytes.</summary>
    Packet = 3,

    /// <summary>The user asked to close the application (for example the window's close button).</summary>
    Quit = 4,
}

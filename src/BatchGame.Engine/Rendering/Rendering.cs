namespace BatchGame.Engine.Rendering;

public readonly record struct Color(byte R, byte G, byte B, byte A = 255)
{
    public Color Scale(float factor) => new(
        (byte)Math.Clamp(R * factor, 0, 255),
        (byte)Math.Clamp(G * factor, 0, 255),
        (byte)Math.Clamp(B * factor, 0, 255),
        A);
}

/// <summary>Minimal immediate-mode 2D renderer. Coordinates are window pixels.</summary>
public interface IRenderer
{
    int Width { get; }
    int Height { get; }

    void BeginFrame(Color clear);
    void FillRect(float x, float y, float width, float height, Color color);
    void FillCircle(float centerX, float centerY, float radius, Color color);
    void EndFrame();
}

/// <summary>Presentation: reads game state, draws it, never feeds anything back into the simulation.</summary>
public interface IGameView
{
    void Render(IRenderer renderer, uint nowMs);
}

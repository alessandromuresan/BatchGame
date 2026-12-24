using System.Runtime.InteropServices;
using BatchGame.Engine.Input;
using BatchGame.Engine.Ledger;
using BatchGame.Engine.Rendering;
using Silk.NET.SDL;
using Color = BatchGame.Engine.Rendering.Color;
using EventType = BatchGame.Engine.Ledger.EventType;
using SdlEvent = Silk.NET.SDL.Event;

namespace BatchGame.Platform.Sdl;

/// <summary>
/// SDL2 window, input and renderer. Implements engine interfaces only; no SDL type, scancode
/// or event ever crosses out of this assembly. Input becomes ledger events with engine <see cref="Key"/> codes.
/// </summary>
public sealed unsafe class SdlPlatform : IEventProducer, IRenderer, IDisposable
{
    // SDL2 constants, spelled out to stay independent of binding-generator naming.
    private const uint InitVideo = 0x20;
    private const uint EvQuit = 0x100, EvKeyDown = 0x300, EvKeyUp = 0x301;
    private const uint EvMouseMotion = 0x400, EvMouseButtonDown = 0x401, EvMouseButtonUp = 0x402;
    private const int WindowPosCentered = 0x2FFF0000;
    private const uint WindowShown = 0x4;
    private const uint RendererAccelerated = 0x2, RendererPresentVsync = 0x4;
    private const uint PixelFormatArgb8888 = 0x16362004;

    private readonly Silk.NET.SDL.Sdl _sdl;
    private readonly Window* _window;
    private readonly Renderer* _renderer;
    private string? _screenshotPath;
    private bool _disposed;

    public SdlPlatform(string title, int width, int height, bool vsync = true)
    {
        Width = width;
        Height = height;
        _sdl = Silk.NET.SDL.Sdl.GetApi();
        if (_sdl.Init(InitVideo) != 0) throw new InvalidOperationException($"SDL_Init failed: {LastError()}");

        _window = _sdl.CreateWindow(title, WindowPosCentered, WindowPosCentered, width, height, WindowShown);
        if (_window == null) throw new InvalidOperationException($"SDL_CreateWindow failed: {LastError()}");

        // SDL2's default Windows backend (Direct3D 9) presented every other vblank under vsync here
        // (~30 fps on a 60 Hz display); Direct3D 11 holds 60. An SDL_RENDER_DRIVER env var still wins.
        if (OperatingSystem.IsWindows()) _sdl.SetHint("SDL_RENDER_DRIVER", "direct3d11");

        uint flags = RendererAccelerated | (vsync ? RendererPresentVsync : 0);
        _renderer = _sdl.CreateRenderer(_window, -1, flags);
        if (_renderer == null) throw new InvalidOperationException($"SDL_CreateRenderer failed: {LastError()}");

        _sdl.SetRenderDrawBlendMode(_renderer, (BlendMode)1); // SDL_BLENDMODE_BLEND
    }

    public int Width { get; }
    public int Height { get; }

    /// <summary>Save the next presented frame as a PNG (a debugging aid for the composition root).</summary>
    public void RequestScreenshot(string path) => _screenshotPath = path;

    // ---- IEventProducer -------------------------------------------------------------------

    public void Poll(FrameEventBuffer frame, uint now)
    {
        SdlEvent ev;
        bool pointerMoved = false;
        int pointerX = 0, pointerY = 0;

        while (_sdl.PollEvent(&ev) != 0)
        {
            switch (ev.Type)
            {
                case EvQuit:
                    frame.Push(EventType.Quit, now);
                    break;

                case EvKeyDown or EvKeyUp:
                    if (ev.Key.Repeat != 0) break; // OS auto-repeat is not a new press
                    var key = MapScancode((int)ev.Key.Keysym.Scancode);
                    if (key != Key.None) frame.PushKey(now, key, ev.Type == EvKeyDown);
                    break;

                case EvMouseMotion:
                    // Coalesce: only the last position of the frame matters.
                    pointerMoved = true;
                    pointerX = ev.Motion.X;
                    pointerY = ev.Motion.Y;
                    break;

                case EvMouseButtonDown or EvMouseButtonUp:
                    if (pointerMoved)
                    {
                        frame.PushPointer(now, pointerX, pointerY); // keep the aim that was current at the click
                        pointerMoved = false;
                    }
                    var button = MapMouseButton(ev.Button.Button);
                    if (button != Key.None) frame.PushKey(now, button, ev.Type == EvMouseButtonDown);
                    break;
            }
        }

        if (pointerMoved) frame.PushPointer(now, pointerX, pointerY);
    }

    // ---- IRenderer ------------------------------------------------------------------------

    public void BeginFrame(Color clear)
    {
        SetColor(clear);
        _sdl.RenderClear(_renderer);
    }

    public void FillRect(float x, float y, float width, float height, Color color)
    {
        SetColor(color);
        var rect = new FRect { X = x, Y = y, W = width, H = height };
        _sdl.RenderFillRectF(_renderer, &rect);
    }

    public void FillCircle(float centerX, float centerY, float radius, Color color)
    {
        const int maxRows = 256;
        if (radius <= 0) return;

        // One 1-pixel-high rect per scanline, submitted in a single call.
        int top = (int)MathF.Floor(centerY - radius);
        int bottom = Math.Min((int)MathF.Ceiling(centerY + radius), top + maxRows);
        FRect* rows = stackalloc FRect[maxRows];
        int count = 0;
        for (int y = top; y < bottom; y++)
        {
            float dy = y + 0.5f - centerY;
            float halfWidthSquared = radius * radius - dy * dy;
            if (halfWidthSquared <= 0) continue;
            float halfWidth = MathF.Sqrt(halfWidthSquared);
            rows[count++] = new FRect { X = centerX - halfWidth, Y = y, W = halfWidth * 2, H = 1 };
        }

        SetColor(color);
        _sdl.RenderFillRectsF(_renderer, rows, count);
    }

    public void EndFrame()
    {
        if (_screenshotPath is not null)
        {
            SaveScreenshot(_screenshotPath);
            _screenshotPath = null;
        }
        _sdl.RenderPresent(_renderer);
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        _sdl.DestroyRenderer(_renderer);
        _sdl.DestroyWindow(_window);
        _sdl.Quit();
    }

    // ---- helpers --------------------------------------------------------------------------

    private void SetColor(Color c) => _sdl.SetRenderDrawColor(_renderer, c.R, c.G, c.B, c.A);

    private void SaveScreenshot(string path)
    {
        var pixels = new byte[Width * Height * 4];
        fixed (byte* p = pixels)
        {
            if (_sdl.RenderReadPixels(_renderer, null, PixelFormatArgb8888, p, Width * 4) != 0)
                throw new InvalidOperationException($"SDL_RenderReadPixels failed: {LastError()}");
        }
        PngWriter.WriteBgra(path, pixels, Width, Height);
    }

    private string LastError() => Marshal.PtrToStringUTF8((nint)_sdl.GetError()) ?? "unknown error";

    private static Key MapScancode(int scancode) => scancode switch
    {
        >= 4 and <= 29 => Key.A + (scancode - 4),     // SDL_SCANCODE_A..Z
        >= 30 and <= 38 => Key.D1 + (scancode - 30),  // SDL_SCANCODE_1..9
        39 => Key.D0,
        40 => Key.Enter,
        41 => Key.Escape,
        42 => Key.Backspace,
        43 => Key.Tab,
        44 => Key.Space,
        79 => Key.Right,
        80 => Key.Left,
        81 => Key.Down,
        82 => Key.Up,
        224 => Key.LeftControl,
        225 => Key.LeftShift,
        228 => Key.RightControl,
        229 => Key.RightShift,
        _ => Key.None,
    };

    private static Key MapMouseButton(byte button) => button switch
    {
        1 => Key.MouseLeft,
        2 => Key.MouseMiddle,
        3 => Key.MouseRight,
        _ => Key.None,
    };
}

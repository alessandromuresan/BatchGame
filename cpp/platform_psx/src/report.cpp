#include "report.hpp"

#include <hwregs_c.h>
#include <psxapi.h>
#include <psxetc.h>
#include <psxgpu.h>
#include <psxspu.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "font_format.hpp"
#include "qr.hpp"
#include "runtime.hpp"
#include "version.hpp"

#pragma GCC diagnostic ignored "-Wvolatile" // the SDK's macros

// Nothing here takes memory from the heap: it may be what broke.

extern "C" {
extern uint8_t __text_start[], __bss_start[], _end[];
void psxReportException();              // report.cpp's, from the BIOS
[[noreturn]] void psxReportCrashed();   // where a broken program goes on
void psxReportExceptionC();
}

// The BIOS calls this for exceptions nobody handles, with its own $gp.
__asm__(R"(
    .set push
    .set noreorder
    .global psxReportException
psxReportException:
    lui   $gp, %hi(_gp)
    addiu $gp, $gp, %lo(_gp)
    j     psxReportExceptionC
    nop
    .set pop
)");

namespace psx::report {

State state;

namespace {

// ---- the log ----

constexpr int Lines = 32, LineLength = 56;
char lines[Lines][LineLength];
int written = 0;

int seconds() { return VSync(-1) / 60; }

// ---- what happened ----

const Pad* pad = nullptr;
const font::File* letters = nullptr;
volatile int sinceAlive = 0;
volatile bool watching = false, stopped = false;

enum class Cause : uint8_t { Check, Exception, Freeze };
Cause cause;
TCB registers;
uint32_t badAddress = 0;
char reason[160];
alignas(8) uint8_t ownStack[6 * 1024]; // the program's may be what broke

constexpr int MostText = 1200;
char text[MostText + 1];
int length = 0;

[[gnu::format(printf, 1, 2)]] void add(const char* format, ...) {
    if (length >= MostText) return;
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(text + length, static_cast<size_t>(MostText + 1 - length), format, args);
    va_end(args);
    length = n < 0 ? length : length + n > MostText ? MostText : length + n;
}

unsigned brief(uint32_t address) { return address & 0xFFFFFF; }
bool isCode(uint32_t a) { return (a & 3) == 0 && a >= reinterpret_cast<uint32_t>(__text_start) && a < reinterpret_cast<uint32_t>(__bss_start); }
bool isMemory(uint32_t a) { return (a & 3) == 0 && a >= 0x80010000 && a < 0x80200000; }

/// Return addresses that lie on the stack: who called whom, and a few that are left over.
void calls(uint32_t stack) {
    int found = 0;
    for (uint32_t at = stack & ~3u, i = 0; i < 400 && found < 14 && isMemory(at); i++, at += 4) {
        const uint32_t to = *reinterpret_cast<const uint32_t*>(at);
        if (!isCode(to) || !isCode(to - 8)) continue;
        const uint32_t call = *reinterpret_cast<const uint32_t*>(to - 8);
        if (call >> 26 != 3 && !(call >> 26 == 0 && (call & 63) == 9)) continue; // jal, jalr
        add(found == 0 ? "calls %x" : " %x", brief(to));
        found++;
    }
    if (found > 0) add("\n");
}

const char* exceptionName(uint32_t code, uint32_t at) {
    switch (code) {
    case 4: return "Bad address (read)";
    case 5: return "Bad address (write)";
    case 6: return "Bus error (code)";
    case 7: return "Bus error (data)";
    case 9: return isMemory(at) && (*reinterpret_cast<const uint32_t*>(at) >> 16 & 0x3FF) == 7 ? "Division by zero" : "Break";
    case 10: return "Not an instruction";
    case 11: return "Coprocessor";
    case 12: return "Overflow";
    default: return "Exception";
    }
}

void write(bool crash) {
    length = 0;
    add("Andesite Sun %s\n", Version);
    if (crash) {
        add("STOPPED: %s\n", reason);
        if (cause != Cause::Check) {
            add("at %x ra %x bad %lx sp %lx cause %lx\n", brief(registers.cop0r14), brief(registers.ra), static_cast<unsigned long>(badAddress),
                static_cast<unsigned long>(registers.sp), static_cast<unsigned long>(registers.cop0r13));
        } else {
            add("from %x\n", brief(registers.ra));
        }
        calls(registers.sp);
        if (cause != Cause::Check) {
            add("v %lx %lx a", static_cast<unsigned long>(registers.v0), static_cast<unsigned long>(registers.v1));
            for (int i = 4; i < 8; i++) add(" %lx", static_cast<unsigned long>(registers.reg[i]));
            add(" s");
            for (int i = 16; i < 24; i++) add(" %lx", static_cast<unsigned long>(registers.reg[i]));
            add("\n");
        }
    }
    const State& s = state;
    add("seed %lx region %d at %d,%d tick %d enemies %d\n", static_cast<unsigned long>(s.seed), s.region, s.x, s.y, s.tick, s.enemies);
    add("%d fps, worst tick %u draw %u gpu %u us, heap %u peak %u\n", s.framesPerSecond, s.worstTick, s.worstDraw, s.worstGpu, static_cast<unsigned>(heapUsed()),
        static_cast<unsigned>(heapPeak()));
    add("log at %d s, newest first:\n", seconds());
    for (int i = written - 1; i >= 0 && i >= written - Lines; i--) add("%s\n", lines[i % Lines]);
}

// ---- the picture: straight into video memory, a few lines at a time ----

constexpr int Width = 320, Height = 240;
constexpr uint16_t Black = 0x0421, White = 0x7FFF, Red = 0x0008, Dim = 0x4210;

alignas(4) uint16_t strip[Width * 4];

void copy(int x, int y, int w, int h) {
    // Word by word, without the SDK's queue and DMA: those may be what broke.
    constexpr uint32_t ReadyForCommand = 1u << 26, ReadyForData = 1u << 28;
    auto wait = [](uint32_t what) {
        for (int i = 0; i < 100000 && (GPU_GP1 & what) == 0; i++) {}
    };
    wait(ReadyForCommand);
    GPU_GP0 = 0xA0000000;
    GPU_GP0 = static_cast<uint32_t>(x) | static_cast<uint32_t>(y) << 16;
    GPU_GP0 = static_cast<uint32_t>(w) | static_cast<uint32_t>(h) << 16;
    const auto* data = reinterpret_cast<const uint32_t*>(strip);
    for (int i = 0; i < w * h / 2; i++) {
        if (i % 8 == 0) wait(ReadyForData);
        GPU_GP0 = data[i];
    }
}

void fill(int x, int y, int w, int h, uint16_t color) { // w even
    for (int i = 0; i < w * 4; i++) strip[i] = color;
    for (int at = 0; at < h; at += 4) copy(x, y + at, w, h - at < 4 ? h - at : 4);
}

int letterWidth(char c) { return letters->advance[font::index(c)]; }

void letter(int x, int y, char c, uint16_t color, uint16_t back) {
    const int glyph = font::index(c);
    const int left = glyph % font::Columns * font::CellWidth, top = glyph / font::Columns * font::CellHeight;
    for (int py = 0; py < font::GlyphHeight; py++)
        for (int px = 0; px < 8; px++) {
            const uint8_t two = letters->pixels[((top + py) * font::Width + left + px) / 2];
            const int value = (px & 1) != 0 ? two >> 4 : two & 15;
            // Without its shadow: that is nearly black.
            strip[py * 8 + px] = value != 0 && (letters->colors[value] & 0x7FFF) > 0x3000 ? color : back;
        }
    copy(x, y, 8, font::GlyphHeight);
}

/// Wrapped at `width`, at most `rows` rows. Returns what is left, `y` after the last row.
const char* words(const char* s, int x, int* y, int width, int rows, uint16_t color, uint16_t back) {
    for (; *s != '\0' && rows > 0; rows--, *y += font::GlyphHeight) {
        int n = 0, across = 0, space = -1;
        while (s[n] != '\0' && s[n] != '\n' && across + letterWidth(s[n]) <= width) {
            if (s[n] == ' ') space = n;
            across += letterWidth(s[n++]);
        }
        if (s[n] != '\0' && s[n] != '\n' && space > 0) n = space;
        for (int i = 0, at = x; i < n; i++) {
            if (s[i] != ' ') letter(at, *y, s[i], color, back);
            at += letterWidth(s[i]);
        }
        s += n;
        if (*s == '\n' || *s == ' ') s++;
    }
    return s;
}

/// Page `page` of the report as a code. Returns how many there are.
int drawCode(int page, bool large, bool crash) {
    static qr::Code code;
    static char part[260];
    // "Andesite 1/5" tells them apart, in whatever order they are read.
    const int room = qr::capacity(large ? 8 : 11) - 13, pages = (length + room - 1) / room;
    const int from = page * room, count = length - from < room ? length - from : room;
    int n = snprintf(part, sizeof part, "Andesite %d/%d\n", page + 1, pages);
    memcpy(part + n, text + from, static_cast<size_t>(count));
    n += count;
    qr::encode(part, n, &code);

    const uint16_t back = crash ? Red : Black;
    fill(0, 0, Width, Height, back);
    constexpr int Border = 3; // modules
    const int size = large ? 4 : 3, side = (code.size + 2 * Border) * size, across = (side + 1) & ~1;
    const int left = Width - 10 - across, top = (Height - side) / 2;
    fill(left, top, across, side, White);
    const int inside = (code.size * size + 1) & ~1;
    for (int y = 0; y < code.size; y++) {
        for (int py = 0; py < size; py++)
            for (int x = 0; x < inside; x++) strip[py * inside + x] = x < code.size * size && code.dark[y][x / size] != 0 ? 0 : White;
        copy(left + Border * size, top + (Border + y) * size, inside, size);
    }

    char line[32];
    const int room2 = left - 14 - 4;
    int y = 22;
    if (crash) {
        words("The game stopped", 14, &y, room2, 2, White, back);
        y += 4;
        words(reason, 14, &y, room2, 6, White, back);
    } else {
        words("Log", 14, &y, room2, 1, White, back);
    }
    y += 8;
    snprintf(line, sizeof line, "Code %d of %d", page + 1, pages);
    words(line, 14, &y, room2, 2, White, back);
    y = 152;
    words("Point a phone's camera at it", 14, &y, room2, 3, Dim | 0x2108, back);
    y = 188;
    words(crash ? "\x80 next\n\x81 size\n\x83 text" : "\x80 next\n\x81 size\n\x83 text\n\x82 close", 14, &y, room2, 4, White, back);
    return pages;
}

int drawText(int page, bool crash) {
    const uint16_t back = crash ? Red : Black;
    const char* s = text;
    int pages = 1;
    for (int at = 0;; at++) {
        if (at == page) fill(0, 0, Width, Height, back);
        int y = at == page ? 16 : 0;
        if (at == page) {
            s = words(s, 14, &y, Width - 28, 19, White, back);
        } else { // only to count: in a corner that is not shown
            y = 256;
            s = words(s, Width, &y, Width - 28, 19, White, back);
        }
        if (*s == '\0') {
            pages = at + 1;
            break;
        }
    }
    int y = 212;
    words(crash ? "\x80 next   \x83 codes" : "\x80 next   \x83 codes   \x82 close", 14, &y, Width - 28, 1, White, back);
    return pages;
}

void view(bool crash) {
    DISPENV display;
    SetDefDispEnv(&display, 0, 0, Width, Height);
    bool large = false, plain = false;
    int page = 0, pages = 1;
    static Pad buttons;
    buttons.readFrom(*pad);
    buttons.poll();
    buttons.ignoreHeld();
    for (bool stale = true;;) {
        if (stale) {
            pages = plain ? drawText(page, crash) : drawCode(page, large, crash);
            PutDispEnv(&display);
            SetDispMask(1);
            printf("[report] shown\n");
        }
        stale = false;
        VSync(0);
        alive();
        buttons.poll();
        const int before = page;
        if (buttons.pressed(PAD_CROSS) || buttons.pressed(PAD_RIGHT)) page = (page + 1) % pages;
        if (buttons.pressed(PAD_LEFT)) page = (page + pages - 1) % pages;
        if (page != before) stale = true;
        if (buttons.pressed(PAD_TRIANGLE) && buttons.held(PAD_L2)) __asm__ volatile("lw $0, 1($0)"); // for testing: a real crash
        if (buttons.pressed(PAD_SQUARE) && buttons.held(PAD_L2))
            for (;;) __asm__ volatile(""); // and a real freeze
        if (buttons.pressed(PAD_TRIANGLE)) {
            plain = !plain;
            page = 0;
            stale = true;
        }
        if (buttons.pressed(PAD_SQUARE) && !plain) {
            large = !large;
            page = 0;
            stale = true;
        }
        if (buttons.pressed(PAD_CIRCLE) && !crash) return;
    }
}

[[noreturn]] void hang() {
    for (;;) __asm__ volatile("");
}

/// Within an exception: the program goes on in psxReportCrashed instead of where it was.
void divert(TCB& thread, Cause why) {
    if (stopped) { // the report itself broke
        thread.cop0r14 = reinterpret_cast<uint32_t>(&hang);
        return;
    }
    stopped = true;
    watching = false;
    cause = why;
    registers = thread;
    thread.cop0r14 = reinterpret_cast<uint32_t>(&psxReportCrashed);
    thread.sp = reinterpret_cast<uint32_t>(ownStack + sizeof ownStack - 32);
    __asm__ volatile("la %0, _gp" : "=r"(thread.gp));
    thread.cop0r12 |= 0x404; // with interrupts
}

TCB& thread() { return *(*reinterpret_cast<PCB**>(0x80000108))->thread; }

/// Sixty times a second, from the interrupt.
void watch() {
    sinceAlive = sinceAlive + 1;
    if (watching && sinceAlive > FreezeSeconds * 60) divert(thread(), Cause::Freeze);
}

} // namespace

void start(const Pad& p, const void* font) {
    pad = &p;
    letters = static_cast<const font::File*>(font);
    // The BIOS's table of functions; A(40h) is what it calls when it does not know what to do.
    EnterCriticalSection();
    reinterpret_cast<void (**)()>(0x80000200)[0x40] = psxReportException;
    ExitCriticalSection();
    VSyncCallback(watch);
    watching = true;
    note("start %s", Version);
}

void note(const char* format, ...) {
    char* line = lines[written % Lines];
    const int n = snprintf(line, LineLength, "%d ", seconds());
    va_list args;
    va_start(args, format);
    vsnprintf(line + n, static_cast<size_t>(LineLength - n), format, args);
    va_end(args);
    written++;
    printf("[log] %s\n", line);
}

void alive() { sinceAlive = 0; }

void show() {
    DrawSync(0);
    write(false);
    view(false);
}

void stop(const char* message, uint32_t calledFrom, uint32_t stack) {
    if (stopped) hang();
    EnterCriticalSection();
    stopped = true;
    watching = false;
    ExitCriticalSection();
    cause = Cause::Check;
    snprintf(reason, sizeof reason, "%s", message);
    registers.ra = calledFrom;
    registers.sp = stack;
    psxReportCrashed();
}

} // namespace psx::report

using namespace psx::report;

void psxReportExceptionC() {
    __asm__ volatile("mfc0 %0, $8\n nop" : "=r"(badAddress));
    divert(thread(), Cause::Exception);
    ReturnFromException();
}

void psxReportCrashed() {
    if (cause == Cause::Exception) snprintf(reason, sizeof reason, "%s", exceptionName(registers.cop0r13 >> 2 & 31, registers.cop0r14));
    else if (cause == Cause::Freeze) snprintf(reason, sizeof reason, "Frozen for %d seconds", FreezeSeconds);
    write(true);
    printf("[report]\n%s[end]\n", text);
    ResetGraph(0);
    SetVideoMode(MODE_NTSC);
    SpuSetCommonMasterVolume(0, 0);
    if (pad == nullptr || letters == nullptr) hang(); // before start: see halt
    view(true);
    hang();
}

#include "card.hpp"

#include <psxapi.h>
#include <psxgpu.h>
#include <string.h>

#include <algorithm>

namespace psx::card {

namespace {

constexpr int Port = 0x00;
constexpr size_t Frame = 128, Block = 8192;
constexpr int Blocks = 2;
constexpr size_t First = 2 * Frame; // after the title and the icon
constexpr size_t CopyBytes = (Blocks * Block - First) / 2 / Frame * Frame;
constexpr int Read = 1, Write = 2, Create = 1 << 9;

/// The first frame of a copy; the save follows it.
struct Header {
    char magic[4];
    uint32_t sequence; // the copy with the higher one is newer
    uint32_t size, sum;
    int32_t level;
    Settings settings; // each + 1; 0 = saved before there were any
    uint8_t unused[Frame - 22];
};
static_assert(sizeof(Header) == Frame);
constexpr char Magic[4] = {'A', 'S', 'U', '1'};
constexpr size_t MaxSize = CopyBytes - sizeof(Header);

// BIOS transfers want whole, aligned frames.
alignas(4) uint8_t buffer[CopyBytes];

/// How the last command ended comes as one of these.
constexpr int Outcomes[] = {EvSpIOE, EvSpERROR, EvSpTIMOUT, EvSpNEW};
int events[4];

int outcome(int frames) {
    for (int until = VSync(-1) + frames; VSync(-1) < until;)
        for (int i = 0; i < 4; i++)
            if (TestEvent(events[i])) return Outcomes[i];
    return EvSpTIMOUT;
}
void forget() {
    for (int e : events) TestEvent(e);
}

const char* path(int slot) {
    static char name[] = "bu00:BAANDE-00001SUN0";
    name[sizeof name - 2] = static_cast<char>('1' + slot);
    return name;
}

uint32_t checksum(const uint8_t* bytes, size_t size, const Header& h) {
    uint32_t sum = 2166136261u ^ h.sequence ^ static_cast<uint32_t>(h.level) << 24;
    for (size_t i = 0; i < size; i++) sum = (sum ^ bytes[i]) * 16777619u;
    return sum;
}

size_t frames(size_t bytes) { return (bytes + Frame - 1) / Frame * Frame; }

class File {
public:
    File(int slot, int mode) : fd_(open(path(slot), mode)) {}
    ~File() {
        if (fd_ >= 0) close(fd_);
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    bool ok() const { return fd_ >= 0; }
    bool readAt(size_t offset, void* to, size_t size) { return lseek(fd_, offset, 0) == static_cast<int>(offset) && read(fd_, to, size) == static_cast<int>(size); }
    bool writeAt(size_t offset, const void* from, size_t size) { return lseek(fd_, offset, 0) == static_cast<int>(offset) && write(fd_, from, size) == static_cast<int>(size); }

private:
    int fd_;
};

bool sound(const Header& h) { return memcmp(h.magic, Magic, 4) == 0 && h.size > 0 && h.size <= MaxSize; }
size_t offsetOf(int copy) { return First + static_cast<size_t>(copy) * CopyBytes; }

/// The headers of both copies; which are plausible. False if the card did not answer.
bool headers(File& f, Header (&h)[2]) { return f.readAt(offsetOf(0), &h[0], Frame) && f.readAt(offsetOf(1), &h[1], Frame); }

/// Copy `copy` into the buffer, if it is whole.
bool readCopy(File& f, int copy, const Header& h) {
    return sound(h) && f.readAt(offsetOf(copy) + Frame, buffer, frames(h.size)) && checksum(buffer, h.size, h) == h.sum;
}

/// What the console's own card screen shows: a title and a sun.
bool writeTitle(File& f, int slot) {
    memset(buffer, 0, First);
    buffer[0] = 'S';
    buffer[1] = 'C';
    buffer[2] = 0x11; // one picture
    buffer[3] = Blocks;
    const char title[] = "ANDESITE SUN 1";
    for (size_t i = 0; i + 1 < sizeof title; i++) { // Shift-JIS
        const char c = i + 2 == sizeof title ? static_cast<char>('1' + slot) : title[i];
        const int code = c == ' ' ? 0x8140 : c <= '9' ? 0x824F + c - '0' : 0x8260 + c - 'A';
        buffer[4 + i * 2] = static_cast<uint8_t>(code >> 8);
        buffer[5 + i * 2] = static_cast<uint8_t>(code);
    }
    const uint16_t colors[4] = {0, 0x1D7F, 0x02FF, 0x0C63}; // none, ember, gold, stone
    memcpy(buffer + 0x60, colors, sizeof colors);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const int dx = 2 * x - 15, dy = 2 * y - 13, far = dx * dx + dy * dy;
            const int color = y >= 12 ? 3 : far < 90 ? 2 : far < 150 ? 1 : 0;
            buffer[Frame + static_cast<size_t>(y * 8 + x / 2)] |= static_cast<uint8_t>(color << (x % 2 * 4));
        }
    return f.writeAt(0, buffer, First);
}

} // namespace

const char* text(Status s) {
    switch (s) {
    case Status::Ok: return "";
    case Status::NoCard: return "No memory card in slot 1";
    case Status::Unformatted: return "The memory card is not formatted";
    case Status::Full: return "The memory card is full";
    case Status::Failed: break;
    }
    return "The memory card could not be used";
}

void start() {
    EnterCriticalSection();
    for (int i = 0; i < 4; i++) events[i] = OpenEvent(SwCARD, static_cast<uint32_t>(Outcomes[i]), EvMdNOINTR, nullptr);
    ExitCriticalSection();
    InitCARD(1); // shares the port with the pad
    StartCARD();
    _bu_init();
    for (int e : events) EnableEvent(e);
    ChangeClearPAD(0);
}

Status check() {
    forget();
    _card_info(Port);
    int result = outcome(60);
    if (result == EvSpTIMOUT) return Status::NoCard;
    if (result == EvSpERROR) return Status::Failed;
    if (result == EvSpNEW) _new_card(); // inserted since: accept it
    // Its directory, which open() works on: some 26 sectors, at two frames each.
    forget();
    _card_load(Port);
    result = outcome(240);
    if (result == EvSpNEW) return Status::Unformatted;
    return result == EvSpIOE ? Status::Ok : result == EvSpTIMOUT ? Status::NoCard : Status::Failed;
}

Status list(Entry (&entries)[Slots]) {
    for (Entry& e : entries) e = {};
    if (const Status s = check(); s != Status::Ok) return s;
    for (int slot = 0; slot < Slots; slot++) {
        File f(slot, Read);
        if (!f.ok()) continue;
        Entry& e = entries[slot];
        e.used = true;
        Header h[2];
        if (!headers(f, h)) return Status::Failed;
        const bool ok[2] = {sound(h[0]), sound(h[1])};
        if (!ok[0] && !ok[1]) continue;
        e.readable = true;
        e.level = h[ok[1] && (!ok[0] || h[1].sequence > h[0].sequence) ? 1 : 0].level;
    }
    return Status::Ok;
}

Status load(int slot, std::vector<uint8_t>* result, Settings* settings) {
    if (const Status s = check(); s != Status::Ok) return s;
    File f(slot, Read);
    Header h[2];
    if (!f.ok() || !headers(f, h)) return Status::Failed;
    // The newer one, or the other if that was cut off.
    const int newer = sound(h[1]) && (!sound(h[0]) || h[1].sequence > h[0].sequence) ? 1 : 0;
    for (const int copy : {newer, 1 - newer})
        if (readCopy(f, copy, h[copy])) {
            result->assign(buffer, buffer + h[copy].size);
            if (h[copy].settings.effects > 0) settings->effects = static_cast<uint8_t>(h[copy].settings.effects - 1);
            if (h[copy].settings.music > 0) settings->music = static_cast<uint8_t>(h[copy].settings.music - 1);
            return Status::Ok;
        }
    return Status::Failed;
}

Status save(int slot, std::span<const uint8_t> bytes, int level, Settings settings) {
    if (bytes.empty() || bytes.size() > MaxSize) return Status::Failed;
    if (const Status s = check(); s != Status::Ok) return s;
    Header h[2] = {};
    bool exists = false;
    {
        File f(slot, Read);
        exists = f.ok();
        if (exists && !headers(f, h)) return Status::Failed;
    }
    if (!exists) {
        File f(slot, Create | Blocks << 16);
        if (!f.ok()) return Status::Full;
    }
    File f(slot, Write);
    if (!f.ok() || (!exists && !writeTitle(f, slot))) return Status::Failed;

    const bool ok[2] = {sound(h[0]), sound(h[1])};
    const int older = !ok[0] ? 0 : !ok[1] ? 1 : h[0].sequence < h[1].sequence ? 0 : 1;
    Header now = {};
    memcpy(now.magic, Magic, 4);
    now.sequence = std::max(ok[0] ? h[0].sequence : 0, ok[1] ? h[1].sequence : 0) + 1;
    now.size = static_cast<uint32_t>(bytes.size());
    now.level = level;
    now.settings = {static_cast<uint8_t>(settings.effects + 1), static_cast<uint8_t>(settings.music + 1)};
    now.sum = checksum(bytes.data(), bytes.size(), now);
    memset(buffer, 0, frames(bytes.size()));
    memcpy(buffer, bytes.data(), bytes.size());
    // The header last: until then the copy does not count as the newer one.
    const Header none = {};
    if (!f.writeAt(offsetOf(older), &none, Frame) || !f.writeAt(offsetOf(older) + Frame, buffer, frames(bytes.size())) || !f.writeAt(offsetOf(older), &now, Frame))
        return Status::Failed;
    return Status::Ok;
}

Status erase(int slot) {
    if (const Status s = check(); s != Status::Ok) return s;
    return ::erase(path(slot)) != 0 ? Status::Ok : Status::Failed;
}

} // namespace psx::card

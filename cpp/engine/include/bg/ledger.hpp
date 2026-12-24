#pragma once
// The ledger: every input a machine receives (keys, pointer, packets, time) as events.
#include <cstdint>
#include <istream>
#include <ostream>
#include <span>
#include <vector>

namespace bg {

/// Kinds of raw input event. The meaning of `a` and `b` depends on the type; use the
/// typed helpers in input.hpp instead of reading them directly.
enum class EventType : uint8_t {
    Tick = 0,            // closes a frame: "it is now `time`"
    Key = 1,             // a = Key, b = 1 pressed / 0 released
    PointerPosition = 2, // a = x, b = y in window pixels
    Packet = 3,          // a = transport peer id, payload = datagram bytes
    Quit = 4,            // the user asked to close the application
    Text = 5,            // typed text: payload = UTF-8 bytes (separate from the Key events)
};

/// One raw input event: a flat, fixed-size record. Its payload lives in the frame's arena.
class Event {
public:
    uint32_t time = 0;
    EventType type = EventType::Tick;
    int32_t a = 0;
    int32_t b = 0;
    uint32_t length = 0; // payload bytes; read them with FrameEventBuffer::payload

private:
    friend class FrameEventBuffer;
    uint32_t offset_ = 0;
    uint32_t epoch_ = 0;
};

/// One frame's events plus a payload arena. Preallocated; reset() empties it in O(1).
class FrameEventBuffer {
public:
    static constexpr size_t DefaultEventCapacity = 256;
    static constexpr size_t DefaultPayloadCapacity = 64 * 1024;

    explicit FrameEventBuffer(size_t maxEvents = DefaultEventCapacity, size_t maxPayloadBytes = DefaultPayloadCapacity);

    std::span<const Event> events() const { return {events_.data(), count_}; }
    size_t payloadCapacity() const { return payload_.size(); }
    int droppedEvents() const { return dropped_; }

    /// The time of the frame's closing Tick event.
    uint32_t frameTime() const;

    bool push(EventType type, uint32_t time, int32_t a = 0, int32_t b = 0);
    bool pushWithPayload(EventType type, uint32_t time, std::span<const uint8_t> payload, int32_t a = 0, int32_t b = 0);

    /// Valid only until the next reset(); using it afterwards throws.
    std::span<const uint8_t> payload(const Event& e) const;

    void reset();

private:
    std::vector<Event> events_;
    std::vector<uint8_t> payload_;
    size_t count_ = 0;
    size_t payloadTop_ = 0;
    uint32_t epoch_ = 0;
    int dropped_ = 0;
};

/// The ledger persisted: a 4-byte magic, then per event a 17-byte little-endian header
/// (time u32, type u8, a i32, b i32, length u32) and the payload. Frames end at their Tick.
namespace journal {
void writeHeader(std::ostream& out);
void readHeader(std::istream& in);
void writeFrame(std::ostream& out, const FrameEventBuffer& frame);
/// Reads up to and including the next Tick. Returns false at the end of the journal.
bool readFrame(std::istream& in, FrameEventBuffer& frame, std::vector<uint8_t>& scratch);
} // namespace journal

/// A wall clock. Implemented by the platform layer; only event sources read it.
class IClock {
public:
    virtual ~IClock() = default;
    virtual uint32_t nowMs() = 0;
};

/// Anything that turns the outside world into events: an input device, a transport, a bot.
class IEventProducer {
public:
    virtual ~IEventProducer() = default;
    virtual void poll(FrameEventBuffer& frame, uint32_t now) = 0;
};

/// The single choke point. Fills a freshly reset frame, closed by a Tick.
/// Returns false when there are no more frames (end of a replay).
class IEventSource {
public:
    virtual ~IEventSource() = default;
    virtual bool fillFrame(FrameEventBuffer& frame) = 0;
};

/// Polls live producers, closes the frame with the current time, optionally journals it.
class LiveEventSource final : public IEventSource {
public:
    LiveEventSource(IClock& clock, std::vector<IEventProducer*> producers, std::ostream* journal = nullptr);
    bool fillFrame(FrameEventBuffer& frame) override;

private:
    IClock& clock_;
    std::vector<IEventProducer*> producers_;
    std::ostream* journal_;
};

/// Reads frames back from a journal. Consumers cannot tell it apart from a live source.
class ReplayEventSource final : public IEventSource {
public:
    explicit ReplayEventSource(std::istream& in, size_t maxPayloadBytes = FrameEventBuffer::DefaultPayloadCapacity);
    bool fillFrame(FrameEventBuffer& frame) override;

private:
    std::istream& in_;
    std::vector<uint8_t> scratch_;
};

} // namespace bg

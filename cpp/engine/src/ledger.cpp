#include "bg/ledger.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>

#include "bg/bytes.hpp"

namespace bg {

FrameEventBuffer::FrameEventBuffer(size_t maxEvents, size_t maxPayloadBytes)
    : events_(std::max<size_t>(maxEvents, 2)), payload_(maxPayloadBytes) {}

uint32_t FrameEventBuffer::frameTime() const {
    if (count_ == 0 || events_[count_ - 1].type != EventType::Tick)
        throw std::logic_error("Frame has no closing Tick event.");
    return events_[count_ - 1].time;
}

bool FrameEventBuffer::push(EventType type, uint32_t time, int32_t a, int32_t b) {
    return pushWithPayload(type, time, {}, a, b);
}

bool FrameEventBuffer::pushWithPayload(EventType type, uint32_t time, std::span<const uint8_t> payload, int32_t a, int32_t b) {
    // The last slot is reserved for Tick, so a flood of input can never leave a frame without a time.
    const size_t limit = type == EventType::Tick ? events_.size() : events_.size() - 1;
    if (count_ >= limit || payload.size() > payload_.size() - payloadTop_) {
        dropped_++;
        return false;
    }

    std::copy(payload.begin(), payload.end(), payload_.begin() + static_cast<std::ptrdiff_t>(payloadTop_));

    Event& e = events_[count_++];
    e.time = time;
    e.type = type;
    e.a = a;
    e.b = b;
    e.length = static_cast<uint32_t>(payload.size());
    e.offset_ = static_cast<uint32_t>(payloadTop_);
    e.epoch_ = epoch_;

    payloadTop_ += payload.size();
    return true;
}

std::span<const uint8_t> FrameEventBuffer::payload(const Event& e) const {
    if (e.epoch_ != epoch_) throw std::logic_error("Event payload used after its frame was reset.");
    return {payload_.data() + e.offset_, e.length};
}

void FrameEventBuffer::reset() {
    count_ = 0;
    payloadTop_ = 0;
    epoch_++;
    dropped_ = 0;
}

namespace journal {

namespace {
constexpr size_t HeaderSize = 17;
constexpr std::array<char, 4> Magic{'B', 'G', 'J', '1'};
} // namespace

void writeHeader(std::ostream& out) { out.write(Magic.data(), Magic.size()); }

void readHeader(std::istream& in) {
    std::array<char, 4> magic{};
    in.read(magic.data(), magic.size());
    if (in.gcount() != 4 || magic != Magic) throw std::runtime_error("Not a BatchGame journal.");
}

void writeFrame(std::ostream& out, const FrameEventBuffer& frame) {
    std::array<uint8_t, HeaderSize> h{};
    for (const Event& e : frame.events()) {
        bytes::writeU32(h, e.time);
        h[4] = static_cast<uint8_t>(e.type);
        bytes::writeI32(std::span(h).subspan(5), e.a);
        bytes::writeI32(std::span(h).subspan(9), e.b);
        bytes::writeU32(std::span(h).subspan(13), e.length);
        out.write(reinterpret_cast<const char*>(h.data()), HeaderSize);

        auto payload = frame.payload(e);
        out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    }
}

bool readFrame(std::istream& in, FrameEventBuffer& frame, std::vector<uint8_t>& scratch) {
    std::array<uint8_t, HeaderSize> h{};
    while (true) {
        in.read(reinterpret_cast<char*>(h.data()), HeaderSize);
        const auto n = in.gcount();
        if (n == 0) return false;
        if (n < static_cast<std::streamsize>(HeaderSize)) throw std::runtime_error("Truncated journal.");

        const uint32_t time = bytes::readU32(h);
        const auto type = static_cast<EventType>(h[4]);
        const int32_t a = bytes::readI32(std::span(h).subspan(5));
        const int32_t b = bytes::readI32(std::span(h).subspan(9));
        const uint32_t length = bytes::readU32(std::span(h).subspan(13));
        if (length > scratch.size())
            throw std::runtime_error("Journal payload of " + std::to_string(length) + " bytes exceeds the replay buffer.");

        in.read(reinterpret_cast<char*>(scratch.data()), static_cast<std::streamsize>(length));
        if (in.gcount() != static_cast<std::streamsize>(length)) throw std::runtime_error("Truncated journal payload.");

        if (!frame.pushWithPayload(type, time, std::span(scratch.data(), length), a, b))
            throw std::runtime_error("Replay frame buffer is smaller than the recording's.");

        if (type == EventType::Tick) return true;
    }
}

} // namespace journal

LiveEventSource::LiveEventSource(IClock& clock, std::vector<IEventProducer*> producers, std::ostream* journal)
    : clock_(clock), producers_(std::move(producers)), journal_(journal) {
    if (journal_ != nullptr) journal::writeHeader(*journal_);
}

bool LiveEventSource::fillFrame(FrameEventBuffer& frame) {
    const uint32_t now = clock_.nowMs();
    for (IEventProducer* producer : producers_) producer->poll(frame, now);
    frame.push(EventType::Tick, now);
    if (journal_ != nullptr) journal::writeFrame(*journal_, frame);
    return true;
}

ReplayEventSource::ReplayEventSource(std::istream& in, size_t maxPayloadBytes) : in_(in), scratch_(maxPayloadBytes) {
    journal::readHeader(in_);
}

bool ReplayEventSource::fillFrame(FrameEventBuffer& frame) { return journal::readFrame(in_, frame, scratch_); }

} // namespace bg

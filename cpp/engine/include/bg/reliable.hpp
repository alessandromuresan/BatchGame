#pragma once
// A reliable, ordered message stream over unreliable datagrams, one per direction of a
// connection. It rides inside the regular packets (snapshots one way, commands the other):
// every packet carries an acknowledgement of what has arrived and, when there is something
// to send, one segment of the outgoing byte stream. Messages of any size are framed in that
// stream (varint length + bytes), so fragmentation comes for free.
//
// Receivers keep segments that arrive early and splice them in once the gap before them
// fills, so reordering costs nothing. Every section also reports where the receiver's first
// gap ends, so the sender retransmits exactly the missing bytes as soon as it hears of a gap.
// If nothing is acknowledged for ResendMs (say the last packet of a burst was lost, leaving no
// later data to reveal a gap), the oldest unacknowledged bytes are sent again.
//
// Stream offsets are 32-bit: a connection can carry 4 GiB of reliable data.
#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <vector>

#include "bg/bytes.hpp"
#include "bg/delta.hpp"

namespace bg {

class ReliableChannel {
public:
    static constexpr size_t SectionHeaderSize = 14; // [ack u32][gap end u32, 0 = none][offset u32][length u16]
    static constexpr uint32_t ResendMs = 200;
    static constexpr size_t WindowBytes = 16 * 1024; // in flight before an acknowledgement

    /// Queue a message for the peer.
    void send(std::span<const uint8_t> message) {
        std::vector<uint8_t> framed;
        delta::writeVarint(framed, static_cast<uint32_t>(message.size()));
        outgoing_.insert(outgoing_.end(), framed.begin(), framed.end());
        outgoing_.insert(outgoing_.end(), message.begin(), message.end());
    }

    /// Bytes queued and not yet acknowledged by the peer.
    size_t pendingBytes() const { return outgoing_.size(); }

    /// Writes this direction's section (ack + at most `budget` bytes of data) into `destination`,
    /// which must hold at least SectionHeaderSize + budget bytes. Returns the section size.
    size_t writeSection(std::span<uint8_t> destination, size_t budget, uint32_t now) {
        const bool inFlight = sentOffset_ > ackedOffset_;
        if (inFlight && now - lastProgressMs_ >= ResendMs) {
            // Silence: resend the oldest bytes. Gap reports will point at anything else missing.
            resendFrom_ = ackedOffset_;
            resendTo_ = std::min(sentOffset_, ackedOffset_ + static_cast<uint32_t>(std::max<size_t>(budget, 256)));
            lastProgressMs_ = now;
        }
        resendFrom_ = std::max(resendFrom_, ackedOffset_);

        uint32_t from = 0;
        uint16_t length = 0;
        const auto cap = static_cast<uint32_t>(std::min<size_t>(budget, 0xFFFF));
        if (resendFrom_ < resendTo_) {
            from = resendFrom_;
            length = static_cast<uint16_t>(std::min(resendTo_ - from, cap));
            resendFrom_ += length;
        } else {
            const uint32_t windowEnd = ackedOffset_ + static_cast<uint32_t>(std::min(outgoing_.size(), WindowBytes));
            from = sentOffset_;
            length = static_cast<uint16_t>(std::min(windowEnd - from, cap));
            if (length > 0 && !inFlight) lastProgressMs_ = now; // the silence timer starts with the first byte in flight
            sentOffset_ = from + length;
        }

        bytes::writeU32(destination, receivedOffset_);
        bytes::writeU32(destination.subspan(4), early_.empty() ? 0u : early_.begin()->first);
        bytes::writeU32(destination.subspan(8), from);
        bytes::writeU16(destination.subspan(12), length);
        std::copy_n(outgoing_.begin() + static_cast<std::ptrdiff_t>(from - ackedOffset_), length, destination.begin() + SectionHeaderSize);
        return SectionHeaderSize + length;
    }

    /// Reads the peer's section at the start of `source`. Returns its size, or 0 if malformed.
    size_t readSection(std::span<const uint8_t> source, uint32_t now) {
        if (source.size() < SectionHeaderSize) return 0;
        const uint32_t ack = bytes::readU32(source);
        const uint32_t gapEnd = bytes::readU32(source.subspan(4));
        const uint32_t offset = bytes::readU32(source.subspan(8));
        const uint16_t length = bytes::readU16(source.subspan(12));
        if (source.size() < SectionHeaderSize + length) return 0;

        // What the peer has received.
        const uint32_t end = ackedOffset_ + static_cast<uint32_t>(outgoing_.size());
        if (ack > ackedOffset_ && ack <= end) {
            outgoing_.erase(outgoing_.begin(), outgoing_.begin() + static_cast<std::ptrdiff_t>(ack - ackedOffset_));
            ackedOffset_ = ack;
            sentOffset_ = std::max(sentOffset_, ackedOffset_);
            lastProgressMs_ = now;
        }
        // The peer is missing [ack, gapEnd): resend it, once per gap (again only if it persists).
        if (gapEnd > ackedOffset_ && gapEnd <= sentOffset_ && (gapEnd != lastGap_ || now - lastGapMs_ >= ResendMs)) {
            const bool resending = resendFrom_ < resendTo_;
            resendFrom_ = ackedOffset_;
            resendTo_ = resending ? std::max(resendTo_, gapEnd) : gapEnd;
            lastGap_ = gapEnd;
            lastGapMs_ = now;
        }

        const auto data = source.subspan(SectionHeaderSize, length);
        if (offset <= receivedOffset_) {
            accept(offset, data);
        } else if (offset - receivedOffset_ < 2 * WindowBytes && early_.size() < 64) {
            auto& kept = early_[offset]; // arrived ahead of a gap: keep it for later
            if (kept.size() < data.size()) kept.assign(data.begin(), data.end());
        }
        return SectionHeaderSize + length;
    }

    /// Pops the next complete message, if one has fully arrived.
    bool receive(std::vector<uint8_t>& message) {
        size_t offset = 0;
        uint32_t length = 0;
        const std::span<const uint8_t> view(incoming_.data() + consumed_, incoming_.size() - consumed_);
        if (!delta::readVarint(view, offset, length) || view.size() - offset < length) return false;
        message.assign(view.begin() + static_cast<std::ptrdiff_t>(offset), view.begin() + static_cast<std::ptrdiff_t>(offset + length));
        consumed_ += offset + length;
        if (consumed_ > 4096 && consumed_ * 2 > incoming_.size()) { // compact now and then
            incoming_.erase(incoming_.begin(), incoming_.begin() + static_cast<std::ptrdiff_t>(consumed_));
            consumed_ = 0;
        }
        return true;
    }

private:
    /// Appends whatever part of [offset, offset + data) is new, then any kept early segments
    /// that have become contiguous.
    void accept(uint32_t offset, std::span<const uint8_t> data) {
        if (receivedOffset_ < offset + data.size()) {
            const auto fresh = data.subspan(receivedOffset_ - offset);
            incoming_.insert(incoming_.end(), fresh.begin(), fresh.end());
            receivedOffset_ += static_cast<uint32_t>(fresh.size());
        }
        while (!early_.empty() && early_.begin()->first <= receivedOffset_) {
            const auto node = early_.extract(early_.begin());
            const auto& bytes = node.mapped();
            if (receivedOffset_ < node.key() + bytes.size()) {
                const auto fresh = std::span<const uint8_t>(bytes).subspan(receivedOffset_ - node.key());
                incoming_.insert(incoming_.end(), fresh.begin(), fresh.end());
                receivedOffset_ += static_cast<uint32_t>(fresh.size());
            }
        }
    }

    // Sending.
    std::deque<uint8_t> outgoing_; // from ackedOffset_ on
    uint32_t ackedOffset_ = 0;
    uint32_t sentOffset_ = 0;
    uint32_t lastProgressMs_ = 0;
    uint32_t resendFrom_ = 0; // a range to retransmit before any new data
    uint32_t resendTo_ = 0;
    uint32_t lastGap_ = 0;
    uint32_t lastGapMs_ = 0;
    // Receiving.
    std::vector<uint8_t> incoming_;
    size_t consumed_ = 0;
    uint32_t receivedOffset_ = 0;
    std::map<uint32_t, std::vector<uint8_t>> early_; // segments past a gap, by stream offset
};

} // namespace bg

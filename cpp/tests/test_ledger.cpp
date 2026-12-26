#include <doctest/doctest.h>

#include <sstream>
#include <vector>

#include "bg/input.hpp"
#include "bg/ledger.hpp"

namespace {
std::vector<uint8_t> copy(std::span<const uint8_t> s) { return {s.begin(), s.end()}; }
} // namespace

TEST_CASE("payload is readable during its frame and rejected after reset") {
    bg::FrameEventBuffer frame;
    const uint8_t data[] = {1, 2, 3};
    frame.pushWithPayload(bg::EventType::Packet, 5, data, 7);
    const bg::Event e = frame.events()[0];

    CHECK(copy(frame.payload(e)) == std::vector<uint8_t>{1, 2, 3});
    frame.reset();
    CHECK_THROWS_AS(frame.payload(e), bg::AssertionFailed);
}

TEST_CASE("the last slot is reserved for the tick") {
    bg::FrameEventBuffer frame(4, 16);
    for (int i = 0; i < 10; i++) bg::pushKey(frame, 1, bg::Key::A, true);

    CHECK(frame.events().size() == 3);
    CHECK(frame.droppedEvents() == 7);
    CHECK(frame.push(bg::EventType::Tick, 42));
    CHECK(frame.frameTime() == 42);
}

TEST_CASE("journal round-trips frames exactly") {
    std::stringstream stream;
    bg::journal::writeHeader(stream);

    bg::FrameEventBuffer frame;
    bg::pushKey(frame, 10, bg::Key::W, true);
    const uint8_t data[] = {9, 8, 7, 6};
    frame.pushWithPayload(bg::EventType::Packet, 11, data, 3);
    frame.push(bg::EventType::Tick, 12);
    bg::journal::writeFrame(stream, frame);

    frame.reset();
    bg::pushPointer(frame, 20, 100, 200);
    frame.push(bg::EventType::Tick, 21);
    bg::journal::writeFrame(stream, frame);

    bg::ReplayEventSource replay(stream);
    bg::FrameEventBuffer read;

    REQUIRE(replay.fillFrame(read));
    REQUIRE(read.events().size() == 3);
    CHECK(bg::asKey(read.events()[0]).key == bg::Key::W);
    CHECK(read.events()[1].a == 3);
    CHECK(copy(read.payload(read.events()[1])) == std::vector<uint8_t>{9, 8, 7, 6});
    CHECK(read.frameTime() == 12);

    read.reset();
    REQUIRE(replay.fillFrame(read));
    CHECK(bg::asPointer(read.events()[0]).x == 100);
    CHECK(bg::asPointer(read.events()[0]).y == 200);
    CHECK(read.frameTime() == 21);

    read.reset();
    CHECK_FALSE(replay.fillFrame(read));
}

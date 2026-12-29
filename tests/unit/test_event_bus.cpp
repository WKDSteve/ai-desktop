#include <cstdint>
#include <string>

#include "event_bus.hpp"
#include "minitest.hpp"

using ai_desktop::EventBus;

TEST(event_bus_gives_every_reader_every_event_in_order) {
    EventBus bus;
    bus.push("before");
    std::uint64_t one = bus.end();
    std::uint64_t two = bus.end();
    bus.push("a");
    bus.push("b");
    std::string got;
    for (std::uint64_t* place : {&one, &two}) {
        CHECK(bus.next(*place, got) == EventBus::Read::kEvent);
        CHECK(got == "a");
        CHECK(bus.next(*place, got) == EventBus::Read::kEvent);
        CHECK(got == "b");
        CHECK(bus.next(*place, got) == EventBus::Read::kNone);
    }
}

TEST(event_bus_keeps_the_newest_and_tells_a_reader_that_fell_behind) {
    EventBus bus(2);
    std::uint64_t slow = bus.end();
    bus.push("a");
    std::uint64_t just = bus.end();
    bus.push("b");
    bus.push("c");
    std::string got;
    CHECK(bus.next(slow, got) == EventBus::Read::kTooFarBehind);
    CHECK(bus.next(just, got) == EventBus::Read::kEvent);
    CHECK(got == "b");
}

#include <atomic>
#include <chrono>
#include <future>
#include <stdexcept>
#include <string>

#include "minitest.hpp"
#include "name_lookup.hpp"
#include "net_util.hpp"

using ai_desktop::NameLookup;
using Result = ai_desktop::NameLookup::Result;
using std::chrono::milliseconds;

// The resolver hangs until the test lets it go: the caller gets its answer after the limit all the same.
TEST(name_lookup_a_hanging_resolver_costs_the_limit_and_one_thread) {
    std::promise<void> release;
    std::shared_future<void> released = release.get_future().share();
    std::atomic<int> asked{0};
    std::atomic<bool> first_done{false};
    NameLookup names([&, released](const std::string&) {
        ++asked;
        released.wait();
        first_done = true;
        return true;
    });
    CHECK(names.within("box", milliseconds(20)) == Result::kPending);
    CHECK(names.within("box", milliseconds(20)) == Result::kPending);
    CHECK(!first_done);
    release.set_value();
    CHECK(names.within("box", milliseconds(10000)) == Result::kFound);
    CHECK(asked >= 1 && asked <= 2);  // 2: the hanging one ended before the third question
}

// A name that stood for one machine may stand for another later: every question goes to the system.
TEST(name_lookup_keeps_no_answer) {
    bool there = true;
    int asked = 0;
    NameLookup names([&](const std::string&) {
        ++asked;
        return there;
    });
    CHECK(names.within("box", milliseconds(10000)) == Result::kFound);
    there = false;
    CHECK(names.within("box", milliseconds(10000)) == Result::kNotFound);
    CHECK(asked == 2);
}

TEST(name_lookup_a_lookup_that_throws_found_nothing) {
    NameLookup names([](const std::string&) -> bool { throw std::runtime_error("no"); });
    CHECK(names.within("box", milliseconds(10000)) == Result::kNotFound);
}

// The name cpp-httplib connects to; empty where it would take the whole text for a host name.
TEST(connect_name_is_what_httplib_reads) {
    using ai_desktop::connect_name;
    CHECK(connect_name("http://box1.example:11434") == "box1.example");
    CHECK(connect_name("https://box1.example") == "box1.example");
    CHECK(connect_name("http://[::1]:11434") == "::1");
    CHECK(connect_name("http://127.0.0.1:x@other.example:11434").empty());
    CHECK(connect_name("http://box1.example:11434/").empty());
    CHECK(connect_name("http://[fe80::1]:11434").empty());
    CHECK(connect_name("http://").empty());
}

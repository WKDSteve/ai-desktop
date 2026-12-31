// The limits of the accounts behind the participants of the hub, and which account should get the next work.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "config.hpp"
#include "nlohmann/json.hpp"

// Pure logic: no clock, no HTTP, no state. The hub keeps the numbers and the rules (hub.hpp) and only recommends: it
// starts nothing and refuses no message because of a limit (docs/HUB.md).
namespace ai_desktop::hub::limits {

constexpr const char* kStrategies[] = {"most-free-first", "fill-first", "mixed"};
constexpr const char* kDefaultStrategy = kStrategies[0];
constexpr std::size_t kMaxTimes = 14;
constexpr int kDefaultOrder = 50;
// Claude Code says that the limit is reached, not always until when. After this long it is worth another try: the
// shorter of its two windows is over by then.
constexpr std::int64_t kReachedSeconds = 5 * 3600;

// One window of a limit: how much of it is used, and when it starts anew (Unix seconds).
struct Window {
    double used = 0;
    std::int64_t resets_at = 0;
};
struct Numbers {
    std::optional<Window> five_hour;
    std::optional<Window> seven_day;
    std::int64_t reported = 0;    // when the two above came; 0 = never
    std::int64_t reached_at = 0;  // a turn ended because the limit was reached; 0 = it did not, or one worked since
};

// When an account may be used: on `days` (1 = Monday to 7) from `from` to `to`, minutes since midnight. An end that is
// not after the start is on the next day.
struct Time {
    std::vector<int> days;
    int from = 0;
    int to = 0;
};
struct Rule {
    int threshold = 100;         // from this many percent on no new work while another account is below its own; 100 = none
    int order = kDefaultOrder;   // fill-first: the lower number first
    std::vector<Time> times;     // none = always
};

struct Moment {
    std::int64_t epoch = 0;  // Unix seconds
    int weekday = 1;         // local, 1 = Monday to 7
    int minute = 0;          // local, since midnight
};

struct Account {
    std::string key;
    bool limited = true;  // false: a local model
    Numbers numbers;
    Rule rule;
};

// free: it may get work. unknown: it never told a number. unlimited: a local model. over: at its threshold, but so are
// all the others. held: at its threshold, others are not yet. outside: not at this time. full: its limit is reached.
struct Verdict {
    std::size_t account = 0;  // the place in the list that was asked about
    std::string state;
    bool usable = false;
    std::optional<double> used;  // percent of the window that is fuller now
    std::int64_t until = 0;      // full: when it is free again; 0 = not known, or not full
};

// The windows as they are now: one that started anew since the report is empty.
std::optional<Window> now_of(const std::optional<Window>& window, std::int64_t epoch);
bool open_at(const Rule& rule, const Moment& now);

// All accounts, the one that should get the next work first; those not usable stand at the end.
std::vector<Verdict> rank(const std::string& strategy, const std::vector<Account>& accounts, const Moment& now);

// {"five_hour"?: {"used_percentage", "resets_at"}, "seven_day"?: {...}, "reached"?: bool}. The names are those Claude
// Code gives its status line. `numbers` is left alone when something is wrong.
config::Status report(const nlohmann::json& body, std::int64_t epoch, Numbers& numbers);

// {"threshold"?, "order"?, "times"?: [{"days": [1..7], "from": "HH:MM", "to": "HH:MM"}]}
config::Status change(const nlohmann::json& body, Rule& rule);
nlohmann::json to_json(const Rule& rule);
nlohmann::json to_json(const std::optional<Window>& window);
std::string iso(std::int64_t epoch);

}  // namespace ai_desktop::hub::limits

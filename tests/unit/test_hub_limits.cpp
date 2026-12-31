// Which account should get the next work: the strategies, the thresholds, the times and what a session reports.

#include <string>
#include <vector>

#include "hub_limits.hpp"
#include "minitest.hpp"

namespace limits = ai_desktop::hub::limits;
using json = nlohmann::json;

namespace {

constexpr std::int64_t kNow = 1000000;
constexpr std::int64_t kHour = 3600;

limits::Moment at(int weekday, int hour, int minute = 0) { return {kNow, weekday, hour * 60 + minute}; }

limits::Account account(const std::string& key, double five, double week, std::int64_t week_in = 48 * kHour) {
    limits::Account one;
    one.key = key;
    one.numbers.five_hour = limits::Window{five, kNow + kHour};
    one.numbers.seven_day = limits::Window{week, kNow + week_in};
    one.numbers.reported = kNow;
    return one;
}

// "a:free b:held", the one to use first in front.
std::string order(const std::string& strategy, const std::vector<limits::Account>& accounts, limits::Moment now = at(1, 12)) {
    std::string text;
    for (const auto& v : limits::rank(strategy, accounts, now)) {
        text += (text.empty() ? "" : " ") + accounts[v.account].key + ":" + v.state;
    }
    return text;
}

limits::Rule rule(const json& body) {
    limits::Rule out;
    CHECK_EQ(limits::change(body, out).message, std::string());
    return out;
}

}  // namespace

TEST(limits_strategies_choose_by_what_is_used) {
    const std::vector<limits::Account> all = {account("a", 10, 60), account("b", 40, 20), account("c", 5, 30)};
    CHECK_EQ(order("most-free-first", all), std::string("c:free b:free a:free"));  // the fuller window counts
    CHECK_EQ(order("fill-first", all), std::string("a:free b:free c:free"));
    auto mine = all;
    mine[2].rule = rule({{"order", 1}});
    CHECK_EQ(order("fill-first", mine), std::string("c:free a:free b:free"));
    CHECK_EQ(order("most-free-first", mine), std::string("c:free b:free a:free"));
}

TEST(limits_mixed_uses_first_what_would_be_lost_soonest) {
    // a has more left, but b loses its rest tomorrow.
    const std::vector<limits::Account> all = {account("a", 0, 10, 160 * kHour), account("b", 0, 40, 20 * kHour)};
    CHECK_EQ(order("mixed", all), std::string("b:free a:free"));
    CHECK_EQ(order("most-free-first", all), std::string("a:free b:free"));
}

TEST(limits_a_threshold_holds_an_account_until_the_others_have_caught_up) {
    std::vector<limits::Account> all = {account("a", 0, 75), account("b", 0, 80)};
    all[0].rule = rule({{"threshold", 75}});
    CHECK_EQ(order("most-free-first", all), std::string("b:free a:held"));
    all[1].rule = rule({{"threshold", 80}});
    CHECK_EQ(order("most-free-first", all), std::string("a:over b:over"));
    all[0].numbers.seven_day->used = 74.9;
    CHECK_EQ(order("most-free-first", all), std::string("a:free b:held"));
    // The other one is full or not at its time: it does not catch up now, so nobody waits for it.
    all[0] = account("a", 100, 75);
    CHECK_EQ(order("most-free-first", all), std::string("b:over a:full"));
}

TEST(limits_times_of_the_week) {
    const auto open = [](const json& times, limits::Moment now) { return limits::open_at(rule({{"times", times}}), now); };
    const json monday = {{{"days", {1}}, {"from", "00:00"}, {"to", "00:00"}}};  // the whole day
    CHECK(open(monday, at(1, 0)));
    CHECK(open(monday, at(1, 23, 59)));
    CHECK(!open(monday, at(2, 0)));
    const json tuesday = {{{"days", {2}}, {"from", "12:00"}, {"to", "13:00"}}};
    CHECK(open(tuesday, at(2, 12)));
    CHECK(!open(tuesday, at(2, 13)));
    CHECK(!open(tuesday, at(3, 12, 30)));
    const json nights = {{{"days", {1, 2, 3, 4, 5, 6}}, {"from", "00:00"}, {"to", "05:00"}}};  // not on Sunday
    CHECK(open(nights, at(6, 4, 59)));
    CHECK(!open(nights, at(7, 1)));
    const json over_midnight = {{{"days", {7}}, {"from", "22:00"}, {"to", "05:00"}}};  // from Sunday into Monday
    CHECK(open(over_midnight, at(7, 23)));
    CHECK(open(over_midnight, at(1, 4)));
    CHECK(!open(over_midnight, at(7, 4)));
    CHECK(limits::open_at({}, at(3, 3)));
    auto one = account("a", 0, 0);
    one.rule = rule({{"times", tuesday}});
    const auto verdict = limits::rank("mixed", {one}, at(1, 12))[0];
    CHECK_EQ(verdict.state, std::string("outside"));
    CHECK(!verdict.usable);
}

TEST(limits_full_until_the_window_starts_anew) {
    auto one = account("a", 100, 40);
    auto verdict = limits::rank("mixed", {one}, at(1, 12))[0];
    CHECK_EQ(verdict.state, std::string("full"));
    CHECK_EQ(verdict.until, kNow + kHour);
    // The report is old, its window is over: nothing of it is used.
    auto later = at(1, 13);
    later.epoch += kHour;
    verdict = limits::rank("mixed", {one}, later)[0];
    CHECK_EQ(verdict.state, std::string("free"));
    CHECK_EQ(*verdict.used, 40.0);
    one.numbers.seven_day->used = 100;  // both are full: free again when the later one is
    CHECK_EQ(limits::rank("mixed", {one}, at(1, 12))[0].until, kNow + 48 * kHour);
}

TEST(limits_a_session_that_only_says_reached) {
    limits::Account one;
    one.key = "a";
    CHECK_EQ(limits::rank("mixed", {one}, at(1, 12))[0].state, std::string("unknown"));
    CHECK(limits::report({{"reached", true}}, kNow, one.numbers).ok());
    auto verdict = limits::rank("mixed", {one}, at(1, 12))[0];
    CHECK_EQ(verdict.state, std::string("full"));
    CHECK_EQ(verdict.until, static_cast<std::int64_t>(0));  // it did not say until when
    auto later = at(1, 17);
    later.epoch += limits::kReachedSeconds;
    CHECK_EQ(limits::rank("mixed", {one}, later)[0].state, std::string("unknown"));
    // Known when the window ends: until then, not longer.
    one.numbers.five_hour = limits::Window{99, kNow + kHour};
    CHECK_EQ(limits::rank("mixed", {one}, at(1, 12))[0].until, kNow + kHour);
    later.epoch = kNow + kHour;
    CHECK_EQ(limits::rank("mixed", {one}, later)[0].state, std::string("free"));
    CHECK(limits::report({{"reached", false}}, kNow, one.numbers).ok());
    CHECK_EQ(limits::rank("mixed", {one}, at(1, 12))[0].state, std::string("free"));
}

TEST(limits_unknown_and_local_ones_have_their_place) {
    limits::Account unknown, local;
    unknown.key = "u";
    local.key = "l";
    local.limited = false;
    auto held = account("h", 90, 0);
    held.rule = rule({{"threshold", 75}});
    CHECK_EQ(order("most-free-first", {local, held, unknown, account("a", 99, 0)}),
             std::string("a:free u:unknown l:unlimited h:held"));
    // A local model is no other account that catches up.
    CHECK_EQ(order("most-free-first", {held, local}), std::string("l:unlimited h:over"));
}

TEST(limits_refuses_what_is_no_report_and_no_rule) {
    limits::Numbers numbers;
    const json good = {{"used_percentage", 10}, {"resets_at", kNow + kHour}};
    CHECK(limits::report({{"five_hour", good}}, kNow, numbers).ok());
    CHECK(limits::report({{"seven_day", good}}, kNow + 1, numbers).ok());
    CHECK(numbers.five_hour.has_value());  // one that is left out stays until its reset
    const auto with = [&](const char* field, const json& value) {
        json window = good;
        window[field] = value;
        return json{{"five_hour", window}};
    };
    for (const json& bad : {json::object(), json::array(), json{{"five_hour", 1}}, json{{"reached", 1}}, json{{"id", "a"}},
                            with("used_percentage", -1), with("used_percentage", "1"), with("resets_at", 1e300),
                            with("resets_at", kNow * 1000), with("resets_at", nullptr)}) {
        CHECK_EQ(limits::report(bad, kNow, numbers).http, 400);
    }
    CHECK_EQ(numbers.five_hour->used, 10.0);
    limits::Rule rule;
    const json time = {{"days", {1}}, {"from", "10:00"}, {"to", "11:00"}};
    const auto times = [&](const char* field, const json& value) {
        json one = time;
        one[field] = value;
        return json{{"times", {one}}};
    };
    for (const json& bad : {json{{"threshold", 0}}, json{{"threshold", 101}}, json{{"threshold", 7.5}}, json{{"order", 100}},
                            json{{"order", 18446744073709551615ULL}}, json{{"times", 1}}, json{{"x", 1}},
                            json{{"times", std::vector<json>(limits::kMaxTimes + 1, time)}}, times("days", json::array()),
                            times("days", {0}), times("days", {8}), times("from", "24:00"), times("to", "9:00"), times("to", "ab:cd")}) {
        CHECK_EQ(limits::change(bad, rule).http, 400);
    }
    CHECK_EQ(limits::to_json(rule), limits::to_json(limits::Rule{}));
    CHECK(limits::change({{"times", {time}}, {"threshold", 75}}, rule).ok());
    CHECK_EQ(limits::to_json(rule), json({{"threshold", 75}, {"order", 50}, {"times", {time}}}));
}

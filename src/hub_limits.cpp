// Which account should get the next work: the strategies, the thresholds and the times.

#include "hub_limits.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <initializer_list>
#include <tuple>

namespace ai_desktop::hub::limits {

using json = nlohmann::json;
using config::Status;

namespace {

constexpr int kDay = 24 * 60;
// The latest reset that is believed: a window of a week, and a clock that is a day off.
constexpr std::int64_t kMaxAhead = 8 * 24 * 3600;

Status only(const json& body, std::initializer_list<const char*> fields) {
    if (!body.is_object()) return {400, "a JSON object is needed"};
    for (const auto& item : body.items()) {
        if (std::none_of(fields.begin(), fields.end(), [&](const char* name) { return item.key() == name; })) {
            return {400, "there is an unknown field"};
        }
    }
    return {};
}

Status take_window(const json& body, const char* field, std::int64_t epoch, std::optional<Window>& out) {
    const auto it = body.find(field);
    if (it == body.end()) return {};
    const std::string name = std::string("'") + field + "'";
    if (!it->is_object() || !it->contains("used_percentage") || !it->contains("resets_at")) {
        return {400, name + " must have 'used_percentage' and 'resets_at'"};
    }
    const json& used = (*it)["used_percentage"];
    const json& resets = (*it)["resets_at"];
    if (!used.is_number() || !std::isfinite(used.get<double>()) || used.get<double>() < 0) {
        return {400, "'used_percentage' of " + name + " must be a number from 0"};
    }
    // As a double first: a number too large for the integer must not be converted.
    if (!resets.is_number() || !(std::fabs(resets.get<double>() - static_cast<double>(epoch)) <= static_cast<double>(kMaxAhead))) {
        return {400, "'resets_at' of " + name + " must be the Unix time in seconds, at most eight days away"};
    }
    out = Window{std::min(used.get<double>(), 100.0), static_cast<std::int64_t>(resets.get<double>())};
    return {};
}

bool minutes_of(const json& value, int& out) {
    if (!value.is_string()) return false;
    const std::string text = value.get<std::string>();
    if (text.size() != 5 || text[2] != ':') return false;
    for (const std::size_t i : {0, 1, 3, 4}) {
        if (text[i] < '0' || text[i] > '9') return false;
    }
    const int hour = (text[0] - '0') * 10 + text[1] - '0';
    const int minute = (text[3] - '0') * 10 + text[4] - '0';
    if (hour > 23 || minute > 59) return false;
    out = hour * 60 + minute;
    return true;
}

std::string clock_text(int minutes) {
    char text[16];
    std::snprintf(text, sizeof text, "%02d:%02d", minutes / 60 % 24, minutes % 60);
    return text;
}

Status take_int(const json& body, const char* field, int low, int high, int& out) {
    const auto it = body.find(field);
    if (it == body.end()) return {};
    if (!it->is_number_integer() || it->get<double>() < low || it->get<double>() > high) {
        return {400, std::string("'") + field + "' must be a whole number from " + std::to_string(low) + " to " + std::to_string(high)};
    }
    out = it->get<int>();
    return {};
}

// How much is lost for every hour until the week starts anew, when nobody uses it.
double lost_per_hour(const Numbers& numbers, std::int64_t epoch) {
    auto window = now_of(numbers.seven_day, epoch);
    if (!window) window = now_of(numbers.five_hour, epoch);
    if (!window || window->resets_at <= epoch) return 0;  // it starts with its next use: nothing runs out
    return (100 - window->used) / std::max(1.0, static_cast<double>(window->resets_at - epoch) / 3600.0);
}

}  // namespace

std::optional<Window> now_of(const std::optional<Window>& window, std::int64_t epoch) {
    if (window && window->resets_at <= epoch) return Window{0, 0};
    return window;
}

bool open_at(const Rule& rule, const Moment& now) {
    if (rule.times.empty()) return true;
    const auto on = [](const Time& time, int day) { return std::find(time.days.begin(), time.days.end(), day) != time.days.end(); };
    const int yesterday = now.weekday == 1 ? 7 : now.weekday - 1;
    return std::any_of(rule.times.begin(), rule.times.end(), [&](const Time& time) {
        if (time.to > time.from) return on(time, now.weekday) && now.minute >= time.from && now.minute < time.to;
        return (on(time, now.weekday) && now.minute >= time.from) || (on(time, yesterday) && now.minute < time.to);
    });
}

std::vector<Verdict> rank(const std::string& strategy, const std::vector<Account>& accounts, const Moment& now) {
    std::vector<Verdict> all;
    bool others = false;  // one below its threshold may get work: those above wait until it has caught up
    for (std::size_t i = 0; i < accounts.size(); ++i) {
        const Account& account = accounts[i];
        const Numbers& numbers = account.numbers;
        Verdict verdict;
        verdict.account = i;
        const auto five = now_of(numbers.five_hour, now.epoch);
        const auto week = now_of(numbers.seven_day, now.epoch);
        if (account.limited && (five || week)) verdict.used = std::max(five ? five->used : 0, week ? week->used : 0);
        for (const auto& window : {five, week}) {
            if (window && window->used >= 100) verdict.until = std::max(verdict.until, window->resets_at);
        }
        bool full = verdict.until > 0;
        if (!full && numbers.reached_at > 0) {
            // Until the shorter window starts anew, when that is known; it is worth another try then.
            const bool known = numbers.five_hour && numbers.five_hour->resets_at > numbers.reached_at;
            std::int64_t end = numbers.reached_at + kReachedSeconds;
            if (known) end = std::min(end, numbers.five_hour->resets_at);
            full = now.epoch < end;
            if (full && known) verdict.until = end;
        }
        if (!open_at(account.rule, now)) {
            verdict.state = "outside";
        } else if (!account.limited) {
            verdict.state = "unlimited";
        } else if (full) {
            verdict.state = "full";
        } else if (!verdict.used) {
            verdict.state = "unknown";
        } else {
            verdict.state = account.rule.threshold < 100 && *verdict.used >= account.rule.threshold ? "held" : "free";
        }
        others = others || verdict.state == "free" || verdict.state == "unknown";
        all.push_back(std::move(verdict));
    }
    for (auto& verdict : all) {
        if (verdict.state == "held" && !others) verdict.state = "over";
        verdict.usable = verdict.state != "held" && verdict.state != "outside" && verdict.state != "full";
    }
    const auto group = [](const std::string& state) {
        static constexpr const char* kGroups[] = {"free", "unknown", "unlimited", "over", "held", "outside", "full"};
        return std::find_if(std::begin(kGroups), std::end(kGroups), [&](const char* one) { return state == one; }) -
               std::begin(kGroups);
    };
    const auto place = [&](const Verdict& verdict) {
        const Account& account = accounts[verdict.account];
        const double used = verdict.used.value_or(0);
        int order = 0;
        double value = used;  // most-free-first
        if (strategy == "fill-first") {
            order = account.rule.order;
            value = -used;
        } else if (strategy == "mixed") {
            value = -lost_per_hour(account.numbers, now.epoch);
        }
        return std::make_tuple(group(verdict.state), order, value, used, account.key);
    };
    std::sort(all.begin(), all.end(), [&](const Verdict& a, const Verdict& b) { return place(a) < place(b); });
    return all;
}

Status report(const json& body, std::int64_t epoch, Numbers& numbers) {
    if (const auto st = only(body, {"five_hour", "seven_day", "reached"}); !st.ok()) return st;
    if (body.empty()) return {400, "name 'five_hour', 'seven_day' or 'reached'"};
    Numbers after = numbers;
    if (body.contains("five_hour") || body.contains("seven_day")) {
        // One that is left out is a window that ended or is not known: what was known of it stays until its reset.
        if (const auto st = take_window(body, "five_hour", epoch, after.five_hour); !st.ok()) return st;
        if (const auto st = take_window(body, "seven_day", epoch, after.seven_day); !st.ok()) return st;
        after.reported = epoch;
    }
    if (const auto it = body.find("reached"); it != body.end()) {
        if (!it->is_boolean()) return {400, "'reached' must be true or false"};
        after.reached_at = it->get<bool>() ? epoch : 0;
    }
    numbers = after;
    return {};
}

Status change(const json& body, Rule& rule) {
    if (const auto st = only(body, {"threshold", "order", "times"}); !st.ok()) return st;
    Rule after = rule;
    if (const auto st = take_int(body, "threshold", 1, 100, after.threshold); !st.ok()) return st;
    if (const auto st = take_int(body, "order", 1, 99, after.order); !st.ok()) return st;
    if (const auto it = body.find("times"); it != body.end()) {
        if (!it->is_array() || it->size() > kMaxTimes) {
            return {400, "'times' must be a list of at most " + std::to_string(kMaxTimes)};
        }
        after.times.clear();
        for (const auto& item : *it) {
            if (const auto st = only(item, {"days", "from", "to"}); !st.ok()) return st;
            Time time;
            const auto days = item.find("days");
            if (days == item.end() || !days->is_array() || days->empty()) return {400, "'days' must name a day at least"};
            for (const auto& day : *days) {
                if (!day.is_number_integer() || day.get<double>() < 1 || day.get<double>() > 7) {
                    return {400, "'days' are numbers from 1 (Monday) to 7"};
                }
                const int number = day.get<int>();
                if (std::find(time.days.begin(), time.days.end(), number) == time.days.end()) time.days.push_back(number);
            }
            std::sort(time.days.begin(), time.days.end());
            if (!item.contains("from") || !item.contains("to") || !minutes_of(item["from"], time.from) ||
                !minutes_of(item["to"], time.to)) {
                return {400, "'from' and 'to' must be a time, HH:MM"};
            }
            after.times.push_back(std::move(time));
        }
    }
    rule = std::move(after);
    return {};
}

json to_json(const Rule& rule) {
    json times = json::array();
    for (const auto& time : rule.times) {
        times.push_back({{"days", time.days}, {"from", clock_text(time.from)}, {"to", clock_text(time.to)}});
    }
    return {{"threshold", rule.threshold}, {"order", rule.order}, {"times", std::move(times)}};
}

json to_json(const std::optional<Window>& window) {
    if (!window) return nullptr;
    return {{"used_percentage", window->used}, {"resets_at", window->resets_at ? json(iso(window->resets_at)) : json(nullptr)}};
}

std::string iso(std::int64_t epoch) {
    const std::time_t time = static_cast<std::time_t>(epoch);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &utc);
    return text;
}

}  // namespace ai_desktop::hub::limits

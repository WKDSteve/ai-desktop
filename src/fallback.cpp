// The fallback chain of the ModelRouter: the models a request may fall back to, and the cooldown of a backend that failed.

#include "fallback.hpp"

#include <algorithm>

namespace ai_desktop::fallback {

namespace {

constexpr std::size_t kMaxNameLength = 200;

std::string trimmed(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::vector<std::string> split_names(const std::string& text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        auto comma = text.find(',', start);
        if (comma == std::string::npos) {
            comma = text.size();
        }
        out.push_back(trimmed(text.substr(start, comma - start)));
        start = comma + 1;
    }
    return out;
}

}  // namespace

std::string error_kind_for(const std::string& message) {
    if (message.find("not set") != std::string::npos || message.find("no API key") != std::string::npos) {
        return "no_key";
    }
    if (message.find("refusing to send") != std::string::npos) {
        return "invalid_request";
    }
    return "backend_error";
}

std::vector<std::string> parse_chain(const std::string& text) {
    std::vector<std::string> out;
    for (auto& name : split_names(text)) {
        if (name.empty() || std::find(out.begin(), out.end(), name) != out.end()) {
            continue;
        }
        out.push_back(std::move(name));
        if (out.size() == kMaxChain) {
            break;
        }
    }
    return out;
}

std::string chain_error(const std::string& text) {
    if (trimmed(text).empty()) {
        return "";
    }
    const auto names = split_names(text);
    std::size_t count = 0;
    for (const auto& name : names) {
        if (name.empty()) {
            continue;
        }
        if (name.size() > kMaxNameLength) {
            return "a model name is longer than 200 characters";
        }
        for (unsigned char c : name) {
            if (c < 0x20 || c == 0x7f) {
                return "a model name must not contain control characters";
            }
        }
        ++count;
    }
    if (count > kMaxChain) {
        return "at most 8 models";
    }
    return "";
}

std::vector<std::string> Cooldowns::plan(const std::vector<std::string>& chain, Clock::time_point now) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> ready;
    const std::string* soonest = nullptr;
    Clock::time_point soonest_until{};
    for (const auto& model : chain) {
        const auto it = states_.find(model);
        if (it == states_.end() || it->second.until <= now) {
            ready.push_back(model);
        } else if (soonest == nullptr || it->second.until < soonest_until) {
            soonest = &model;
            soonest_until = it->second.until;
        }
    }
    if (ready.empty() && soonest != nullptr) {
        ready.push_back(*soonest);
    }
    return ready;
}

void Cooldowns::failure(const std::string& model, Clock::time_point now, int base_seconds) {
    if (base_seconds < 1) {
        base_seconds = 1;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto& state = states_[model];
    ++state.failures;
    const long cap = std::max(base_seconds, kMaxCooldownCapSeconds);
    long seconds = base_seconds;
    for (int i = 1; i < state.failures && seconds < cap; ++i) {
        seconds *= 2;
    }
    state.until = now + std::chrono::seconds(std::min(seconds, cap));
}

void Cooldowns::success(const std::string& model) {
    std::lock_guard<std::mutex> lock(mutex_);
    states_.erase(model);
}

void Cooldowns::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    states_.clear();
}

nlohmann::json Cooldowns::status(Clock::time_point now) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::pair<Clock::time_point, nlohmann::json>> rows;
    for (const auto& [model, state] : states_) {
        if (state.until <= now) {
            continue;
        }
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(state.until - now).count();
        rows.push_back({state.until,
                        {{"model", model}, {"failures", state.failures}, {"retry_in_s", (left + 999) / 1000}}});
    }
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    auto out = nlohmann::json::array();
    for (auto& row : rows) {
        out.push_back(std::move(row.second));
    }
    return out;
}

Outcome run(const std::vector<std::string>& chain, Cooldowns& cooldowns, int base_seconds,
            const std::function<Clock::time_point()>& now,
            const std::function<void(const std::string&, const std::vector<Attempt>&)>& before,
            const std::function<Step(const std::string&)>& try_model) {
    Outcome outcome;
    for (const auto& model : cooldowns.plan(chain, now())) {
        if (before) {
            before(model, outcome.failed);
        }
        const Step step = try_model(model);
        outcome.model = model;
        if (step.ok) {
            cooldowns.success(model);
            outcome.ok = true;
            outcome.error_message.clear();
            return outcome;
        }
        const std::string kind = error_kind_for(step.error_message);
        if (kind == "backend_error") {
            cooldowns.failure(model, now(), base_seconds);
        }
        outcome.error_message = step.error_message;
        if (step.delivered) {
            return outcome;  // text went out already: another model cannot continue the answer
        }
        outcome.failed.push_back({model, kind, step.error_message});
    }
    // The last failure is the answer, not a "failed before" entry.
    if (!outcome.failed.empty()) {
        outcome.failed.pop_back();
    }
    return outcome;
}

Cooldowns& shared() {
    static Cooldowns instance;
    return instance;
}

}  // namespace ai_desktop::fallback

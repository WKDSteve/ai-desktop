// The fallback chain of the ModelRouter: the models a request may fall back to, and the cooldown of a backend that failed.

#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

// A request without a model of its own (or with a "fallback" list) may be answered by a chain of models: the first
// that answers wins. A model that failed because its backend is down (error, timeout, unreachable) sits out for a
// while -- the cooldown doubles with every failure in a row and ends with the first success -- so the next requests
// do not wait for a dead backend again. A model the client named without a "fallback" list is never swapped for
// another one: that would be a silent change of model, and a switch to a cloud model costs money.
// A prompt that is larger than the context of a model (context_overflow) says nothing about the backend: no cooldown,
// and only a model that is known to have a larger context is tried after it. Nothing is cut or summarized.
// Pure logic, no HTTP, so it lives in ai_desktop_core and is unit-tested directly.
namespace ai_desktop::fallback {

using Clock = std::chrono::steady_clock;

constexpr std::size_t kMaxChain = 8;            // models in one chain, the first one included
constexpr int kMaxCooldownCapSeconds = 600;     // a cooldown grows to this at most (or to the base, if that is larger)

// A coarse class for a failed request, derived from the backend's message: no_key, invalid_request, context_overflow or
// backend_error.
std::string error_kind_for(const std::string& message);

// The size of the context in tokens that the message of a context_overflow names, 0 when it names none.
long long context_in(const std::string& message);

// Splits "a, b,,c" into {"a","b","c"}: trimmed, empty and repeated entries dropped. At most kMaxChain are kept.
std::vector<std::string> parse_chain(const std::string& text);

// "" when `text` is a valid chain setting (up to kMaxChain names of 1..200 characters, no control characters),
// else the reason. An empty text is valid (no chain).
std::string chain_error(const std::string& text);

struct Attempt {
    std::string model;       // the model as named in the chain ("" = the default model)
    std::string error_kind;  // backend_error | no_key | invalid_request | context_overflow
    std::string message;
};

// The cooldown state of the models, shared by all requests. Thread-safe.
class Cooldowns {
public:
    // The models of `chain` in the order to try: those not cooling down first, in chain order. When every model of the
    // chain cools down, the one whose cooldown ends first is tried alone (an outage of all of them still gets an
    // answer once the first is due, not an error for the whole cooldown).
    std::vector<std::string> plan(const std::vector<std::string>& chain, Clock::time_point now) const;

    // A failure of `model` because of its backend: it sits out base_seconds, then twice that, ... up to the cap.
    void failure(const std::string& model, Clock::time_point now, int base_seconds);
    void success(const std::string& model);
    void clear();

    // [{"model", "failures", "retry_in_s"}] of the models that cool down at `now`, the one ready first first.
    nlohmann::json status(Clock::time_point now) const;

private:
    struct State {
        int failures = 0;
        Clock::time_point until{};
    };
    mutable std::mutex mutex_;
    std::map<std::string, State> states_;
};

// What one try of one model reports.
struct Step {
    bool ok = false;
    std::string error_message;  // when !ok
    bool delivered = false;     // a stream that sent text before it failed cannot be continued by another model
};

struct Outcome {
    bool ok = false;
    std::string model;               // the model that answered, or the last one tried when none did
    std::string error_message;       // the last failure when !ok
    std::vector<Attempt> failed;     // the models that failed before `model`, in order
};

// Tries the models of plan(chain) in turn. `before` runs ahead of every try (a stream announces its model there).
// A failure of kind backend_error starts a cooldown; a missing key or a refused request only moves on. After a
// context_overflow a model is tried only if `context_of` (tokens, 0 = not known; asked only then) says that its context
// is larger than that of the model that failed; if there is none, that failure is the answer.
Outcome run(const std::vector<std::string>& chain, Cooldowns& cooldowns, int base_seconds,
            const std::function<Clock::time_point()>& now,
            const std::function<void(const std::string& model, const std::vector<Attempt>& failed)>& before,
            const std::function<Step(const std::string& model)>& try_model,
            const std::function<long long(const std::string& model)>& context_of = nullptr);

// The cooldown shared by the server, and the base cooldown from the setting "fallback_cooldown_s".
Cooldowns& shared();

}  // namespace ai_desktop::fallback

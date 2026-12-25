// Scheduled runs: a prompt that ai-desktop asks a model at set times, while it runs (docs/SCHEDULE.md).

#pragma once

#include <chrono>
#include <cstdint>
#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "config.hpp"
#include "models.hpp"
#include "nlohmann/json.hpp"

namespace ai_desktop {
class Stop;  // stop.hpp: ends a request under way
}

// The entries, when they are due, and the runs. No HTTP and no thread of its own: the routes and the threads are in
// schedule_api.cpp, the clock and the model come in through Hooks, so the tests set both.
//
// Everything is off until the person turns it on: the whole (`enabled` of the document) and each entry. Nothing is made
// up for: a time that passed while ai-desktop did not run (or the computer slept) is shown as missed.
namespace ai_desktop::schedule {

constexpr std::size_t kMaxEntries = 10;
constexpr std::size_t kMaxNameBytes = 120;
constexpr std::size_t kMaxPromptBytes = 8 * 1024;
constexpr std::size_t kMaxAnswerBytes = 64 * 1024;
constexpr std::size_t kKeepRuns = 10;  // per entry, in memory
constexpr int kMinMinutes = 15;
constexpr int kMaxMinutes = 24 * 60;
constexpr int kMaxFailures = 3;  // in a row: then the entry pauses
constexpr std::chrono::minutes kMaxRun{10};
// Two looks at the clock further apart than this: ai-desktop did not run in between (sleep, a clock set forward).
constexpr std::chrono::seconds kMaxGap{300};

// The wall clock of this computer, to the minute.
struct LocalTime {
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
};
LocalTime local_time(std::time_t t);

struct Entry {
    std::string id;
    std::string name;
    std::string prompt;
    std::string source = "none";  // what goes along: "none" | "open_tasks" (local models only)
    std::string model;            // "" = the setting default_model
    bool daily = true;            // daily at `at` on `days`, else every `minutes`
    int at = 0;                   // minutes since midnight
    std::vector<int> days;        // 1 (Monday) to 7; empty = every day
    int minutes = 60;
    bool enabled = false;
    // The model the person said yes to although it is not local (route_id()); any other model needs a new yes.
    std::string cloud_ok;
    // State. A slot is the local time a daily entry was due at, "YYYY-MM-DD HH:MM"; written before the run starts, so
    // a clock set back, the hour that comes twice in autumn or a crash never runs it a second time.
    std::string last_slot;
    std::string since;  // the local time the entry was turned on: nothing before it counts as missed
    int failures = 0;   // in a row
    std::string month;  // "YYYY-MM" the sums below are for
    int month_runs = 0;
    int month_unknown = 0;  // runs whose price is not known
    double month_usd = 0;
};

nlohmann::json to_json(const Entry& entry);
// Reads a stored entry or a request (`stored` false: only the fields of a person, an unknown one is refused).
config::Status parse(const nlohmann::json& body, bool stored, Entry& out);

// The slot of a daily entry between two looks at the clock (`before` excluded, `now` included), "" when none is due.
std::string due_slot(const Entry& entry, const LocalTime& before, const LocalTime& now);
// The latest slot that passed since the entry was turned on without a run, "" when there is none (a week back).
std::string missed_slot(const Entry& entry, const LocalTime& now);
std::string next_slot(const Entry& entry, const LocalTime& now);

// Names a model with its provider and address: what a yes to a cloud model is bound to.
std::string route_id(const models::Route& route, const std::string& model);

// The tasks of a `tasks list --format=json` document as lines of data for a prompt. False (and `error`) for another
// document.
bool task_lines(const std::string& document, std::string& out, std::string* error);
// The whole prompt: the person's, then `data` marked as data.
std::string prompt_with(const std::string& prompt, const std::string& data);
std::string system_text();

struct Answer {
    bool ok = false;
    std::string text;
    std::string error;
    long input_tokens = 0;
    long output_tokens = 0;
};

struct Hooks {
    std::function<std::time_t()> now;
    std::function<std::chrono::steady_clock::time_point()> steady;
    std::function<LocalTime(std::time_t)> local;
    std::function<std::string()> default_model;  // the model of an entry that names none
    // Asks exactly this route (no fallback chain), once.
    std::function<Answer(const models::Route& route, const std::string& model, const std::string& prompt,
                         const std::string& system, const Stop& stop)>
        ask;
    // The open tasks as a document of the tasks command.
    std::function<bool(std::string& document, std::string* error)> open_tasks;
    std::function<void(const std::string& id)> changed;  // something to show (may be null)
    std::function<void()> work;                          // a run waits: call work() on another thread
};

struct Run {
    std::string when;   // UTC
    std::string state;  // "running", "done", "failed", "cancelled"
    std::string trigger;  // "time" | "hand"
    std::string model;
    bool local = true;
    std::string text;
    std::string error;
    long duration_ms = 0;
    long input_tokens = 0;
    long output_tokens = 0;
    std::optional<double> usd;  // none: not known
};

class Scheduler {
public:
    explicit Scheduler(Hooks hooks) : hooks_(std::move(hooks)) {}

    // Looks at the clock: hands every due entry to work() and ends a run that takes too long. Call it a few times a
    // minute, always from the same thread.
    void tick();
    // Runs what waits, one after the other; returns when nothing waits (at once when another call is at it).
    void work();
    // Ends the run under way and starts none any more: the end of ai-desktop.
    void close();

    nlohmann::json list();                                       // the document of GET /schedule
    config::Status get(const std::string& id, nlohmann::json& out);  // one entry with the texts of its runs
    config::Status enable(bool on);
    // Adds (id "") or changes an entry. 409 with `needs` = the model when it needs a yes to a model that is not local.
    config::Status save(const std::string& id, const nlohmann::json& body, bool confirm_cloud, nlohmann::json& out,
                        std::string* needs);
    config::Status remove(const std::string& id);
    config::Status run_now(const std::string& id, bool confirm_cloud, std::string* needs);
    config::Status cancel(const std::string& id);

private:
    struct Waiting {
        std::string id;
        std::string trigger;
    };
    void execute(const Waiting& item, const Stop& stop);
    nlohmann::json view(const Entry& entry, bool on, bool with_text);
    void forget(const std::string& id);  // takes it from the queue and ends its run
    void notify(const std::string& id);
    // The model of a run of `entry` now, by the general rule about models as well; with `refusal`, why it does not start.
    struct Picked {
        std::string model;
        std::string refusal;
    };
    Picked pick(const Entry& entry) const;
    LocalTime wall() const { return hooks_.local(hooks_.now()); }

    const Hooks hooks_;
    std::mutex mutex_;  // never held while the config or a hook is called
    std::deque<Waiting> queue_;
    bool working_ = false;
    bool closed_ = false;
    std::string running_;  // the id of the entry that runs
    std::shared_ptr<Stop> stop_;
    std::chrono::steady_clock::time_point started_;
    bool too_long_ = false;
    std::map<std::string, std::deque<Run>> runs_;  // newest first
    std::map<std::string, std::chrono::steady_clock::time_point> next_;  // of the entries "every n minutes"
    bool looked_ = false;
    std::time_t last_now_ = 0;
    std::chrono::steady_clock::time_point last_steady_;
};

}  // namespace ai_desktop::schedule

// The durable copy of the hub: who takes part, who holds the role and the log, in a git repository of the person.

#pragma once

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>

#include "config.hpp"
#include "nlohmann/json.hpp"

// Off until the person names the checkout of a repository (docs/HUB.md "The archive"). Each computer writes below
// hosts/<name>/ only: config.json (never a secret, nor the hash of one) and log/<year>-<month>.jsonl, which only grows.
// The text of a message goes along only when the person wants that: what was pushed once cannot be taken back.
namespace ai_desktop::hub_archive {

// The file at the root of a repository that is meant for this: {"ai_vault": 1}. Nothing is written without it, so a
// wrong folder, a public repository say, never gets the log.
constexpr const char* kMarker = "ai-vault.json";

struct Settings {
    bool on = false;
    std::string folder;  // the checkout, absolute
    std::string name;    // of this computer in it
    bool texts = false;
};

nlohmann::json to_json(const Settings& settings);
// What is stored; anything that cannot be used counts as turned off.
Settings read(const nlohmann::json& stored);
// {"on"?, "folder"?, "name"?, "texts"?}
config::Status change(const nlohmann::json& body, Settings& settings);

// "" when the folder is the root of a checkout with the marker, else why it cannot be used.
std::string check(const Settings& settings);

// Puts `state` and what the log has more than the copy below hosts/<name>/. Returns "" or why it could not.
std::string write(const Settings& settings, const nlohmann::json& state, const std::filesystem::path& log_dir);

// How long a git may take; a test has less patience.
struct Limits {
    std::chrono::seconds local{60};
    std::chrono::seconds network{120};
};

// Beside the index of the checkout while a git that changes it runs: which locks were there before. It stays behind when
// that git was ended by force (the limit, the end of ai-desktop), and the next save() then takes away the locks it left.
// A lock that was there before, or came later, is that of somebody else and is never touched.
constexpr const char* kNote = "ai-desktop-archive.json";

// check(), write(), then a commit of hosts/<name>/ alone and a push. Without anything new there is no commit, but what
// an earlier push left behind is pushed. Returns "" or why it is not all there; the next time goes on from that.
std::string save(const Settings& settings, const nlohmann::json& state, const std::filesystem::path& log_dir,
                 const Limits& limits = {});

// Does `work` in a thread of its own: when it is asked to, and every `every`.
class Keeper {
public:
    // `work` returns "" or what went wrong, and sets `did` when there was something to do; `told` comes after each turn.
    using Work = std::function<std::string(bool& did)>;
    Keeper(Work work, std::function<std::string()> now, std::function<void()> told, std::chrono::milliseconds every);
    Keeper(const Keeper&) = delete;
    Keeper& operator=(const Keeper&) = delete;

    void start();
    void ask();
    // No new turn; waits for the one under way for at most `most`. The thread is not joined: this is the end of the
    // process, and a Keeper is never destroyed.
    void stop(std::chrono::milliseconds most);
    // {"busy", "saved": when it last went well or "", "error"}
    nlohmann::json state();

private:
    void run();

    const Work work_;
    const std::function<std::string()> now_;
    const std::function<void()> told_;
    const std::chrono::milliseconds every_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable rest_;
    bool started_ = false;
    bool asked_ = false;
    bool busy_ = false;
    bool stopping_ = false;
    std::string saved_;
    std::string error_;
};

}  // namespace ai_desktop::hub_archive

// The durable copy of the hub: its files, the commit and the push, and the thread that does it now and then.

#include "hub_archive.hpp"

#include <algorithm>
#include <exception>
#include <map>
#include <sstream>
#include <thread>
#include <utility>

#include "git_run.hpp"
#include "hub.hpp"
#include "replace_file.hpp"

namespace ai_desktop::hub_archive {

namespace fs = std::filesystem;
using json = nlohmann::json;
using config::Status;

namespace {

// What a file system and a clock may be off.
constexpr std::chrono::seconds kSlack{2};

std::string dumped(const json& value, int indent = -1) {
    return value.dump(indent, ' ', false, json::error_handler_t::replace);
}

// The whole lines of `text`: one that is just being written has no end yet.
std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t at = 0;
    for (std::size_t end = 0; (end = text.find('\n', at)) != std::string::npos; at = end + 1) {
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) lines.push_back(std::move(line));
    }
    return lines;
}

// The line without the text of its message; "" when it is no line of the log.
std::string without_text(const std::string& line) {
    json entry = json::parse(line, nullptr, false);
    if (!entry.is_object()) return "";
    entry.erase("text");
    return dumped(entry);
}

std::string put(const fs::path& file, const std::string& bytes) {
    std::string before;
    const auto got = files::read(file, before);
    if (got == files::Read::unreadable) return file.u8string() + " cannot be read";
    if (got == files::Read::ok && before == bytes) return "";
    return files::replace(file, bytes);
}

// Adds to the copy what the log has more. Nothing that is in the copy goes: the log of a computer that was set up anew
// starts from nothing, and the switch for the texts only says what comes from now on.
std::string add_lines(const fs::path& from, const fs::path& to, bool texts) {
    std::string log;
    if (files::read(from, log) != files::Read::ok) return from.u8string() + " cannot be read";
    std::string copy;
    if (files::read(to, copy) == files::Read::unreadable) return to.u8string() + " cannot be read";
    std::map<std::string, int> there;
    for (const auto& line : lines_of(copy)) ++there[without_text(line)];
    std::string more;
    for (const auto& line : lines_of(log)) {
        const std::string bare = without_text(line);
        if (bare.empty()) continue;
        if (const auto it = there.find(bare); it != there.end() && it->second > 0) {
            --it->second;
            continue;
        }
        more += (texts ? line : bare) + "\n";
    }
    if (more.empty()) return "";
    if (!copy.empty() && copy.back() != '\n') copy += "\n";
    return files::replace(to, copy + more);
}

bool is_device(const std::string& name) {
    for (const char* device : {"con", "prn", "aux", "nul"}) {
        if (name == device) return true;
    }
    return name.size() == 4 && (name.compare(0, 3, "com") == 0 || name.compare(0, 3, "lpt") == 0) && name[3] >= '0' &&
           name[3] <= '9';
}

bool is_month(const std::string& name) {
    if (name.size() != 13 || name.substr(7) != ".jsonl" || name[4] != '-') return false;
    return (name.substr(0, 4) + name.substr(5, 2)).find_first_not_of("0123456789") == std::string::npos;
}

// git in the checkout. One that changes something leaves a note while it runs (hub_archive.hpp).
class Checkout {
public:
    Checkout(fs::path folder, const Limits& limits)
        : program_(git_run::git_program()), folder_(std::move(folder)), limits_(limits) {
        find_paths();
    }

    git_run::Git run(std::vector<std::string> args, std::chrono::seconds limit) const {
        // Without this git warns about every line end it would change, or refuses the file (core.autocrlf).
        args.insert(args.begin(), {"-c", "core.safecrlf=false"});
        return git_run::git(program_, folder_, std::move(args), limit);
    }
    git_run::Git look(std::vector<std::string> args) const { return run(std::move(args), limits_.local); }

    git_run::Git change(std::vector<std::string> args, bool network = false) const {
        const auto limit = network ? limits_.network : limits_.local;
        const fs::path note = path_of(kNote);
        json before = json::array();
        for (const auto& lock : locks()) before.push_back(lock.u8string());
        git_run::Git git;
        git.error = note.empty() ? "git does not say where its files are"
                                 : files::replace(note, dumped({{"step", args.front()}, {"limit", limit.count()}, {"locks", before}}));
        if (!git.error.empty()) return git;
        git = run(std::move(args), limit);
        // A git that ended by itself, or never started, has nothing left behind.
        std::error_code ec;
        if (git.code >= 0 || git.code == kNotStarted) fs::remove(note, ec);
        return git;
    }

    // Takes away what a git of an earlier save() left when it was ended by force. Returns "" or why it could not.
    std::string recover() const {
        const fs::path note = path_of(kNote);
        std::string text;
        if (note.empty()) return "";
        const files::Read got = files::read(note, text);
        if (got == files::Read::missing) return "";
        // Without what it says the locks would stay for good.
        if (got == files::Read::unreadable) return "cannot read " + note.u8string();
        std::error_code ec;
        const json left = json::parse(text, nullptr, false);
        const fs::file_time_type started = fs::last_write_time(note, ec);
        const bool known = !ec && left.is_object() && left.contains("step") && left["step"].is_string() && left.contains("limit") &&
                           left["limit"].is_number_integer() && left.contains("locks") && left["locks"].is_array();
        if (known) {
            const std::chrono::seconds limit(left["limit"].get<int>());
#ifndef _WIN32
            // Here git outlives an ai-desktop that ends; on Windows its job ends with it.
            const auto age = fs::file_time_type::clock::now() - started;
            if (age >= age.zero() && age < limit) return "a git of the last time may still be at work in the archive";
#endif
            const auto of_that_git = [&](const fs::path& path) {
                std::error_code gone;
                const auto when = fs::last_write_time(path, gone);
                return !gone && when >= started - kSlack && when <= started + limit + kSlack;
            };
            for (const auto& lock : locks()) {
                const json& before = left["locks"];
                // As paths, not as text: on Windows the same one may be written with either slash.
                const bool was_there = std::any_of(before.begin(), before.end(), [&](const json& one) {
                    return one.is_string() && fs::u8path(one.get<std::string>()) == lock;
                });
                if (was_there || !of_that_git(lock)) continue;
                if (!fs::remove(lock, ec) && ec) return "cannot remove " + lock.u8string() + ": " + ec.message();
            }
            // save() starts no rebase while there is one.
            if (left["step"] == "rebase" && (of_that_git(path_of("rebase-merge")) || of_that_git(path_of("rebase-apply")))) {
                if (const auto abort = look({"rebase", "--abort"}); !abort.ok()) return said("git rebase --abort failed", abort);
            }
        }
        fs::remove(note, ec);
        return ec ? "cannot remove " + note.u8string() + ": " + ec.message() : "";
    }

    // Somebody is in the middle of one in this checkout.
    bool under_way() const {
        std::error_code ec;
        for (const char* name : {"rebase-merge", "rebase-apply", "MERGE_HEAD"}) {
            const fs::path path = path_of(name);
            if (!path.empty() && fs::exists(path, ec)) return true;
        }
        return false;
    }

    static std::string said(const std::string& what, const git_run::Git& git) {
        std::string why = git_run::reason(git.error);
        if (why.empty()) why = git_run::reason(git.out);
        return what + ": " + (why.empty() ? git_run::first_line(git.error) : why);
    }

private:
    static constexpr int kNotStarted = -3;

    // Where git has its files; they may lie elsewhere (a worktree). Empty when git does not say.
    void find_paths() {
        std::vector<std::string> names{kNote, "rebase-merge", "rebase-apply", "MERGE_HEAD", "refs/remotes",
                                       "index.lock", "HEAD.lock", "packed-refs.lock"};
        const std::size_t first_lock = 5;
        if (const auto head = look({"symbolic-ref", "--quiet", "HEAD"}); head.ok()) names.push_back(git_run::trimmed(head.out) + ".lock");
        std::vector<std::string> args{"rev-parse"};
        for (const auto& name : names) args.insert(args.end(), {"--git-path", name});
        const auto said = look(std::move(args));
        const auto lines = lines_of(said.out);
        if (!said.ok() || lines.size() != names.size()) return;
        for (std::size_t i = 0; i < names.size(); ++i) {
            const fs::path path = folder_ / fs::u8path(lines[i]);
            paths_[names[i]] = path;
            if (i >= first_lock) known_locks_.push_back(path);
        }
    }
    fs::path path_of(const std::string& name) const {
        const auto it = paths_.find(name);
        return it == paths_.end() ? fs::path() : it->second;
    }

    // The locks that are there now, of the files a change here writes: the index, the branch and what is known of the
    // other side.
    std::vector<fs::path> locks() const {
        std::vector<fs::path> found;
        std::error_code ec;
        for (const auto& lock : known_locks_) {
            if (fs::exists(lock, ec)) found.push_back(lock);
        }
        const fs::path remotes = path_of("refs/remotes");
        if (remotes.empty() || !fs::is_directory(remotes, ec)) return found;
        for (fs::recursive_directory_iterator it(remotes, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->path().extension() == ".lock") found.push_back(it->path());
        }
        return found;
    }

    const fs::path program_;
    const fs::path folder_;
    const Limits limits_;
    std::map<std::string, fs::path> paths_;
    std::vector<fs::path> known_locks_;
};

}  // namespace

json to_json(const Settings& s) { return {{"on", s.on}, {"folder", s.folder}, {"name", s.name}, {"texts", s.texts}}; }

Settings read(const json& stored) {
    Settings settings;
    if (!stored.is_object() || !change(stored, settings).ok()) return {};
    return settings;
}

Status change(const json& body, Settings& settings) {
    Settings next = settings;
    for (const auto& item : body.items()) {
        const json& value = item.value();
        if (item.key() == "on" || item.key() == "texts") {
            if (!value.is_boolean()) return {400, "'" + item.key() + "' must be true or false"};
            (item.key() == "on" ? next.on : next.texts) = value.get<bool>();
        } else if (item.key() == "folder" || item.key() == "name") {
            if (!value.is_string()) return {400, "'" + item.key() + "' must be a string"};
            (item.key() == "folder" ? next.folder : next.name) = value.get<std::string>();
        } else {
            return {400, "unknown field '" + item.key() + "'"};
        }
    }
    if (!next.folder.empty() && (next.folder.size() > 1000 || !fs::u8path(next.folder).is_absolute())) {
        return {400, "'folder' must be an absolute path"};
    }
    if (!next.name.empty() && !hub::valid_id(next.name)) {
        return {400, "'name' takes a-z, 0-9 and single '-' in between, at most 40 characters"};
    }
    // Another computer may check the repository out on Windows, which has no folder of these names.
    if (is_device(next.name)) return {400, "'" + next.name + "' cannot be the name: Windows keeps it for a device"};
    if (next.on && (next.folder.empty() || next.name.empty())) return {400, "the folder and the name of this computer are needed"};
    settings = std::move(next);
    return {};
}

std::string check(const Settings& settings) {
    const fs::path folder = fs::u8path(settings.folder);
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return "there is no folder " + settings.folder;
    std::string text;
    const json marker = files::read(folder / kMarker, text) == files::Read::ok ? json::parse(text, nullptr, false) : json();
    if (!marker.is_object() || marker.value("ai_vault", json()) != 1) {
        return std::string("the folder has no ") + kMarker + " with {\"ai_vault\": 1}: it is not marked as the archive of the hub";
    }
    const auto git = git_run::git(git_run::git_program(), folder, {"rev-parse", "--show-prefix"}, Limits{}.local);
    if (!git.ok()) return "the folder is no git checkout: " + git_run::first_line(git.error);
    if (!git_run::trimmed(git.out).empty()) return "the folder is not the root of its git checkout";
    return "";
}

std::string write(const Settings& settings, const json& state, const fs::path& log_dir) {
    const fs::path mine = fs::u8path(settings.folder) / "hosts" / settings.name;
    std::error_code ec;
    fs::create_directories(mine / "log", ec);
    if (ec) return "cannot create " + (mine / "log").u8string() + ": " + ec.message();
    if (const auto why = put(mine / "config.json", dumped(state, 2) + "\n"); !why.empty()) return why;
    if (!fs::is_directory(log_dir, ec)) return "";
    for (fs::directory_iterator it(log_dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().u8string();
        if (!is_month(name)) continue;
        if (const auto why = add_lines(it->path(), mine / "log" / name, settings.texts); !why.empty()) return why;
    }
    return ec ? "the hub's log cannot be listed: " + ec.message() : "";
}

std::string save(const Settings& settings, const json& state, const fs::path& log_dir, const Limits& limits) {
    if (const auto why = check(settings); !why.empty()) return why;
    const Checkout checkout(fs::u8path(settings.folder), limits);
    const auto said = Checkout::said;
    if (const auto why = checkout.recover(); !why.empty()) return why;
    // Nothing is committed into it, nor ended for them.
    if (checkout.under_way()) return "a rebase or a merge is under way in the archive";
    if (const auto why = write(settings, state, log_dir); !why.empty()) return why;

    const std::string mine = "hosts/" + settings.name;
    if (const auto add = checkout.change({"add", "--", mine}); !add.ok()) return said("git add failed", add);
    const auto changed = checkout.look({"diff", "--cached", "--quiet", "--", mine});
    if (changed.code == 1) {
        // Only these files, also when something else is staged.
        const auto commit = checkout.change({"commit", "--quiet", "-m", "state(" + settings.name + "): the hub and its log", "--", mine});
        if (!commit.ok()) return said("git commit failed", commit);
    } else if (!changed.ok()) {
        return said("git diff failed", changed);
    }

    const auto ahead = checkout.look({"rev-list", "--count", "@{upstream}..HEAD"});
    if (!ahead.ok()) return said("committed, not pushed: the branch has no upstream", ahead);
    if (git_run::trimmed(ahead.out) == "0") return "";
    if (const auto fetch = checkout.change({"fetch", "--quiet"}, true); !fetch.ok()) return said("committed, not pushed: git fetch failed", fetch);
    const auto behind = checkout.look({"rev-list", "--count", "HEAD..@{upstream}"});
    if (!behind.ok() || git_run::trimmed(behind.out) != "0") {
        // Another computer was faster; each has a folder of its own, so the two never meet in a file.
        if (const auto rebase = checkout.change({"rebase", "--quiet", "@{upstream}"}); !rebase.ok()) {
            // One that was ended by force is for recover(): it may hold locks.
            if (rebase.code >= 0) checkout.look({"rebase", "--abort"});
            return said("committed, not pushed: git rebase failed", rebase);
        }
    }
    if (const auto push = checkout.change({"push", "--quiet"}, true); !push.ok()) return said("committed, not pushed: git push failed", push);
    return "";
}

Keeper::Keeper(Work work, std::function<std::string()> now, std::function<void()> told, std::chrono::milliseconds every)
    : work_(std::move(work)), now_(std::move(now)), told_(std::move(told)), every_(every) {}

void Keeper::start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_) return;
    started_ = asked_ = true;
    std::thread([this] { run(); }).detach();
}

void Keeper::ask() {
    std::lock_guard<std::mutex> lock(mutex_);
    asked_ = true;
    wake_.notify_all();
}

void Keeper::stop(std::chrono::milliseconds most) {
    std::unique_lock<std::mutex> lock(mutex_);
    stopping_ = true;
    wake_.notify_all();
    rest_.wait_for(lock, most, [this] { return !busy_; });
}

json Keeper::state() {
    std::lock_guard<std::mutex> lock(mutex_);
    return {{"busy", busy_}, {"saved", saved_}, {"error", error_}};
}

void Keeper::run() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
        wake_.wait_for(lock, every_, [this] { return asked_ || stopping_; });
        if (stopping_) return;
        asked_ = false;
        busy_ = true;
        lock.unlock();
        bool did = false;
        // Whatever goes wrong here is a reason on the page, never the end of the server.
        std::string error;
        try {
            error = work_(did);
        } catch (const std::exception& e) {
            did = true;
            error = "the archive failed: " + git_run::first_line(e.what());
        }
        lock.lock();
        busy_ = false;
        error_ = error;
        if (did && error.empty()) saved_ = now_();
        rest_.notify_all();
        if (!did || stopping_) continue;
        lock.unlock();
        told_();
        lock.lock();
    }
}

}  // namespace ai_desktop::hub_archive

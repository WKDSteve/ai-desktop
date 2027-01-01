// The durable copy of the hub: its files, the commit and the push, and the thread that does it now and then.

#include "hub_archive.hpp"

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

constexpr std::chrono::seconds kLocal{60};
constexpr std::chrono::seconds kNetwork{120};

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

bool is_month(const std::string& name) {
    if (name.size() != 13 || name.substr(7) != ".jsonl" || name[4] != '-') return false;
    return (name.substr(0, 4) + name.substr(5, 2)).find_first_not_of("0123456789") == std::string::npos;
}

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
    const auto git = git_run::git(git_run::git_program(), folder, {"rev-parse", "--show-prefix"}, kLocal);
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

std::string save(const Settings& settings, const json& state, const fs::path& log_dir) {
    if (const auto why = check(settings); !why.empty()) return why;
    const fs::path program = git_run::git_program();
    const fs::path folder = fs::u8path(settings.folder);
    const auto git = [&](std::vector<std::string> args, std::chrono::seconds limit = kLocal) {
        return git_run::git(program, folder, std::move(args), limit);
    };
    const auto said = [](const std::string& what, const git_run::Git& git) {
        return what + ": " + git_run::first_line(git.error.empty() ? git.out : git.error);
    };
    // Somebody is in the middle of one in this checkout: nothing is committed into it, nor ended for them.
    for (const char* under_way : {"rebase-merge", "rebase-apply", "MERGE_HEAD"}) {
        const auto path = git({"rev-parse", "--git-path", under_way});
        std::error_code ec;
        if (path.ok() && fs::exists(folder / fs::u8path(git_run::trimmed(path.out)), ec)) {
            return "a rebase or a merge is under way in the archive";
        }
    }
    if (const auto why = write(settings, state, log_dir); !why.empty()) return why;

    const std::string mine = "hosts/" + settings.name;
    if (const auto add = git({"add", "--", mine}); !add.ok()) return said("git add failed", add);
    const auto changed = git({"diff", "--cached", "--quiet", "--", mine});
    if (changed.code == 1) {
        // Only these files, also when something else is staged.
        const auto commit = git({"commit", "--quiet", "-m", "state(" + settings.name + "): the hub and its log", "--", mine});
        if (!commit.ok()) return said("git commit failed", commit);
    } else if (!changed.ok()) {
        return said("git diff failed", changed);
    }

    const auto ahead = git({"rev-list", "--count", "@{upstream}..HEAD"});
    if (!ahead.ok()) return said("committed, not pushed: the branch has no upstream", ahead);
    if (git_run::trimmed(ahead.out) == "0") return "";
    if (const auto fetch = git({"fetch", "--quiet"}, kNetwork); !fetch.ok()) return said("committed, not pushed: git fetch failed", fetch);
    const auto behind = git({"rev-list", "--count", "HEAD..@{upstream}"});
    if (!behind.ok() || git_run::trimmed(behind.out) != "0") {
        // Another computer was faster; each has a folder of its own, so the two never meet in a file.
        if (const auto rebase = git({"rebase", "--quiet", "@{upstream}"}); !rebase.ok()) {
            git({"rebase", "--abort"});
            return said("committed, not pushed: git rebase failed", rebase);
        }
    }
    if (const auto push = git({"push", "--quiet"}, kNetwork); !push.ok()) return said("committed, not pushed: git push failed", push);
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
        const std::string error = work_(did);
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

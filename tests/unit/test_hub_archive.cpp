// The archive of the hub: what is in the copy and what never is, that it only grows, and that only its own files are
// committed and pushed.

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

#include "git_run.hpp"
#include "hub_archive.hpp"
#include "minitest.hpp"

namespace fs = std::filesystem;
namespace archive = ai_desktop::hub_archive;
using json = nlohmann::json;
using ai_desktop::git_run::git;
using ai_desktop::git_run::git_program;
using ai_desktop::git_run::trimmed;

namespace {

void put(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

std::string get(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

const std::string kLine1 = R"({"from":"a","kind":"note","seq":1,"text":"hello","to":"b","ts":"2026-12-31T10:00:00Z"})";
const std::string kBare1 = R"({"from":"a","kind":"note","seq":1,"to":"b","ts":"2026-12-31T10:00:00Z"})";
const std::string kLine2 = R"({"from":"b","kind":"note","seq":2,"text":"again","to":"a","ts":"2026-12-31T10:01:00Z"})";
const std::string kBare2 = R"({"from":"b","kind":"note","seq":2,"to":"a","ts":"2026-12-31T10:01:00Z"})";

// A repository on "another server", a checkout of it that is marked, and a log.
struct Vault {
    fs::path dir = minitest::make_temp_dir("hub-archive");
    fs::path origin = dir / "origin.git";
    fs::path checkout = dir / "vault";
    fs::path log_dir = dir / "hub-log";
    fs::path month = log_dir / "2026-12.jsonl";
    archive::Settings settings;

    Vault() {
        run(dir, {"init", "--quiet", "--bare", "--initial-branch=main", origin.u8string()});
        clone(checkout);
        put(checkout / archive::kMarker, "{\"ai_vault\": 1}\n");
        run(checkout, {"add", "."});
        run(checkout, {"commit", "--quiet", "-m", "start"});
        run(checkout, {"push", "--quiet", "-u", "origin", "HEAD:main"});
        settings.on = true;
        settings.folder = checkout.u8string();
        settings.name = "pc-one";
        put(month, kLine1 + "\n");
    }
    ~Vault() { minitest::remove_tree(dir); }

    std::string run(const fs::path& where, std::vector<std::string> args) {
        const auto done = git(git_program(), where, std::move(args), std::chrono::seconds(60));
        CHECK_EQ(done.error + (done.ok() ? "" : " failed"), std::string());
        return trimmed(done.out);
    }
    void clone(const fs::path& to) {
        run(dir, {"clone", "--quiet", origin.u8string(), to.u8string()});
        run(to, {"checkout", "--quiet", "-B", "main"});
        for (const char* setting : {"user.name=Test", "user.email=test@example.com", "commit.gpgsign=false", "core.hooksPath=none"}) {
            const std::string text = setting;
            const auto at = text.find('=');
            run(to, {"config", text.substr(0, at), text.substr(at + 1)});
        }
    }
    std::string save(const json& state = {{"term", 1}}) { return archive::save(settings, state, log_dir); }
    std::string pushed(const std::string& file) { return run(origin, {"show", "main:" + file}); }
    std::string log() { return get(checkout / "hosts" / settings.name / "log" / "2026-12.jsonl"); }
};

}  // namespace

TEST(hub_archive_pushes_the_state_and_the_log_without_texts) {
    Vault v;
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(json::parse(v.pushed("hosts/pc-one/config.json")), json({{"term", 1}}));
    CHECK_EQ(v.pushed("hosts/pc-one/log/2026-12.jsonl"), kBare1);
    // Nothing new: no commit.
    const std::string head = v.run(v.checkout, {"rev-parse", "HEAD"});
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(v.run(v.checkout, {"rev-parse", "HEAD"}), head);
}

TEST(hub_archive_log_only_grows) {
    Vault v;
    CHECK_EQ(v.save(), std::string());
    // Texts from now on; what is there stays as it is and does not come twice. A line without its end is not there yet.
    v.settings.texts = true;
    put(v.month, kLine1 + "\n" + kLine2 + "\n" + "{\"half");
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(v.log(), kBare1 + "\n" + kLine2 + "\n");
    // The computer was set up anew: its log starts from nothing, the copy keeps what it has.
    put(v.month, kLine1 + "\n");
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(v.log(), kBare1 + "\n" + kLine2 + "\n");
    // The same line twice in the log is twice in the copy.
    v.settings.texts = false;
    put(v.month, kLine1 + "\n" + kLine2 + "\n" + kLine2 + "\n");
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(v.log(), kBare1 + "\n" + kLine2 + "\n" + kBare2 + "\n");
}

TEST(hub_archive_takes_only_a_marked_checkout) {
    Vault v;
    const auto refused = [&](const fs::path& folder, const std::string& why) {
        auto s = v.settings;
        s.folder = folder.u8string();
        const std::string said = archive::save(s, {{"term", 1}}, v.log_dir);
        CHECK(said.find(why) != std::string::npos);
        CHECK(!fs::exists(folder / "hosts"));
    };
    refused(v.dir / "nowhere", "there is no folder");
    fs::create_directories(v.dir / "plain");
    refused(v.dir / "plain", "is not marked");
    put(v.dir / "plain" / archive::kMarker, "{\"ai_vault\": 1}");
    refused(v.dir / "plain", "is no git checkout");
    put(v.checkout / "inner" / archive::kMarker, "{\"ai_vault\": 1}");
    refused(v.checkout / "inner", "not the root");
}

TEST(hub_archive_commits_only_its_own_files) {
    Vault v;
    put(v.checkout / "draft.md", "mine\n");
    v.run(v.checkout, {"add", "draft.md"});
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(v.run(v.checkout, {"diff", "--cached", "--name-only"}), std::string("draft.md"));
    CHECK(v.run(v.origin, {"ls-tree", "-r", "--name-only", "main"}).find("draft") == std::string::npos);
}

TEST(hub_archive_of_two_computers_meets_in_one_repository) {
    Vault v;
    const fs::path other = v.dir / "other";
    v.clone(other);
    auto two = v.settings;
    two.folder = other.u8string();
    two.name = "pc-two";
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(archive::save(two, {{"term", 2}}, v.log_dir), std::string());
    CHECK_EQ(json::parse(v.pushed("hosts/pc-one/config.json")), json({{"term", 1}}));
    CHECK_EQ(json::parse(v.pushed("hosts/pc-two/config.json")), json({{"term", 2}}));
}

TEST(hub_archive_pushes_later_what_could_not_go_at_once) {
    Vault v;
    fs::rename(v.origin, v.dir / "away.git");
    CHECK(v.save().find("committed, not pushed") == 0);
    fs::rename(v.dir / "away.git", v.origin);
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(json::parse(v.pushed("hosts/pc-one/config.json")), json({{"term", 1}}));
}

TEST(hub_archive_leaves_a_rebase_of_the_person_alone) {
    Vault v;
    fs::create_directories(v.checkout / ".git" / "rebase-merge");
    CHECK(v.save().find("under way") != std::string::npos);
    CHECK(fs::exists(v.checkout / ".git" / "rebase-merge"));
    CHECK(!fs::exists(v.checkout / "hosts"));
}

TEST(hub_archive_settings_are_checked) {
    archive::Settings s;
    const std::string folder = fs::temp_directory_path().u8string();
    CHECK_EQ(archive::change({{"on", true}}, s).http, 400);
    CHECK_EQ(archive::change({{"folder", "vault"}}, s).http, 400);
    for (const char* name : {"../up", "PC", "a--b", "..", "con", "nul", "aux", "prn", "com1", "lpt9"}) CHECK_EQ(archive::change({{"name", name}}, s).http, 400);
    for (const char* name : {"console", "com", "com10", "lpt-1"}) {
        archive::Settings other;
        CHECK(archive::change({{"name", name}}, other).ok());
    }
    CHECK_EQ(archive::change({{"more", 1}}, s).http, 400);
    CHECK_EQ(archive::change({{"on", "yes"}}, s).http, 400);
    CHECK_EQ(archive::to_json(s), archive::to_json({}));
    CHECK(archive::change({{"on", true}, {"folder", folder}, {"name", "pc-one"}}, s).ok());
    CHECK_EQ(archive::to_json(archive::read(archive::to_json(s))), archive::to_json(s));
    CHECK(!archive::read({{"on", true}, {"folder", "vault"}, {"name", "pc"}}).on);
}

TEST(hub_archive_keeper_works_when_asked_and_says_how_it_went) {
    std::atomic<int> turns{0};
    std::atomic<int> told{0};
    // Never destroyed: its thread ends with the process.
    auto* keeper = new archive::Keeper(
        [&](bool& did) -> std::string {
            did = true;
            return ++turns == 1 ? "no network" : "";
        },
        [] { return std::string("2026-12-31T18:00:00Z"); }, [&] { ++told; }, std::chrono::hours(1));
    const auto until = [&](int n) {
        for (int i = 0; i < 1000 && told < n; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK_EQ(told.load(), n);
    };
    keeper->start();
    until(1);
    CHECK_EQ(keeper->state(), json({{"busy", false}, {"saved", ""}, {"error", "no network"}}));
    keeper->ask();
    until(2);
    CHECK_EQ(keeper->state(), json({{"busy", false}, {"saved", "2026-12-31T18:00:00Z"}, {"error", ""}}));
    keeper->stop(std::chrono::seconds(5));
}

TEST(hub_archive_keeper_survives_work_that_throws) {
    std::atomic<int> told{0};
    auto* keeper = new archive::Keeper([](bool&) -> std::string { throw std::runtime_error("no such luck"); },
                                       [] { return std::string("now"); }, [&] { ++told; }, std::chrono::hours(1));
    keeper->start();
    for (int i = 0; i < 1000 && told < 1; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK_EQ(keeper->state(), json({{"busy", false}, {"saved", ""}, {"error", "the archive failed: no such luck"}}));
    keeper->stop(std::chrono::seconds(5));
}

// A filter that does not end holds git in the middle of `add` or `commit`, with the lock of the index.
TEST(hub_archive_goes_on_after_a_git_that_was_ended_by_force) {
    Vault v;
    const fs::path lock = v.checkout / ".git" / "index.lock";
    put(v.checkout / ".git" / "info" / "attributes", "hosts/** filter=slow\n");
    v.run(v.checkout, {"config", "filter.slow.clean", "sleep 60"});
    const archive::Limits short_ones{std::chrono::seconds(4), std::chrono::seconds(60)};
    const std::string said = archive::save(v.settings, {{"term", 1}}, v.log_dir, short_ones);
    CHECK(said.find("git add failed: it did not end within 4 s") == 0);
    CHECK(fs::exists(lock));
    v.run(v.checkout, {"config", "filter.slow.clean", "cat"});
    CHECK_EQ(archive::save(v.settings, {{"term", 1}}, v.log_dir, short_ones), std::string());
    CHECK(!fs::exists(lock));
    CHECK(!fs::exists(v.checkout / ".git" / archive::kNote));
    CHECK_EQ(json::parse(v.pushed("hosts/pc-one/config.json")), json({{"term", 1}}));
}

TEST(hub_archive_leaves_the_lock_of_somebody_else_alone) {
    Vault v;
    const fs::path lock = v.checkout / ".git" / "index.lock";
    const fs::path note = v.checkout / ".git" / archive::kNote;
    // One that is there when git starts.
    put(lock, "theirs");
    for (int turn = 0; turn < 2; ++turn) CHECK(v.save().find("index.lock") != std::string::npos);
    CHECK_EQ(get(lock), std::string("theirs"));
    // A git was ended by force an hour ago, and each of these locks is not from it: there before, and come later.
    const auto hour_ago = fs::file_time_type::clock::now() - std::chrono::hours(1);
    const auto note_of = [&](const json& locks) {
        put(note, json({{"step", "add"}, {"limit", 60}, {"locks", locks}}).dump());
        fs::last_write_time(note, hour_ago);
    };
    note_of(json::array());
    CHECK(v.save().find("index.lock") != std::string::npos);
    CHECK_EQ(get(lock), std::string("theirs"));
    note_of({lock.u8string()});
    fs::last_write_time(lock, hour_ago + std::chrono::seconds(1));
    CHECK(v.save().find("index.lock") != std::string::npos);
    CHECK_EQ(get(lock), std::string("theirs"));
    // A note that cannot be read stays, and so does what it is about.
    fs::remove(note);
    fs::create_directories(note);
    CHECK(v.save().find("cannot read") == 0);
    CHECK(fs::exists(note));
    fs::remove(note);
    // The same, but from that git.
    note_of(json::array());
    fs::last_write_time(lock, hour_ago + std::chrono::seconds(1));
    CHECK_EQ(v.save(), std::string());
    CHECK(!fs::exists(lock));
}

TEST(hub_archive_ends_its_own_rebase_that_was_ended_by_force) {
    Vault v;
    const fs::path other = v.dir / "other";
    v.clone(other);
    auto two = v.settings;
    two.folder = other.u8string();
    two.name = "pc-two";
    CHECK_EQ(archive::save(two, {{"term", 2}}, v.log_dir), std::string());
    // Stopped in the middle, as one that was ended by force leaves it.
    const auto half = git(git_program(), v.checkout, {"-c", "core.editor=true", "rebase", "--quiet", "-i", "--exec", "false", "--root"}, std::chrono::seconds(30));
    CHECK(!half.ok());
    const fs::path middle = v.checkout / ".git" / "rebase-merge";
    CHECK(fs::exists(middle));
    CHECK(v.save().find("under way") != std::string::npos);
    const fs::path note = v.checkout / ".git" / archive::kNote;
    put(note, json({{"step", "rebase"}, {"limit", 60}, {"locks", json::array()}}).dump());
    const auto then = fs::last_write_time(middle) - std::chrono::seconds(1);
#ifndef _WIN32
    // Within the limit that git may still be at work: nothing is touched.
    CHECK(v.save().find("may still be at work") != std::string::npos);
    CHECK(fs::exists(middle));
    fs::last_write_time(note, then - std::chrono::minutes(2));
    fs::last_write_time(middle, then - std::chrono::minutes(2));
#else
    // No limit to wait for here, and the C++ library cannot set the time of a folder.
    fs::last_write_time(note, then);
#endif
    CHECK_EQ(v.save(), std::string());
    CHECK(!fs::exists(middle));
    CHECK_EQ(json::parse(v.pushed("hosts/pc-one/config.json")), json({{"term", 1}}));
    CHECK_EQ(json::parse(v.pushed("hosts/pc-two/config.json")), json({{"term", 2}}));
}

// core.autocrlf=true is what Git for Windows sets: its warning about line ends stood where the reason belongs.
TEST(hub_archive_says_why_git_failed_and_not_what_it_warned_of) {
    Vault v;
    v.run(v.checkout, {"config", "core.autocrlf", "true"});
    v.run(v.checkout, {"config", "core.safecrlf", "true"});
    const fs::path hooks = v.dir / "hooks";
    put(hooks / "pre-commit", "#!/bin/sh\necho 'warning: a word before' >&2\necho 'no room left' >&2\nexit 1\n");
    fs::permissions(hooks / "pre-commit", fs::perms::owner_all);
    v.run(v.checkout, {"config", "core.hooksPath", hooks.u8string()});
    CHECK_EQ(v.save(), std::string("git commit failed: no room left"));
    v.run(v.checkout, {"config", "core.hooksPath", "none"});
    CHECK_EQ(v.save(), std::string());
    CHECK_EQ(v.pushed("hosts/pc-one/log/2026-12.jsonl"), kBare1);
}

// A program that answers would be asked for a login by git: through both variables and the setting.
TEST(git_asks_no_askpass_program) {
    const fs::path dir = minitest::make_temp_dir("askpass");
    const fs::path asked = dir / "asked";
    const fs::path program = dir / "askpass.sh";
    put(program, "#!/bin/sh\necho asked > '" + asked.generic_u8string() + "'\necho me\n");
    fs::permissions(program, fs::perms::owner_all);
    const fs::path input = dir / "input";
    put(input, "protocol=https\nhost=example.invalid\n\n");
    const std::string fill = "alias.ask=!git credential fill < '" + input.generic_u8string() + "'";
    const auto ask = [&] {
        return git(git_program(), dir, {"-c", "credential.helper=", "-c", fill, "ask"}, std::chrono::seconds(30));
    };
    const fs::path config = dir / "gitconfig";
    put(config, "[core]\n\taskPass = " + program.generic_u8string() + "\n");
    const std::pair<const char*, fs::path> ways[] = {
        {"GIT_ASKPASS", program}, {"SSH_ASKPASS", program}, {"GIT_CONFIG_GLOBAL", config}};
    for (const auto& [name, value] : ways) {
        const char* before = std::getenv(name);
        const std::string old = before ? before : "";
        minitest::set_env(name, value.generic_u8string());
        CHECK(!ask().ok());
        minitest::set_env(name, old);
        CHECK(!fs::exists(asked));
        fs::remove(asked);
    }
    minitest::remove_tree(dir);
}

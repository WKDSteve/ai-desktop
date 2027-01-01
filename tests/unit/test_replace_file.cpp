#include <chrono>
#include <filesystem>
#include <iterator>
#include <set>
#include <string>
#include <system_error>
#include <thread>

#include "config.hpp"
#include "minitest.hpp"
#include "replace_file.hpp"
#include "secrets.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;
namespace files = ai_desktop::files;
namespace config = ai_desktop::config;
namespace secrets = ai_desktop::secrets;

namespace {

struct Folder {
    fs::path dir;
    explicit Folder(const std::string& tag) : dir(minitest::make_temp_dir(tag)) {}
    ~Folder() { minitest::remove_tree(dir); }
    std::ptrdiff_t entries() const { return std::distance(fs::directory_iterator(dir), fs::directory_iterator()); }
};

// The stores on a folder of their own, the secrets in a file (never the Credential Manager).
struct Stores : Folder {
    explicit Stores(const std::string& tag) : Folder(tag) {
        minitest::set_env("AI_DESKTOP_CONFIG_DIR", dir.string());
        minitest::set_env("AI_DESKTOP_SECRET_BACKEND", "file");
        minitest::set_env("OPENAI_API_KEY", "");
        minitest::set_env("GEMINI_API_KEY", "");
        config::reload();
        secrets::reload();
    }
    ~Stores() {
        minitest::set_env("AI_DESKTOP_SECRET_BACKEND", "");
        config::reload();
        secrets::reload();
    }
};

#ifdef _WIN32
// Another program that has a file open for reading and lets nobody rename or delete it meanwhile.
struct Held {
    HANDLE handle;
    explicit Held(const fs::path& path, DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE)
        : handle(CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr)) {
        CHECK(handle != INVALID_HANDLE_VALUE);
    }
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;
    ~Held() { CloseHandle(handle); }
};
#endif

// A move while another program looks at the new file.
std::error_code refused_move(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
    const Held scanner(from);
    return files::move_over(from, to);
#else
    (void)from;
    (void)to;
    return std::make_error_code(std::errc::permission_denied);
#endif
}

}  // namespace

// Something else in its place stands in for a file that another program keeps closed for a moment.
TEST(append_waits_a_little_for_a_file_that_cannot_be_opened) {
    const fs::path dir = minitest::make_temp_dir("append");
    const fs::path file = dir / "log.jsonl";
    CHECK_EQ(files::append(file, "1\n"), std::string());
    CHECK_EQ(files::append(file, "2\n"), std::string());
    CHECK_EQ(minitest::read_file(file), std::string("1\n2\n"));
    fs::remove(file);
    fs::create_directories(file);
    std::thread frees([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        fs::remove(file);
    });
    CHECK_EQ(files::append(file, "3\n"), std::string());
    frees.join();
    CHECK_EQ(minitest::read_file(file), std::string("3\n"));
    fs::remove(file);
    fs::create_directories(file);
    CHECK(files::append(file, "4\n").find("cannot write") == 0);
    minitest::remove_tree(dir);
}

TEST(replace_writes_a_new_file_and_over_an_old_one_and_leaves_nothing_beside) {
    const Folder box("replace");
    const fs::path file = box.dir / "a.json";
    CHECK_EQ(files::replace(file, "one\n"), std::string());
    CHECK_EQ(minitest::read_file(file), std::string("one\n"));
    CHECK_EQ(files::replace(file, std::string("t\0wo\r\n", 6)), std::string());
    CHECK_EQ(minitest::read_file(file), std::string("t\0wo\r\n", 6));
    CHECK_EQ(box.entries(), 1);
}

TEST(a_refused_move_keeps_the_old_file_byte_for_byte_and_says_so) {
    const Folder box("replace-refused");
    const fs::path file = box.dir / "a.json";
    const std::string old("{\"keep\": \"\xC3\xA4\"}\r\n\0x", 18);
    minitest::write_file(file, old);
    int tries = 0;
    files::ReplaceOptions options;
    options.move = [&](const fs::path& from, const fs::path& to) {
        ++tries;
        const std::error_code ec = refused_move(from, to);
        CHECK(static_cast<bool>(ec));
        CHECK_EQ(minitest::read_file(to), old);  // at no moment without the old file
        return ec;
    };
    const std::string error = files::replace(file, "new", options);
    CHECK(error.find("a.json") != std::string::npos);
    CHECK(error.find("left as it was") != std::string::npos);
    CHECK(tries > 1);
    CHECK_EQ(minitest::read_file(file), old);
    CHECK_EQ(box.entries(), 1);  // and the new file is gone
}

TEST(a_move_refused_for_a_moment_is_tried_again) {
    const Folder box("replace-again");
    const fs::path file = box.dir / "a.json";
    minitest::write_file(file, "old");
    int tries = 0;
    files::ReplaceOptions options;
    options.move = [&](const fs::path& from, const fs::path& to) {
        return ++tries < 3 ? refused_move(from, to) : files::move_over(from, to);
    };
    CHECK_EQ(files::replace(file, "new", options), std::string());
    CHECK_EQ(tries, 3);
    CHECK_EQ(minitest::read_file(file), std::string("new"));
    CHECK_EQ(box.entries(), 1);
}

TEST(every_write_has_a_file_beside_of_its_own_with_its_rights_before_the_move) {
    const Folder box("replace-names");
    std::set<std::string> names;
    files::ReplaceOptions options;
    options.rights = files::Rights::owner_only;
    options.suffix = ".part";
    options.move = [&](const fs::path& from, const fs::path& to) {
        names.insert(from.filename().u8string());
        CHECK(from.parent_path() == to.parent_path());
        CHECK_EQ(from.extension().u8string(), std::string(".part"));
#ifndef _WIN32
        CHECK((fs::status(from).permissions() & fs::perms::all) == (fs::perms::owner_read | fs::perms::owner_write));
#endif
        return files::move_over(from, to);
    };
    for (int i = 0; i < 3; ++i) {
        CHECK_EQ(files::replace(box.dir / "a.json", "x", options), std::string());
    }
    CHECK_EQ(names.size(), static_cast<std::size_t>(3));
}

TEST(a_file_beside_that_a_crash_left_goes_with_a_later_write_and_no_other_file_does) {
    const Folder box("replace-sweep");
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(2);
    const char* const others[] = {"a.json.tmp", "a.json.corrupt-12", "a.json.1.tmp", "a.json.1.x.tmp", "b.json.1.2.tmp"};
    for (const char* name : others) {
        minitest::write_file(box.dir / name, "x");
        fs::last_write_time(box.dir / name, old);
    }
    minitest::write_file(box.dir / "a.json.1.2.tmp", "x");
    fs::last_write_time(box.dir / "a.json.1.2.tmp", old);
    minitest::write_file(box.dir / "a.json.1.3.tmp", "x");  // a moment old: somebody may be writing it
    CHECK_EQ(files::replace(box.dir / "a.json", "new"), std::string());
    CHECK(!fs::exists(box.dir / "a.json.1.2.tmp"));
    CHECK(fs::exists(box.dir / "a.json.1.3.tmp"));
    for (const char* name : others) {
        CHECK(fs::exists(box.dir / name));
    }
}

#ifdef _WIN32
TEST(a_program_that_holds_config_json_costs_neither_settings_nor_keys) {
    const Stores box("replace-stores");
    CHECK(config::update_settings({{"theme", "dark"}}).ok());
    CHECK(secrets::set("OPENAI_API_KEY", "sk-test-old").ok());
    const std::string settings = minitest::read_file(box.dir / "config.json");
    const std::string keys = minitest::read_file(box.dir / "secrets.json");
    {
        const Held a(box.dir / "config.json");
        const Held b(box.dir / "secrets.json");
        CHECK_EQ(config::update_settings({{"theme", "light"}}).http, 500);
        CHECK_EQ(secrets::set("GEMINI_API_KEY", "test-new").http, 500);
        CHECK_EQ(config::effective("theme"), std::string("dark"));
    }
    CHECK_EQ(minitest::read_file(box.dir / "config.json"), settings);
    CHECK_EQ(minitest::read_file(box.dir / "secrets.json"), keys);
    CHECK_EQ(box.entries(), 2);
}

// Until 2026-12 the file beside was always "<name>.tmp". A program that held it made both renames fail, and the old
// file had been deleted between them.
TEST(a_program_that_holds_the_file_beside_costs_neither_settings_nor_keys) {
    const Stores box("replace-beside");
    CHECK(config::update_settings({{"theme", "dark"}}).ok());
    CHECK(secrets::set("OPENAI_API_KEY", "sk-test-old").ok());
    for (const char* name : {"config.json.tmp", "secrets.json.tmp"}) {
        minitest::write_file(box.dir / name, "");
    }
    {
        const Held a(box.dir / "config.json.tmp");
        const Held b(box.dir / "secrets.json.tmp");
        config::update_settings({{"theme", "light"}});
        secrets::set("GEMINI_API_KEY", "test-new");
    }
    CHECK(fs::exists(box.dir / "config.json"));
    CHECK(fs::exists(box.dir / "secrets.json"));
    secrets::reload();
    CHECK_EQ(secrets::get("OPENAI_API_KEY"), std::string("sk-test-old"));
}
#endif

TEST(read_tells_a_missing_file_from_one_with_bytes) {
    const Folder box("read");
    std::string text = "before";
    CHECK(files::read(box.dir / "none", text) == files::Read::missing);
    CHECK_EQ(text, std::string());
    minitest::write_file(box.dir / "empty", "");
    CHECK(files::read(box.dir / "empty", text) == files::Read::ok);
    CHECK_EQ(text, std::string());
    const std::string big = std::string(4096, 'a') + std::string("\r\n\0z", 4);
    minitest::write_file(box.dir / "big", big);
    CHECK(files::read(box.dir / "big", text) == files::Read::ok);
    CHECK(text == big);
}

TEST(set_aside_never_replaces_an_earlier_copy) {
    const Folder box("aside");
    std::set<std::string> kept;
    for (const char* text : {"first", "second", "third"}) {
        minitest::write_file(box.dir / "a.json", text);
        fs::path aside;
        CHECK_EQ(files::set_aside(box.dir / "a.json", aside), std::string());
        CHECK(!fs::exists(box.dir / "a.json"));
        CHECK_EQ(minitest::read_file(aside), std::string(text));
        kept.insert(aside.filename().u8string());
    }
    CHECK_EQ(kept.size(), static_cast<std::size_t>(3));
    CHECK_EQ(box.entries(), 3);
}

TEST(settings_of_the_wrong_kind_are_moved_aside_not_replaced) {
    const Stores box("read-kind");
    minitest::write_file(box.dir / "config.json", R"({"version":1,"settings":["theme"]})");
    config::reload();
    CHECK(config::update_settings({{"theme", "dark"}}).ok());
    CHECK_EQ(box.entries(), 2);
}

#ifdef _WIN32
// A file that is there and cannot be read is not an empty one: nothing is written over it, and it counts again as soon
// as it can be read, without a restart.
TEST(a_file_nobody_else_may_read_is_neither_moved_nor_overwritten_and_comes_back) {
    const Stores box("read-locked");
    CHECK(config::update_settings({{"theme", "dark"}}).ok());
    CHECK(secrets::set("OPENAI_API_KEY", "sk-test-old").ok());
    const std::string settings = minitest::read_file(box.dir / "config.json");
    const std::string keys = minitest::read_file(box.dir / "secrets.json");
    config::reload();
    secrets::reload();
    {
        const Held a(box.dir / "config.json", 0);
        const Held b(box.dir / "secrets.json", 0);
        CHECK_EQ(config::effective("theme"), std::string("system"));
        CHECK_EQ(secrets::get("OPENAI_API_KEY"), std::string());
    }
    // The file is free again, and the first thing that happens is a write.
    CHECK(config::update_settings({{"language", "en"}}).ok());
    CHECK(secrets::set("GEMINI_API_KEY", "test-new").ok());
    CHECK_EQ(config::effective("theme"), std::string("dark"));
    CHECK_EQ(secrets::get("OPENAI_API_KEY"), std::string("sk-test-old"));
    CHECK_EQ(box.entries(), 2);

    config::reload();
    secrets::reload();
    const std::string settings_now = minitest::read_file(box.dir / "config.json");
    const std::string keys_now = minitest::read_file(box.dir / "secrets.json");
    CHECK(settings_now != settings);
    CHECK(keys_now != keys);
    {
        const Held a(box.dir / "config.json", 0);
        const Held b(box.dir / "secrets.json", 0);
        const auto saved = config::update_settings({{"theme", "light"}});
        CHECK_EQ(saved.http, 500);
        CHECK(saved.message.find("nothing was saved") != std::string::npos);
        CHECK_EQ(secrets::set("GEMINI_API_KEY", "test-other").http, 500);
        CHECK_EQ(secrets::remove("OPENAI_API_KEY").http, 500);
    }
    CHECK_EQ(minitest::read_file(box.dir / "config.json"), settings_now);
    CHECK_EQ(minitest::read_file(box.dir / "secrets.json"), keys_now);
    CHECK_EQ(box.entries(), 2);
}

// Not valid, and held so that it cannot be moved aside either: it stays, and a save does not take its place.
TEST(a_broken_file_that_cannot_be_moved_aside_is_not_overwritten) {
    const Stores box("read-broken");
    minitest::write_file(box.dir / "config.json", "{ broken settings");
    minitest::write_file(box.dir / "secrets.json", "{ broken keys");
    config::reload();
    {
        const Held a(box.dir / "config.json");
        const Held b(box.dir / "secrets.json");
        CHECK_EQ(config::update_settings({{"theme", "light"}}).http, 500);
        CHECK_EQ(secrets::set("GEMINI_API_KEY", "test-new").http, 500);
    }
    CHECK_EQ(minitest::read_file(box.dir / "config.json"), std::string("{ broken settings"));
    CHECK_EQ(minitest::read_file(box.dir / "secrets.json"), std::string("{ broken keys"));
    CHECK_EQ(box.entries(), 2);

    // Free again: the next save first moves the broken file aside, though it was already loaded once.
    CHECK(config::update_settings({{"theme", "light"}}).ok());
    CHECK(secrets::set("GEMINI_API_KEY", "test-new").ok());
    CHECK_EQ(box.entries(), 4);
}
#endif

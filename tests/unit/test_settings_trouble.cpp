// config::trouble(): when the settings in force are not the person's, and what ends it.
#include <filesystem>
#include <string>

#include "config.hpp"
#include "jobs.hpp"
#include "minitest.hpp"

namespace fs = std::filesystem;
namespace config = ai_desktop::config;
namespace jobs = ai_desktop::jobs;
using State = config::Trouble::State;

namespace {

struct Settings {
    fs::path dir;
    explicit Settings(const std::string& tag) : dir(minitest::make_temp_dir(tag)) {
        minitest::set_env("AI_DESKTOP_CONFIG_DIR", dir.u8string());
        minitest::set_env("AI_DESKTOP_PRIVATE_AREAS", "");
        config::reload();
    }
    ~Settings() {
        minitest::set_env("AI_DESKTOP_CONFIG_DIR", "");
        minitest::set_env("AI_DESKTOP_PRIVATE_AREAS", "");
        config::reload();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    fs::path file() const { return dir / "config.json"; }
    // A start of the program with this text as config.json.
    void start_with(const std::string& text) const {
        minitest::write_file(file(), text);
        config::reload();
    }
};

}  // namespace

TEST(a_new_installation_is_no_trouble_and_no_file_is_made_for_it) {
    const Settings box("trouble-fresh");
    CHECK(config::trouble().ok());
    CHECK(!jobs::is_private("any", false));
    CHECK(!fs::exists(box.file()));
    minitest::set_env("AI_DESKTOP_CONFIG_DIR", (box.dir / "not" / "there").u8string());
    config::reload();
    CHECK(config::trouble().ok());
}

TEST(settings_that_cannot_be_read_make_every_area_private_until_they_can) {
    const Settings box("trouble-unreadable");
    fs::create_directories(box.file());  // a folder in its place: there, and not readable on any system
    config::reload();
    CHECK(config::trouble().state == State::unreadable);
    CHECK(!config::trouble().detail.empty());
    CHECK(jobs::is_private("open-area", false));
    CHECK_EQ(config::update_settings({{"private_areas", ""}, {"confirm_reset", true}}).http, 500);
    CHECK(config::trouble().state == State::unreadable);

    fs::remove_all(box.file());
    minitest::write_file(box.file(), R"({"version":1,"settings":{"private_areas":"secret"}})");
    CHECK(config::trouble().ok());
    CHECK(jobs::is_private("secret", false));
    CHECK(!jobs::is_private("open-area", false));
}

TEST(settings_that_were_reset_stay_strict_over_a_restart_until_they_are_saved) {
    const Settings box("trouble-reset");
    box.start_with(R"({"version":1,"settings":{"private_areas":"secret")");
    const config::Trouble trouble = config::trouble();
    CHECK(trouble.state == State::reset);
    CHECK(fs::exists(box.dir / fs::u8path(trouble.detail)));
    CHECK(jobs::is_private("open-area", false));

    // Neither another setting, nor another module's save, nor a restart, nor a lost backup ends it.
    CHECK(config::update_settings({{"theme", "dark"}, {"jobs", "on"}}).ok());
    CHECK(config::mutate([](nlohmann::json& doc) {
              doc["custom_models"] = nlohmann::json::array();
              return config::Status{};
          }).ok());
    fs::remove(box.dir / fs::u8path(trouble.detail));
    config::reload();
    CHECK(config::trouble().state == State::reset);
    CHECK_EQ(config::trouble().detail, trouble.detail);
    CHECK_EQ(config::update_settings({{"private_areas", "not an area"}}).http, 400);
    CHECK_EQ(config::update_settings({{"confirm_reset", false}}).http, 400);
    CHECK(config::trouble().state == State::reset);

    CHECK(config::update_settings({{"private_areas", "secret"}}).ok());
    CHECK(config::trouble().ok());
    config::reload();
    CHECK(config::trouble().ok());
    CHECK(jobs::is_private("secret", false));
    CHECK(!jobs::is_private("open-area", false));
    CHECK_EQ(config::effective("theme"), std::string("dark"));
}

// What is left when the mark could not be written after the broken file was moved: a backup and no config.json.
TEST(a_backup_without_a_config_file_counts_as_a_reset) {
    const Settings box("trouble-no-mark");
    minitest::write_file(box.dir / "config.json.corrupt-1700000000", "{");
    minitest::write_file(box.dir / "config.json.corrupt-1700000001", "{");
    config::reload();
    CHECK(config::trouble().state == State::reset);
    CHECK_EQ(config::trouble().detail, std::string("config.json.corrupt-1700000001"));
    CHECK(jobs::is_private("open-area", false));
    // Without private areas of its own, and also when the environment locks them, the person confirms it.
    minitest::set_env("AI_DESKTOP_PRIVATE_AREAS", "locked");
    CHECK(config::update_settings({{"confirm_reset", true}}).ok());
    CHECK(config::trouble().ok());
    CHECK(!jobs::is_private("open-area", false));
}

TEST(an_old_backup_beside_valid_settings_is_no_trouble) {
    const Settings box("trouble-old-backup");
    minitest::write_file(box.dir / "config.json.corrupt-1700000000", "{");
    box.start_with(R"({"version":1,"settings":{}})");
    CHECK(config::trouble().ok());
}

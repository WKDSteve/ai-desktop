#include <filesystem>
#include <fstream>
#include <string>

#include "minitest.hpp"
#include "tray_text.hpp"

namespace fs = std::filesystem;
namespace tray_text = ai_desktop::tray_text;

namespace {
fs::path fresh_dir(const std::string& name) {
    const fs::path dir = fs::temp_directory_path() / ("ai-desktop-tray-text-" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
}  // namespace

TEST(tray_labels_are_german_for_a_german_ui_and_english_otherwise) {
    CHECK_EQ(tray_text::labels_for(0x07).open, std::string("Dashboard öffnen"));
    CHECK_EQ(tray_text::labels_for(0x07).quit, std::string("Beenden"));
    CHECK_EQ(tray_text::labels_for(0x09).open, std::string("Open dashboard"));
    CHECK_EQ(tray_text::labels_for(0).quit, std::string("Quit"));
}

TEST(tray_tooltip_names_the_address_and_fits_the_tray) {
    const std::string tip = tray_text::tooltip(tray_text::labels_for(0x09), 65535);
    CHECK_EQ(tip, std::string("ai-desktop is running · 127.0.0.1:65535"));
    CHECK(tip.size() < 128);
}

TEST(server_log_lies_in_the_config_folder) {
    CHECK(tray_text::log_path(fs::path("C:/cfg")) == fs::path("C:/cfg") / "server.log");
}

TEST(rotate_log_keeps_one_old_generation) {
    const fs::path dir = fresh_dir("rotate");
    const fs::path log = tray_text::log_path(dir);
    CHECK(tray_text::rotate_log(log));  // nothing to move
    std::ofstream(log) << "first";
    CHECK(tray_text::rotate_log(log));
    CHECK(!fs::exists(log));
    CHECK_EQ(read(dir / "server.log.old"), std::string("first"));
    std::ofstream(log) << "second";
    CHECK(tray_text::rotate_log(log));
    CHECK_EQ(read(dir / "server.log.old"), std::string("second"));
    fs::remove_all(dir);
}

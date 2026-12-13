// The texts of the tray icon and the log file of a server without a console.

#include "tray_text.hpp"

#include <system_error>

namespace ai_desktop::tray_text {

namespace fs = std::filesystem;

namespace {
constexpr unsigned kLangGerman = 0x07;
}  // namespace

Labels labels_for(unsigned primary_language) {
    if (primary_language == kLangGerman) {
        return {"Dashboard öffnen", "Log öffnen", "Beenden", "ai-desktop läuft"};
    }
    return {"Open dashboard", "Open log", "Quit", "ai-desktop is running"};
}

std::string tooltip(const Labels& labels, int port) {
    return labels.tooltip + " · 127.0.0.1:" + std::to_string(port);
}

fs::path log_path(const fs::path& config_dir) { return config_dir / "server.log"; }

bool rotate_log(const fs::path& log) {
    std::error_code ec;
    if (!fs::exists(log, ec)) return !ec;
    fs::path old = log;
    old += ".old";
    fs::remove(old, ec);
    ec.clear();
    fs::rename(log, old, ec);
    return !ec;
}

}  // namespace ai_desktop::tray_text

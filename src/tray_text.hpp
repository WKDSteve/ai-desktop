// The texts of the tray icon of ai-desktop-tray (src/tray.cpp) and the log file that takes the place of its console.
// No Windows API here, so the unit tests cover it on every platform.

#pragma once

#include <filesystem>
#include <string>

namespace ai_desktop::tray_text {

struct Labels {
    std::string open;     // the default item: the dashboard in the browser
    std::string log;      // the log file in the person's editor
    std::string quit;     // ends the server
    std::string tooltip;  // without the port; see tooltip()
};

// German for a German user interface (`primary_language` is the primary language id of Windows, LANG_GERMAN = 0x07),
// English otherwise.
Labels labels_for(unsigned primary_language);

// "<tooltip> · 127.0.0.1:<port>": well below the 127 characters a tooltip of the tray can hold.
std::string tooltip(const Labels& labels, int port);

// <config dir>/server.log: the output of a server without a console (ai-desktop-tray, and `start` outside Windows).
std::filesystem::path log_path(const std::filesystem::path& config_dir);

// Moves the log of the last run to server.log.old (one generation; an older one goes), so a start begins with an
// empty file and the log never grows without bound. False when the old log stays (then the new run appends to it).
bool rotate_log(const std::filesystem::path& log);

}  // namespace ai_desktop::tray_text

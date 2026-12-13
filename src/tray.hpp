// The tray icon of ai-desktop-tray on Windows: the server without a console window. The icon is how the person sees
// that it runs and how they end it (docs/PROCESSES.md); its menu opens the dashboard and the log.

#pragma once

#include <functional>
#include <string>

namespace ai_desktop::tray {

struct Hooks {
    int port = 0;
    std::function<void()> open_dashboard;  // the default item, and a click on the icon
    std::function<void()> open_log;
    std::function<void()> quit;         // the item "Quit": the server ends (its listen() returns)
    std::function<void()> end_session;  // logoff or shutdown of Windows: the process may be ended once this returns
};

// Shows the icon from a thread of its own (its window and message loop). False when there is no icon (no tray, no
// window); the server then still runs, and `ai-desktop stop` ends it.
bool start(Hooks hooks);

// Takes the icon away and ends its thread; safe to call when start() failed or was never called.
void stop();

// A message box for an error before the icon exists (port taken, no dashboard): a program without a console has
// nowhere else to say it. UTF-8.
void show_error(const std::string& text);

}  // namespace ai_desktop::tray

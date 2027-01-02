// The terminal command of ai-desktop (start, stop, status, open, --version, --help): argument parsing, texts and the
// starter files.

#pragma once

// The command in the terminal: `ai-desktop start [--open]`, `stop` (`quit`), `status [--json]`, `open`, `--version`,
// `--help`, the same set the other apps of the family have (docs/FAMILY.md of appkit, "The command in the terminal").
// Without an argument -- or with only `--port N` -- ai-desktop is the server, as it always was.
//
// This file is the part that needs no HTTP and no process: the parsing of the arguments, the texts, and the starter
// files (`ai-desktop.cmd` and `ai-desktop` in the family folder's `bin`) that the setup writes with `cli-install`.
// What talks to the server is src/cli_run.cpp.
//
// Exit codes: 0 done, 1 failed (or, for `status`, not running), 2 wrong use.

#include <filesystem>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace ai_desktop::cli {

enum class Command {
    Serve,         // no command: run the server in this process
    Start,         // start it in the background
    Stop,          // end the running one (also `quit`)
    Status,
    Open,          // open the dashboard in the browser, starting the server when needed
    Version,
    Help,
    CliInstall,    // write the starters (called by the setup)
    CliUninstall,  // take them away again
    HubLimits,     // the status line of a session: tell the hub the limits of its account (docs/HUB.md)
    HubWait,       // the hook of a session: wait for a message in the hub and wake the session (docs/HUB.md)
    HubLocal,      // a local model as a participant of the hub (hub_local.hpp)
    HubCloud,      // a model anywhere as a participant, for public messages (hub_local.hpp)
    Invalid,       // `error` says why; exit 2
};

struct Parsed {
    Command command = Command::Serve;
    bool open = false;      // start --open
    bool json = false;      // status --json
    std::string port;       // start --port N (as typed; the server checks it)
    std::string program;    // cli-install --program <exe> (empty: this executable)
    bool settings = false;  // hub-wait and hub-limits --settings: print what goes into the settings of Claude Code
    bool quiet = false;     // hub-limits --quiet: print no line (for a status line of one's own)
    std::string model;      // hub-local and hub-cloud --model <name>
    bool once = false;      // hub-local and hub-cloud --once: answer what waits, then end
    int per_hour = 0;       // hub-local and hub-cloud --max-per-hour N (0: the default)
    std::string error;
};

// `args` without the program name. `--port N` / `--port=N` alone is the server.
Parsed parse(const std::vector<std::string>& args);

inline constexpr int kExitOk = 0;
inline constexpr int kExitFailed = 1;
inline constexpr int kExitUsage = 2;
// A starter whose program is gone ends with this (as the starters of appkit).
inline constexpr int kExitProgramGone = 3;

// What `hub-wait` ends with when there is a message: Claude Code wakes a session on it (`asyncRewake`).
inline constexpr int kExitWake = 2;

std::string usage_text();
// The hooks that start `hub-wait` of `program`, for the settings.json of Claude Code.
std::string hub_hooks_json(const std::string& program);
// The status line that runs `hub-limits` of `program`, for the same file.
std::string hub_status_line_json(const std::string& program);
// What the hub gets of what Claude Code gives its status line (`null`: no limits in it), and the line it shows.
// The hub on another computer (AI_DESKTOP_HUB_URL) as "scheme://host[:port]"; "" when the secret must not go there: only
// over HTTPS, or to this machine itself (an SSH tunnel).
std::string hub_address(const std::string& given);
nlohmann::json hub_limits_of(const nlohmann::json& status);
std::string hub_limits_line(const nlohmann::json& limits);
// What a woken session is told: who wrote and how many, never a text of theirs. `from` holds ids of the hub.
// What it is told when the person changed something about its role.
std::string hub_role_notice();
std::string hub_notice(std::size_t unread, const std::vector<std::string>& from);
std::string version_text(const std::string& version);

// `status`: what it says for the running (`running` and the record) or the stopped server.
struct Status {
    bool running = false;
    std::string version;
    int port = 0;
    unsigned pid = 0;
    std::string instance;
    std::string config_dir;
    std::string log_file;
};
std::string status_text(const Status& status);
std::string status_json(const Status& status);  // one line, no trailing newline

// The marker every starter carries: a file of that name without it is never overwritten or removed.
inline constexpr const char* kStarterMark = "appkit starter";

// The folder of the starters: APPKIT_FAMILY_DIR\bin, else %LOCALAPPDATA%\appkit-family\bin (Windows); elsewhere
// APPKIT_FAMILY_DIR/bin, else ~/.local/bin. Empty when none of them is known.
std::filesystem::path starter_dir();

// The text of the starters. `local_app_data` is the value of %LOCALAPPDATA% (empty: none; the path is written whole).
// False and `*error` when the path cannot be named in a `.cmd` (not plain ASCII, a quote).
bool cmd_starter(const std::string& program, const std::string& local_app_data, std::string* text, std::string* error);
bool sh_starter(const std::string& program, std::string* text, std::string* error);

// Writes the starters of `command` for `program` into `dir` (made if missing); a file of that name that is not a
// starter is left alone and reported. Returns "" or the problem.
std::string install_starters(const std::filesystem::path& dir, const std::string& command,
                             const std::string& program, const std::string& local_app_data);
// Removes the starters of `command` from `dir` (only files that carry the mark), and `dir` itself when it is then
// empty. `*dir_removed` says whether it went. Returns "" or the problem.
std::string uninstall_starters(const std::filesystem::path& dir, const std::string& command, bool* dir_removed);

// How `start` and `open` start the server on Windows. Visible is the only way for people: ai-desktop-tray, whose tray
// icon shows it (a copy without it: ai-desktop.exe in a console window of its own; docs/PROCESSES.md). None is for the
// tests only (AI_DESKTOP_NO_CONSOLE=1): ai-desktop.exe with a console without a window, so a test run on a runner opens
// no window and no tray icon.
enum class ServerConsole { Visible, None };

// The console for the value of AI_DESKTOP_NO_CONSOLE (`nullptr` when unset): None for a value other than "" and "0".
ServerConsole server_console(const char* no_console);

}  // namespace ai_desktop::cli

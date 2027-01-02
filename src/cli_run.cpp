// Runs the terminal commands of ai-desktop (start, stop, status, open) against the server and returns their exit
// codes.

#include "cli_run.hpp"

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include "httplib.h"
#include "nlohmann/json.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "control_secret.hpp"
#include "family.hpp"
#include "hub_local.hpp"
#include "parent.hpp"
#include "process.hpp"
#include "resolve.hpp"
#include "tray_text.hpp"

namespace ai_desktop::cli {

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace std::chrono_literals;

namespace {

fs::path log_path(const fs::path& config_dir) { return tray_text::log_path(config_dir); }

// Where to look when a start fails: the log, when the server started writes one (ai-desktop-tray on Windows, the
// background server elsewhere). The console fallback on Windows shows its output in its own window, and the tests'
// server writes none: no file is named that the start never wrote.
std::string where_to_look(const fs::path& config_dir, bool writes_log) {
    return writes_log ? " (see " + log_path(config_dir).string() + ")" : "";
}

// The log file for `status`: only one that exists (a server run in a terminal, or the console fallback, writes none).
std::string existing_log(const fs::path& config_dir) {
    std::error_code ec;
    const fs::path log = log_path(config_dir);
    return fs::is_regular_file(log, ec) ? log.string() : "";
}

// Whether /health on `port` answers as ai-desktop (and, when `instance` is given, as that instance); `*version` is
// what it says.
bool answers(int port, const std::string& instance, std::string* version) {
    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(2, 0);
    client.set_read_timeout(3, 0);
    const auto res = client.Get("/health");
    if (!res || res->status != 200) return false;
    const json body = json::parse(res->body, nullptr, false);
    if (!body.is_object() || body.value("app", "") != family::kApp) return false;
    if (!instance.empty() && body.value("instance", "") != instance) return false;
    if (version) *version = body.value("version", "");
    return true;
}

// Whether the process `pid` is gone. The end of a stop is the end of the process: a server that is ending stops
// answering before it stops listening, and a refused connection is slow and ambiguous on Windows.
bool process_gone(std::uint32_t pid) {
#ifdef _WIN32
    HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!handle) return true;
    const bool gone = WaitForSingleObject(handle, 0) == WAIT_OBJECT_0;
    CloseHandle(handle);
    return gone;
#else
    return kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH;
#endif
}

// The running server of this config folder: hub.json names it and /health on its port answers as that instance.
bool find_running(const fs::path& config_dir, family::HubRecord* record) {
    family::HubRecord found;
    if (config_dir.empty() || !family::read_record(config_dir, &found)) return false;
    std::string live;
    if (!answers(found.port, found.instance, &live)) return false;
    if (!live.empty()) found.version = live;
    *record = found;
    return true;
}

struct Spawned {
    std::uint32_t pid = 0;
    bool writes_log = false;  // the server started writes its output to log_path (where_to_look)
#ifdef _WIN32
    HANDLE handle = nullptr;
#endif
};

#ifdef _WIN32
std::wstring widen(const std::string& text) {
    if (text.empty()) return L"";
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}
#endif

// The server in its own place. Windows: ai-desktop-tray.exe next to this program with --background (the dashboard is
// opened by `open`, not by the server), nothing inherited from this process. It is a program of the GUI subsystem:
// no console window, its tray icon shows that it runs and ends it, its output goes to `log` (docs/PROCESSES.md). A
// build without it (a copy of ai-desktop.exe alone) gets the old way, a console window of its own (never hidden).
// Only the tests (AI_DESKTOP_NO_CONSOLE=1) start ai-desktop.exe itself with a console that has no window: a test run
// on a runner opens no window and no tray icon. Elsewhere it is a session of its own with its output in `log`.
bool spawn_server(const std::string& exe, const std::vector<std::string>& args, const fs::path& log,
                  Spawned* spawned, std::string* error) {
#ifdef _WIN32
    (void)log;
    const bool tests = server_console(std::getenv("AI_DESKTOP_NO_CONSOLE")) == ServerConsole::None;
    const fs::path tray = fs::path(exe).parent_path() / "ai-desktop-tray.exe";
    std::error_code ec;
    const bool use_tray = !tests && fs::is_regular_file(tray, ec);
    const std::string program = use_tray ? tray.string() : exe;
    std::wstring command = widen(process::quote_windows_arg(program));
    if (use_tray) command += L" --background";
    for (const auto& arg : args) command += L" " + widen(process::quote_windows_arg(arg));

    const DWORD console = tests ? CREATE_NO_WINDOW : use_tray ? 0 : CREATE_NEW_CONSOLE;
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION info{};
    const BOOL ok = CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                                   console | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &startup, &info);
    if (!ok) {
        *error = "cannot start " + program + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(info.hThread);
    spawned->pid = info.dwProcessId;
    spawned->writes_log = use_tray;
    spawned->handle = info.hProcess;
    return true;
#else
    std::error_code ec;
    fs::create_directories(log.parent_path(), ec);
    const pid_t pid = fork();
    if (pid < 0) {
        *error = "cannot fork";
        return false;
    }
    if (pid == 0) {
        setsid();
        const int out = open(log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
        const int in = open("/dev/null", O_RDONLY);
        if (out >= 0) {
            dup2(out, 1);
            dup2(out, 2);
        }
        if (in >= 0) dup2(in, 0);
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(exe.c_str()));
        for (const auto& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
        argv.push_back(nullptr);
        execv(exe.c_str(), argv.data());
        _exit(127);
    }
    spawned->pid = static_cast<std::uint32_t>(pid);
    spawned->writes_log = true;
    return true;
#endif
}

bool has_exited(const Spawned& spawned) {
#ifdef _WIN32
    return spawned.handle && WaitForSingleObject(spawned.handle, 0) == WAIT_OBJECT_0;
#else
    int status = 0;
    return waitpid(static_cast<pid_t>(spawned.pid), &status, WNOHANG) != 0;
#endif
}

void release(Spawned& spawned) {
#ifdef _WIN32
    if (spawned.handle) CloseHandle(spawned.handle);
    spawned.handle = nullptr;
#else
    (void)spawned;
#endif
}

Status to_status(const family::HubRecord& record, const fs::path& config_dir) {
    Status status;
    status.running = true;
    status.version = record.version;
    status.port = record.port;
    status.pid = record.pid;
    status.instance = record.instance;
    status.config_dir = config_dir.string();
    status.log_file = existing_log(config_dir);
    return status;
}

// Starts the server unless it runs. 0 started or was running; 1 failed. `*record` is the running one.
int ensure_running(const Parsed& parsed, const std::string& self_exe, const fs::path& config_dir,
                   family::HubRecord* record, bool* started) {
    *started = false;
    if (find_running(config_dir, record)) return kExitOk;

    std::vector<std::string> args;
    if (!parsed.port.empty()) {
        args = {"--port", parsed.port};
    }
    std::string error;
    Spawned spawned;
    if (!spawn_server(self_exe, args, log_path(config_dir), &spawned, &error)) {
        std::cerr << "ai-desktop: " << error << "\n";
        return kExitFailed;
    }
    const auto deadline = std::chrono::steady_clock::now() + 20s;
    while (std::chrono::steady_clock::now() < deadline) {
        if (find_running(config_dir, record) && record->pid == spawned.pid) {
            release(spawned);
            *started = true;
            return kExitOk;
        }
        if (has_exited(spawned)) {
            release(spawned);
            std::cerr << "ai-desktop: the server ended right after it started (port taken?)"
                      << where_to_look(config_dir, spawned.writes_log) << "\n";
            return kExitFailed;
        }
        std::this_thread::sleep_for(100ms);
    }
    const bool writes_log = spawned.writes_log;
    release(spawned);
    std::cerr << "ai-desktop: the server did not answer within 20 seconds" << where_to_look(config_dir, writes_log)
              << "\n";
    return kExitFailed;
}

void open_in_browser(const std::string& url) {
    const char* skip = std::getenv("AI_DESKTOP_NO_BROWSER");
    if (skip && *skip && std::string(skip) != "0") return;
#ifdef _WIN32
    const std::wstring wide = widen(url);
    ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
#ifdef __APPLE__
    const char* opener = "open";
#else
    const char* opener = "xdg-open";
#endif
    const pid_t pid = fork();
    if (pid == 0) {
        execlp(opener, opener, url.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
#endif
}

// The dashboard in the browser. On Windows the link carries a one-time ticket (the console's link does too), so the
// dashboard is logged in; elsewhere no ticket goes into a command line another user can read.
int open_dashboard(const family::HubRecord& record, const fs::path& config_dir) {
    const std::string base = "http://127.0.0.1:" + std::to_string(record.port) + "/";
    std::string url = base;
#ifdef _WIN32
    if (const std::string secret = control_secret::read(config_dir); !secret.empty()) {
        httplib::Client client("127.0.0.1", record.port);
        client.set_connection_timeout(2, 0);
        client.set_read_timeout(5, 0);
        const auto res = client.Post("/session/ticket", {{"Authorization", "Bearer " + secret}}, "", "application/json");
        if (res && res->status == 200) {
            const json body = json::parse(res->body, nullptr, false);
            if (body.is_object() && body.contains("ticket") && body["ticket"].is_string()) {
                url += "#ticket=" + body["ticket"].get<std::string>();
            }
        }
    }
#else
    (void)config_dir;
#endif
    open_in_browser(url);
    std::cout << "Dashboard: " << base << "\n";
    return kExitOk;
}

int do_start(const Parsed& parsed, const std::string& self_exe, const std::string& version) {
    const fs::path config_dir = family::config_dir();
    if (config_dir.empty()) {
        std::cerr << "ai-desktop: no config folder (set AI_DESKTOP_CONFIG_DIR)\n";
        return kExitFailed;
    }
    family::HubRecord record;
    bool started = false;
    if (const int rc = ensure_running(parsed, self_exe, config_dir, &record, &started); rc != kExitOk) return rc;
    if (started) {
        std::cout << "ai-desktop " << version << " started: pid " << record.pid << ", http://127.0.0.1:" << record.port
                  << "/\n";
    } else {
        std::cout << "ai-desktop is already running: pid " << record.pid << ", http://127.0.0.1:" << record.port
                  << "/\n";
    }
    return parsed.open ? open_dashboard(record, config_dir) : kExitOk;
}

int do_open(const Parsed& parsed, const std::string& self_exe) {
    const fs::path config_dir = family::config_dir();
    if (config_dir.empty()) {
        std::cerr << "ai-desktop: no config folder (set AI_DESKTOP_CONFIG_DIR)\n";
        return kExitFailed;
    }
    family::HubRecord record;
    bool started = false;
    if (const int rc = ensure_running(parsed, self_exe, config_dir, &record, &started); rc != kExitOk) return rc;
    return open_dashboard(record, config_dir);
}

int do_stop() {
    const fs::path config_dir = family::config_dir();
    family::HubRecord record;
    if (!find_running(config_dir, &record)) {
        std::cout << "ai-desktop is not running\n";
        return kExitOk;
    }
    const std::string secret = control_secret::read(config_dir);
    if (secret.empty()) {
        std::cerr << "ai-desktop: cannot stop pid " << record.pid << ": no control secret in "
                  << control_secret::path_in(config_dir).string() << "\n";
        return kExitFailed;
    }
    httplib::Client client("127.0.0.1", record.port);
    client.set_connection_timeout(2, 0);
    client.set_read_timeout(10, 0);
    const auto res = client.Post("/shutdown", {{"Authorization", "Bearer " + secret}}, "", "application/json");
    if (!res || res->status != 200) {
        std::cerr << "ai-desktop: the server did not accept the stop (pid " << record.pid << ")\n";
        return kExitFailed;
    }
    const auto deadline = std::chrono::steady_clock::now() + 15s;
    while (std::chrono::steady_clock::now() < deadline) {
        if (process_gone(record.pid)) {
            std::cout << "ai-desktop stopped\n";
            return kExitOk;
        }
        std::this_thread::sleep_for(100ms);
    }
    std::cerr << "ai-desktop: the server still runs 15 seconds after the stop (pid " << record.pid << ")\n";
    return kExitFailed;
}

int do_status(const Parsed& parsed, const std::string& version) {
    const fs::path config_dir = family::config_dir();
    family::HubRecord record;
    Status status;
    const bool running = find_running(config_dir, &record);
    if (running) {
        status = to_status(record, config_dir);
    } else {
        status.version = version;
        status.config_dir = config_dir.string();
        status.log_file = existing_log(config_dir);
    }
    if (parsed.json) {
        std::cout << status_json(status) << "\n";
    } else {
        std::cout << status_text(status);
    }
    return running ? kExitOk : kExitFailed;
}

// Called by the setup: the starters of `ai-desktop` for this program. The PATH is the setup's business.
int do_cli_install(const Parsed& parsed, const std::string& self_exe) {
    const fs::path dir = starter_dir();
    if (dir.empty()) {
        std::cerr << "ai-desktop: no folder for the starters (set APPKIT_FAMILY_DIR)\n";
        return kExitFailed;
    }
    const std::string program = parsed.program.empty() ? self_exe : parsed.program;
    const char* local = std::getenv("LOCALAPPDATA");
    if (const std::string problem = install_starters(dir, "ai-desktop", program, local ? local : "");
        !problem.empty()) {
        std::cerr << "ai-desktop: " << problem << "\n";
        return kExitFailed;
    }
    std::cout << "starters in " << dir.string() << "\n";
    return kExitOk;
}

int do_cli_uninstall() {
    const fs::path dir = starter_dir();
    if (dir.empty()) return kExitOk;
    bool removed = false;
    if (const std::string problem = uninstall_starters(dir, "ai-desktop", &removed); !problem.empty()) {
        std::cerr << "ai-desktop: " << problem << "\n";
        return kExitFailed;
    }
    // The setup reads this to know that the folder is empty and its PATH entry may go.
    std::cout << (removed ? "starter folder removed: " : "starters removed from ") << dir.string() << "\n";
    return kExitOk;
}

bool typed_in_terminal() {
#ifdef _WIN32
    // Not the type of the file: NUL is a character device as well.
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

// Where the hub is that a session belongs to.
struct HubPlace {
    std::string address;  // of another computer; "" = the ai-desktop of this one
    bool wrong = false;   // named, but no address the secret may go to
};
HubPlace hub_place() {
    const char* given = std::getenv("AI_DESKTOP_HUB_URL");
    HubPlace place;
    if (!given || !*given) return place;
    place.address = hub_address(given);
    place.wrong = place.address.empty();
    return place;
}

// The hook of a session (docs/HUB.md): asks the hub every second and ends with kExitWake when there is a message. It
// starts nothing and passes no text on. A session without a secret takes no part: the hook may stand in the settings of
// all of them.
int do_hub_wait() {
    const char* given = std::getenv("AI_DESKTOP_HUB_SECRET");
    const std::string secret = given ? given : "";
    if (secret.empty()) return kExitOk;
    if (secret.find_first_not_of("0123456789abcdef") != std::string::npos) {
        std::cerr << "ai-desktop: AI_DESKTOP_HUB_SECRET is not a secret of the hub\n";
        return kExitFailed;
    }
    const HubPlace place = hub_place();
    if (place.wrong) {
        std::cerr << "ai-desktop: AI_DESKTOP_HUB_URL must be the https:// address of the hub, without a path\n";
        return kExitFailed;
    }
    const bool remote = !place.address.empty();
    const process::Parent parent;
    bool all = false;
    std::optional<bool> reached;
    if (!typed_in_terminal()) {
        const std::string input{std::istreambuf_iterator<char>(std::cin), {}};
        const json event = json::parse(input, nullptr, false);
        const auto name = event.is_object() ? event.find("hook_event_name") : event.end();
        all = event.is_object() && name != event.end() && *name == "SessionStart";
        // How the turn ended: the only word about a limit where Claude Code shows no status line.
        if (event.is_object() && name != event.end()) {
            if (*name == "Stop") reached = false;
            if (*name == "StopFailure" && event.contains("error") && event["error"] == "rate_limit") reached = true;
        }
    }
    json body = {{"waiter", control_secret::generate()}, {"start", true}, {"all", all}};
    if (reached) body["reached"] = *reached;
    // Kept while it works: over HTTPS every new connection is a handshake.
    std::unique_ptr<httplib::Client> client;
    while (!parent.gone()) {
        // Asked again after every failure: only an ai-desktop that says who it is gets the secret; on another computer
        // its certificate says so.
        if (!client) {
            family::HubRecord record;
            if (remote) {
                if (resolve::failure(place.address, "hub", 5000).empty()) client = std::make_unique<httplib::Client>(place.address);
            } else if (find_running(family::config_dir(), &record)) {
                client = std::make_unique<httplib::Client>("127.0.0.1", record.port);
            }
            if (client) {
                client->set_keep_alive(remote);
                client->set_connection_timeout(remote ? 5 : 2, 0);
                client->set_read_timeout(5, 0);
            }
        }
        auto pause = 5s;
        if (client) {
            const auto res = client->Post("/hub/wait", {{"Authorization", "Bearer " + secret}}, body.dump(), "application/json");
            if (!res) {
                client.reset();
            } else if (remote && res->status == 403) {
                const json answer = json::parse(res->body, nullptr, false);
                const auto error = answer.is_object() ? answer.find("error") : answer.end();
                std::cerr << "ai-desktop: the hub does not let this session in: "
                          << (error != answer.end() && error->is_object() ? error->value("message", "") : "") << "\n";
                return kExitFailed;
            } else if (res->status == 401) {
                std::cerr << "ai-desktop: the hub does not know the secret in AI_DESKTOP_HUB_SECRET (renewed or removed?)\n";
                return kExitFailed;
            } else if (res->status == 200) {
                const json answer = json::parse(res->body, nullptr, false);
                const std::string state = answer.is_object() ? answer.value("state", "") : "";
                if (state == "superseded") return kExitOk;
                if (state == "role") {
                    std::cerr << hub_role_notice();
                    return kExitWake;
                }
                if (state == "mail") {
                    std::cerr << hub_notice(answer.value("unread", std::size_t{0}),
                                            answer.value("from", std::vector<std::string>{}));
                    return kExitWake;
                }
                body = {{"waiter", body["waiter"]}};
                pause = remote ? 3s : 1s;
            }
            // Anything else is a hub that is turned off: it may be turned on again.
        }
        for (auto left = pause; left > 0s && !parent.gone(); left -= 1s) std::this_thread::sleep_for(1s);
    }
    return kExitOk;
}

// POST /ask of the ai-desktop of this computer, which holds the keys, the model rule and the usage log.
AskResult ask_here(const std::string& prompt, const std::string& system, const std::string& model) {
    AskResult result;
    family::HubRecord record;
    const fs::path config_dir = family::config_dir();
    if (!find_running(config_dir, &record)) {
        result.error_message = "ai-desktop does not run on this computer";
        return result;
    }
    httplib::Client client("127.0.0.1", record.port);
    client.set_connection_timeout(2, 0);
    client.set_read_timeout(310, 0);
    const json body = {{"prompt", prompt}, {"system", system}, {"model", model}, {"timeout_ms", 300000}};
    const auto res = client.Post("/ask", {{"Authorization", "Bearer " + control_secret::read(config_dir)}},
                                 body.dump(-1, ' ', false, json::error_handler_t::replace), "application/json");
    if (!res) {
        result.error_message = "no answer of ai-desktop";
        return result;
    }
    const json answer = json::parse(res->body, nullptr, false);
    if (res->status != 200 || !answer.is_object()) {
        const auto error = answer.is_object() ? answer.find("error") : answer.end();
        result.error_message = "ai-desktop answered " + std::to_string(res->status);
        if (error != answer.end() && error->is_object()) result.error_message += ": " + error->value("message", "");
        return result;
    }
    result.text = answer.value("text", "");
    result.ok = true;
    return result;
}

// A model as a participant (hub_local.hpp). The secret goes to the same places as that of `hub-wait`.
int do_hub_local(const Parsed& parsed) {
    const char* given = std::getenv("AI_DESKTOP_HUB_SECRET");
    const std::string secret = given ? given : "";
    if (secret.empty() || secret.find_first_not_of("0123456789abcdef") != std::string::npos) {
        std::cerr << "ai-desktop: AI_DESKTOP_HUB_SECRET must hold the secret of the participant of the local model\n";
        return kExitUsage;
    }
    const HubPlace place = hub_place();
    if (place.wrong) {
        std::cerr << "ai-desktop: AI_DESKTOP_HUB_URL must be the https:// address of the hub, without a path\n";
        return kExitUsage;
    }
    hub_local::Options options;
    options.model = parsed.model;
    options.once = parsed.once;
    if (parsed.per_hour > 0) options.per_hour = parsed.per_hour;
    const hub_local::Ask cloud = parsed.command == Command::HubCloud ? hub_local::Ask(ask_here) : hub_local::Ask();
    const hub_local::Connect connect = [place]() -> std::unique_ptr<httplib::Client> {
        std::unique_ptr<httplib::Client> client;
        family::HubRecord record;
        if (!place.address.empty()) {
            if (resolve::failure(place.address, "hub", 5000).empty()) client = std::make_unique<httplib::Client>(place.address);
        } else if (find_running(family::config_dir(), &record)) {
            client = std::make_unique<httplib::Client>("127.0.0.1", record.port);
        }
        if (client) {
            client->set_connection_timeout(5, 0);
            client->set_read_timeout(10, 0);
        }
        return client;
    };
    return hub_local::run(options, secret, connect, cloud);
}

// The status line of a session. It ends with 0 whatever happens: Claude Code shows an empty line otherwise. A session
// without a secret has a line, the hub hears nothing of it.
int do_hub_limits(const Parsed& parsed) {
    if (typed_in_terminal()) {
        std::cerr << "ai-desktop: hub-limits is the status line of Claude Code (hub-limits --settings, docs/HUB.md)\n";
        return kExitUsage;
    }
    const std::string input{std::istreambuf_iterator<char>(std::cin), {}};
    const json limits = hub_limits_of(json::parse(input, nullptr, false));
    if (limits.is_null()) return kExitOk;
    if (!parsed.quiet) std::cout << hub_limits_line(limits) << std::endl;
    const char* given = std::getenv("AI_DESKTOP_HUB_SECRET");
    const std::string secret = given ? given : "";
    const HubPlace place = hub_place();
    family::HubRecord record;
    if (place.wrong || secret.empty() || secret.find_first_not_of("0123456789abcdef") != std::string::npos) return kExitOk;
    if (!place.address.empty()) {
        if (!resolve::failure(place.address, "hub", 1000).empty()) return kExitOk;
    } else if (!find_running(family::config_dir(), &record)) {
        return kExitOk;
    }
    httplib::Client client(place.address.empty() ? "http://127.0.0.1:" + std::to_string(record.port) : place.address);
    client.set_connection_timeout(1, 0);
    client.set_read_timeout(2, 0);
    client.Post("/hub/report", {{"Authorization", "Bearer " + secret}}, limits.dump(), "application/json");
    return kExitOk;
}

}  // namespace

int open_if_running(bool open, int wanted_port) {
    const fs::path config_dir = family::config_dir();
    family::HubRecord record;
    if (!find_running(config_dir, &record)) return 0;
    if (open && (wanted_port == 0 || wanted_port == record.port)) open_dashboard(record, config_dir);
    return record.port;
}

std::string own_executable(const char* argv0) {
#ifdef _WIN32
    (void)argv0;
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    buffer.resize(length);
    return fs::path(buffer).string();
#else
    std::error_code ec;
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return self.string();
    return fs::absolute(argv0, ec).string();
#endif
}

int run(const Parsed& parsed, const std::string& self_exe, const std::string& version) {
    switch (parsed.command) {
        case Command::Version:
            std::cout << version_text(version);
            return kExitOk;
        case Command::Help:
            std::cout << usage_text();
            return kExitOk;
        case Command::Start:
            return do_start(parsed, self_exe, version);
        case Command::Open:
            return do_open(parsed, self_exe);
        case Command::Stop:
            return do_stop();
        case Command::Status:
            return do_status(parsed, version);
        case Command::CliInstall:
            return do_cli_install(parsed, self_exe);
        case Command::CliUninstall:
            return do_cli_uninstall();
        case Command::HubLimits:
            if (!parsed.settings) return do_hub_limits(parsed);
            std::cout << hub_status_line_json(fs::path(self_exe).u8string());
            return kExitOk;
        case Command::HubLocal:
        case Command::HubCloud:
            return do_hub_local(parsed);
        case Command::HubWait:
            if (!parsed.settings) return do_hub_wait();
            std::cout << hub_hooks_json(fs::path(self_exe).u8string());  // JSON is UTF-8, a path on Windows is not
            return kExitOk;
        case Command::Serve:
        case Command::Invalid:
            break;
    }
    return kExitUsage;
}

}  // namespace ai_desktop::cli

// The entry point of ai-desktop: the HTTP server with /health, /ask and /ask/stream, the routing of a model name to
// its backend, and the startup.

#include <iostream>
#include <thread>
#include <atomic>
#include <vector>
#include <mutex>
#include <set>
#include <string>
#include <ctime>
#include <chrono>
#include <filesystem>
#include <sstream>
#include <functional>
#include <iterator>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string_view>

#include "httplib.h"
#include "nlohmann/json.hpp"

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <shellapi.h>
#else
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

#include "anthropic_client.hpp"
#include "api.hpp"
#include "catalog.hpp"
#include "cli.hpp"
#include "cli_run.hpp"
#include "control_secret.hpp"
#include "fallback.hpp"
#include "family.hpp"
#include "foreground.hpp"
#include "gemini_client.hpp"
#include "jobs_api.hpp"
#include "legacy.hpp"
#include "model_choice.hpp"
#include "model_rule.hpp"
#include "models.hpp"
#include "paths.hpp"
#include "profile.hpp"
#include "ollama_client.hpp"
#include "openai_client.hpp"
#include "providers.hpp"
#include "schedule_api.hpp"
#include "secrets.hpp"
#include "session.hpp"
#include "stop.hpp"
#include "usage.hpp"
#ifdef AI_DESKTOP_TRAY
#include "tray.hpp"
#include "tray_text.hpp"
#endif

using json = nlohmann::json;

// ---------------------------------------------------------------------------
// ModelRouter: models::resolve() decides the backend -- an exact custom model
// id first, then the model-name prefixes ("claude-*"/"gpt-*"/"o1-*"/"o3-*"/
// "gemini-*", overridable with AI_DESKTOP_PREFIXES_*), and anything else,
// including no model at all, goes to the local Ollama client (the only backend
// that existed before this router). Prefix routing keeps the /ask and
// /ask/stream HTTP contract unchanged (no new request field ai.nvim's
// ai-desktop.lua would need to set) -- see the ai.nvim handover's ai-desktop
// ModelRouter scoping, Option (a), for the reasoning. A custom model is just a
// `model` value that happens to be registered in config.json.
// ---------------------------------------------------------------------------
namespace {

// Per-backend default timeout, used only when the caller's request body
// omits "timeout_ms" -- ai.nvim's own ai-desktop.lua always sends one, so this
// only matters for other callers (a raw curl call, a future client).
// Ollama's model can take several seconds just to load on a cold first
// request (measured live against this machine's Ollama: ~4.5s cold vs
// ~300ms warm for a 4.7GB model) -- a local backend (Ollama or a loopback
// OpenAI-compatible server) earns a longer default than the cloud ones, which
// fail on their own gateway timeouts well under a minute anyway.
constexpr int kDefaultTimeoutLocalMs = 120000;
constexpr int kDefaultTimeoutCloudMs = 60000;

int default_timeout_for(const std::string& model) {
    // Ollama keeps the longer time wherever it runs (a cold model loads slowly on another machine too); `local` is
    // about where a private task may go, not about speed.
    const auto route = ai_desktop::models::resolve(model);
    const bool slow = route.local || route.unsure || route.provider == ai_desktop::providers::kLocal;
    return slow ? kDefaultTimeoutLocalMs : kDefaultTimeoutCloudMs;
}

// Endpoint for a user-defined OpenAI-compatible model. A key is optional (local
// servers usually have none) but is sent when one is stored.
ai_desktop::openai::Endpoint endpoint_for(const ai_desktop::models::Route& route) {
    ai_desktop::openai::Endpoint endpoint;
    endpoint.base_url = route.base_url;
    endpoint.path_prefix = route.path_prefix;
    endpoint.api_key = ai_desktop::secrets::get(route.key_name);
    endpoint.label = route.label;
    endpoint.key_required = false;
    return endpoint;
}

using OnDelta = std::function<void(const std::string&)>;

// How a request reaches a provider: one entry per provider name. The cloud
// providers come from providers::cloud() (key, prefixes, model list); this
// table only adds the client that sends the request. A route whose provider
// has no entry goes to the local fallback, Ollama.
struct Backend {
    std::string_view provider;
    ai_desktop::AskResult (*ask)(const ai_desktop::models::Route&, const std::string& prompt, const std::string& system,
                                 int timeout_ms, const ai_desktop::Stop* stop);
    std::string (*ask_stream)(const ai_desktop::models::Route&, const std::string& prompt, const std::string& system,
                              int timeout_ms, const OnDelta& on_delta, const ai_desktop::Stop* stop);
};

const Backend kBackends[] = {
    {"anthropic",
     [](const auto& r, const auto& p, const auto& s, int t, const ai_desktop::Stop* stop) {
         return ai_desktop::anthropic::ask(p, s, r.upstream_model, t, stop);
     },
     [](const auto& r, const auto& p, const auto& s, int t, const OnDelta& d, const ai_desktop::Stop* stop) {
         return ai_desktop::anthropic::ask_stream(p, s, r.upstream_model, t, d, stop);
     }},
    {"openai",
     [](const auto& r, const auto& p, const auto& s, int t, const ai_desktop::Stop* stop) {
         return ai_desktop::openai::ask(p, s, r.upstream_model, t, stop);
     },
     [](const auto& r, const auto& p, const auto& s, int t, const OnDelta& d, const ai_desktop::Stop* stop) {
         return ai_desktop::openai::ask_stream(p, s, r.upstream_model, t, d, stop);
     }},
    {"gemini",
     [](const auto& r, const auto& p, const auto& s, int t, const ai_desktop::Stop* stop) {
         return ai_desktop::gemini::ask(p, s, r.upstream_model, t, stop);
     },
     [](const auto& r, const auto& p, const auto& s, int t, const OnDelta& d, const ai_desktop::Stop* stop) {
         return ai_desktop::gemini::ask_stream(p, s, r.upstream_model, t, d, stop);
     }},
    {ai_desktop::providers::kCompatible,
     [](const auto& r, const auto& p, const auto& s, int t, const ai_desktop::Stop* stop) {
         return ai_desktop::openai::ask(p, s, r.upstream_model, t, endpoint_for(r), stop);
     },
     [](const auto& r, const auto& p, const auto& s, int t, const OnDelta& d, const ai_desktop::Stop* stop) {
         return ai_desktop::openai::ask_stream(p, s, r.upstream_model, t, endpoint_for(r), d, stop);
     }},
    {ai_desktop::providers::kLocal,
     [](const auto& r, const auto& p, const auto& s, int t, const ai_desktop::Stop* stop) {
         return ai_desktop::ollama::ask(p, s, r.upstream_model, t, r.whole_prompt, stop);
     },
     [](const auto& r, const auto& p, const auto& s, int t, const OnDelta& d, const ai_desktop::Stop* stop) {
         return ai_desktop::ollama::ask_stream(p, s, r.upstream_model, t, d, r.whole_prompt, stop);
     }},
};

const Backend& backend_for(const std::string& provider) {
    for (const auto& backend : kBackends) {
        if (backend.provider == provider) {
            return backend;
        }
    }
    return kBackends[std::size(kBackends) - 1];  // Ollama
}

ai_desktop::AskResult route_ask(const std::string& prompt,
                             const std::string& system,
                             const std::string& model,
                             int timeout_ms,
                             bool whole_prompt = false) {
    auto route = ai_desktop::models::resolve(model);
    // A chain has to see a prompt that does not fit, so it can go to a larger model; a request with the profile of a
    // project must not lose just that.
    route.whole_prompt = whole_prompt;
    return backend_for(route.provider).ask(route, prompt, system, timeout_ms, nullptr);
}

std::string route_ask_stream(const std::string& prompt,
                              const std::string& system,
                              const std::string& model,
                              int timeout_ms,
                              const OnDelta& on_delta,
                              bool whole_prompt = false,
                              const ai_desktop::Stop* stop = nullptr) {
    auto route = ai_desktop::models::resolve(model);
    route.whole_prompt = whole_prompt;
    return backend_for(route.provider).ask_stream(route, prompt, system, timeout_ms, on_delta, stop);
}

// ---------------------------------------------------------------------------
// Fallback chain (src/fallback.hpp). A request names its chain with "fallback" (the models after the one in "model"),
// or, when it names no model at all, the setting "fallback_chain" is the chain. A request that names a model and no
// "fallback" is answered by that model alone: a silent change of model could cost money.
// ---------------------------------------------------------------------------
std::vector<std::string> chain_of(const json& body) {
    const std::string model = body.value("model", "");
    if (body.contains("fallback") && body["fallback"].is_array() && !body["fallback"].empty()) {
        std::vector<std::string> chain{model};
        for (const auto& name : body["fallback"]) {
            const auto next = name.get<std::string>();
            if (std::find(chain.begin(), chain.end(), next) == chain.end()) {
                chain.push_back(next);
            }
        }
        return chain;
    }
    if (model.empty()) {
        auto chain = ai_desktop::fallback::parse_chain(ai_desktop::config::effective("fallback_chain"));
        if (chain.size() > 1) {
            return chain;
        }
    }
    return {};
}

// Is it known that whatever answers this request runs on this machine? Asked for what is private, so Ollama is asked now.
bool stays_here(const std::string& model, const std::vector<std::string>& chain) {
    const auto local = [](const std::string& name) {
        return ai_desktop::models::resolve(name, ai_desktop::models::Look::now).local;
    };
    return chain.empty() ? local(model) : std::all_of(chain.begin(), chain.end(), local);
}

// Why /ask answers nothing now, or "": while the settings are not the person's (config.json cannot be read, or was not
// valid and was reset), a model the person made local may resolve to a cloud provider and everything counts as private,
// so only what stays on this machine is asked. The sentence reaches the person through the client.
std::string refused_by_settings(const std::string& model, const std::vector<std::string>& chain) {
    const auto state = ai_desktop::config::trouble().state;
    if (state == ai_desktop::config::Trouble::State::ok) {
        return "";
    }
    if (stays_here(model, chain)) {
        return "";
    }
    // A model of this machine is refused as well while Ollama does not say that it is one: then that is the reason.
    std::string why;
    for (const auto& name : chain.empty() ? std::vector<std::string>{model} : chain) {
        const auto route = ai_desktop::models::resolve(name);
        if (route.unsure && why.empty()) {
            why = "; " + (name.empty() ? "the default model" : name) + ai_desktop::models::not_local(route);
        }
    }
    if (state == ai_desktop::config::Trouble::State::reset) {
        return "the settings of ai-desktop were not valid and were reset, so everything counts as private and only local "
               "models answer until the private areas are saved again in its dashboard" + why;
    }
    return "ai-desktop cannot read its settings (config.json) and does not know what may leave this machine, so only "
           "local models answer until it can; is another program holding the file?" + why;
}

// What a request asks once the general rule about models (src/model_rule.hpp) was looked at.
struct Asked {
    std::string model;
    std::vector<std::string> chain;
    ai_desktop::model_choice::Choice refused;  // ok() unless nothing may be asked
};

// What the rule speaks against is refused, never replaced, unless "confirm_rule" says that the person saw that; a
// fallback chain loses what is off.
Asked by_rule(const json& body, const std::string& model, const std::vector<std::string>& chain) {
    Asked out{model, chain, {}};
    const auto rule = ai_desktop::model_rule::current().rule;
    if (!ai_desktop::model_rule::is_active(rule)) {
        return out;
    }
    const bool confirmed = body.value("confirm_rule", false);
    if (!chain.empty()) {
        auto allowed = ai_desktop::model_choice::for_chain(rule, chain, !model.empty(), confirmed);
        out.chain = std::move(allowed.models);
        out.refused = std::move(allowed.refused);
    } else {
        out.refused = ai_desktop::model_choice::for_run(rule, model, /*named=*/true, confirmed);
    }
    if (!out.refused.ok() && out.refused.starts.empty()) {
        out.refused.starts = ai_desktop::ollama::default_model();
    }
    return out;
}

json attempts_json(const std::vector<ai_desktop::fallback::Attempt>& failed) {
    json out = json::array();
    for (const auto& attempt : failed) {
        out.push_back({{"model", attempt.model}, {"error_kind", attempt.error_kind}});
    }
    return out;
}

std::string first_failed(const std::vector<ai_desktop::fallback::Attempt>& failed) {
    if (failed.empty()) {
        return "";
    }
    return failed.front().model.empty() ? "default" : failed.front().model;
}

// ---------------------------------------------------------------------------
// Usage log: every /ask and /ask/stream request leaves one metadata line in
// <config dir>/usage.jsonl (provider, model, tokens, duration, outcome; never
// any text). Recording must not be able to fail a response, so a write error
// only goes to the log.
// ---------------------------------------------------------------------------
using Clock = std::chrono::steady_clock;

using ai_desktop::fallback::error_kind_for;

// The model name of a request body for the usage log: "" unless it is a string
// (a non-string must not throw here -- the 400 answer is already on its way).
std::string model_of(const json& body) {
    if (body.is_object() && body.contains("model") && body["model"].is_string()) {
        return body["model"].get<std::string>();
    }
    return "";
}

// The request body of /ask and /ask/stream: `prompt` (string) is required, `system` and `model` are optional
// strings, `timeout_ms` an optional integer. Returns the 400 message, or "" when the body is fine -- the
// handlers used to read `model` with body.value(), which throws (so answers 500) on a non-string.
std::string ask_body_error(const json& body) {
    if (body.is_discarded() || !body.is_object() || !body.contains("prompt") || !body["prompt"].is_string()) {
        return "invalid request: 'prompt' (string) is required";
    }
    for (const char* field : {"system", "model", "project"}) {
        if (body.contains(field) && !body[field].is_string()) {
            return std::string("invalid request: '") + field + "' must be a string";
        }
    }
    if (body.contains("confirm_rule") && !body["confirm_rule"].is_boolean()) {
        return "invalid request: 'confirm_rule' must be true or false";
    }
    if (body.contains("timeout_ms") && !body["timeout_ms"].is_number_integer()) {
        return "invalid request: 'timeout_ms' must be an integer";
    }
    if (body.contains("fallback")) {
        const auto& list = body["fallback"];
        if (!list.is_array() || list.size() >= ai_desktop::fallback::kMaxChain) {
            return "invalid request: 'fallback' must be a list of at most 7 model names";
        }
        for (const auto& name : list) {
            if (!name.is_string() || name.get<std::string>().empty() ||
                !ai_desktop::fallback::chain_error(name.get<std::string>()).empty() ||
                name.get<std::string>().find(',') != std::string::npos) {
                return "invalid request: 'fallback' must be a list of at most 7 model names";
            }
        }
    }
    return "";
}

void record_usage(const std::string& model, bool stream, Clock::time_point started, bool ok,
                  const std::string& error_kind, long prompt_tokens, long completion_tokens,
                  const std::string& fallback_from = "", const std::vector<std::string>& profile_files = {}) {
    try {
        ai_desktop::usage::Event event;
        event.ts = ai_desktop::usage::now_iso8601();
        event.source = "ai-desktop";
        event.provider = ai_desktop::models::resolve(model).provider;
        // The client's model name goes through the same bounds POST
        // /usage/events enforces, so the log holds short identifiers only.
        event.model = ai_desktop::usage::normalize_name(model, ai_desktop::usage::kMaxNameLength);
        event.stream = stream;
        event.ok = ok;
        event.error_kind = ok ? "" : error_kind;
        event.fallback_from = ai_desktop::usage::normalize_name(fallback_from, ai_desktop::usage::kMaxNameLength);
        for (const auto& name : profile_files) {
            event.profile += (event.profile.empty() ? "" : ",") + name;
        }
        event.prompt_tokens = prompt_tokens < 0 ? 0 : prompt_tokens;
        event.completion_tokens = completion_tokens < 0 ? 0 : completion_tokens;
        event.duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
        std::string error;
        if (!ai_desktop::usage::Store::for_config_dir().append(event, &error)) {
            std::cerr << "ai-desktop: usage event not recorded: " << error << "\n";
        }
    } catch (const std::exception& e) {
        std::cerr << "ai-desktop: usage event not recorded: " << e.what() << "\n";
    } catch (...) {
        std::cerr << "ai-desktop: usage event not recorded\n";
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// Event-Bus (vereinfacht für ersten Schritt)
// ---------------------------------------------------------------------------
static std::vector<std::string> event_log;
static std::mutex               event_mutex;
static std::atomic<bool>        running{true};

void push_event(const std::string& type,
                const std::string& agent,
                const std::string& message) {
    json ev;
    ev["type"]    = type;
    ev["agent"]   = agent;
    ev["message"] = message;
    ev["ts"]      = static_cast<long>(std::time(nullptr));

    std::lock_guard<std::mutex> lk(event_mutex);
    event_log.push_back(ev.dump());
    std::cout << "[" << agent << "] " << message << "\n" << std::flush;
}

// ---------------------------------------------------------------------------
// ai.nvim provider contract (/health, /ask, /ask/stream)
// ---------------------------------------------------------------------------
void send_json_error(httplib::Response& res, int status, const std::string& message) {
    ai_desktop::api::send_error(res, status, message);
}

// ---------------------------------------------------------------------------
// Cross-origin protection: the server binds 127.0.0.1 only, but that alone
// does not stop an arbitrary web page open in the same browser from firing
// fetch()/XHR requests at it -- a browser happily lets JS on any origin talk
// to localhost, and (for POST bodies whose Content-Type doesn't trigger a
// CORS preflight, e.g. "text/plain" carrying JSON-shaped text, which every
// handler here parses regardless of the declared Content-Type) that request
// still executes server-side even without a wildcard Access-Control-Allow-
// Origin response header -- that header only controls whether the page can
// *read* the response, not whether the request happens at all. A browser
// cannot forge or suppress its own Origin header on a cross-origin request
// though, so rejecting any request whose Origin doesn't match this server's
// own origin closes that gap without requiring a shared secret on ai.nvim's
// side: curl-based clients (ai.nvim's ai-desktop.lua, plain `curl`) send no
// Origin header at all and are unaffected, and the dashboard's own JS is
// always same-origin.
// ---------------------------------------------------------------------------
// The port is configurable (AI_DESKTOP_PORT / --port, needed by the desktop app's
// sidecar), so the allowed origins follow the port the server really listens
// on instead of a hardcoded 8080.
constexpr int kDefaultPort = 8080;
int g_port = kDefaultPort;

// ---------------------------------------------------------------------------
// The family: hub.json in the config folder says that ai-desktop runs, on which
// port and as which instance (src/family.hpp). Written once the port is bound,
// removed when the server ends -- also on Ctrl+C, closing the console window or
// SIGTERM, which stop the server instead of killing the process.
// ---------------------------------------------------------------------------
#ifndef AI_DESKTOP_VERSION
#define AI_DESKTOP_VERSION "0.0.0"
#endif

// New with every start; set before the server takes requests, read-only afterwards.
std::string g_instance = ai_desktop::family::new_instance();
std::filesystem::path g_family_dir;
httplib::Server* g_server = nullptr;
// The control secret of the jobs (docs/JOBS.md) and its folder; set before the server takes requests (empty: no
// secret in force, POST /jobs answers 503), read-only afterwards.
std::string g_control_secret;
std::filesystem::path g_secret_dir;

void leave_family() {
    // The agents' process trees end, the git worktrees of their runs go (a commit on no remote stays on its branch).
    ai_desktop::jobs_api::shutdown();
    ai_desktop::schedule_api::shutdown();
    if (!g_family_dir.empty()) {
        ai_desktop::family::remove_record(g_family_dir, g_instance);
    }
    if (!g_secret_dir.empty()) {
        ai_desktop::control_secret::remove_if_ours(g_secret_dir, g_control_secret);
    }
}

#ifdef _WIN32
// Runs on a thread of its own. For a closed window or a logoff Windows ends the process when this returns, so
// the record goes here, not only after listen() returned.
BOOL WINAPI on_console_event(DWORD) {
    leave_family();
    if (g_server) g_server->stop();
    return TRUE;
}
#endif

void stop_on_signals(httplib::Server& svr) {
    g_server = &svr;
#ifdef _WIN32
    SetConsoleCtrlHandler(on_console_event, TRUE);
#else
    // Blocked here, before the threads of the server start (they inherit the mask), and taken by one thread.
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, nullptr);
    std::thread([set]() {
        int signal = 0;
        sigwait(&set, &signal);
        leave_family();
        if (g_server) g_server->stop();
    }).detach();
#endif
}

// The port is this server's alone. cpp-httplib's default lets a second server bind it as well (SO_REUSEADDR on
// Windows, where the SO_EXCLUSIVEADDRUSE set after it then fails; SO_REUSEPORT elsewhere): two servers took turns
// at the requests, and the second wrote over the hub.json of the first. SO_EXCLUSIVEADDRUSE alone on Windows;
// SO_REUSEADDR alone elsewhere, which only allows a restart while old connections wait in TIME_WAIT.
void exclusive_port(socket_t sock) {
    int yes = 1;
#ifdef _WIN32
    setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof(yes));
#else
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const void*>(&yes), sizeof(yes));
#endif
}

// A new control secret for this run, readable by the user only; after the bind, like hub.json, so that a second
// start whose port is taken does not replace the secret of the server that holds it. Without it the server still
// runs; POST /jobs then answers 503.
void write_control_secret() {
    // The folder of hub.json (never the old loomAI folder config.json may still use): a caller finds both together.
    const std::filesystem::path dir = ai_desktop::family::config_dir();
    if (dir.empty()) {
        std::cerr << "ai-desktop: no config folder for the control secret; jobs from other apps are off\n";
        return;
    }
    std::string secret = ai_desktop::control_secret::generate();
    if (secret.empty()) {
        std::cerr << "ai-desktop: no random source for the control secret; jobs from other apps are off\n";
        return;
    }
    if (const auto error = ai_desktop::control_secret::write(dir, secret); !error.empty()) {
        std::cerr << "ai-desktop: " << error << "; jobs from other apps are off\n";
        return;
    }
    g_control_secret = std::move(secret);
    g_secret_dir = dir;
}

void announce_to_family(httplib::Server& svr) {
    stop_on_signals(svr);
    write_control_secret();
    ai_desktop::family::HubRecord record;
    record.port = g_port;
    record.pid = ai_desktop::family::current_pid();
    record.version = AI_DESKTOP_VERSION;
    record.instance = g_instance;
    const std::filesystem::path dir = ai_desktop::family::config_dir();
    std::string error = "no config folder (APPDATA / HOME unset; set AI_DESKTOP_CONFIG_DIR)";
    if (!dir.empty() && ai_desktop::family::write_record(dir, record, &error)) {
        g_family_dir = dir;
        std::cout << "Family:    " << ai_desktop::family::record_path(dir).u8string() << " (port, instance)\n";
    } else {
        // The server works without it; the other apps of the family just do not find it.
        std::cerr << "ai-desktop: the other apps of the family will not find this server: " << error << "\n";
    }
}

// The control secret (a program of the person) or a session token (the dashboard): docs/JOBS.md, "Threat model".
bool has_proof(const httplib::Request& req) {
    const std::string authorization = req.get_header_value("Authorization");
    return ai_desktop::control_secret::matches(authorization, g_control_secret) ||
           ai_desktop::session::token_matches(authorization);
}

// The profile of the project a request names (src/profile.hpp), nothing without one. Unlike the rest of /ask it reads
// files of the person, and 127.0.0.1 is shared by every account of the machine: so it wants a proof. The profile of a
// project in a private area goes to local models only.
ai_desktop::config::Status profile_of(const httplib::Request& req, const json& body, const std::string& model,
                                      const std::vector<std::string>& chain, ai_desktop::profile::Profile& out) {
    const std::string project = body.value("project", "");
    if (project.empty()) {
        return {};
    }
    if (!has_proof(req)) {
        return {401, "'project' reads files of the person: the control secret or a session of the dashboard is required"};
    }
    if (const auto st = ai_desktop::profile::load(project, out); !st.ok()) {
        return st;
    }
    if (ai_desktop::profile::is_private(project) && !stays_here(model, chain)) {
        return {403, "the project is in a private area: its profile goes to local models only"};
    }
    return {};
}

// Says once per route and start that a program asks without a proof (setting `ask_proof` = "warn").
void warn_without_proof(const std::string& path) {
    static std::mutex mutex;
    static std::set<std::string> said;
    std::lock_guard<std::mutex> lock(mutex);
    if (said.insert(path).second) {
        std::cerr << "ai-desktop: POST " << path
                  << " without the control secret or a session of the dashboard; it is answered for now, and refused "
                     "with the setting ask_proof = require (docs/JOBS.md)\n"
                  << std::flush;
    }
}

bool stdout_is_console() {
#ifdef _WIN32
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

bool is_allowed_origin(const std::string& origin) {
    const std::string port = std::to_string(g_port);
    return origin == "http://127.0.0.1:" + port || origin == "http://localhost:" + port;
}

// Parses a TCP port; returns 0 for anything that is not a plain 1..65535.
int parse_port(const std::string& text) {
    if (text.empty() || text.size() > 5) {
        return 0;
    }
    for (char c : text) {
        if (c < '0' || c > '9') {
            return 0;
        }
    }
    int value = std::stoi(text);
    return (value >= 1 && value <= 65535) ? value : 0;
}

// The Windows console defaults to a legacy code page, so the UTF-8 this server
// writes (umlauts, dashes in the status lines) shows up as mojibake. Switching
// the output code page fixes that for the process; it never touches the
// user's console settings afterwards.
void use_utf8_console() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}

// ---------------------------------------------------------------------------
// Simulation agent (a placeholder until a real LLM agent runs). Its texts are
// English, as the rest of the events are; the agent names are the ids of the
// dashboard's cards (dot-<agent>, msg-<agent> in dashboard/index.html).
// ---------------------------------------------------------------------------
void run_simulation_agent() {
    using namespace std::chrono_literals;

    // A sleep that ends when the server does: `ai-desktop stop` must not wait for the rest of the story.
    const auto nap = [](std::chrono::seconds length) {
        const auto until = std::chrono::steady_clock::now() + length;
        while (running && std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(100ms);
        }
        return running.load();
    };

    if (!nap(1s)) return;
    push_event("agent_status", "Planner",
               "ai-desktop started — looking at the project structure...");

    if (!nap(3s)) return;
    push_event("agent_status", "Planner",
               "Project structure found: src/, agents/, containers/");

    if (!nap(2s)) return;
    push_event("agent_status", "Executor",
               "Checking for a container runtime (Podman)...");

    if (!nap(2s)) return;
    push_event("agent_status", "Executor",
               "Podman rootless available — ready for a sandbox");

    if (!nap(2s)) return;
    push_event("decision_point", "Planner",
               "Shall I start the first agent container now?");

    if (!nap(6s)) return;
    push_event("agent_status", "Executor",
               "Waiting for the human's decision...");
}

// ---------------------------------------------------------------------------
// ai-desktop-tray (Windows): the same server, built for the GUI subsystem, so it has no console window. Its output
// goes to <config dir>/server.log, an error before the tray icon exists to a message box, and the icon is how it is
// seen and ended (src/tray.hpp, docs/PROCESSES.md). ai-desktop.exe stays the program of the terminal.
// ---------------------------------------------------------------------------
#ifdef AI_DESKTOP_TRAY
constexpr bool kTray = true;

// stdout and stderr into the log of this run (the last run's goes to server.log.old). Without a config folder the
// output is lost, as it would be in a console nobody looks at; the server runs anyway.
bool g_logging_to_file = false;

// One line at the end of server.log, for an error before log_to_file(); the folder is not made for it.
void append_to_log(const std::string& line) {
    const std::filesystem::path dir = ai_desktop::family::config_dir();
    if (dir.empty()) return;
    if (FILE* file = _wfopen(ai_desktop::tray_text::log_path(dir).c_str(), L"a")) {
        std::fputs((line + "\n").c_str(), file);
        std::fclose(file);
    }
}

void log_to_file() {
    g_logging_to_file = true;
    const std::filesystem::path dir = ai_desktop::family::config_dir();
    if (dir.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path log = ai_desktop::tray_text::log_path(dir);
    ai_desktop::tray_text::rotate_log(log);
    if (_wfreopen(log.c_str(), L"a", stdout)) setvbuf(stdout, nullptr, _IONBF, 0);
    if (_wfreopen(log.c_str(), L"a", stderr)) setvbuf(stderr, nullptr, _IONBF, 0);
}

void open_log() {
    const std::filesystem::path log = ai_desktop::tray_text::log_path(ai_desktop::family::config_dir());
    ShellExecuteW(nullptr, L"open", log.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
#else
constexpr bool kTray = false;
#endif

// An error that ends the start: to stderr, and in ai-desktop-tray also into a message box (it has no console).
int fail(const std::string& message, int code) {
    std::cerr << "ai-desktop: " << message << "\n" << std::flush;
#ifdef AI_DESKTOP_TRAY
    // Before log_to_file() stderr leads nowhere (a GUI program): the line goes to the end of server.log as it is, not
    // rotated, as that file may be the running server's.
    if (!g_logging_to_file) append_to_log("ai-desktop: " + message);
    // Not in the tests (AI_DESKTOP_NO_DIALOG, a value other than "" and "0"): a message box would wait for a click
    // no one makes.
    const char* no_dialog = std::getenv("AI_DESKTOP_NO_DIALOG");
    if (!no_dialog || !*no_dialog || std::string(no_dialog) == "0") ai_desktop::tray::show_error(message);
#endif
    return code;
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
// Validators for the dashboard files. cpp-httplib sends no ETag, Last-Modified or Cache-Control for a mount point, so a
// browser fetched every file in full on every load. The files have no hash in their names (no build step), so they
// are not cached for long: `Cache-Control: no-cache` lets a browser keep a copy but ask first, and the weak ETag
// (size and modification time of the file, no read of it) lets the answer be a 304. True when the request was
// answered (304); otherwise the headers are set and the static file goes out as before. Not a file of the dashboard
// (an API route, a missing file, a path out of the folder): nothing is touched.
static bool dashboard_not_modified(const httplib::Request& req, httplib::Response& res, const std::string& dir) {
    if (req.method != "GET" && req.method != "HEAD") return false;
    if (req.path.empty() || req.path[0] != '/' || req.path.find("..") != std::string::npos ||
        req.path.find('\\') != std::string::npos) {
        return false;
    }
    const std::string sub = req.path.back() == '/' ? req.path + "index.html" : req.path;
    std::error_code ec;
    // `dir / rel` is `rel` alone when `rel` is absolute ("//etc/passwd" leaves "etc/passwd" rooted after the first
    // slash is cut, "/C:/x" is a drive path on Windows): such a path names a file that is not the dashboard's.
    const std::filesystem::path rel = sub.substr(1);
    if (rel.empty() || rel.has_root_name() || rel.has_root_directory()) return false;
    const std::filesystem::path file = std::filesystem::path(dir) / rel;
    if (!std::filesystem::is_regular_file(file, ec) || ec) return false;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec) return false;
    const auto stamp = std::filesystem::last_write_time(file, ec).time_since_epoch().count();
    if (ec) return false;
    std::ostringstream tag;
    tag << "W/\"" << std::hex << size << "-" << (stamp < 0 ? -stamp : stamp) << "\"";
    res.set_header("ETag", tag.str());
    res.set_header("Cache-Control", "no-cache");
    const std::string seen = req.get_header_value("If-None-Match");
    if (!seen.empty() && (seen == "*" || seen.find(tag.str()) != std::string::npos)) {
        res.status = 304;
        return true;
    }
    return false;
}

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    // ai-desktop-tray only: --background starts it without opening the dashboard (`ai-desktop start`, a hub that
    // opens the page itself); without it a start opens the dashboard, as a click on the Start menu link should.
#ifdef AI_DESKTOP_TRAY
    const auto background_flag = std::remove(args.begin(), args.end(), std::string("--background"));
    const bool background = background_flag != args.end();
    args.erase(background_flag, args.end());
#endif
    {
        // `ai-desktop start|stop|status|open|--version|--help ...` (src/cli.hpp); no command or only --port is the server.
        const ai_desktop::cli::Parsed parsed = ai_desktop::cli::parse(args);
        if (parsed.command == ai_desktop::cli::Command::Invalid) {
            return fail(parsed.error + " (ai-desktop --help)", ai_desktop::cli::kExitUsage);
        }
        if (parsed.command != ai_desktop::cli::Command::Serve) {
            if (kTray) {
                return fail("ai-desktop-tray is the server only; the commands are those of ai-desktop.exe in a terminal",
                            ai_desktop::cli::kExitUsage);
            }
            return ai_desktop::cli::run(parsed, ai_desktop::cli::own_executable(argv[0]), AI_DESKTOP_VERSION);
        }
    }
    use_utf8_console();

    // Port: --port N wins over AI_DESKTOP_PORT, default 8080 (what ai.nvim expects).
    // An empty AI_DESKTOP_PORT counts as unset (a common way to "clear" a variable),
    // but an explicit empty --port is a mistake and must not silently fall back
    // to the default.
    std::string port_text;
    bool have_port = false;
    bool port_argument = false;  // --port given on this start, not only AI_DESKTOP_PORT of the environment
    if (const char* env_port = ai_desktop::legacy::env("AI_DESKTOP_PORT")) {
        port_text = env_port;
        have_port = true;
    }
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--port" && i + 1 < args.size()) {
            port_text = args[++i];
            have_port = true;
            port_argument = true;
        } else if (arg.rfind("--port=", 0) == 0) {
            port_text = arg.substr(7);
            have_port = true;
            port_argument = true;
        } else {
            return fail("unknown argument '" + arg + "' (supported: --port N)", 2);
        }
    }
    if (have_port) {
        g_port = parse_port(port_text);
        if (g_port == 0) {
            return fail("invalid port '" + port_text + "' (expected 1-65535)", 2);
        }
    }
#ifdef AI_DESKTOP_TRAY
    // A second start of ai-desktop-tray (the Start menu link clicked again): the server of this config folder runs
    // already, so the click means "show me the dashboard", not "port taken". A --port of this start that is not the
    // running server's is a conflict: opening the other one would hide that this start did not happen. Only --port:
    // AI_DESKTOP_PORT is the environment of every start, not a wish of this one (a server started with another
    // --port is still the one to open). The exit code of this start when that server runs, nothing when none runs.
    const auto already_running = [&]() -> std::optional<int> {
        const int running = ai_desktop::cli::open_if_running(!background, port_argument ? g_port : 0);
        if (running == 0) return std::nullopt;
        if (!port_argument || running == g_port) return 0;
        return fail("the server of this config folder runs on port " + std::to_string(running) + " already, not on " +
                        std::to_string(g_port) + "; quit it from its tray icon (or: ai-desktop stop) and start again",
                    1);
    };
    // Before the log moves: that file is the running server's.
    if (const auto code = already_running()) return *code;
    log_to_file();
#endif
    const std::string base = "http://127.0.0.1:" + std::to_string(g_port);

    // The dashboard lies next to the program, not in the working directory, so the
    // server starts from any folder; AI_DESKTOP_DASHBOARD_DIR points it elsewhere
    // (the desktop app's sidecar, the tests).
    const std::string dashboard_dir = ai_desktop::paths::dashboard_dir(
        ai_desktop::legacy::env("AI_DESKTOP_DASHBOARD_DIR"), ai_desktop::paths::exe_dir());
    if (dashboard_dir.empty()) {
        return fail("the folder of the program is unknown or cannot be named in the system's code page, so the "
                    "dashboard is not found; set AI_DESKTOP_DASHBOARD_DIR.", 1);
    }

    std::cout << "=== ai-desktop Framework ===\n";
    // The link with the console's ticket logs the dashboard in (src/session.hpp); only a console shows it, a file
    // that stdout was sent to gets the plain address.
    std::cout << "Dashboard: " << base << "/";
    if (stdout_is_console()) {
        if (const std::string ticket = ai_desktop::session::console_ticket(); !ticket.empty()) {
            std::cout << "#ticket=" << ticket;
        }
    }
    std::cout << "\n";
    std::cout << "SSE:       " << base << "/events\n";
    std::cout << "Health:    " << base << "/health\n";
    std::cout << "Ask:       POST " << base << "/ask\n";
    std::cout << "Stream:    POST " << base << "/ask/stream\n";
    std::cout << "Jobs:      POST " << base << "/jobs (family apps, with the control secret; docs/JOBS.md)\n";
    std::cout << "Usage:     " << base << "/usage (metadata only, usage.jsonl in the config folder)\n";
    // Ollama itself is not asked here: the server must listen even when the answer, or only the address of the host,
    // takes long. GET /health says which model is used and whether it is installed.
    const bool model_chosen =
        ai_desktop::config::settings_json()["default_model"].value("source", "default") != "default";
    std::cout << "Ollama:    " << ai_desktop::ollama::host() << " (model default: "
               << (model_chosen ? ai_desktop::config::effective("default_model") : "chosen by what is installed")
               << ")\n";
    std::cout << "OpenAI:    "
               << (ai_desktop::openai::configured() ? "configured" : "not configured (OPENAI_API_KEY unset)")
               << "\n";
    std::cout << "Anthropic: "
               << (ai_desktop::anthropic::configured() ? "configured"
                                                    : "not configured (ANTHROPIC_API_KEY unset)")
               << "\n";
    std::cout << "Gemini:    "
               << (ai_desktop::gemini::configured() ? "configured" : "not configured (GEMINI_API_KEY unset)")
               << "\n";
    std::cout << "Herkunft:  Anfragen mit fremdem Origin-Header werden abgelehnt "
                  "(schuetzt vor einer bösartigen Webseite im selben Browser)\n";
    std::cout << (kTray ? "Stoppen:   Tray-Symbol > Beenden, oder ai-desktop stop\n\n" : "Stoppen:   Ctrl+C\n\n")
              << std::flush;

    ai_desktop::models::set_place_of(ai_desktop::ollama::place_of);
    httplib::Server svr;

    // Request bodies here are prompts and small JSON documents; a megabyte is
    // far more than any legitimate one, and bounds what a local client can make
    // the server buffer.
    svr.set_payload_max_length(1024 * 1024);

    // Every answer carries the policy of the dashboard: scripts and styles of this origin only (no inline
    // script, handler or style attribute), and Trusted Types refuse any string turned into HTML, so a line of
    // an event (foreign text: any local program may send one) can only ever become text. The icon is a data:
    // image, the picture of an image job a blob: (its route wants the session token, which an <img> cannot send).
    // httplib puts these on the response before the handler runs, static files included.
    svr.set_default_headers({
        {"Content-Security-Policy",
         "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data: blob:; "
         "connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'; "
         "object-src 'none'; require-trusted-types-for 'script'; trusted-types 'none'"},
        {"X-Content-Type-Options", "nosniff"},
        {"Referrer-Policy", "no-referrer"},
    });

    // Statische Dashboard-Dateien ausliefern
    if (!svr.set_mount_point("/", dashboard_dir)) {
        return fail("Dashboard-Verzeichnis '" + dashboard_dir + "' nicht gefunden!", 1);
    }

    // Reject any request whose Origin header names a foreign page before it
    // reaches a single route handler -- see is_allowed_origin()'s comment.
    // A top-level navigation (loading the dashboard itself) and every
    // non-browser client send no Origin header at all, so those still pass.
    svr.set_pre_routing_handler([dashboard_dir](const httplib::Request& req, httplib::Response& res) {
        // DNS rebinding: a page under a name of its own that resolves to 127.0.0.1 is same-origin to the browser
        // and sends no Origin on a GET, so it could read /settings, /usage or /keys. A browser always names the
        // host it asked for; only this server's own names pass. A program that sends no Host at all (HTTP/1.0)
        // is no browser and passes; the routes of the jobs want a Host even so (jobs_api.cpp).
        const std::string host = req.get_header_value("Host");
        if (!host.empty() && !ai_desktop::jobs_api::is_own_host(host, g_port)) {
            send_json_error(res, 403, "unknown host");
            return httplib::Server::HandlerResponse::Handled;
        }
        std::string origin = req.get_header_value("Origin");
        if (!origin.empty() && !is_allowed_origin(origin)) {
            send_json_error(res, 403, "cross-origin request blocked");
            return httplib::Server::HandlerResponse::Handled;
        }
        // Pages are kept out above; programs are not (any of them can send the dashboard's Origin, and 127.0.0.1 is
        // shared by every account of the machine). A route with an effect, or one that reads jobs or settings,
        // wants the control secret or a session token of the dashboard (src/session.hpp).
        if (ai_desktop::session::needs_proof(req.method, req.path) && !has_proof(req)) {
            send_json_error(res, 401, "a session of the dashboard or the control secret of ai-desktop is required");
            return httplib::Server::HandlerResponse::Handled;
        }
        // The routes ai.nvim uses: by the setting `ask_proof` a request without a proof is refused, or answered and
        // named in the log, once per route, so that a program that sends none is found before it is locked out.
        if (ai_desktop::session::is_ask_route(req.method, req.path) && !has_proof(req)) {
            if (ai_desktop::config::ask_proof_required()) {
                send_json_error(res, 401,
                                "the control secret of ai-desktop or a session of the dashboard is required "
                                "(setting ask_proof)");
                return httplib::Server::HandlerResponse::Handled;
            }
            warn_without_proof(req.path);
        }
        // The dashboard files: a validator and "ask before you reuse", or 304 for a copy that is still current.
        if (dashboard_not_modified(req, res, dashboard_dir)) return httplib::Server::HandlerResponse::Handled;
        return httplib::Server::HandlerResponse::Unhandled;
    });

    // Management API (models, settings, keys, custom models) for the dashboard
    // and the desktop app; the ai.nvim contract below stays as it is.
    ai_desktop::api::register_routes(svr);

    // Jobs from the family apps (docs/JOBS.md); the control secret is written after the bind (announce_to_family).
    ai_desktop::jobs_api::Hooks job_hooks;
    job_hooks.port = g_port;
    job_hooks.secret = &g_control_secret;
    job_hooks.run = [](const std::string& prompt, const std::string& system, const std::string& model,
                       const ai_desktop::jobs_api::OnDelta& on_delta, const ai_desktop::Stop& stop) {
        const auto started = Clock::now();
        std::string error = route_ask_stream(prompt, system, model, default_timeout_for(model), on_delta, false, &stop);
        const bool stopped = !error.empty() && stop.stopped();
        if (stopped) {
            error = ai_desktop::kStopped;
        }
        record_usage(model, true, started, error.empty(), stopped ? "cancelled" : error_kind_for(error), 0, 0);
        return error;
    };
    job_hooks.event = push_event;
    job_hooks.usage = [](const std::string& provider, const std::string& model, bool ok, long input_tokens,
                         long output_tokens, long duration_ms) {
        ai_desktop::usage::Event event;
        event.ts = ai_desktop::usage::now_iso8601();
        event.source = "ai-desktop";
        event.provider = provider;
        event.model = ai_desktop::usage::normalize_name(model, ai_desktop::usage::kMaxNameLength);
        event.stream = true;
        event.ok = ok;
        event.error_kind = ok ? "" : "backend_error";
        event.prompt_tokens = input_tokens < 0 ? 0 : input_tokens;
        event.completion_tokens = output_tokens < 0 ? 0 : output_tokens;
        event.duration_ms = duration_ms;
        std::string error;
        if (!ai_desktop::usage::Store::for_config_dir().append(event, &error)) {
            std::cerr << "ai-desktop: usage event not recorded: " << error << "\n";
        }
    };
    job_hooks.show = [](const std::string& job_id) { ai_desktop::foreground::show_job(g_port, job_id); };
    ai_desktop::jobs_api::register_routes(svr, std::move(job_hooks));

    // Scheduled runs (docs/SCHEDULE.md): off until the person turns them on; the clock is read after the bind.
    ai_desktop::schedule_api::Hooks schedule_hooks;
    schedule_hooks.port = g_port;
    schedule_hooks.event = push_event;
    schedule_hooks.ask = [](const ai_desktop::models::Route& route, const std::string& model, const std::string& prompt,
                            const std::string& system, const ai_desktop::Stop& stop) {
        const auto started = Clock::now();
        // The answer comes in one piece, so nothing arrives while the model writes: the time limit of a run holds.
        const int timeout_ms = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(ai_desktop::schedule::kMaxRun).count());
        const auto result = backend_for(route.provider).ask(route, prompt, system, timeout_ms, &stop);
        record_usage(model, false, started, result.ok,
                     stop.stopped() ? "cancelled" : error_kind_for(result.error_message), result.prompt_tokens,
                     result.completion_tokens);
        return ai_desktop::schedule::Answer{result.ok, result.text, result.error_message, result.prompt_tokens,
                                            result.completion_tokens};
    };
    ai_desktop::schedule_api::register_routes(svr, std::move(schedule_hooks));

    // The login of the dashboard (src/session.hpp). {ticket} -> {token}: the page trades the ticket of its address
    // for a session token. Without a ticket, the control secret gets a token too (a program of the person, the tests).
    svr.Post("/session", [](const httplib::Request& req, httplib::Response& res) {
        std::string token;
        const json body = json::parse(req.body, nullptr, false);
        if (body.is_object() && body.contains("ticket") && body["ticket"].is_string()) {
            token = ai_desktop::session::redeem(body["ticket"].get<std::string>());
        } else if (ai_desktop::control_secret::matches(req.get_header_value("Authorization"), g_control_secret)) {
            token = ai_desktop::session::new_token();
        }
        if (token.empty()) {
            send_json_error(res, 401, "the ticket is unknown, used or expired; open the dashboard from ai-desktop again");
            return;
        }
        res.set_header("Cache-Control", "no-store");
        res.set_content(json{{"token", token}}.dump(), "application/json");
    });

    // A one-time ticket for a program with the control secret, which opens the dashboard at
    // http://127.0.0.1:<port>/#ticket=<ticket> (the hub's tile, the dashboard link of a family app).
    svr.Post("/session/ticket", [](const httplib::Request& req, httplib::Response& res) {
        if (!ai_desktop::control_secret::matches(req.get_header_value("Authorization"), g_control_secret)) {
            send_json_error(res, 401, "the control secret of ai-desktop is required");
            return;
        }
        const std::string ticket = ai_desktop::session::new_ticket();
        if (ticket.empty()) {
            send_json_error(res, 503, "no random source for a ticket");
            return;
        }
        res.set_header("Cache-Control", "no-store");
        res.set_content(json{{"ticket", ticket},
                             {"expires_in", static_cast<long>(ai_desktop::session::kTicketLifetime.count())}}
                            .dump(),
                        "application/json");
    });

    // The end of the server for `ai-desktop stop`: the control secret only, like a job. The answer goes out first.
    svr.Post("/shutdown", [&svr](const httplib::Request& req, httplib::Response& res) {
        if (!ai_desktop::control_secret::matches(req.get_header_value("Authorization"), g_control_secret)) {
            send_json_error(res, 401, "the control secret of ai-desktop is required");
            return;
        }
        res.set_content("{\"ok\":true}", "application/json");
        std::thread([&svr]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            leave_family();
            svr.stop();
        }).detach();
    });

    // SSE-Endpoint: Browser verbindet sich hier und empfängt live Events
    svr.Get("/events", [](const httplib::Request&, httplib::Response& res) {
        res.set_header("Cache-Control", "no-cache");
        res.set_header("X-Accel-Buffering", "no");

        res.set_chunked_content_provider(
            "text/event-stream",
            [](size_t, httplib::DataSink& sink) {
                std::string data;
                {
                    std::lock_guard<std::mutex> lk(event_mutex);
                    if (!event_log.empty()) {
                        data = "data: " + event_log.front() + "\n\n";
                        event_log.erase(event_log.begin());
                    }
                }

                if (!data.empty()) {
                    sink.write(data.c_str(), data.size());
                } else {
                    // Heartbeat damit die Verbindung offen bleibt
                    std::string hb = ": heartbeat\n\n";
                    sink.write(hb.c_str(), hb.size());
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
                return running.load();
            }
        );
    });

    // Decision-Endpoint: Browser schickt hier die Human-Antwort rein
    svr.Post("/decision", [](const httplib::Request& req,
                              httplib::Response& res) {
        auto body = json::parse(req.body, nullptr, false);
        if (body.is_discarded() || !body.is_object()) {
            res.status = 400;
            res.set_content("{\"error\":\"invalid json\"}", "application/json");
            return;
        }
        // The id is the timestamp of the decision point, which the dashboard sends back as the number it got; a
        // string is taken too. Anything else (or a missing field) is "unknown" instead of an exception (HTTP 500).
        std::string id  = "unknown";
        if (body.contains("id") && body["id"].is_string()) {
            id = body["id"].get<std::string>();
        } else if (body.contains("id") && body["id"].is_number()) {
            id = body["id"].dump();
        }
        std::string ans = body.contains("answer") && body["answer"].is_string() ? body["answer"].get<std::string>() : "unknown";
        push_event("decision_answer", "human",
                   "Decision [" + id + "] -> " + ans);
        res.set_content("{\"ok\":true}", "application/json");
    });

    // Health-Endpoint: billiger "läuft und kann annehmen"-Check für
    // ai.nvim/andere Clients (Aufgabe A)
    svr.Get("/health", [](const httplib::Request&, httplib::Response& res) {
        json body;
        body["status"] = "ready";
        body["model_router_ready"] = true;
        // Presence-only, like everywhere else in this project -- never the
        // key values themselves. Lets a manual `curl /health` (see the
        // ai.nvim live-testing-plan) see which cloud backends are even
        // worth trying without guessing from an /ask error message.
        body["backends"] = {{std::string(ai_desktop::providers::kLocal), true}};
        for (const auto& cloud : ai_desktop::providers::cloud()) {
            body["backends"][cloud.name] = !ai_desktop::secrets::get(cloud.key_name).empty();
        }
        // A key that is present is not yet a key that works: the last model listing's failures (a 401 for a
        // revoked key, an Ollama that is down), from the cache only, so this check stays cheap.
        body["catalog_errors"] = ai_desktop::catalog::cached_errors();
        // The fallback chain and the backends that sit out a cooldown (src/fallback.hpp).
        body["fallback"] = {
            {"chain", ai_desktop::fallback::parse_chain(ai_desktop::config::effective("fallback_chain"))},
            {"cooldown_s", ai_desktop::config::fallback_cooldown_seconds()},
            {"cooling", ai_desktop::fallback::shared().status(ai_desktop::fallback::Clock::now())},
        };
        // The model a request without "model" goes to, and whether Ollama has it (null: Ollama not reachable).
        // Not installed means every such request ends in an Ollama error, which is worth seeing before asking.
        {
            const auto model = ai_desktop::ollama::default_model_info();
            body["default_model"] = {{"name", model.name},
                                     {"source", model.source},
                                     {"installed", model.installed < 0 ? json(nullptr) : json(model.installed == 1)}};
        }
        // Who answers: the same app, version and instance as hub.json, so a client of the family can tell
        // that the server on this port is the one the file names.
        body["app"] = ai_desktop::family::kApp;
        // "ok", "unreadable" or "reset" (config.hpp, Trouble); the reason names a path, so only GET /settings has it.
        body["settings_state"] = ai_desktop::config::trouble_name(ai_desktop::config::trouble().state);
        body["version"] = AI_DESKTOP_VERSION;
        body["instance"] = g_instance;
        res.set_content(body.dump(), "application/json");
    });

    // Non-Streaming Ask-Endpoint für ai.nvim's M.ask() (Aufgabe B).
    // route_ask() dispatcht per Modellname-Präfix an Ollama/OpenAI/
    // Anthropic/Gemini -- der HTTP-Kontrakt selbst ändert sich dadurch
    // nicht (kein neues Request-Feld nötig).
    svr.Post("/ask", [](const httplib::Request& req, httplib::Response& res) {
        const auto started = Clock::now();
        auto body = json::parse(req.body, nullptr, false);
        if (const auto error = ask_body_error(body); !error.empty()) {
            send_json_error(res, 400, error);
            record_usage(model_of(body), false, started, false, "invalid_request", 0, 0);
            return;
        }

        std::string prompt = body.value("prompt", "");
        std::string system = body.value("system", "");
        const auto asked   = by_rule(body, body.value("model", ""), chain_of(body));
        std::string model  = asked.model;
        const auto& chain  = asked.chain;
        int timeout_ms     = body.value("timeout_ms", default_timeout_for(model));
        if (!asked.refused.ok()) {
            json refused = {{"error", {{"message", asked.refused.refusal}}},
                            {"rule", ai_desktop::model_choice::refusal_json(asked.refused)}};
            res.status = 409;
            res.set_content(refused.dump(), "application/json");
            record_usage(model, false, started, false, "invalid_request", 0, 0);
            return;
        }
        if (const auto refusal = refused_by_settings(model, chain); !refusal.empty()) {
            send_json_error(res, 503, refusal);
            record_usage(model, false, started, false, error_kind_for(refusal), 0, 0);
            return;
        }
        ai_desktop::profile::Profile profile;
        if (const auto st = profile_of(req, body, model, chain, profile); !st.ok()) {
            send_json_error(res, st.http, st.message);
            record_usage(model, false, started, false, "invalid_request", 0, 0);
            return;
        }
        system = ai_desktop::profile::with_system(profile, system);
        ai_desktop::fallback::Outcome outcome;
        ai_desktop::AskResult result;
        if (chain.empty()) {
            result = route_ask(prompt, system, model, timeout_ms, /*whole_prompt=*/!profile.files.empty());
        } else {
            outcome = ai_desktop::fallback::run(
                chain, ai_desktop::fallback::shared(), ai_desktop::config::fallback_cooldown_seconds(),
                [] { return Clock::now(); }, nullptr,
                [&](const std::string& candidate) {
                    result = route_ask(prompt, system, candidate,
                                       body.value("timeout_ms", default_timeout_for(candidate)), /*whole_prompt=*/true);
                    return ai_desktop::fallback::Step{result.ok, result.error_message, false};
                },
                ai_desktop::catalog::context_length);
            result.error_message = outcome.error_message;
            model = outcome.model;
        }
        record_usage(model, false, started, result.ok, error_kind_for(result.error_message), result.prompt_tokens,
                     result.completion_tokens, first_failed(outcome.failed), profile.files);
        if (!result.ok) {
            send_json_error(res, 502, result.error_message);
            return;
        }

        json out;
        if (!chain.empty()) {
            out["model"] = model.empty() ? ai_desktop::ollama::default_model() : model;
            if (!outcome.failed.empty()) {
                out["fallback_from"] = attempts_json(outcome.failed);
            }
        }
        if (!profile.files.empty()) {
            out["profile"] = profile.files;
        }
        out["text"]     = result.text;
        out["provider"] = "ai_desktop";
        if (!result.stop_reason.empty()) {
            out["stop_reason"] = result.stop_reason;
        }
        out["usage"] = {
            {"prompt_tokens", result.prompt_tokens},
            {"completion_tokens", result.completion_tokens},
        };
        res.set_content(out.dump(), "application/json");
    });

    // Streaming Ask-Endpoint für ai.nvim's M.stream() (Aufgabe C). SSE mit
    // einem JSON-Objekt pro "data:"-Zeile; Fehler mitten im Stream werden
    // als reguläres SSE-Event gesendet statt die Verbindung roh abzureißen.
    svr.Post("/ask/stream", [](const httplib::Request& req, httplib::Response& res) {
        res.set_header("Cache-Control", "no-cache");
        res.set_header("X-Accel-Buffering", "no");

        const auto started = Clock::now();
        auto body = json::parse(req.body, nullptr, false);
        if (const auto error = ask_body_error(body); !error.empty()) {
            send_json_error(res, 400, error);
            record_usage(model_of(body), true, started, false, "invalid_request", 0, 0);
            return;
        }

        std::string prompt = body.value("prompt", "");
        std::string system = body.value("system", "");
        const auto asked   = by_rule(body, body.value("model", ""), chain_of(body));
        std::string model  = asked.model;
        const auto& chain  = asked.chain;
        int timeout_ms     = body.value("timeout_ms", default_timeout_for(model));
        const bool has_timeout = body.contains("timeout_ms");
        const int cooldown_s = ai_desktop::config::fallback_cooldown_seconds();
        // Sent as an event of the stream like every other failure: the clients read nothing else from this route.
        const std::string refusal = asked.refused.ok() ? refused_by_settings(model, chain) : asked.refused.refusal;
        ai_desktop::profile::Profile profile;
        if (refusal.empty()) {
            if (const auto st = profile_of(req, body, model, chain, profile); !st.ok()) {
                send_json_error(res, st.http, st.message);
                record_usage(model, true, started, false, "invalid_request", 0, 0);
                return;
            }
        }
        system = ai_desktop::profile::with_system(profile, system);

        res.set_chunked_content_provider(
            "text/event-stream",
            [prompt, system, model, timeout_ms, started, chain, has_timeout, cooldown_s,
             by_rule = asked.refused, refusal, files = profile.files](size_t, httplib::DataSink& sink) {
                auto write_event = [&sink](const json& payload) {
                    std::string data = "data: " + payload.dump() + "\n\n";
                    sink.write(data.c_str(), data.size());
                };

                // This callback runs outside cpp-httplib's own
                // request-routing try/catch (it executes while the response
                // body is being written, not while the handler above is
                // being routed) -- an exception escaping it is not caught
                // anywhere and crashes the whole process, not just this
                // request. Everything below is defensive because of that,
                // not because an exception is expected in the normal case.
                try {
                    std::string err;
                    std::string used = model;
                    std::string from;
                    if (!files.empty()) {
                        write_event(json{{"profile", files}});
                    }
                    if (!refusal.empty()) {
                        err = refusal;
                    } else if (chain.empty()) {
                        err = route_ask_stream(
                            prompt, system, model, timeout_ms,
                            [&](const std::string& delta) {
                                write_event(json{{"delta", delta}});
                            },
                            /*whole_prompt=*/!files.empty());
                    } else {
                        // Each try announces its model first (and the ones that failed before it); a model that
                        // failed after sending text ends the answer, since another one cannot continue it.
                        const auto outcome = ai_desktop::fallback::run(
                            chain, ai_desktop::fallback::shared(), cooldown_s, [] { return Clock::now(); },
                            [&](const std::string& candidate, const std::vector<ai_desktop::fallback::Attempt>& failed) {
                                json announce = {{"model", candidate.empty() ? ai_desktop::ollama::default_model() : candidate}};
                                if (!failed.empty()) {
                                    announce["fallback_from"] = attempts_json(failed);
                                }
                                write_event(announce);
                            },
                            [&](const std::string& candidate) {
                                bool delivered = false;
                                const auto message = route_ask_stream(
                                    prompt, system, candidate, has_timeout ? timeout_ms : default_timeout_for(candidate),
                                    [&](const std::string& delta) {
                                        delivered = true;
                                        write_event(json{{"delta", delta}});
                                    },
                                    /*whole_prompt=*/true);
                                return ai_desktop::fallback::Step{message.empty(), message, delivered};
                            },
                            ai_desktop::catalog::context_length);
                        err = outcome.ok ? "" : outcome.error_message;
                        used = outcome.model;
                        from = first_failed(outcome.failed);
                    }

                    if (!err.empty()) {
                        json failure = {{"error", {{"message", err}}}};
                        if (!by_rule.ok()) failure["rule"] = ai_desktop::model_choice::refusal_json(by_rule);
                        write_event(failure);
                    } else {
                        static const std::string done_event = "data: [DONE]\n\n";
                        sink.write(done_event.c_str(), done_event.size());
                    }
                    // The streaming clients report no token counts, so a
                    // streamed request is logged with zero tokens.
                    record_usage(used, true, started, err.empty(), error_kind_for(err), 0, 0, from, files);
                } catch (const std::exception& e) {
                    write_event(json{{"error", {{"message", std::string("ai-desktop: ") + e.what()}}}});
                    record_usage(model, true, started, false, "internal_error", 0, 0);
                } catch (...) {
                    write_event(json{{"error", {{"message", "ai-desktop: unknown internal error"}}}});
                    record_usage(model, true, started, false, "internal_error", 0, 0);
                }

                sink.done();
                return true;
            }
        );
    });

    // Bind first, then tell the family: a second start whose port is taken must not write over the hub.json of
    // the server that holds it. bind_to_port() returns false on a bind failure (e.g. port already in use)
    // instead of throwing -- an unchecked return made the process exit silently with no indication why, which
    // is exactly what happened during ModelRouter testing when a stray leftover instance still held the port.
    svr.set_socket_options(exclusive_port);
    if (!svr.bind_to_port("127.0.0.1", g_port)) {
#ifdef AI_DESKTOP_TRAY
        // Two starts close together (a double click on the desktop link): the other one has the port and writes its
        // hub.json right after its bind; then this click only opens its dashboard, as a later second start does.
        for (int i = 0; i < 20; ++i) {
            if (const auto code = already_running()) return *code;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
#endif
        return fail("failed to bind 127.0.0.1:" + std::to_string(g_port) + " (port already in use?)", 1);
    }
    announce_to_family(svr);
    // What an earlier ai-desktop left behind (a crash, a killed process): only now that the port is this server's.
    ai_desktop::jobs_api::sweep_worktrees();
    ai_desktop::jobs_api::sweep_images();
    ai_desktop::schedule_api::start();

#ifdef AI_DESKTOP_TRAY
    {
        ai_desktop::tray::Hooks hooks;
        hooks.port = g_port;
        hooks.open_dashboard = [] { ai_desktop::foreground::show_dashboard(g_port); };
        hooks.open_log = open_log;
        // Quit only stops the server: main() then ends the agents and takes hub.json away after listen() returns,
        // so the icon's thread is not blocked while the agents stop. At the end of the session Windows ends the
        // process soon after WM_ENDSESSION returns, so that cleanup runs there and then (as on_console_event).
        hooks.quit = [&svr] { svr.stop(); };
        hooks.end_session = [&svr] {
            leave_family();
            svr.stop();
        };
        if (!ai_desktop::tray::start(std::move(hooks))) {
            // No window for the icon: nothing would show that the server runs or end it.
            leave_family();
            return fail("cannot create the window of the tray icon; ai-desktop does not run unseen", 1);
        }
    }
    if (!background) ai_desktop::foreground::show_dashboard(g_port);
#endif

    // Simulations-Agent in eigenem Thread starten
    std::thread sim(run_simulation_agent);

    // HTTP-Server blockiert hier (Ctrl+C beendet, und nimmt hub.json mit).
    bool listen_ok = svr.listen_after_bind();

    leave_family();
    running = false;
    sim.join();
#ifdef AI_DESKTOP_TRAY
    ai_desktop::tray::stop();
#endif

    if (!listen_ok) {
        return fail("the server on 127.0.0.1:" + std::to_string(g_port) + " stopped with an error", 1);
    }
    return 0;
}

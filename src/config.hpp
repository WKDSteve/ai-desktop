// Persistent settings in config.json: environment over file over default, atomic writes, locked keys and the price
// table.

#pragma once

#include <functional>
#include <string>

#include "nlohmann/json.hpp"

// Persistent settings (config.json) for ai-desktop, shared by the web dashboard and
// the desktop app: the server is the single source of truth, the UI only reads
// and writes through the HTTP API.
//
// Value precedence for every setting is environment variable > config.json >
// built-in default. An environment variable therefore *locks* its setting: the
// API reports it as locked and refuses to change it, instead of accepting a
// write that would have no effect.
//
// The file is written atomically (temp file + rename), a corrupt file is moved
// aside rather than overwritten, and unknown keys are preserved so a newer
// version's file survives a round trip through an older one.
namespace ai_desktop::config {

// Outcome of a mutating call. `http == 0` means success; otherwise `http` is the
// status the API should answer with and `message` names the problem.
struct Status {
    int http = 0;
    std::string message;
    bool ok() const { return http == 0; }
};

// Directory that holds config.json (and the file-based secret store).
// AI_DESKTOP_CONFIG_DIR, else %APPDATA%\ai-desktop (Windows), $XDG_CONFIG_HOME/ai-desktop or
// ~/.config/ai-desktop (Linux), ~/Library/Application Support/ai-desktop (macOS).
std::string directory();

// Effective value of a setting: env > config.json > default. Unknown key -> "".
std::string effective(const std::string& key);

// Context window for Ollama requests from the "ollama_num_ctx" setting; 0 = send
// none (Ollama's own default). A malformed environment value yields the built-in
// default (32768).
int ollama_num_ctx();

// The address Ollama is asked at, from the "ollama_host" setting: always with a lower-case http:// or https://, http://
// when it names none (the environment variable is taken as written). The clients and the check whether Ollama is on
// this machine (models.cpp) read it here, so both mean the same host.
std::string ollama_host();

// Base cooldown in seconds of a failed fallback-chain backend ("fallback_cooldown_s", 1..3600); a malformed
// value yields the built-in default (30).
int fallback_cooldown_seconds();

// Every setting as {"<key>": {"value", "source": "env|config|default",
// "locked": bool, "default": "..."}}.
nlohmann::json settings_json();

// Partial update, {"<key>": "<value>" | null}. null resets a key to its default.
// All-or-nothing: either every key validates and the file is written, or nothing
// changes. 400 for an unknown key or an invalid value, 409 for a key that an
// environment variable locks, 500 if the file cannot be written.
// "private_areas", or "confirm_reset": true (for a person without private areas), also ends Trouble::State::reset;
// saving anything else does not.
// The key "prices" takes an object instead of a string (see prices() below):
// {"<model>": {"input_per_mtok": number, "output_per_mtok": number}}, where a
// model set to null drops the stored entry; null for the whole key drops them all.
Status update_settings(const nlohmann::json& patch);

// Price table for the usage view, USD per million tokens:
// {"<model>": {"input_per_mtok": number, "output_per_mtok": number}}. The
// built-in defaults for the common cloud models, overlaid model by model with what
// config.json stores under settings.prices. Not part of settings_json(), which
// holds the string settings; the API reports it beside them.
nlohmann::json prices();
nlohmann::json default_prices();

// Whether the settings in force are the person's. Not `ok` means that a setting which protects (private_areas, jobs)
// may have been set and is not known, so the callers act as if it had been (docs/JOBS.md "When the settings are lost").
struct Trouble {
    enum class State {
        ok,          // read, or a new installation without a config.json
        unreadable,  // config.json is there and cannot be used now: the defaults stand in, nothing is saved
        reset,       // config.json was not valid and was moved aside: the defaults hold until the person saves them
    };
    State state = State::ok;
    std::string detail;  // unreadable: why (with the path); reset: the file name of the backup, "" when not known
    bool ok() const { return state == State::ok; }
};
Trouble trouble();

// The setting `ask_proof`: is a request to /ask, /ask/stream or /usage/events without a proof refused ("require") or
// only logged ("warn")? Refused as well while the settings are lost: the person may have set it.
bool ask_proof_required();

const char* trouble_name(Trouble::State state);  // "ok", "unreadable", "reset"

// Copy of the whole document (settings plus whatever other modules store).
nlohmann::json snapshot();

// Runs `read` on the live document while holding the lock, without copying it.
// Use this on hot paths (resolving a model per request); `read` must be quick and
// must not call back into this module.
void inspect(const std::function<void(const nlohmann::json&)>& read);

// Lets another module (the custom model list) edit the document under the same
// lock and the same atomic write. `edit` works on a copy; it is persisted only
// if it returns an ok status.
Status mutate(const std::function<Status(nlohmann::json&)>& edit);

// Drops the in-memory copy so the next call re-reads the file. For tests, and
// after AI_DESKTOP_CONFIG_DIR changed.
void reload();

// Validation helpers, exposed for unit tests.
// Normalises `url` in place (trims, drops a trailing '/') and returns true if it
// is a plain http(s) origin: scheme, host, optional port, nothing else.
bool normalize_http_origin(std::string& url);

}  // namespace ai_desktop::config

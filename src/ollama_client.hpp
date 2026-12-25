// Client for Ollama's local REST API, the local model backend behind /ask and /ask/stream.

#pragma once

#include <functional>
#include <string>

#include "model_client.hpp"
#include "models.hpp"

// Minimal client for Ollama's local REST API (POST /api/generate), used to
// back ai-desktop's /ask and /ask/stream endpoints (phase 1 of the
// agent framework: a plain Ollama REST client in C++).
//
// Returns the shared ai_desktop::AskResult (see model_client.hpp) rather than a
// private struct: main.cpp's model-name-prefix router dispatches to this or
// one of the cloud clients (openai/anthropic/gemini) and needs one uniform
// result shape to build its HTTP response from, not four near-identical
// ones.
namespace ai_desktop {
class Stop;  // stop.hpp: ends a request under way
}

namespace ai_desktop::ollama {

// Base URL of the local Ollama daemon. Reads AI_DESKTOP_OLLAMA_HOST, falls back
// to http://127.0.0.1:11434 (Ollama's own default). Deliberately not named
// OLLAMA_HOST -- that variable already means "address the Ollama *server*
// binds to" (e.g. commonly "0.0.0.0:11434") on machines running Ollama,
// which is a different thing from "address a client should connect to".
std::string host();

// Whether the name in host() has an address, asked with a limit (resolve.hpp): empty, or the error to report.
// Called before every connection to Ollama, so a resolver that hangs holds no request for longer than `limit_ms`.
// It never decides whether Ollama is on this machine: that is read from the setting alone (models.cpp).
std::string unresolved(int limit_ms);

// Model used when the caller doesn't specify one: AI_DESKTOP_DEFAULT_MODEL, else the setting, else (nobody chose
// one) the built-in llama3.1:8b-q5_K_M if Ollama has it, otherwise the installed model changed last. With no model
// installed, or Ollama unreachable, it stays the built-in name and Ollama's own error says what is missing.
// Asks GET /api/tags, kept for 15 s.
std::string default_model();

struct DefaultModel {
    std::string name;
    std::string source;  // "env" | "config" (chosen), "installed" (picked from Ollama), "builtin"
    int installed = -1;  // 1 Ollama has it, 0 it does not, -1 unknown (Ollama unreachable)
};
DefaultModel default_model_info();

// Where this model ("" = default_model()) runs: elsewhere with a "remote_host" in its entry of GET /api/tags, which it
// has for a model of Ollama's cloud whatever name it was given; here only when the entry is there without one. Kept:
// while Ollama does not answer, what it said last counts. Now: it is asked, with more patience, and no answer is unknown.
models::Place place_of(const std::string& model, models::Look look);

// Blocking, non-streaming call to /api/generate. Ollama drops the beginning of a prompt that is larger than the context
// and answers from the rest, without a word; with `whole_prompt` it refuses such a prompt instead ("truncate": false).
ai_desktop::AskResult ask(const std::string& prompt,
              const std::string& system,
              const std::string& model,
              int timeout_ms,
              bool whole_prompt = false,
              const Stop* stop = nullptr);

// Streaming call to /api/generate. Invokes on_delta once per text chunk as
// it arrives. Returns an empty string on success, or an error message.
std::string ask_stream(const std::string& prompt,
                        const std::string& system,
                        const std::string& model,
                        int timeout_ms,
                        const std::function<void(const std::string&)>& on_delta,
                        bool whole_prompt = false,
                        const Stop* stop = nullptr);

}  // namespace ai_desktop::ollama

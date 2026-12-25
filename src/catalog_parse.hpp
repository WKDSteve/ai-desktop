// Turns the model-list responses of Ollama and the cloud providers into ai-desktop's own entry shape, as pure
// functions on parsed JSON.

#pragma once

#include <string>

#include "nlohmann/json.hpp"

// Turns the model-list responses of the backends into ai-desktop's own entry shape.
// Pure functions on already-parsed JSON (no HTTP), so they are unit-tested with
// fixtures and a provider changing its format degrades one list, not the UI.
//
// Entry: {"id", "name", "category": "local"|"cloud", "provider", "available",
//         "details": {...}}. Only what the provider actually reports goes into
// "details"; nothing is guessed, and there are deliberately no prices (they go
// stale in code).
namespace ai_desktop::catalog {

// GET <ollama>/api/tags  ->  entries (category "local").
nlohmann::json parse_ollama_tags(const nlohmann::json& response);

// GET https://api.openai.com/v1/models  ->  chat models matching the routing
// prefixes, newest first. Embedding/audio/image/moderation models are dropped:
// they would not work through /ask.
nlohmann::json parse_openai_models(const nlohmann::json& response);

// GET https://api.anthropic.com/v1/models
nlohmann::json parse_anthropic_models(const nlohmann::json& response);

// GET https://generativelanguage.googleapis.com/v1beta/models  ->  models that
// support generateContent and match the routing prefixes.
nlohmann::json parse_gemini_models(const nlohmann::json& response);

// POST <ollama>/api/show  ->  the details worth showing in the hover popup.
nlohmann::json parse_ollama_show(const nlohmann::json& response);

// Fallback suggestions for a cloud provider without a key: available=false and
// details.preset=true. "openai" | "anthropic" | "gemini".
nlohmann::json presets(const std::string& provider);

// The model an unset default_model should become, from GET <ollama>/api/tags: `preferred` if it is installed,
// else the installed model changed last (modified_at; a tie goes to the smaller name), "" if none is installed or the
// response is not a model list.
std::string pick_installed_model(const nlohmann::json& tags, const std::string& preferred);

// Whether `name` is one of the models in GET <ollama>/api/tags.
bool is_installed_model(const nlohmann::json& tags, const std::string& name);

// The same for a name in any of the spellings Ollama takes for one model: without a tag it is the one with "latest", the
// host "registry.ollama.ai" and the namespace "library" may be left out, and the case does not count.
bool is_listed_model(const nlohmann::json& tags, const std::string& name);

// Whether that answer says that Ollama passes `name`, in any of these spellings, on to another host ("remote_host").
bool is_remote_model(const nlohmann::json& tags, const std::string& name);

// The context length in tokens of the model `id` in a list of entries, 0 if it is not there or the provider does not say.
// An alias counts as its dated version: "claude-haiku-4-5" is "claude-haiku-4-5-20251001".
long long listed_context(const nlohmann::json& entries, const std::string& id);

// "YYYY-MM-DD" for a Unix timestamp (UTC), "" for non-positive input.
std::string iso_date(long long epoch_seconds);

}  // namespace ai_desktop::catalog

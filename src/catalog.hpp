// The model listing behind GET /models and /models/info: local Ollama models, cloud provider lists and custom models,
// cached.

#pragma once

#include <string>

#include "nlohmann/json.hpp"

// The model listing behind GET /models and GET /models/info: local models from
// Ollama, cloud models from the providers' own list endpoints (only when a key is
// available, otherwise clearly marked suggestions), and the user's custom models.
//
// Remote lists are fetched in parallel with short timeouts and cached (cloud
// ~10 min, Ollama ~15 s, failures ~30 s). One provider failing leaves the rest of
// the list intact; its message ends up in "errors", never as a failed request.
namespace ai_desktop::catalog {

// {"default": "<default model>", "models": [entry...], "errors": {"<provider>": "msg"}}.
// `refresh` bypasses the cache.
nlohmann::json list(bool refresh);

// The errors of the last listing that still hold for the current Ollama host and keys, from the cache only (no
// request leaves): {"<provider>": "msg"}. For GET /health, so a rejected key shows without the dashboard asking the
// providers on every open. Empty until something listed the models (GET /models).
nlohmann::json cached_errors();

struct InfoResult {
    int http = 200;
    nlohmann::json body;  // {"id","category","provider","details"} or {"error":{"message"}}
};

// Details for the hover popup. Local models are asked at Ollama (/api/show) for
// context length and capabilities; for everything else the details already in
// the list are returned. 404 for an unknown id, 502 if Ollama cannot be reached.
InfoResult info(const std::string& id);

// How many tokens the context of `model` holds as /ask would use it ("" = the default model): what the person gave a
// custom model, what its provider lists, for Ollama at most the setting ollama_num_ctx. 0 when nobody says (OpenAI
// lists no sizes). May ask the provider or Ollama, with the short timeouts and the cache of the listing.
long long context_length(const std::string& model);

}  // namespace ai_desktop::catalog

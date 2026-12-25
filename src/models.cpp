// The model registry: which backend a model name goes to, and the user-defined custom models kept in config.json.

#include "models.hpp"

#include <cstdlib>

#include "ids.hpp"
#include "legacy.hpp"
#include "model_rule.hpp"
#include "net_util.hpp"
#include "providers.hpp"
#include "secrets.hpp"

using json = nlohmann::json;

namespace ai_desktop::models {

namespace {

constexpr size_t kMaxCustomModels = 100;
constexpr long long kMaxContextLength = 100'000'000;  // tokens
constexpr size_t kMaxNameLength = 100;

std::vector<std::string> split_csv(const std::string& value) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= value.size()) {
        size_t comma = value.find(',', start);
        size_t len = (comma == std::string::npos) ? std::string::npos : comma - start;
        std::string part = value.substr(start, len);
        if (!part.empty()) {
            parts.push_back(part);
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return parts;
}

// `env_var`, if set, REPLACES `fallback` wholesale (comma-separated), e.g.
// AI_DESKTOP_PREFIXES_OPENAI=gpt-,o1-,o3-,o4- to pick up a new model family without
// a rebuild. Read once per provider (function-local static).
std::vector<std::string> prefixes_for(const char* env_var, const std::vector<std::string>& fallback) {
    const char* override_value = legacy::env(env_var);
    if (override_value) {
        return split_csv(override_value);
    }
    return fallback;
}

bool matches_any(const std::string& model, const std::vector<std::string>& list) {
    for (const auto& prefix : list) {
        if (model.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

bool valid_provider(const std::string& provider) {
    return providers::known(provider);
}

bool has_control_chars(const std::string& text) {
    for (unsigned char c : text) {
        if (c < 0x20 || c == 0x7f) {
            return true;
        }
    }
    return false;
}

std::string key_name_for_provider(const std::string& provider) {
    const auto* cloud = providers::find(provider);
    return cloud ? cloud->key_name : "";
}

// Whether Ollama, as it is asked now, is on this machine: the host of the setting `ollama_host` is a loopback host
// (net_util.hpp). A private task may only go to such a model; `ollama_host` may name any address, so the provider
// alone says nothing. An SSH tunnel to another machine looks like loopback and counts as local: it cannot be told apart.
// It reads the settings, so never call it inside config::inspect(), which holds their lock.
bool ollama_is_local() {
    std::string origin = config::ollama_host();  // the environment or a config.json edited by hand is not checked yet
    return config::normalize_http_origin(origin) && ai_desktop::is_loopback_host(ai_desktop::host_of(origin));
}

// The context a custom model was given; the file may be edited by hand, so anything but a sensible number counts as none.
long long context_length_of(const json& record) {
    const auto found = record.find("context_length");
    if (found == record.end() || !found->is_number_integer()) {
        return 0;
    }
    const auto tokens = found->get<long long>();
    return tokens >= 1 && tokens <= kMaxContextLength ? tokens : 0;
}

std::function<Place(const std::string&, Look)>& place_of() {
    static std::function<Place(const std::string&, Look)> ask;
    return ask;
}

// A model that Ollama passes on to its cloud leaves this machine, though the Ollama that is asked runs on it. It counts
// as well behind a custom entry for the OpenAI-compatible API of an Ollama. Not inside config::inspect(): it asks the
// settings, and Ollama.
void find_hosted(Route& route, Look look) {
    const bool ollama = route.provider == providers::kLocal;
    if (!ollama && !route.local) {
        return;
    }
    const std::string name = route.upstream_model.empty() ? config::effective("default_model") : route.upstream_model;
    std::string host = config::ollama_host();
    // Another spelling of this machine ("localhost" for 127.0.0.1) with the same port is the same Ollama.
    const auto port = [](const std::string& origin) { return origin.substr(origin.find_last_of(':') + 1); };
    const bool same = ollama || (config::normalize_http_origin(host) && ollama_is_local() && port(host) == port(route.base_url));
    Place place = model_rule::is_ollama_cloud(name) ? Place::elsewhere : Place::here;
    if (place == Place::here && same) {
        place = place_of() ? place_of()(route.upstream_model, look) : Place::unknown;
    }
    if (place == Place::elsewhere) {
        route.hosted = name;
    }
    route.unsure = route.local && place == Place::unknown;
    route.local = route.local && place == Place::here;
}

Route route_from_custom(const json& record, bool ollama_local) {
    Route route;
    route.custom = true;
    route.provider = record.value("provider", std::string(providers::kLocal));
    const std::string id = record.value("id", "");
    route.upstream_model = record.value("upstream_model", "");
    if (route.upstream_model.empty()) {
        route.upstream_model = id;
    }
    route.label = id;
    route.context_length = context_length_of(record);
    if (route.provider == providers::kCompatible) {
        std::string origin;
        std::string path;
        if (split_base_url(record.value("base_url", ""), origin, path)) {
            route.base_url = origin;
            route.path_prefix = path;
            route.local = ai_desktop::is_loopback_host(ai_desktop::host_of(origin));
        }
        route.key_name = "custom:" + id;
    } else {
        route.key_name = key_name_for_provider(route.provider);
        route.local = route.provider == providers::kLocal && ollama_local;
    }
    return route;
}

json public_view(const json& record) {
    json view = {{"id", record.value("id", "")},
                 {"name", record.value("name", record.value("id", ""))},
                 {"provider", record.value("provider", "")},
                 {"upstream_model", record.value("upstream_model", "")}};
    if (record.contains("base_url") && record["base_url"].is_string()) {
        view["base_url"] = record["base_url"];
    }
    if (const long long tokens = context_length_of(record); tokens > 0) {
        view["context_length"] = tokens;
    }
    const std::string id = record.value("id", "");
    view["has_key"] = record.value("provider", "") == providers::kCompatible &&
                      secrets::source("custom:" + id) != "none";
    return view;
}

}  // namespace

const std::vector<std::string>& prefixes(std::string_view provider) {
    // Read once, in the order of the table (function-local static).
    static const std::vector<std::vector<std::string>> by_provider = [] {
        std::vector<std::vector<std::string>> all;
        for (const auto& cloud : providers::cloud()) {
            all.push_back(prefixes_for(cloud.prefix_env.c_str(), cloud.default_prefixes));
        }
        return all;
    }();
    static const std::vector<std::string> none;
    const auto& table = providers::cloud();
    for (size_t i = 0; i < table.size(); ++i) {
        if (table[i].name == provider) {
            return by_provider[i];
        }
    }
    return none;
}

bool split_base_url(const std::string& url, std::string& origin, std::string& path_prefix) {
    std::string text = url;
    size_t begin = text.find_first_not_of(" \t\r\n");
    size_t end = text.find_last_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return false;
    }
    text = text.substr(begin, end - begin + 1);

    size_t scheme = text.find("://");
    if (scheme == std::string::npos) {
        return false;
    }
    size_t slash = text.find('/', scheme + 3);
    std::string origin_part = text.substr(0, slash);
    std::string path = (slash == std::string::npos) ? "" : text.substr(slash);
    while (!path.empty() && path.back() == '/') {
        path.pop_back();
    }
    if (!config::normalize_http_origin(origin_part)) {
        return false;
    }
    for (unsigned char c : path) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '.' || c == '_' || c == '~' || c == '/' || c == '-';
        if (!ok) {
            return false;
        }
    }
    if (path.find("..") != std::string::npos || path.find("//") != std::string::npos) {
        return false;
    }
    origin = origin_part;
    path_prefix = path;
    return true;
}

Route resolve(const std::string& model, Look look) {
    const bool ollama_local = ollama_is_local();
    if (!model.empty()) {
        Route found;
        bool hit = false;
        config::inspect([&](const json& doc) {
            if (!doc.contains("custom_models") || !doc["custom_models"].is_array()) {
                return;
            }
            for (const auto& record : doc["custom_models"]) {
                if (record.is_object() && record.value("id", "") == model) {
                    found = route_from_custom(record, ollama_local);
                    hit = true;
                    return;
                }
            }
        });
        if (hit) {
            find_hosted(found, look);
            return found;
        }
    }

    Route route;
    route.upstream_model = model;
    route.provider = std::string(providers::kLocal);
    route.local = ollama_local;
    for (const auto& cloud : providers::cloud()) {
        if (matches_any(model, prefixes(cloud.name))) {
            route.provider = cloud.name;
            route.local = false;
            break;
        }
    }
    route.label = route.provider;
    route.key_name = key_name_for_provider(route.provider);
    find_hosted(route, look);
    return route;
}

std::string not_local(const Route& route) {
    // `local` by what Ollama said before, and turned down when it was asked now: nobody knows either.
    return route.unsure || route.local ? " is not known to stay on this machine (Ollama did not say so)" : " is not local";
}

void set_place_of(std::function<Place(const std::string&, Look)> ask) {
    place_of() = std::move(ask);
}

json custom_list() {
    json out = json::array();
    config::inspect([&](const json& doc) {
        if (!doc.contains("custom_models") || !doc["custom_models"].is_array()) {
            return;
        }
        for (const auto& record : doc["custom_models"]) {
            if (record.is_object()) {
                out.push_back(public_view(record));
            }
        }
    });
    return out;
}

config::Status custom_add(const json& body, json& created) {
    if (!body.is_object()) {
        return {400, "expected a JSON object"};
    }
    for (const auto& item : body.items()) {
        const std::string& key = item.key();
        if (key == "context_length") {
            if (!item.value().is_null() && context_length_of(body) == 0) {
                return {400, "context_length: expected a whole number of tokens from 1 to 100000000"};
            }
            continue;
        }
        if (key != "id" && key != "provider" && key != "name" && key != "upstream_model" && key != "base_url" &&
            key != "api_key") {
            return {400, "unknown field '" + key + "'"};
        }
        if (!item.value().is_string() && !item.value().is_null()) {
            return {400, key + ": expected a string"};
        }
    }
    auto text = [&](const char* key) {
        return (body.contains(key) && body[key].is_string()) ? body[key].get<std::string>() : std::string();
    };

    const std::string id = text("id");
    const std::string provider = text("provider");
    std::string name = text("name");
    std::string upstream = text("upstream_model");
    std::string base_url = text("base_url");
    const std::string api_key = text("api_key");

    if (!valid_model_id(id)) {
        return {400, "id: 1-100 characters from letters, digits and . _ : / -"};
    }
    if (!valid_provider(provider)) {
        return {400, "provider: one of ollama, openai, anthropic, gemini, openai-compatible"};
    }
    if (name.size() > kMaxNameLength || has_control_chars(name)) {
        return {400, "name: at most 100 characters, no control characters"};
    }
    if (name.empty()) {
        name = id;
    }
    if (!upstream.empty() && !valid_model_id(upstream)) {
        return {400, "upstream_model: 1-100 characters from letters, digits and . _ : / -"};
    }

    json record = {{"id", id}, {"name", name}, {"provider", provider}};
    if (!upstream.empty()) {
        record["upstream_model"] = upstream;
    }
    if (const long long tokens = context_length_of(body); tokens > 0) {
        record["context_length"] = tokens;
    }
    if (provider == providers::kCompatible) {
        std::string origin;
        std::string path;
        if (!split_base_url(base_url, origin, path)) {
            return {400, "base_url: expected an http(s) address like http://127.0.0.1:1234/v1"};
        }
        record["base_url"] = origin + path;
    } else {
        if (!base_url.empty()) {
            return {400, "base_url: only for provider openai-compatible"};
        }
        if (!api_key.empty()) {
            return {400, "api_key: only for provider openai-compatible (the other providers use their own key)"};
        }
    }

    config::Status added = config::mutate([&](json& doc) -> config::Status {
        if (!doc.contains("custom_models") || !doc["custom_models"].is_array()) {
            doc["custom_models"] = json::array();
        }
        auto& list = doc["custom_models"];
        if (list.size() >= kMaxCustomModels) {
            return {400, "at most 100 custom models"};
        }
        for (const auto& existing : list) {
            if (existing.is_object() && existing.value("id", "") == id) {
                return {409, "a custom model with id '" + id + "' already exists"};
            }
        }
        list.push_back(record);
        return {};
    });
    if (!added.ok()) {
        return added;
    }

    if (!api_key.empty()) {
        config::Status stored = secrets::set("custom:" + id, api_key);
        if (!stored.ok()) {
            // Do not leave a model behind whose key could not be saved.
            config::mutate([&](json& doc) -> config::Status {
                auto& list = doc["custom_models"];
                for (size_t i = 0; i < list.size(); ++i) {
                    if (list[i].value("id", "") == id) {
                        list.erase(i);
                        break;
                    }
                }
                return {};
            });
            return stored;
        }
    }
    created = public_view(record);
    return {};
}

config::Status custom_remove(const std::string& id) {
    if (!valid_model_id(id)) {
        return {400, "not a valid model id"};
    }
    config::Status removed = config::mutate([&](json& doc) -> config::Status {
        if (!doc.contains("custom_models") || !doc["custom_models"].is_array()) {
            return {404, "unknown custom model '" + id + "'"};
        }
        auto& list = doc["custom_models"];
        for (size_t i = 0; i < list.size(); ++i) {
            if (list[i].is_object() && list[i].value("id", "") == id) {
                list.erase(i);
                return {};
            }
        }
        return {404, "unknown custom model '" + id + "'"};
    });
    if (!removed.ok()) {
        return removed;
    }
    return secrets::remove("custom:" + id);
}

}  // namespace ai_desktop::models

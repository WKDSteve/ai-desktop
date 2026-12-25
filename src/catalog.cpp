// The model listing behind GET /models and /models/info: local Ollama models, cloud provider lists and custom models,
// cached.

#include "catalog.hpp"

#include <algorithm>
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <vector>

#include "catalog_parse.hpp"
#include "config.hpp"
#include "httplib.h"
#include "model_client.hpp"
#include "models.hpp"
#include "ollama_client.hpp"
#include "providers.hpp"
#include "resolve.hpp"
#include "secrets.hpp"

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace ai_desktop::catalog {

namespace {

constexpr int kFetchTimeoutMs = 4000;
constexpr auto kCloudTtl = std::chrono::minutes(10);
constexpr auto kOllamaTtl = std::chrono::seconds(15);
constexpr auto kErrorTtl = std::chrono::seconds(30);
constexpr auto kInfoTtl = std::chrono::seconds(60);
constexpr size_t kMaxInfoCacheEntries = 64;

struct Remote {
    std::string fingerprint;  // what the fetch depended on (host / key hash); a change forces a refetch
    json entries = json::array();
    std::string error;
    Clock::time_point at;
    bool valid = false;
};

std::mutex g_mutex;
std::map<std::string, Remote> g_remote;
std::map<std::string, std::pair<Clock::time_point, json>> g_info;

// One GET returning JSON, with the backend's own error text on failure. Never
// includes request headers (they carry the key) in the message.
bool get_json(const std::string& origin, const std::string& path, const httplib::Headers& headers,
              const std::string& label, json& out, std::string& error) {
    httplib::Client client(origin);
    client.set_connection_timeout(std::chrono::milliseconds(kFetchTimeoutMs));
    client.set_read_timeout(std::chrono::milliseconds(kFetchTimeoutMs));
    auto res = client.Get(path, headers);
    if (!res) {
        error = label + ": " + httplib::to_string(res.error());
        return false;
    }
    out = json::parse(res->body, nullptr, false);
    if (out.is_discarded()) {
        error = label + ": invalid JSON response (HTTP " + std::to_string(res->status) + ")";
        return false;
    }
    if (res->status != 200) {
        std::string detail = (out.is_object() && out.contains("error")) ? ai_desktop::error_text(out["error"]) : "";
        if (detail.size() > 200) {
            detail.resize(200);
        }
        // error_text has replaced anything shaped like a key already (redact.hpp)
        error = label + ": HTTP " + std::to_string(res->status) + (detail.empty() ? "" : ": " + detail);
        return false;
    }
    return true;
}

struct Fetched {
    json entries = json::array();
    std::string error;
};

Fetched fetch_ollama() {
    Fetched fetched;
    fetched.error = ollama::unresolved(kFetchTimeoutMs);
    if (!fetched.error.empty()) {
        return fetched;
    }
    json body;
    if (get_json(ollama::host(), "/api/tags", {}, "ollama", body, fetched.error)) {
        fetched.entries = parse_ollama_tags(body);
    }
    return fetched;
}

Fetched fetch_provider(const providers::Cloud& provider, const std::string& key) {
    Fetched fetched;
    fetched.error = ai_desktop::resolve::failure(provider.list_origin, provider.name, kFetchTimeoutMs);
    if (!fetched.error.empty()) {
        return fetched;
    }
    json body;
    httplib::Headers headers;
    for (auto& [name, value] : providers::list_headers(provider, key)) {
        headers.emplace(std::move(name), std::move(value));
    }
    if (get_json(provider.list_origin, provider.list_path, headers, provider.name, body, fetched.error)) {
        fetched.entries = provider.parse_list(body);
    }
    return fetched;
}

// Cached fetch. The network call runs outside the lock.
Remote cached(const std::string& name, const std::string& fingerprint, Clock::duration ok_ttl, bool refresh,
              const std::function<Fetched()>& fetch) {
    if (!refresh) {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto hit = g_remote.find(name);
        if (hit != g_remote.end() && hit->second.valid && hit->second.fingerprint == fingerprint) {
            const auto ttl = hit->second.error.empty() ? ok_ttl : Clock::duration(kErrorTtl);
            if (Clock::now() - hit->second.at < ttl) {
                return hit->second;
            }
        }
    }
    Fetched fetched = fetch();
    Remote fresh;
    fresh.fingerprint = fingerprint;
    fresh.entries = std::move(fetched.entries);
    fresh.error = std::move(fetched.error);
    fresh.at = Clock::now();
    fresh.valid = true;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_remote[name] = fresh;
    return fresh;
}

std::string key_fingerprint(const std::string& key) {
    return std::to_string(std::hash<std::string>{}(key));  // in memory only; the key itself is never stored here
}

json custom_entry(const json& view) {
    const std::string provider = view.value("provider", "");
    const auto* cloud = providers::find(provider);
    const bool available = !cloud || !secrets::get(cloud->key_name).empty();
    json details = {{"upstream_model", view.value("upstream_model", view.value("id", ""))}};
    if (view.contains("base_url")) {
        details["base_url"] = view["base_url"];
    }
    if (view.contains("context_length")) {
        details["context_length"] = view["context_length"];
    }
    details["has_key"] = view.value("has_key", false);
    return {{"id", view.value("id", "")},
            {"name", view.value("name", view.value("id", ""))},
            {"category", "custom"},
            {"provider", provider},
            {"available", available},
            {"details", details}};
}

}  // namespace

json list(bool refresh) {
    // Everything that needs the network runs at once, so a slow or dead provider
    // costs one timeout, not the sum of them.
    auto ollama_future = std::async(std::launch::async, [&] {
        return cached("ollama", ollama::host(), kOllamaTtl, refresh, fetch_ollama);
    });
    std::vector<std::pair<std::string, std::future<Remote>>> cloud_futures;
    std::map<std::string, bool> has_key;
    for (const auto& provider : providers::cloud()) {
        const std::string key = secrets::get(provider.key_name);
        has_key[provider.name] = !key.empty();
        if (key.empty()) {
            continue;
        }
        const std::string name = provider.name;
        cloud_futures.emplace_back(name, std::async(std::launch::async, [&provider, key, refresh] {
                                       return cached(provider.name, key_fingerprint(key), kCloudTtl, refresh,
                                                     [&] { return fetch_provider(provider, key); });
                                   }));
    }

    json custom = json::array();
    std::set<std::string> custom_ids;
    for (const auto& view : models::custom_list()) {
        custom_ids.insert(view.value("id", ""));
        custom.push_back(custom_entry(view));
    }

    json models = json::array();
    json errors = json::object();
    auto add = [&](const json& entries) {
        for (const auto& item : entries) {
            // A custom model with the same id wins (it is what routing uses).
            if (!custom_ids.count(item.value("id", ""))) {
                models.push_back(item);
            }
        }
    };

    Remote local = ollama_future.get();
    add(local.entries);
    if (!local.error.empty()) {
        errors["ollama"] = local.error;
    }

    std::map<std::string, Remote> cloud;
    for (auto& [name, future] : cloud_futures) {
        cloud[name] = future.get();
    }
    for (const auto& provider : providers::cloud()) {
        const std::string name = provider.name;
        if (!has_key[name]) {
            add(presets(name));
            continue;
        }
        const Remote& remote = cloud[name];
        if (!remote.error.empty()) {
            errors[name] = remote.error;
        }
        if (remote.entries.empty() && !remote.error.empty()) {
            // The key exists but the list could not be fetched: offer the
            // suggestions as usable, the user can still try them.
            json fallback = presets(name);
            for (auto& item : fallback) {
                item["available"] = true;
            }
            add(fallback);
        } else {
            add(remote.entries);
        }
    }
    for (const auto& item : custom) {
        models.push_back(item);
    }

    return {{"default", ollama::default_model()}, {"models", models}, {"errors", errors}};
}

json cached_errors() {
    // What each listing depends on right now: a cached failure for another host or another key says nothing
    // about the current one (a key replaced through PUT /keys drops the old 401 at once).
    std::map<std::string, std::string> current = {{"ollama", ollama::host()}};
    for (const auto& provider : providers::cloud()) {
        const std::string key = secrets::get(provider.key_name);
        if (!key.empty()) {
            current[provider.name] = key_fingerprint(key);
        }
    }
    json errors = json::object();
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const auto& [name, fingerprint] : current) {
        auto hit = g_remote.find(name);
        if (hit != g_remote.end() && hit->second.valid && hit->second.fingerprint == fingerprint &&
            !hit->second.error.empty()) {
            errors[name] = hit->second.error;
        }
    }
    return errors;
}

InfoResult info(const std::string& id) {
    InfoResult result;
    if (id.empty() || id.size() > 200) {
        result.http = 400;
        result.body = {{"error", {{"message", "id: 1-200 characters expected"}}}};
        return result;
    }

    const models::Route route = models::resolve(id);

    // Local models: ask Ollama for the details a list does not carry.
    if (route.provider == "ollama") {
        const std::string host = ollama::host();
        const std::string cache_key = host + "|" + route.upstream_model;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            auto hit = g_info.find(cache_key);
            if (hit != g_info.end() && Clock::now() - hit->second.first < kInfoTtl) {
                result.body = hit->second.second;
                return result;
            }
        }
        if (const std::string error = ollama::unresolved(kFetchTimeoutMs); !error.empty()) {
            result.http = 502;
            result.body = {{"error", {{"message", error}}}};
            return result;
        }
        httplib::Client client(host);
        client.set_connection_timeout(std::chrono::milliseconds(kFetchTimeoutMs));
        client.set_read_timeout(std::chrono::milliseconds(kFetchTimeoutMs));
        json request = {{"model", route.upstream_model.empty() ? ollama::default_model() : route.upstream_model}};
        auto res = client.Post("/api/show", request.dump(), "application/json");
        if (!res) {
            result.http = 502;
            result.body = {{"error", {{"message", "ollama: " + httplib::to_string(res.error())}}}};
            return result;
        }
        json parsed = json::parse(res->body, nullptr, false);
        if (res->status == 404) {
            result.http = 404;
            result.body = {{"error", {{"message", "ollama does not know the model '" + id + "'"}}}};
            return result;
        }
        if (res->status != 200 || parsed.is_discarded()) {
            result.http = 502;
            result.body = {{"error", {{"message", "ollama: HTTP " + std::to_string(res->status)}}}};
            return result;
        }
        result.body = {{"id", id},
                       {"category", route.custom ? "custom" : route.hosted.empty() ? "local" : "cloud"},
                       {"provider", "ollama"},
                       {"details", parse_ollama_show(parsed)}};
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_info.size() >= kMaxInfoCacheEntries) {
            g_info.clear();
        }
        g_info[cache_key] = {Clock::now(), result.body};
        return result;
    }

    // Everything else: what the (cached) list already knows.
    const json listing = list(false);
    for (const auto& item : listing["models"]) {
        if (item.value("id", "") == id) {
            result.body = {{"id", id},
                           {"category", item.value("category", "")},
                           {"provider", item.value("provider", "")},
                           {"details", item.value("details", json::object())}};
            return result;
        }
    }
    result.http = 404;
    result.body = {{"error", {{"message", "unknown model '" + id + "'"}}}};
    return result;
}

long long context_length(const std::string& model) {
    const models::Route route = models::resolve(model);
    if (route.provider == providers::kLocal) {
        const long long asked = config::ollama_num_ctx();
        long long size = route.context_length;
        if (size == 0) {
            const InfoResult known = info(model.empty() ? ollama::default_model() : model);
            if (known.http == 200) {
                size = known.body["details"].value("context_length", 0LL);
            }
        }
        // 0 sends no num_ctx: then only the Ollama server knows, unless the person said it.
        return asked > 0 ? std::min(size, asked) : route.context_length;
    }
    if (route.context_length > 0) {
        return route.context_length;
    }
    const auto* provider = providers::find(route.provider);
    const std::string key = provider ? secrets::get(provider->key_name) : "";
    if (key.empty()) {
        return 0;
    }
    const Remote listed = cached(provider->name, key_fingerprint(key), kCloudTtl, false,
                                 [&] { return fetch_provider(*provider, key); });
    return listed_context(listed.entries, route.upstream_model);
}

}  // namespace ai_desktop::catalog

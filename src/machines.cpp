#include "machines.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>

#include "process.hpp"

using json = nlohmann::json;

namespace ai_desktop::machines {

namespace {

constexpr std::size_t kMaxDocBytes = 256 * 1024;
constexpr std::size_t kMaxMachines = 32;
constexpr std::size_t kMaxText = 64;

// The characters a name or a word of the tile may have; anything else is dropped (no bidi trick, no escape sequence).
std::string clean(const json& value) {
    if (!value.is_string()) return "";
    std::string out;
    for (const unsigned char c : value.get<std::string>()) {
        if (std::isalnum(c) || c == '.' || c == '_' || c == ' ' || c == ':' || c == '/' || c == '+' || c == '-') {
            out.push_back(static_cast<char>(c));
        }
        if (out.size() >= kMaxText) break;
    }
    return out;
}

// A whole, non-negative number up to a bound; -1 when it is none.
std::int64_t count(const json& object, const char* key, std::int64_t max) {
    if (!object.is_object() || !object.contains(key)) return -1;
    const json& v = object[key];
    if (!v.is_number_integer() && !v.is_number_unsigned()) return -1;
    const std::int64_t n = v.get<std::int64_t>();
    return (n < 0 || n > max) ? -1 : n;
}

// A timestamp of the form 2026-12-23T19:00:00Z, else empty.
std::string stamp(const json& value) {
    const std::string text = value.is_string() ? value.get<std::string>() : "";
    if (text.size() != 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' ||
        text[16] != ':' || text[19] != 'Z') {
        return "";
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (i == 4 || i == 7 || i == 10 || i == 13 || i == 16 || i == 19) continue;
        if (!std::isdigit(static_cast<unsigned char>(text[i]))) return "";
    }
    return text;
}

}  // namespace

bool parse(const std::string& text, json& out, std::string* error) {
    const auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (text.size() > kMaxDocBytes) return fail("the document is too big");
    const json doc = json::parse(text, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return fail("no JSON document");
    if (!doc.contains("schema") || doc["schema"] != "testing-machines/1") return fail("another schema than testing-machines/1");
    if (!doc.contains("machines") || !doc["machines"].is_array()) return fail("no machines list");

    json list = json::array();
    for (const json& m : doc["machines"]) {
        if (list.size() >= kMaxMachines) break;
        if (!m.is_object()) continue;
        const std::string id = clean(m.value("id", json()));
        if (id.empty()) continue;
        std::string label = clean(m.value("label", json()));
        if (label.empty()) label = id;
        std::string state = clean(m.value("state", json()));
        if (state != "online" && state != "asleep" && state != "offline") state = "unknown";
        json item = {{"id", id}, {"label", label}, {"state", state}};
        if (const std::string checked = stamp(m.value("checked", json())); !checked.empty()) item["checked"] = checked;
        if (m.contains("current") && m["current"].is_object()) {
            json current = {{"what", clean(m["current"].value("what", json()))},
                            {"repo", clean(m["current"].value("repo", json()))}};
            if (const std::string since = stamp(m["current"].value("since", json())); !since.empty()) current["since"] = since;
            item["current"] = current;
        }
        if (m.contains("stats") && m["stats"].is_object()) {
            json stats = json::object();
            for (const char* key : {"runs_7d", "busy_s_7d", "green_7d"}) {
                if (const std::int64_t n = count(m["stats"], key, 100000000); n >= 0) stats[key] = n;
            }
            if (!stats.empty()) item["stats"] = stats;
        }
        list.push_back(std::move(item));
    }
    out = {{"machines", std::move(list)}};
    return true;
}

bool ask(const agent::TasksCommand& testing, json& out, bool* none, std::string* error) {
    if (none) *none = false;
    if (!testing.ok()) {
        if (none) *none = true;
        if (error) *error = testing.error;
        return false;
    }
    process::Spec spec;
    spec.program = testing.program;
    spec.args = testing.prefix;
    spec.args.insert(spec.args.end(), {"machines", "--json"});
    std::string text;
    std::string run_error;
    const int code = process::run_capture(spec, std::chrono::seconds(8), kMaxDocBytes, text, &run_error);
    if (code != 0) {
        if (error) *error = "testing machines gave no answer (" + std::to_string(code) + ")";
        return false;
    }
    return parse(text, out, error);
}

}  // namespace ai_desktop::machines

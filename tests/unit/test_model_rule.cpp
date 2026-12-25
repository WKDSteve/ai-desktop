// The rule about AI models: the reader is held to the cases of lib.nvim, and the file is never "no rule" by mistake.

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "minitest.hpp"
#include "model_rule.hpp"
#include "nlohmann/json.hpp"

namespace fs = std::filesystem;
namespace mr = ai_desktop::model_rule;
using json = nlohmann::json;

namespace {

json cases() {
    std::ifstream in(AI_DESKTOP_MODEL_RULE_CASES, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return json::parse(text.str(), nullptr, false);
}

json list(const json& value) { return value.is_null() ? json::array() : value; }

json get(const json& one, const char* key) { return one.contains(key) ? one[key] : json(nullptr); }

std::string text_of(const json& one, const char* key) { return one.value(key, std::string()); }

// Compares and names the case, which CHECK_EQ alone would not.
void same(const std::string& name, const json& got, const json& want) {
    CHECK_EQ(name + ": " + got.dump(), name + ": " + want.dump());
}

struct RuleFile {
    fs::path dir = minitest::make_temp_dir("model-rule");
    fs::path file = dir / "deep" / "model-rule.json";
    std::string before = std::getenv("AI_MODEL_RULE_FILE") ? std::getenv("AI_MODEL_RULE_FILE") : "";
    RuleFile() { minitest::set_env("AI_MODEL_RULE_FILE", file.u8string()); }
    ~RuleFile() {
        minitest::set_env("AI_MODEL_RULE_FILE", before);
        minitest::remove_tree(dir);
    }
    void put(const std::string& bytes) const {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << bytes;
    }
};

}  // namespace

TEST(model_rule_reads_every_text_as_lib_nvim_does) {
    const json all = cases();
    CHECK_EQ(all.value("schema", 0), 1);
    CHECK(all["parse"].size() > 60);
    for (const auto& one : all["parse"]) {
        const std::string text = one["text"].get<std::string>();
        const json got = mr::to_json(mr::parse(text));
        for (const char* key : {"off", "prefer", "ask", "conflicts", "versions", "unread"}) {
            same("parse \"" + text + "\" " + key, got[key], list(get(one, key)));
        }
        same("parse \"" + text + "\" only", got["only"], get(one, "only"));
        const bool says = one.size() > (one.contains("versions") ? 2u : 1u);
        same("parse \"" + text + "\" active", got["active"], says);
    }
}

TEST(model_rule_knows_families_and_judges_them_as_lib_nvim_does) {
    const json all = cases();
    CHECK(all["family"].size() > 20 && all["decide"].size() > 12 && all["choose"].size() > 20);
    for (const auto& one : all["family"]) {
        const std::string id = one["id"].get<std::string>();
        same("family " + id, mr::family(id, one.value("local", false)), text_of(one, "family"));
    }
    for (const auto& one : all["decide"]) {
        const std::string name = "decide \"" + text_of(one, "text") + "\" " + text_of(one, "family");
        const auto got = mr::decide(mr::parse(text_of(one, "text")), text_of(one, "family"));
        same(name, got.verdict, one["result"]);
        same(name + " why", got.why, text_of(one, "why"));
    }
    for (const auto& one : all["choose"]) {
        mr::ChooseOptions options;
        options.recommended = text_of(one, "recommended");
        options.fallback = text_of(one, "default");
        options.fallback_local = one.value("default_local", false);
        options.fallback_named = one.value("default_named", false);
        if (one.contains("can")) options.can = one["can"].get<std::vector<std::string>>();
        const auto got = mr::choose(mr::parse(text_of(one, "text")), options);
        const std::string name = "choose \"" + text_of(one, "text") + "\" " + options.recommended + "/" + options.fallback;
        same(name, got.model, text_of(one, "model"));
        same(name + " source", got.source, one["source"]);
    }
}

TEST(model_rule_no_text_is_no_byte_out_of_range) {
    // Cut in the middle of every sign that is looked up as several bytes.
    const std::string text = "au\xC3\x9F" "er \xE2\x80\x9E" "Fable\xE2\x80\x9C \xE2\x80\x93 mo\xCC\x88glichst \xC3\x84 5.";
    for (std::size_t from = 0; from < text.size(); ++from) {
        for (std::size_t to = from; to <= text.size(); ++to) {
            mr::parse(text.substr(from, to - from));
        }
    }
    CHECK(mr::parse(text).off.empty());
}

TEST(model_rule_file_is_kept_read_and_taken_away) {
    const RuleFile file;
    CHECK_EQ(mr::current().state, std::string("none"));
    CHECK(mr::write("  bevorzugt Opus, kein Fable \n", "dashboard", "").ok());
    const auto kept = mr::current();
    CHECK_EQ(kept.state, std::string("ok"));
    CHECK_EQ(kept.rule.text, std::string("bevorzugt Opus, kein Fable"));
    CHECK_EQ(kept.set_by, std::string("dashboard"));
    CHECK_EQ(kept.set_at.size(), static_cast<std::size_t>(20));
    // Another program changed it since it was shown: nothing is written over.
    CHECK_EQ(mr::write("nur Sonnet", "dashboard", "").http, 409);
    CHECK_EQ(mr::current().rule.text, std::string("bevorzugt Opus, kein Fable"));
    CHECK_EQ(mr::write(std::string(mr::kMaxText + 1, 'x'), "dashboard", kept.etag).http, 400);
    CHECK_EQ(mr::write("kein\x01 Fable", "dashboard", kept.etag).http, 400);
    CHECK(mr::write(" ", "dashboard", kept.etag).ok());
    CHECK(!fs::exists(file.file));
    CHECK(mr::write("", "dashboard", "").ok());
}

TEST(model_rule_a_file_that_cannot_be_read_is_not_no_rule) {
    const RuleFile file;
    for (const std::string bytes : {"", "{", "[]", "{\"schema\":2,\"text\":\"\"}", "{\"schema\":1}", "{\"schema\":1,\"text\":3}",
                                    "{\"schema\":1,\"text\":\"kein \\u0001\"}", "{\"schema\":1,\"text\":\"\xFF\"}"}) {
        file.put(bytes);
        const auto state = mr::current();
        CHECK_EQ(bytes + state.state, bytes + "unreadable");
        CHECK(!state.error.empty());
        CHECK_EQ(mr::decide(state.rule, "opus").verdict, std::string("ask"));
        CHECK_EQ(mr::decide(state.rule, "").verdict, std::string("ask"));
        CHECK(mr::decide(state.rule, "local").ok());
    }
    // The person can still write over it with what the page was shown.
    CHECK(mr::write("nur Opus", "dashboard", mr::current().etag).ok());
    CHECK_EQ(mr::current().state, std::string("ok"));
    // lib.nvim and an editor may write a mark in front.
    file.put("\xEF\xBB\xBF{\"schema\":1,\"text\":\"nur Opus\"}");
    CHECK_EQ(mr::current().state, std::string("ok"));
    fs::remove(file.file);
    fs::create_directories(file.file);
    CHECK_EQ(mr::current().state, std::string("unreadable"));
}

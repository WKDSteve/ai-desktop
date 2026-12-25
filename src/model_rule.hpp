// The general rule about AI models: what the person wrote in plain words ("prefer Opus, no Fable"), read as a rule, and
// the file of this machine it lives in.

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "config.hpp"
#include "nlohmann/json.hpp"

// The reader is a second one: every other tool of the family reads the same text with lib.nvim (`lib.lua.model_rule`),
// and ai-desktop has to do it without Neovim. Both are held to the same cases, tests/fixtures/model_rule_cases.json, a
// copy of the file of lib.nvim. No model is asked: a fixed list of German and English words, and a part of the text
// with any other word is reported and never half applied.
//
// A family is one of kFamilies; "" stands for a model of no known family, which counts as one of the cloud.
namespace ai_desktop::model_rule {

// Every family, in the order lists are given in.
extern const std::vector<std::string> kFamilies;

struct Unread {
    std::string text;
    std::string reason;  // word | no_model | no_directive | two_directives | unclear
    std::string word;    // the word that is not known ("word")
};

struct Rule {
    std::string text;
    std::vector<std::string> off;
    std::optional<std::vector<std::string>> only;
    std::vector<std::string> prefer;  // in the order of the text
    std::vector<std::string> ask;     // an unread part wants them off or alone: not started without asking
    std::vector<Unread> unread;
    std::vector<std::string> conflicts;
    std::vector<std::string> versions;  // named with a version, which a rule does not look at
    bool unreadable = false;            // the file is there and cannot be read: everything in the cloud is asked about
};

Rule parse(const std::string& text);

// Does the rule say anything at all, understood or not?
bool is_active(const Rule& rule);

// Whether Ollama passes a model of this name on to its own cloud: the tag is "cloud" or ends in "-cloud"
// ("gpt-oss:120b-cloud"), as Ollama itself reads it. One that was given another name does not show it here.
bool is_ollama_cloud(const std::string& id);

// The family of a model id ("claude-opus-5-6", "claude-code:opus", "gpt-5"), "" when it is none known here. A model
// that runs on this machine is "local", whatever it is called; one of Ollama's cloud never is.
std::string family(const std::string& id, bool is_local = false);

struct Decision {
    std::string verdict = "ok";  // ok | off | ask
    std::string why;             // off | only | unread | unreadable
    bool ok() const { return verdict == "ok"; }
};

// "only" speaks about models in the cloud: a local one is off only when it is named.
Decision decide(const Rule& rule, const std::string& family);

// Does no model of any cloud start without a question?
bool no_cloud(const Rule& rule);

struct ChooseOptions {
    std::string recommended;         // a family
    std::string fallback;            // the model a program takes on its own
    bool fallback_local = false;     // it runs on this machine
    bool fallback_named = false;     // it names a model for certain, though its family is not known
    std::optional<std::vector<std::string>> can;  // the families the program can start
};

struct Chosen {
    std::string model;   // the fallback as it was given, or a family; "" when nothing is left
    std::string source;  // recommended | prefer | default | left | nothing_left | none
};

// `can` holds for every answer, the program's own model and no rule included: private text wants {"local"} there.
// The model when nobody chose one for this run: the recommendation, what the rule prefers, the program's own, then the
// first family that is left.
Chosen choose(const Rule& rule, const ChooseOptions& options);

// {"off", "only" (null without), "prefer", "ask", "unread": [{"text", "reason", "word"?}], "conflicts", "versions",
// "active", "unreadable"} for the dashboard, which holds no reader of its own.
nlohmann::json to_json(const Rule& rule);

// ---------------------------------------------------------------------------------------------------------- the file

constexpr std::size_t kMaxText = 2000;  // bytes
constexpr int kSchema = 1;

// AI_MODEL_RULE_FILE, else <home>/.local/share/ai-family/model-rule.json; empty without a home folder. Not below
// AppData: an app from a Windows package writes into a copy of its own there, and no other program sees it.
std::filesystem::path path();

struct State {
    std::string state = "none";  // none | ok | unreadable
    Rule rule;
    std::string etag;  // of the bytes; "" when there is no file
    std::string set_at;
    std::string set_by;
    std::string error;  // why it is unreadable
};

// Read at every call: another program may have changed it. No file is no rule; a file that is there and cannot be read
// is a rule that asks about every model in the cloud.
State current();

// Keeps `text`; an empty one takes the rule away, with its file. 409 when the file is not the one of `expect` (an etag)
// any more, 400 for a text that is no rule to keep, 500 when it cannot be written.
config::Status write(const std::string& text, const std::string& by, const std::string& expect);

}  // namespace ai_desktop::model_rule

// The general rule about AI models (model_rule.hpp) applied to a run: which model starts, or why none does.

#pragma once

#include <string>
#include <vector>

#include "model_rule.hpp"

// Asked at the start of every run that sends text to a model: the jobs, /ask, /ask/stream with their fallback chain, and
// the scheduled runs. A run under way is not ended by a new rule, and a model that draws a picture is no matter of it.
//
// The rule never opens anything: what is private is asked after it, with the model that came out here. It takes no run
// from a local model to one in the cloud either: "prefer Opus" chooses among the models of the provider the run would
// go to anyway.
namespace ai_desktop::model_choice {

// The family of a model as the rule means it: what Ollama runs is "local" (also on another machine of the person), but
// not what it passes on to its cloud. A custom model is the model it stands for, "" is none known. Claude Code without a model of its own has none. No name
// at all is the default of /ask, which goes to Ollama whatever it is called.
std::string family_of(const std::string& model);

struct Choice {
    std::string model;    // what starts; "" with a refusal
    std::string refusal;  // why nothing starts, for a person
    std::string why;      // with a refusal: off | only | unread | unreadable
    std::string family;   // the family that was refused
    std::string rule;     // the text of the rule
    bool ok() const { return refusal.empty(); }
};

// The "rule" of an answer that refuses, for the page that asks the person: {"why", "family", "text"}.
nlohmann::json refusal_json(const Choice& choice);

// `model` is what the run would take without a rule. `named`: somebody asked for exactly this one, so another never
// stands in for it; it is refused when the rule speaks against it, unless `confirmed` (the person saw that and wants it
// for this run; a yes where nothing is refused changes nothing). Without `named` it is the setting of the program, and an allowed model takes its place.
// Claude Code gets a model by name as soon as the rule speaks about Claude: on its own it takes the one of its own
// settings, which may be the one that is off.
Choice for_run(const model_rule::Rule& rule, const std::string& model, bool named, bool confirmed);

// The models of a fallback chain that may answer; empty with a refusal. The first one is judged like for_run when it is
// `named`; the others stand in on their own, so one the rule speaks against is left out, whatever was confirmed.
struct Chain {
    std::vector<std::string> models;
    Choice refused;  // ok() while there is a model to ask
};
Chain for_chain(const model_rule::Rule& rule, const std::vector<std::string>& chain, bool named, bool confirmed);

}  // namespace ai_desktop::model_choice

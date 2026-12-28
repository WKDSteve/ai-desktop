// The general rule about AI models (model_rule.hpp) applied to a run: which model starts, or why none does.

#include "model_choice.hpp"

#include <algorithm>
#include <map>

#include "agent.hpp"
#include "image.hpp"
#include "models.hpp"
#include "providers.hpp"

namespace ai_desktop::model_choice {

namespace {

const std::vector<std::string> kClaude = {"fable", "opus", "sonnet", "haiku"};

Choice refuse(const model_rule::Rule& rule, const std::string& name, const std::string& family, const std::string& why) {
    const std::string model = name.empty() ? "the local default model" : name;
    Choice out;
    out.why = why;
    out.family = family;
    out.rule = rule.text;
    out.starts = name;
    if (why == "unreadable") {
        out.refusal = "the file of the model rule of this machine is there and cannot be read, so " + model +
                      " is not started without asking";
    } else if (why == "unread") {
        out.refusal = "the model rule \"" + rule.text + "\" is not fully understood and may speak against " + model;
    } else {
        out.refusal = model + " is off by the model rule \"" + rule.text + "\"";
    }
    out.refusal += ": nothing was sent";
    return out;
}

Choice take(const std::string& model) {
    Choice out;
    out.model = model;
    return out;
}

std::string family_of(const models::Route& route, const std::string& model) {
    if (route.hosted.empty() && (route.local || route.unsure || route.provider == providers::kLocal)) {
        return "local";
    }
    const std::string& name = !route.hosted.empty()                             ? route.hosted
                              : route.custom && !route.upstream_model.empty() ? route.upstream_model
                                                                                : model;
    // Its name may begin with "local"; where it runs is known better here.
    const std::string family = model_rule::family(name);
    return family == "local" ? "" : family;
}

// The families the provider of `route` can start, with the model id of each.
std::map<std::string, std::string> siblings(const models::Route& route) {
    std::map<std::string, std::string> out;
    const providers::Cloud* provider = route.custom ? nullptr : providers::find(route.provider);
    if (provider != nullptr) {
        for (const auto& preset : provider->presets) {
            out.emplace(model_rule::family(preset.first), preset.first);
        }
    }
    return out;
}

}  // namespace

nlohmann::json refusal_json(const Choice& choice) {
    return {{"why", choice.why}, {"family", choice.family}, {"text", choice.rule}, {"model", choice.starts}};
}

std::string family_of(const std::string& model, models::Look look) {
    if (agent::is_agent_model(model)) {
        return model_rule::family(model);
    }
    return family_of(models::resolve(model, look), model);
}

Choice for_run(const model_rule::Rule& rule, const std::string& model, bool named, bool confirmed) {
    if (!model_rule::is_active(rule)) {
        return take(model);
    }
    // A picture of OpenAI: run_image sends it there by its name, whatever models::resolve makes of the name (a prefix
    // override, a custom model of that id). It is judged as what it is.
    if (image::is_openai_model(model)) {
        const model_rule::Decision decision = model_rule::decide(rule, "gpt");
        return decision.ok() || confirmed ? take(model) : refuse(rule, model, "gpt", decision.why);
    }
    const bool agent_model = agent::is_agent_model(model);
    const bool bare = model == agent::kModel;
    // Where a model of the cloud that nobody knows may not start, one that is not known to run here may not either: what
    // Ollama said a while ago does not do, and neither does that it says nothing.
    const bool strict = !agent_model && !model_rule::decide(rule, "").ok();
    const models::Route route = models::resolve(model, strict ? models::Look::now : models::Look::kept);
    const std::string family = agent_model ? family_of(model) : family_of(route, model);
    const model_rule::Decision own = model_rule::decide(rule, family);
    if (strict && route.unsure && own.ok()) {
        if (confirmed) return take(model);
        Choice asked = refuse(rule, model, "", model_rule::decide(rule, "").why);
        asked.unsure = true;
        asked.refusal += "; the model" + models::not_local(route);
        return asked;
    }
    if ((named && !bare) || family == "local") {
        return own.ok() || confirmed ? take(model) : refuse(rule, model, family, own.why);
    }

    std::map<std::string, std::string> ids;
    if (agent_model) {
        for (const auto& name : kClaude) ids.emplace(name, std::string(agent::kModel) + ":" + name);
    } else {
        ids = siblings(route);
    }
    model_rule::ChooseOptions options;
    // Judged as the model it stands for: the id of a custom one says nothing, or something else.
    options.fallback = family.empty() ? "unknown" : family;
    options.fallback_named = !bare;
    options.can.emplace();
    for (const auto& entry : ids) options.can->push_back(entry.first);
    if (bare) {
        // The rule says nothing about Claude ("no GPT"): Claude Code keeps the model of its own settings.
        const bool free = std::all_of(kClaude.begin(), kClaude.end(), [&](const std::string& name) {
            return model_rule::decide(rule, name).ok() &&
                   std::find(rule.prefer.begin(), rule.prefer.end(), name) == rule.prefer.end();
        });
        if (free) return take(model);
    }
    const model_rule::Chosen chosen = model_rule::choose(rule, options);
    // `can` is what may stand in here, not what may start: the model itself stays when the rule prefers no other.
    if (!bare && own.ok() && (chosen.source == "left" || chosen.source == "nothing_left")) return take(model);
    if (chosen.model.empty()) {
        if (confirmed) return take(model);
        std::string why = own.why;
        if (why.empty()) why = rule.unreadable ? "unreadable" : model_rule::decide(rule, kClaude[0]).why;
        return refuse(rule, model, family, why);
    }
    if (chosen.source == "default" || chosen.model == family) {
        return take(model);
    }
    return take(ids[chosen.model]);
}

Chain for_chain(const model_rule::Rule& rule, const std::vector<std::string>& chain, bool named, bool confirmed) {
    Chain out;
    std::vector<std::string> away;  // allowed, in the cloud, and only next because the rule took a local model away
    bool local_gone = false;
    for (std::size_t i = 0; i < chain.size(); ++i) {
        // Each one by its own name, never another in its place: the chain is what the person or the client wrote down.
        const bool asked_for = i == 0 && named;
        const Choice choice = for_run(rule, chain[i], /*named=*/true, asked_for && confirmed);
        const bool here = family_of(chain[i]) == "local";
        if (choice.ok()) {
            (local_gone && !here ? away : out.models).push_back(chain[i]);
            continue;
        }
        // Ollama that does not answer is what a chain is for: the next one follows as it does without a rule.
        local_gone = local_gone || (here && !choice.unsure);
        if (out.refused.ok()) out.refused = choice;
        if (asked_for) return out;
    }
    // The chain of the settings: what the rule prefers comes first among the models in the cloud. A local one keeps its
    // place, so the preference moves no run off this machine.
    const auto preferred_first = [&rule](std::vector<std::string>& models) {
        std::vector<std::size_t> places;
        std::vector<std::string> cloud;
        for (std::size_t i = 0; i < models.size(); ++i) {
            if (family_of(models[i]) == "local") continue;
            places.push_back(i);
            cloud.push_back(models[i]);
        }
        const auto rank = [&](const std::string& model) {
            return std::find(rule.prefer.begin(), rule.prefer.end(), family_of(model)) - rule.prefer.begin();
        };
        std::stable_sort(cloud.begin(), cloud.end(),
                         [&](const std::string& a, const std::string& b) { return rank(a) < rank(b); });
        for (std::size_t i = 0; i < places.size(); ++i) models[places[i]] = cloud[i];
    };
    if (!named) {
        preferred_first(out.models);
        preferred_first(away);  // before the question names them
    }
    if (out.models.empty() && !named && !chain.empty()) {
        // What a yes asks: the cloud in place of the local model, or the first one when nothing is left of the chain.
        const std::vector<std::string> then = away.empty() ? std::vector<std::string>{chain.front()} : away;
        if (confirmed) {
            out.models = then;
        } else {
            out.refused.starts.clear();
            for (const auto& model : then) out.refused.starts += (out.refused.starts.empty() ? "" : ", ") + model;
            if (!away.empty()) {
                out.refused.refusal += "; next in the fallback chain, and not on this machine: " + out.refused.starts;
            }
        }
    }
    if (!out.models.empty()) out.refused = {};
    return out;
}

}  // namespace ai_desktop::model_choice

// The rule about models applied to a run: what a program names, what it takes on its own, and what may stand in.

#include <filesystem>
#include <string>
#include <vector>

#include "config.hpp"
#include "minitest.hpp"
#include "model_choice.hpp"
#include "models.hpp"

namespace mc = ai_desktop::model_choice;
namespace mr = ai_desktop::model_rule;

namespace {

using ai_desktop::models::Look;
using ai_desktop::models::Place;

// What Ollama says of its models.
struct Ollama {
    explicit Ollama(Place place) {
        ai_desktop::models::set_place_of([place](const std::string&, Look) { return place; });
    }
    ~Ollama() { ai_desktop::models::set_place_of({}); }
};

std::string run(const std::string& rule, const std::string& model, bool named = false, bool confirmed = false) {
    const auto choice = mc::for_run(mr::parse(rule), model, named, confirmed);
    return choice.ok() ? choice.model : "refused: " + choice.why;
}

std::string chain(const std::string& rule, const std::vector<std::string>& models, bool named = false,
                  bool confirmed = false) {
    const auto out = mc::for_chain(mr::parse(rule), models, named, confirmed);
    std::string text = out.refused.ok() ? "" : "refused: " + out.refused.why;
    for (const auto& model : out.models) text += (text.empty() ? "" : " ") + (model.empty() ? "(default)" : model);
    return text;
}

const std::string kFable = "claude-code:fable";

}  // namespace

TEST(model_choice_knows_what_a_model_is) {
    CHECK_EQ(mc::family_of("claude-code"), std::string(""));
    CHECK_EQ(mc::family_of(""), std::string("local"));
    CHECK_EQ(mc::family_of(kFable), std::string("fable"));
    CHECK_EQ(mc::family_of("claude-opus-5-5"), std::string("opus"));
    CHECK_EQ(mc::family_of("gpt-5-mini"), std::string("gpt"));
    CHECK_EQ(mc::family_of("llama3.1:8b"), std::string("local"));
    CHECK_EQ(mc::family_of("magnum-opus:7b"), std::string("local"));
    CHECK_EQ(mc::family_of("gpt-oss:120b-cloud"), std::string("gpt"));  // Ollama passes it on to its cloud
    CHECK_EQ(mc::family_of("glm-4.6:cloud"), std::string(""));
    CHECK_EQ(run("nur lokal", "glm-4.6:cloud", true), std::string("refused: only"));
    CHECK_EQ(run("keine Cloud", "glm-4.6:cloud", true), std::string("refused: off"));
}

TEST(model_choice_without_a_rule_changes_nothing) {
    for (const std::string model : {"claude-code", "claude-opus-5-5", "llama3.1:8b", "gpt-5-mini"}) {
        CHECK_EQ(run("", model), model);
        CHECK_EQ(run("", model, true), model);
    }
}

TEST(model_choice_a_named_model_is_refused_and_never_replaced) {
    CHECK_EQ(run("kein Fable", kFable, true), std::string("refused: off"));
    CHECK_EQ(run("nur Sonnet", "claude-opus-5-5", true), std::string("refused: only"));
    CHECK_EQ(run("kein Fable bis Montag", kFable, true), std::string("refused: unread"));
    CHECK_EQ(run("bevorzugt Opus", "claude-code:sonnet", true), std::string("claude-code:sonnet"));
    // The person saw it and wants it for this run.
    CHECK_EQ(run("kein Fable", kFable, true, true), kFable);
    const auto refused = mc::for_run(mr::parse("kein Fable"), kFable, true, false);
    CHECK_EQ(refused.family, std::string("fable"));
    CHECK_EQ(refused.rule, std::string("kein Fable"));
    CHECK(refused.refusal.find("kein Fable") != std::string::npos);
}

TEST(model_choice_claude_code_gets_a_model_by_name_when_the_rule_speaks_about_claude) {
    CHECK_EQ(run("kein Fable", "claude-code"), std::string("claude-code:opus"));
    CHECK_EQ(run("kein Fable", "claude-code", true), std::string("claude-code:opus"));
    CHECK_EQ(run("kein Fable, kein Opus", "claude-code"), std::string("claude-code:sonnet"));
    CHECK_EQ(run("bevorzugt Haiku", "claude-code"), std::string("claude-code:haiku"));
    CHECK_EQ(run("kein GPT", "claude-code"), std::string("claude-code"));
    CHECK_EQ(run("kein Claude", "claude-code"), std::string("refused: off"));
    CHECK_EQ(run("nur lokal", "claude-code"), std::string("refused: only"));
    // A yes is for what was refused: it does not send Claude Code back to the model of its own settings.
    CHECK_EQ(run("kein Fable", "claude-code", true, true), std::string("claude-code:opus"));
    CHECK_EQ(run("kein Claude", "claude-code", true, true), std::string("claude-code"));
}

TEST(model_choice_the_setting_of_a_program_gives_way_within_its_provider) {
    CHECK_EQ(run("kein Fable", "claude-code:fable"), std::string("claude-code:opus"));
    CHECK_EQ(mc::family_of(run("nur Sonnet", "claude-opus-5-5")), std::string("sonnet"));
    CHECK_EQ(mc::family_of(run("bevorzugt Haiku", "claude-opus-5-5")), std::string("haiku"));
    // No other company is asked instead.
    CHECK_EQ(run("kein GPT", "gpt-5-mini"), std::string("refused: off"));
    CHECK_EQ(run("bevorzugt Opus", "gpt-5-mini"), std::string("gpt-5-mini"));
}

TEST(model_choice_moves_no_run_off_this_machine) {
    const Ollama here(Place::here);
    for (const std::string rule : {"bevorzugt Opus", "nur Opus", "kein Fable", "nur lokal"}) {
        CHECK_EQ(run(rule, "llama3.1:8b"), std::string("llama3.1:8b"));
    }
    CHECK_EQ(run("nichts lokal, kein lokales Modell", "llama3.1:8b"), std::string("refused: off"));
    CHECK_EQ(chain("bevorzugt Opus", {"", "claude-opus-5-5"}), std::string("(default) claude-opus-5-5"));
}

TEST(model_choice_a_chain_leaves_this_machine_only_after_a_yes) {
    const std::vector<std::string> models = {"", "claude-opus-5-5"};
    for (const std::string rule : {"kein lokales Modell", "nur Cloud"}) {
        CHECK_EQ(chain(rule, models), std::string("refused: off"));
        CHECK_EQ(chain(rule, models, false, true), std::string("claude-opus-5-5"));
        CHECK_EQ(chain(rule, models, true), std::string("refused: off"));
    }
    CHECK_EQ(chain("kein lokales Modell bis Montag", models), std::string("refused: unread"));
    const auto refused = mc::for_chain(mr::parse("kein lokales Modell"), models, false, false).refused;
    CHECK_EQ(refused.starts, std::string("claude-opus-5-5"));
    CHECK(refused.refusal.find("not on this machine: claude-opus-5-5") != std::string::npos);
    // The question names what a yes starts: every model, the preferred one first.
    const std::vector<std::string> three = {"", "gpt-5", "claude-opus-5-5"};
    const auto asked = mc::for_chain(mr::parse("kein lokales Modell, bevorzugt Opus"), three, false, false).refused;
    CHECK_EQ(asked.starts, std::string("claude-opus-5-5, gpt-5"));
    CHECK_EQ(chain("kein lokales Modell, bevorzugt Opus", three, false, true), std::string("claude-opus-5-5 gpt-5"));
    // One in the cloud was first anyway; what is behind the local one stays out.
    CHECK_EQ(chain("kein lokales Modell", {"gpt-5-mini", "", "claude-opus-5-5"}), std::string("gpt-5-mini"));
    CHECK_EQ(chain("kein GPT, kein lokales Modell", {"gpt-5-mini", "", "claude-opus-5-5"}), std::string("refused: off"));
    // The cloud of Ollama is one as well.
    CHECK_EQ(chain("kein lokales Modell", {"llama3.1:8b", "glm-4.6:cloud"}), std::string("refused: off"));
}

TEST(model_choice_a_custom_model_is_judged_as_the_one_it_stands_for) {
    const auto dir = minitest::make_temp_dir("model-choice");
    minitest::set_env("AI_DESKTOP_CONFIG_DIR", dir.string());
    ai_desktop::config::reload();
    nlohmann::json made;
    const auto add = [&made](const char* id, const char* upstream) {
        return ai_desktop::models::custom_add({{"id", id}, {"provider", "anthropic"}, {"upstream_model", upstream}}, made).ok();
    };
    CHECK(add("house", "claude-fable-5-2"));
    CHECK(add("opus-like", "claude-fable-5-2"));  // the id says something else
    CHECK(add("home", "claude-opus-5-5"));
    for (const std::string model : {"house", "opus-like"}) {
        CHECK_EQ(run("kein Fable", model), std::string("refused: off"));
        CHECK_EQ(run("nur Opus", model), std::string("refused: only"));
        CHECK_EQ(run("nur Fable", model), model);
        CHECK_EQ(run("kein Fable", model, false, true), model);
    }
    CHECK_EQ(run("nur Opus", "home"), std::string("home"));
    CHECK_EQ(run("kein Fable", "home"), std::string("home"));
    CHECK_EQ(run("bevorzugt Haiku", "home"), std::string("home"));
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    ai_desktop::config::reload();
}

TEST(model_choice_a_chain_loses_what_is_off) {
    const std::vector<std::string> models = {"gpt-5-mini", "claude-opus-5-5", ""};
    CHECK_EQ(chain("", models), std::string("gpt-5-mini claude-opus-5-5 (default)"));
    CHECK_EQ(chain("kein GPT", models), std::string("claude-opus-5-5 (default)"));
    CHECK_EQ(chain("bevorzugt Opus", models), std::string("claude-opus-5-5 gpt-5-mini (default)"));
    CHECK_EQ(chain("bevorzugt Opus", models, true), std::string("gpt-5-mini claude-opus-5-5 (default)"));
    CHECK_EQ(chain("kein GPT", models, true), std::string("refused: off"));
    CHECK_EQ(chain("kein GPT, kein Opus", models, true, true), std::string("gpt-5-mini (default)"));
    CHECK_EQ(chain("nur Sonnet", {"gpt-5-mini", "claude-opus-5-5"}), std::string("refused: only"));
    CHECK_EQ(chain("nur Sonnet", {"gpt-5-mini", "claude-opus-5-5"}, false, true), std::string("gpt-5-mini"));
}

TEST(model_choice_a_renamed_model_of_the_cloud_of_ollama_is_none_of_this_machine) {
    const Ollama elsewhere(Place::elsewhere);
    for (const std::string model : {"mine", "local-mine", "local"}) {
        CHECK_EQ(mc::family_of(model), std::string(""));
        CHECK_EQ(run("nur lokal", model, true), std::string("refused: only"));
        CHECK_EQ(run("keine Cloud", model, true), std::string("refused: off"));
        CHECK_EQ(run("nur Opus", model, true), std::string("refused: only"));
        CHECK_EQ(run("kein lokales Modell", model, true), model);
        CHECK_EQ(chain("nur lokal", {model}), std::string("refused: only"));
    }
}

TEST(model_choice_no_cloud_wants_to_know_where_a_model_runs) {
    const Ollama unknown(Place::unknown);
    for (const std::string rule : {"nur lokal", "keine Cloud"}) {
        CHECK_EQ(run(rule, "mine"), std::string(rule == "nur lokal" ? "refused: only" : "refused: off"));
        CHECK_EQ(run(rule, "mine", true, true), std::string("mine"));
    }
    CHECK(mc::for_run(mr::parse("nur lokal"), "mine", true, false).refusal.find("not known to stay") != std::string::npos);
    CHECK_EQ(run("nur Opus", "mine", true), std::string("refused: only"));
    // One of the cloud that nobody knows may start under these: no question.
    CHECK_EQ(run("kein Fable", "mine", true), std::string("mine"));
    CHECK_EQ(run("bevorzugt Opus", "mine", true), std::string("mine"));
    CHECK_EQ(run("kein lokales Modell", "mine", true), std::string("refused: off"));
    // A chain goes on without a question, as without a rule; with one nothing in the cloud is allowed, it ends.
    CHECK_EQ(chain("nur Opus", {"mine", "claude-opus-5-5"}), std::string("claude-opus-5-5"));
    CHECK_EQ(chain("nur lokal", {"mine", "claude-opus-5-5"}), std::string("refused: only"));
    CHECK_EQ(chain("kein lokales Modell", {"mine", "claude-opus-5-5"}), std::string("refused: off"));
}

TEST(model_choice_no_cloud_asks_ollama_at_that_moment) {
    ai_desktop::models::set_place_of([](const std::string&, Look look) { return look == Look::now ? Place::elsewhere : Place::here; });
    CHECK_EQ(run("nur lokal", "mine", true), std::string("refused: only"));
    ai_desktop::models::set_place_of({});
}

TEST(model_choice_a_file_that_cannot_be_read_starts_nothing_in_the_cloud) {
    const Ollama here(Place::here);
    mr::Rule rule;
    rule.unreadable = true;
    for (const std::string model : {"claude-code", "claude-opus-5-5", "gpt-5-mini", "gpt-unknown"}) {
        CHECK_EQ(mc::for_run(rule, model, false, false).why, std::string("unreadable"));
        CHECK_EQ(mc::for_run(rule, model, true, false).why, std::string("unreadable"));
    }
    CHECK(mc::for_run(rule, "llama3.1:8b", false, false).ok());
}

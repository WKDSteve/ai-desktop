#include <chrono>
#include <string>
#include <vector>

#include "fallback.hpp"
#include "minitest.hpp"

namespace fb = ai_desktop::fallback;
using std::chrono::seconds;

namespace {

const fb::Clock::time_point kT0{};

fb::Step ok() { return {true, "", false}; }
fb::Step down() { return {false, "ollama: connection refused", false}; }

}  // namespace

TEST(parse_chain_trims_drops_empty_and_repeated_names) {
    const auto chain = fb::parse_chain(" a , b,,a,c ");
    CHECK_EQ(chain.size(), static_cast<size_t>(3));
    CHECK_EQ(chain[0], std::string("a"));
    CHECK_EQ(chain[2], std::string("c"));
    CHECK(fb::parse_chain("  ").empty());
}

TEST(chain_error_rejects_too_many_and_control_characters) {
    CHECK(fb::chain_error("").empty());
    CHECK(fb::chain_error("a,b,c").empty());
    CHECK(!fb::chain_error("1,2,3,4,5,6,7,8,9").empty());
    CHECK(!fb::chain_error(std::string("a,b\x01")).empty());
    CHECK(!fb::chain_error("a," + std::string(201, 'x')).empty());
}

TEST(failure_starts_a_cooldown_that_doubles_and_success_ends_it) {
    fb::Cooldowns cooldowns;
    const std::vector<std::string> chain{"local", "cloud"};
    cooldowns.failure("local", kT0, 30);
    CHECK(cooldowns.plan(chain, kT0 + seconds(29)) == (std::vector<std::string>{"cloud"}));
    CHECK(cooldowns.plan(chain, kT0 + seconds(30)) == chain);
    cooldowns.failure("local", kT0 + seconds(30), 30);  // second failure in a row: 60 s
    CHECK(cooldowns.plan(chain, kT0 + seconds(30 + 59)) == (std::vector<std::string>{"cloud"}));
    CHECK(cooldowns.plan(chain, kT0 + seconds(30 + 60)) == chain);
    cooldowns.success("local");
    CHECK(cooldowns.plan(chain, kT0 + seconds(31)) == chain);
}

TEST(the_cooldown_is_capped_at_ten_minutes) {
    fb::Cooldowns cooldowns;
    for (int i = 0; i < 12; ++i) {
        cooldowns.failure("m", kT0, 30);
    }
    CHECK(cooldowns.plan({"m", "n"}, kT0 + seconds(599)) == std::vector<std::string>{"n"});
    CHECK(cooldowns.plan({"m", "n"}, kT0 + seconds(600)).size() == 2);
}

TEST(a_chain_that_cools_down_entirely_tries_the_one_due_first) {
    fb::Cooldowns cooldowns;
    cooldowns.failure("a", kT0, 60);
    cooldowns.failure("b", kT0, 30);
    CHECK(cooldowns.plan({"a", "b"}, kT0 + seconds(1)) == (std::vector<std::string>{"b"}));
}

TEST(run_falls_through_to_the_next_model_and_names_the_failed_one) {
    fb::Cooldowns cooldowns;
    std::vector<std::string> tried;
    const auto outcome = fb::run({"local", "cloud"}, cooldowns, 30, [] { return kT0; }, nullptr,
                                 [&](const std::string& model) {
                                     tried.push_back(model);
                                     return model == "local" ? down() : ok();
                                 });
    CHECK(outcome.ok);
    CHECK_EQ(outcome.model, std::string("cloud"));
    CHECK_EQ(outcome.failed.size(), static_cast<size_t>(1));
    CHECK_EQ(outcome.failed[0].model, std::string("local"));
    CHECK_EQ(outcome.failed[0].error_kind, std::string("backend_error"));
    // The next request skips the dead backend without calling it.
    tried.clear();
    const auto second = fb::run({"local", "cloud"}, cooldowns, 30, [] { return kT0 + seconds(5); }, nullptr,
                                [&](const std::string& model) {
                                    tried.push_back(model);
                                    return ok();
                                });
    CHECK(tried == std::vector<std::string>{"cloud"});
    CHECK(second.failed.empty());
}

TEST(a_missing_key_moves_on_without_a_cooldown) {
    fb::Cooldowns cooldowns;
    const auto outcome = fb::run({"cloud", "local"}, cooldowns, 30, [] { return kT0; }, nullptr,
                                 [&](const std::string& model) {
                                     return model == "cloud" ? fb::Step{false, "ANTHROPIC_API_KEY not set", false} : ok();
                                 });
    CHECK(outcome.ok);
    CHECK_EQ(outcome.failed[0].error_kind, std::string("no_key"));
    CHECK_EQ(cooldowns.plan({"cloud", "local"}, kT0).size(), static_cast<size_t>(2));
}

TEST(run_fails_with_the_last_error_when_every_model_fails) {
    fb::Cooldowns cooldowns;
    const auto outcome = fb::run({"a", "b"}, cooldowns, 30, [] { return kT0; }, nullptr,
                                 [&](const std::string& model) {
                                     return fb::Step{false, model + ": down", false};
                                 });
    CHECK(!outcome.ok);
    CHECK_EQ(outcome.model, std::string("b"));
    CHECK_EQ(outcome.error_message, std::string("b: down"));
    CHECK_EQ(outcome.failed.size(), static_cast<size_t>(1));
}

TEST(a_stream_that_sent_text_does_not_fall_back) {
    fb::Cooldowns cooldowns;
    int tries = 0;
    const auto outcome = fb::run({"a", "b"}, cooldowns, 30, [] { return kT0; }, nullptr,
                                 [&](const std::string&) {
                                     ++tries;
                                     return fb::Step{false, "connection lost", true};
                                 });
    CHECK(!outcome.ok);
    CHECK_EQ(tries, 1);
}

TEST(before_runs_ahead_of_each_try_with_the_models_that_failed) {
    fb::Cooldowns cooldowns;
    std::vector<std::string> seen;
    fb::run({"a", "b"}, cooldowns, 30, [] { return kT0; },
            [&](const std::string& model, const std::vector<fb::Attempt>& failed) {
                seen.push_back(model + ":" + std::to_string(failed.size()));
            },
            [&](const std::string& model) { return model == "a" ? down() : ok(); });
    CHECK(seen == (std::vector<std::string>{"a:0", "b:1"}));
}

TEST(status_lists_the_models_that_cool_down) {
    fb::Cooldowns cooldowns;
    cooldowns.failure("a", kT0, 30);
    const auto status = cooldowns.status(kT0 + seconds(10));
    CHECK_EQ(status.size(), static_cast<size_t>(1));
    CHECK_EQ(status[0]["model"].get<std::string>(), std::string("a"));
    CHECK_EQ(status[0]["retry_in_s"].get<int>(), 20);
    CHECK(cooldowns.status(kT0 + seconds(30)).empty());
}

namespace {

const char* const kTooLong =
    R"(ollama: HTTP 400: {"error":{"code":400,"message":"request (4009 tokens) exceeds the available context size (2048 tokens), try increasing it","type":"exceed_context_size_error"}})";

}  // namespace

TEST(a_prompt_that_does_not_fit_has_a_kind_of_its_own) {
    const struct {
        const char* message;
        long long context;
    } said[] = {
        {kTooLong, 2048},
        {"openai: This model's maximum context length is 128,000 tokens. However, your messages resulted in 130000 tokens.",
         128000},
        {"openai: Your input exceeds the context window of this model. Please adjust your input and try again.", 0},
        {"anthropic: prompt is too long: 250000 tokens > 200000 maximum", 200000},
        {"anthropic: input length and `max_tokens` exceed context limit: 188240 + 21333 > 200000, decrease input length",
         200000},
        {"gemini: The input token count (1200000) exceeds the maximum number of tokens allowed (1048576).", 1048576},
    };
    for (const auto& item : said) {
        CHECK_EQ(fb::error_kind_for(item.message), std::string("context_overflow"));
        CHECK_EQ(fb::context_in(item.message), item.context);
    }
    for (const char* other : {"openai: Rate limit reached: limit 30000 tokens per minute, requested 31000",
                              "anthropic: max_tokens: 300000 > 64000, which is the maximum allowed number of output tokens",
                              "ollama: connection refused"}) {
        CHECK_EQ(fb::error_kind_for(other), std::string("backend_error"));
    }
}

TEST(after_an_overflow_only_a_model_with_a_larger_context_is_tried) {
    fb::Cooldowns cooldowns;
    std::vector<std::string> tried;
    std::vector<std::string> asked;
    const auto outcome = fb::run({"small", "same", "unknown", "large"}, cooldowns, 30, [] { return kT0; }, nullptr,
                                 [&](const std::string& model) {
                                     tried.push_back(model);
                                     return model == "large" ? ok() : fb::Step{false, kTooLong, false};
                                 },
                                 [&](const std::string& model) {
                                     asked.push_back(model);
                                     return model == "same" ? 2048LL : model == "large" ? 200000LL : 0LL;
                                 });
    CHECK(outcome.ok);
    CHECK(tried == (std::vector<std::string>{"small", "large"}));
    CHECK(asked == (std::vector<std::string>{"same", "unknown", "large"}));
    CHECK_EQ(outcome.failed.size(), static_cast<size_t>(1));
    CHECK_EQ(outcome.failed[0].error_kind, std::string("context_overflow"));
    // No cooldown: the next prompt, a shorter one, goes to the first model again.
    CHECK_EQ(cooldowns.plan({"small", "large"}, kT0).size(), static_cast<size_t>(2));
}

TEST(an_overflow_without_a_larger_model_is_reported) {
    fb::Cooldowns cooldowns;
    for (const char* message : {kTooLong, "openai: Your input exceeds the context window of this model."}) {
        int tries = 0;
        // The second message names no size and nobody knows it: then no other model can be called larger.
        const auto outcome = fb::run({"a", "b"}, cooldowns, 30, [] { return kT0; }, nullptr,
                                     [&](const std::string&) {
                                         ++tries;
                                         return fb::Step{false, message, false};
                                     },
                                     [&](const std::string& model) {
                                         return model == "b" ? (message == kTooLong ? 2048LL : 1000000LL) : 0LL;
                                     });
        CHECK(!outcome.ok);
        CHECK_EQ(tries, 1);
        CHECK_EQ(outcome.model, std::string("a"));
        CHECK_EQ(outcome.error_message.rfind(message, 0), static_cast<size_t>(0));
        CHECK(outcome.error_message.find("no other model of the chain is known to have a larger context") !=
              std::string::npos);
        CHECK(outcome.failed.empty());
    }
}

TEST(a_failure_after_an_overflow_does_not_open_the_way_to_a_smaller_model) {
    fb::Cooldowns cooldowns;
    std::vector<std::string> tried;
    const auto outcome = fb::run({"small", "large", "tiny"}, cooldowns, 30, [] { return kT0; }, nullptr,
                                 [&](const std::string& model) {
                                     tried.push_back(model);
                                     return model == "small" ? fb::Step{false, kTooLong, false} : down();
                                 },
                                 [](const std::string& model) { return model == "large" ? 200000LL : 1024LL; });
    CHECK(tried == (std::vector<std::string>{"small", "large"}));
    CHECK_EQ(outcome.error_message, std::string("ollama: connection refused"));
    CHECK_EQ(cooldowns.plan({"small", "large"}, kT0).size(), static_cast<size_t>(1));
}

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

// The local participant of the hub (src/hub_local.hpp): what it answers, to whom, and how the text is made fit.

#include "cli.hpp"
#include "hub.hpp"
#include "hub_local.hpp"
#include "minitest.hpp"

using namespace ai_desktop;
using nlohmann::json;

static_assert(hub_local::kMaxReplyBytes == hub::kMaxTextBytes, "the reply fits what the hub takes");

TEST(only_a_task_and_a_question_are_answered_and_only_to_the_role) {
    const json task = {{"seq", 7u}, {"kind", "task"}, {"from", "boss"}, {"private", false}, {"to", "local"}};
    const auto report = hub_local::reply_for(task, "done");
    CHECK(report.has_value());
    CHECK((*report)["to"] == "orchestrator");
    CHECK((*report)["kind"] == "report");
    CHECK((*report)["reply_to"] == 7u);
    CHECK((*report)["client_id"] == "local-7");
    CHECK((*report)["private"] == false);
    CHECK((*report)["text"] == "done");

    const auto answer = hub_local::reply_for({{"seq", 8u}, {"kind", "question"}}, "yes");
    CHECK((*answer)["kind"] == "answer");
    CHECK((*answer)["private"] == true);  // nobody said it is public

    for (const char* kind : {"report", "answer", "note", "blocked", "handover"}) {
        CHECK(!hub_local::reply_for({{"seq", 9u}, {"kind", kind}}, "x").has_value());
    }
    CHECK(!hub_local::reply_for({{"kind", "task"}}, "x").has_value());
    CHECK(!hub_local::reply_for(json(nullptr), "x").has_value());
}

TEST(the_text_of_a_model_is_made_fit_for_the_hub) {
    CHECK_EQ(hub_local::clean_reply("a\r\nb\tc\x01\x7f"), std::string("a\nb\tc"));
    // Cut before the two bytes of the umlaut, not between them.
    CHECK_EQ(hub_local::clean_reply("ab\xc3\xa4", 3), std::string("ab"));
    CHECK_EQ(hub_local::clean_reply("ab\xc3\xa4", 4), std::string("ab\xc3\xa4"));
    CHECK((*hub_local::reply_for({{"seq", 1u}, {"kind", "task"}}, " \r\n"))["text"] ==
          "(the model answered with no text)");
}

TEST(hub_cloud_takes_the_same_flags) {
    const auto parsed = cli::parse({"hub-cloud", "--model", "claude-sonnet-5-6", "--once"});
    CHECK(parsed.command == cli::Command::HubCloud);
    CHECK_EQ(parsed.model, std::string("claude-sonnet-5-6"));
    CHECK(parsed.once);
    CHECK(cli::parse({"hub-cloud", "--settings"}).command == cli::Command::Invalid);
}

TEST(hub_local_takes_its_flags) {
    const auto parsed = cli::parse({"hub-local", "--model", "llama3.1:8b", "--once", "--max-per-hour", "5"});
    CHECK(parsed.command == cli::Command::HubLocal);
    CHECK_EQ(parsed.model, std::string("llama3.1:8b"));
    CHECK(parsed.once);
    CHECK_EQ(parsed.per_hour, 5);
    CHECK(cli::parse({"hub-local", "--max-per-hour", "0"}).command == cli::Command::Invalid);
    CHECK(cli::parse({"hub-local", "--model"}).command == cli::Command::Invalid);
    CHECK(cli::parse({"hub-wait", "--once"}).command == cli::Command::Invalid);
}

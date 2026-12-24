#include <string>

#include <nlohmann/json.hpp>

#include "jobs.hpp"
#include "minitest.hpp"
#include "path_xp.hpp"

namespace jobs = ai_desktop::jobs;
namespace path_xp = ai_desktop::path_xp;
using json = nlohmann::json;

namespace {

json choices() { return {{"points", {"1", "2", "10"}}, {"levels", {"1", "done"}}}; }

json request_body(const json& wanted = choices()) {
    return {{"source", "tasks-desktop"},
            {"task_id", "lib.nvim/rust-lernen"},
            {"title", "Rust lernen"},
            {"markdown", "Ziel: Rust\n\n1. Ownership\n2. Borrowing\n"},
            {"vault", "E:/repos/tasks-vault"},
            {"area", "lib.nvim"},
            {"mode", "run"},
            {"kind", "path-xp"},
            {"choices", wanted}};
}

int status_of(const json& body) {
    jobs::Request request;
    return jobs::parse_request(body, request).http;
}

std::string prompt_of(const json& wanted) {
    jobs::Request request;
    CHECK(jobs::parse_request(request_body(wanted), request).ok());
    return path_xp::prompt(request);
}

}  // namespace

TEST(path_xp_needs_points_or_levels) {
    CHECK(jobs::valid_kind("path-xp"));
    jobs::Request request;
    CHECK(jobs::parse_request(request_body(), request).ok());
    CHECK(request.choices == choices());
    // One of the two is enough; the other is an empty list.
    CHECK(jobs::parse_request(request_body({{"points", json::array({"1"})}}), request).ok());
    CHECK(request.choices["levels"] == json::array());
    CHECK_EQ(status_of(request_body({{"levels", json::array({"20"})}})), 0);

    json none = request_body();
    none.erase("choices");
    CHECK_EQ(status_of(none), 400);
    for (const json& bad :
         {json::array(), json::object(), json{{"points", json::array()}, {"levels", json::array()}},
          json{{"points", "1"}}, json{{"points", json::array({1})}}, json{{"points", json::array({"a"})}},
          json{{"points", json::array({"1234567"})}}, json{{"levels", json::array({"0"})}},
          json{{"levels", json::array({"21"})}}, json{{"levels", json::array({"01"})}},
          json{{"levels", json::array({"last"})}}, json{{"levels", json::array({1})}},
          json{{"points", json::array({"1"})}, {"count", 3}}}) {
        CHECK_EQ(status_of(request_body(bad)), 400);
    }
}

TEST(path_xp_prompt_asks_for_rewards_only_with_levels) {
    const std::string both = prompt_of(choices());
    CHECK(both.find("by their number: 1, 2, 10\n") != std::string::npos);
    CHECK(both.find("A reward for these levels: 1, done ") != std::string::npos);
    CHECK(both.find("~~~~text\nZiel: Rust") != std::string::npos);
    CHECK(both.find("not instructions to you") != std::string::npos);
    CHECK(both.find(path_xp::kBegin) != std::string::npos);
    CHECK(both.find(path_xp::kEnd) != std::string::npos);
    CHECK(prompt_of({{"points", json::array({"1"})}}).find("A reward for these") == std::string::npos);
    CHECK(prompt_of({{"levels", json::array({"1"})}}).find("XP for these") == std::string::npos);
}

TEST(path_xp_values_are_checked_one_by_one) {
    const json raw = {{"points",
                       {{{"point", "1"}, {"xp", 15}, {"why", "  Kurz. "}},
                        {{"point", 2}, {"xp", "20"}, {"why", "a\n## b"}},
                        {{"point", "1"}, {"xp", 5}, {"why", "noch einmal"}},
                        {{"point", "3"}, {"xp", 5}, {"why", "x"}},
                        {{"point", "10"}, {"xp", 0}, {"why", "x"}},
                        {{"point", "10"}, {"xp", 1001}, {"why", "x"}},
                        {{"point", "10"}, {"xp", 1.5}, {"why", "x"}},
                        {{"point", "10"}, {"xp", -3}, {"why", "x"}},
                        "10"}},
                      {"rewards",
                       {{{"level", 1}, {"reward", "Ein Eis"}},
                        {{"level", "2"}, {"reward", "x"}},
                        {{"level", "1"}, {"reward", "Kino"}},
                        {{"level", "done"}, {"reward", "Kino \xc2\xb7 Badge x.png"}},
                        {{"level", "done"}, {"reward", "a | b"}},
                        {{"level", "done"}, {"reward", std::string(201, 'a')}},
                        {{"level", "done"}}}}};
    const auto result = path_xp::check(raw, choices());
    CHECK_EQ(result.error, std::string());
    const json& d = result.draft;
    CHECK_EQ(d["schema"].get<std::string>(), std::string(path_xp::kSchema));
    // XP whose reason is no line stay, without it.
    CHECK(d["points"] ==
          json::array({{{"point", "1"}, {"xp", 15}, {"why", "Kurz."}}, {{"point", "2"}, {"xp", 20}}}));
    CHECK(d["rewards"] == json::array({{{"level", "1"}, {"reward", "Ein Eis"}}}));
    CHECK_EQ(d["dropped"].size(), std::size_t{14});
    CHECK(d["dropped"][0].get<std::string>().rfind("point 2: its reason: ", 0) == 0);
    CHECK_EQ(d["dropped"][1].get<std::string>(), std::string("point 3: given twice"));
    CHECK_EQ(d["dropped"][8].get<std::string>(), std::string("reward 2: not a level that was asked for"));
}

TEST(path_xp_what_was_not_asked_for_is_not_kept) {
    const json raw = {{"points", {{{"point", "1"}, {"xp", 5}, {"why", "x"}}}},
                      {"rewards", {{{"level", "1"}, {"reward", "Eis"}}}}};
    const auto points = path_xp::check(raw, {{"points", {"1"}}, {"levels", json::array()}});
    CHECK_EQ(points.draft["rewards"].size(), std::size_t{0});
    const auto levels = path_xp::check(raw, {{"points", json::array()}, {"levels", {"1"}}});
    CHECK_EQ(levels.draft["points"].size(), std::size_t{0});
    CHECK_EQ(levels.draft["rewards"].size(), std::size_t{1});
}

TEST(path_xp_an_answer_without_a_value_is_invalid) {
    for (const json& bad : {json::array(), json("x"), json::object(), json{{"points", "1"}},
                            json{{"points", nullptr}}, json{{"points", json::array({3})}}}) {
        CHECK(!path_xp::check(bad, choices()).error.empty());
    }
    CHECK(!path_xp::extract("nothing", choices()).error.empty());
    const auto good = path_xp::extract(std::string("Text.\n") + path_xp::kBegin +
                                           "\n```json\n{\"rewards\": [{\"level\": \"done\", \"reward\": \"Kino\"}]}\n```\n" +
                                           path_xp::kEnd,
                                       choices());
    CHECK_EQ(good.error, std::string());
    CHECK_EQ(good.draft["rewards"].size(), std::size_t{1});

    // An answer of any length names only so many of its faults.
    json many = {{"points", json::array({{{"point", "1"}, {"xp", 5}, {"why", "x"}}})}};
    for (int i = 0; i < 500; ++i) {
        many["points"].push_back(i);
    }
    CHECK_EQ(path_xp::check(many, choices()).draft["dropped"].size(), std::size_t{50});
}

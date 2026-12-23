#include <string>

#include "machines.hpp"
#include "minitest.hpp"
#include "nlohmann/json.hpp"

using json = nlohmann::json;
namespace machines = ai_desktop::machines;

namespace {

json doc() {
    return {{"schema", "testing-machines/1"},
            {"generated", "2026-12-23T19:00:00Z"},
            {"machines",
             json::array({{{"id", "box1"},
                           {"label", "box1"},
                           {"kind", "ssh"},
                           {"state", "online"},
                           {"checked", "2026-12-23T19:00:00Z"},
                           {"load", {{"cpu_percent", 12}}},
                           {"current", {{"what", "ci commit"}, {"repo", "x.nvim"}, {"sha", "0123abcd"}, {"since", "2026-12-23T18:58:00Z"}}},
                           {"stats", {{"runs_7d", 12}, {"busy_s_7d", 4200}, {"green_7d", 11}}}}})}};
}

}  // namespace

TEST(machines_pass_on_what_the_tile_shows) {
    json out;
    std::string error;
    CHECK(machines::parse(doc().dump(), out, &error));
    const json& m = out["machines"][0];
    CHECK_EQ(m["id"].get<std::string>(), std::string("box1"));
    CHECK_EQ(m["state"].get<std::string>(), std::string("online"));
    CHECK_EQ(m["current"]["what"].get<std::string>(), std::string("ci commit"));
    CHECK_EQ(m["current"]["repo"].get<std::string>(), std::string("x.nvim"));
    CHECK_EQ(m["stats"]["green_7d"].get<int>(), 11);
    CHECK(!m.contains("kind"));
    CHECK(!m.contains("load"));
    CHECK(!m["current"].contains("sha"));
}

TEST(machines_never_pass_an_address_a_user_or_a_mac) {
    json d = doc();
    d["machines"][0]["address"] = "192.0.2.10";
    d["machines"][0]["user"] = "tester";
    d["machines"][0]["mac"] = "02:00:00:00:00:01";
    d["machines"][0]["current"]["host"] = "192.0.2.10";
    json out;
    CHECK(machines::parse(d.dump(), out, nullptr));
    const std::string text = out.dump();
    CHECK(text.find("192.0.2.10") == std::string::npos);
    CHECK(text.find("tester") == std::string::npos);
    CHECK(text.find("02:00:00") == std::string::npos);
}

TEST(machines_clean_hostile_text_and_unknown_states) {
    json d = doc();
    d["machines"][0]["label"] = std::string("a\x1b[31m<b>\xe2\x80\xae" "x");
    d["machines"][0]["state"] = "on fire";
    d["machines"][0]["stats"]["runs_7d"] = -3;
    d["machines"][0]["stats"]["busy_s_7d"] = 1.5;
    json out;
    CHECK(machines::parse(d.dump(), out, nullptr));
    const json& m = out["machines"][0];
    CHECK_EQ(m["label"].get<std::string>(), std::string("a31mbx"));
    CHECK_EQ(m["state"].get<std::string>(), std::string("unknown"));
    CHECK(!m["stats"].contains("runs_7d"));
    CHECK(!m["stats"].contains("busy_s_7d"));
    CHECK(m["stats"].contains("green_7d"));
}

TEST(machines_refuse_another_schema_and_cap_the_list) {
    json out;
    std::string error;
    json d = doc();
    d["schema"] = "testing-machines/2";
    CHECK(!machines::parse(d.dump(), out, &error));
    CHECK(!machines::parse("not json", out, &error));
    d = doc();
    for (int i = 0; i < 60; ++i) d["machines"].push_back({{"id", "m" + std::to_string(i)}});
    CHECK(machines::parse(d.dump(), out, nullptr));
    CHECK_EQ(out["machines"].size(), static_cast<std::size_t>(32));
    CHECK_EQ(out["machines"][5]["state"].get<std::string>(), std::string("unknown"));
}

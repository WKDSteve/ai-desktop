// The door for other computers: which addresses it takes, who may come through, and where a session sends its secret.

#include <string>

#include "cli.hpp"
#include "config.hpp"
#include "hub.hpp"
#include "minitest.hpp"

namespace hub = ai_desktop::hub;
using json = nlohmann::json;

namespace {

std::string address(const std::string& text) {
    std::string why;
    const std::string out = hub::tailnet_address(text, why);
    CHECK_EQ(out.empty(), !why.empty());
    return out;
}

}  // namespace

TEST(the_door_takes_only_an_address_in_a_tailnet_that_funnel_cannot_open) {
    CHECK_EQ(address("https://PC.Example-Net.ts.net:8444/"), std::string("https://pc.example-net.ts.net:8444"));
    const hub::Remote remote{true, "https://pc.example-net.ts.net:8444", 8091};
    CHECK_EQ(remote.host(), std::string("pc.example-net.ts.net:8444"));
    for (const char* bad :
         {"", "pc.example-net.ts.net:8444", "http://pc.example-net.ts.net:8444", "https://pc.example.com:8444",
          "https://pc.example-net.ts.net", "https://pc.example-net.ts.net:443", "https://pc.example-net.ts.net:8443",
          "https://pc.example-net.ts.net:10000", "https://pc.example-net.ts.net:70000", "https://ts.net:8444",
          "https://a@pc.example-net.ts.net:8444", "https://pc.example-net.ts.net:8444/mcp",
          "https://pc.example-net.ts.net.evil.example:8444", "https://pc.example-net.ts.net:8444\r\nX: y"}) {
        CHECK_EQ(address(bad), std::string(""));
    }
}

TEST(nobody_comes_from_another_computer_until_the_person_allowed_it) {
    const auto dir = minitest::make_temp_dir("hub-door");
    minitest::set_env("AI_DESKTOP_CONFIG_DIR", dir.u8string());
    ai_desktop::config::reload();
    {
        hub::Hub one(dir / "hub-log", hub::system_clock());
        CHECK(!one.remote().open);
        CHECK_EQ(one.set_remote({{"open", true}}).http, 400);  // no address
        CHECK_EQ(one.set_remote({{"port", 80}}).http, 400);
        CHECK_EQ(one.set_remote({{"adress", ""}}).http, 400);
        CHECK(one.set_remote({{"open", true}, {"address", "https://pc.example-net.ts.net:8444"}, {"port", 9000}}).ok());
        CHECK(!one.remote().open);  // the hub itself is off
        CHECK(one.configure({{"enabled", true}}).ok());
        CHECK(one.remote().open);
        CHECK_EQ(one.set_remote({{"address", ""}}).http, 400);  // it stays open with the one it has

        std::string secret;
        CHECK(one.add({{"id", "a"}, {"provider", "claude"}}, secret).ok());
        const std::string who = "Bearer " + secret;
        CHECK_EQ(one.may_be_remote(who).http, 403);
        CHECK_EQ(one.may_be_remote("Bearer x").http, 401);
        CHECK(one.change("a", {{"remote_ok", true}}).ok());
        CHECK(one.may_be_remote(who).ok());
        CHECK(one.change("a", {{"name", "b"}}).ok());
        CHECK(one.may_be_remote(who).ok());
        CHECK(one.change("a", {{"remote_ok", false}}).ok());
        CHECK_EQ(one.may_be_remote(who).http, 403);
    }
    ai_desktop::config::reload();
    {
        hub::Hub again(dir / "hub-log", hub::system_clock());
        const auto remote = again.remote();
        CHECK(remote.open);
        CHECK_EQ(remote.port, 9000);
        CHECK_EQ(remote.host(), std::string("pc.example-net.ts.net:8444"));
    }
    minitest::set_env("AI_DESKTOP_CONFIG_DIR", "");
    ai_desktop::config::reload();
    minitest::remove_tree(dir);
}

TEST(the_secret_of_a_session_goes_over_https_or_stays_on_this_machine) {
    namespace cli = ai_desktop::cli;
    CHECK_EQ(cli::hub_address("https://pc.example-net.ts.net:8444/"), std::string("https://pc.example-net.ts.net:8444"));
    CHECK_EQ(cli::hub_address("http://127.0.0.1:8080"), std::string("http://127.0.0.1:8080"));
    for (const char* bad : {"", "http://pc.example-net.ts.net:8444", "http://127.evil.example:80", "pc:8444", "ftp://127.0.0.1",
                            "https://x@y.example", "https://pc.example-net.ts.net:8444/mcp"}) {
        CHECK_EQ(cli::hub_address(bad), std::string(""));
    }
}

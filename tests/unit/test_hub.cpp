// The hub: who may send what to whom, one holder of the role, nothing lost and nothing private given away.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "config.hpp"
#include "hub.hpp"
#include "minitest.hpp"

namespace fs = std::filesystem;
namespace hub = ai_desktop::hub;
using json = nlohmann::json;

namespace {

// A hub of its own: config folder, log and clocks.
struct Place {
    fs::path dir = minitest::make_temp_dir("hub");
    fs::path log_dir = dir / "hub-log";
    std::string now = "2026-12-31T18:00:00Z";
    std::int64_t ms = 1000;
    std::chrono::steady_clock::time_point steady{};
    hub::limits::Moment moment{1000000, 1, 12 * 60};
    std::unique_ptr<hub::Hub> it;

    Place() {
        minitest::set_env("AI_DESKTOP_CONFIG_DIR", dir.u8string());
        ai_desktop::config::reload();
        restart();
        CHECK(it->configure({{"enabled", true}}).ok());
    }
    ~Place() {
        it.reset();
        minitest::set_env("AI_DESKTOP_CONFIG_DIR", "");
        ai_desktop::config::reload();
        minitest::remove_tree(dir);
    }
    void restart() {
        hub::Clock clock;
        clock.iso = [this] { return now; };
        clock.epoch_ms = [this] { return ms; };
        clock.steady = [this] { return steady; };
        clock.moment = [this] { return moment; };
        it = std::make_unique<hub::Hub>(log_dir, clock);
    }
    // Adds a participant and gives its Authorization header.
    std::string add(const std::string& id, bool private_ok = true, const std::string& provider = "claude") {
        std::string secret;
        const auto st = it->add({{"id", id}, {"provider", provider}, {"private_ok", private_ok}}, secret);
        CHECK_EQ(st.message, std::string(""));
        CHECK_EQ(secret.size(), static_cast<std::size_t>(64));
        return "Bearer " + secret;
    }
    std::uint64_t term() { return it->overview()["term"].get<std::uint64_t>(); }
    void lead(const json& id) { CHECK(it->assign({{"participant", id}, {"if_term", term()}}).ok()); }
    int send(const std::string& who, json body, json* out = nullptr) {
        steady += std::chrono::seconds(3);  // below the rate limit
        json answer;
        const auto st = it->send(who, body, answer);
        if (out) *out = answer;
        return st.http;
    }
    json inbox(const std::string& who) {
        json out;
        CHECK(it->inbox(who, out).ok());
        return out;
    }
    std::string file(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }
    std::string log() { return file(log_dir / "2026-12.jsonl"); }
};

json note(const std::string& to, const std::string& text = "hello") {
    return {{"to", to}, {"kind", "note"}, {"text", text}};
}

}  // namespace

TEST(hub_is_off_until_the_person_turns_it_on) {
    Place p;
    const auto a = p.add("a");
    CHECK(p.it->configure({{"enabled", false}}).ok());
    json out;
    CHECK_EQ(p.it->me(a, out).http, 403);
    CHECK_EQ(p.it->me("Bearer " + std::string(64, '0'), out).http, 401);  // a stranger does not learn that it is off
    CHECK_EQ(p.it->configure(json::object()).http, 400);
    CHECK_EQ(p.it->configure({{"enable", true}}).http, 400);
    CHECK_EQ(p.it->configure({{"enabled", 1}}).http, 400);
}

TEST(hub_knows_sha256) {
    CHECK_EQ(hub::sha256_hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}

TEST(hub_takes_the_sender_from_the_secret_never_from_the_message) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    json forged = note("orchestrator");
    forged["from"] = "boss";
    CHECK_EQ(p.send(a, forged), 400);
    CHECK_EQ(p.send(a, note("orchestrator")), 0);
    CHECK_EQ(p.inbox(boss)["messages"][0]["from"].get<std::string>(), std::string("a"));
    CHECK_EQ(p.inbox(boss)["messages"][0]["from_orchestrator"].get<bool>(), false);
}

TEST(hub_keeps_only_the_digest_of_a_secret) {
    Place p;
    const auto a = p.add("a");
    const std::string secret = a.substr(7);
    const std::string stored = p.file(p.dir / "config.json");
    CHECK(stored.find(hub::sha256_hex(secret)) != std::string::npos);
    CHECK(stored.find(secret) == std::string::npos);
    CHECK(p.log().find(secret) == std::string::npos);
    CHECK(p.it->overview().dump().find("secret") == std::string::npos);
    json out;
    CHECK_EQ(p.it->me("Bearer " + hub::sha256_hex(secret), out).http, 401);  // the digest is no secret
    CHECK_EQ(p.it->me(secret, out).http, 401);
    CHECK_EQ(p.it->me("", out).http, 401);
}

TEST(hub_a_renewed_or_removed_secret_stops_at_once) {
    Place p;
    const auto a = p.add("a");
    std::string fresh;
    json out;
    CHECK(p.it->renew("a", fresh).ok());
    CHECK_EQ(p.it->me(a, out).http, 401);
    CHECK_EQ(p.it->me("Bearer " + fresh, out).http, 0);
    CHECK(p.it->remove("a").ok());
    CHECK_EQ(p.it->me("Bearer " + fresh, out).http, 401);
    CHECK_EQ(p.it->remove("a").http, 404);
    CHECK_EQ(p.it->renew("a", fresh).http, 404);
}

TEST(hub_checks_a_new_participant) {
    Place p;
    std::string secret;
    for (const char* id : {"", "A", "a b", "-a", "a-", "a--b", "orchestrator", "ä"}) {
        CHECK_EQ(p.it->add({{"id", id}, {"provider", "claude"}}, secret).http, 400);
    }
    CHECK_EQ(p.it->add({{"id", std::string(41, 'a')}, {"provider", "claude"}}, secret).http, 400);
    CHECK_EQ(p.it->add({{"id", "a"}, {"provider", "nobody"}}, secret).http, 400);
    CHECK_EQ(p.it->add({{"id", "a"}, {"provider", "claude"}, {"name", "x\ny"}}, secret).http, 400);
    CHECK_EQ(p.it->add({{"id", "a"}, {"provider", "claude"}, {"privat_ok", true}}, secret).http, 400);
    CHECK_EQ(secret, std::string(""));
    p.add("a");
    CHECK_EQ(p.it->add({{"id", "a"}, {"provider", "claude"}}, secret).http, 409);
    // Nobody is trusted with private text unless the person says so.
    CHECK(p.it->add({{"id", "b"}, {"provider", "local"}}, secret).ok());
    CHECK_EQ(p.it->overview()["participants"][1]["private_ok"].get<bool>(), false);
    for (int i = 2; i < static_cast<int>(hub::kMaxParticipants); ++i) p.add("p" + std::to_string(i));
    CHECK_EQ(p.it->add({{"id", "one-more"}, {"provider", "claude"}}, secret).http, 409);
}

TEST(hub_only_the_orchestrator_writes_to_the_others_and_hands_out_tasks) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.add("b");
    p.lead("boss");
    CHECK_EQ(p.send(a, note("b")), 403);
    json task = {{"to", "a"}, {"kind", "task"}, {"text", "do it"}, {"term", p.term()}};
    CHECK_EQ(p.send(boss, task), 0);
    CHECK_EQ(p.inbox(a)["messages"][0]["term"].get<std::uint64_t>(), p.term());
    json from_worker = {{"to", "orchestrator"}, {"kind", "task"}, {"text", "do it"}};
    CHECK_EQ(p.send(a, from_worker), 403);
    from_worker["term"] = p.term();
    CHECK_EQ(p.send(a, from_worker), 409);
    json without_term = {{"to", "a"}, {"kind", "task"}, {"text", "do it"}};
    CHECK_EQ(p.send(boss, without_term), 400);
    CHECK_EQ(p.send(boss, note("boss")), 400);
    CHECK_EQ(p.send(boss, note("orchestrator")), 400);
    CHECK_EQ(p.send(boss, note("nobody")), 404);
}

TEST(hub_the_old_orchestrator_is_refused_once_the_role_moved) {
    Place p;
    const auto a = p.add("a");
    const auto b = p.add("b");
    p.add("c");
    p.lead("a");
    const auto old = p.term();
    p.lead("b");
    const json task = {{"to", "c"}, {"kind", "task"}, {"text", "x"}, {"term", old}};
    CHECK_EQ(p.send(a, task), 409);
    CHECK_EQ(p.send(a, note("c")), 403);
    // And with the role back: what was meant for the first term does not go out in the third.
    p.lead("a");
    CHECK_EQ(p.send(a, task), 409);
    CHECK_EQ(p.send(b, note("c")), 403);
    // Two people at two dashboards: the second one is told.
    CHECK_EQ(p.it->assign({{"participant", "b"}, {"if_term", old}}).http, 409);
    CHECK_EQ(p.it->assign({{"participant", "b"}}).http, 400);
    CHECK_EQ(p.it->assign({{"participant", "x"}, {"if_term", p.term()}}).http, 404);
    CHECK_EQ(p.it->overview()["orchestrator"].get<std::string>(), std::string("a"));
}

TEST(hub_a_late_no_does_not_decline_a_request_that_moved) {
    Place p;
    p.add("boss");
    const std::string worker = p.add("worker");
    const std::string worker2 = p.add("worker2");
    p.lead("boss");
    json out, question;
    CHECK(p.it->request_role(worker, {{"to", "worker"}}, out, question).ok());
    const auto t = p.term();
    // A no carrying a term that is not the waiting request's is refused: it must not decline a request that moved since.
    CHECK_EQ(p.it->decline_role(t + 1).http, 409);
    // The refused no changed nothing: the right term still declines the request that stands.
    CHECK(p.it->decline_role(t).ok());
    // And now nothing stands, so even the right term is a 409.
    CHECK_EQ(p.it->decline_role(t).http, 409);
    // if_term 0 keeps the dashboard path unguarded: a fresh request is declined with no term given.
    CHECK(p.it->request_role(worker2, {{"to", "worker2"}}, out, question).ok());
    CHECK(p.it->decline_role().ok());
}

TEST(hub_what_was_sent_to_the_role_waits_for_whoever_holds_it) {
    Place p;
    const auto a = p.add("a");
    const auto b = p.add("b");
    const auto w = p.add("w");
    CHECK_EQ(p.send(w, note("orchestrator", "one")), 0);  // nobody holds it yet
    p.lead("a");
    CHECK_EQ(p.send(w, note("orchestrator", "two")), 0);
    CHECK_EQ(p.inbox(a)["messages"].size(), static_cast<std::size_t>(2));
    CHECK(p.it->remove("a").ok());
    CHECK(p.it->overview()["orchestrator"].is_null());
    CHECK_EQ(p.inbox(b)["messages"].size(), static_cast<std::size_t>(0));
    p.lead("b");
    const json got = p.inbox(b)["messages"];
    CHECK_EQ(got.size(), static_cast<std::size_t>(2));
    CHECK_EQ(got[0]["text"].get<std::string>(), std::string("one"));
}

TEST(hub_removing_the_orchestrator_ends_its_term) {
    Place p;
    p.add("a");
    p.lead("a");
    const auto old = p.term();
    CHECK(p.it->remove("a").ok());
    CHECK_EQ(p.term(), old + 1);
}

TEST(hub_a_message_is_private_unless_its_sender_says_otherwise) {
    Place p;
    const auto boss = p.add("boss");
    const auto cloud = p.add("cloud", false);
    p.lead("boss");
    CHECK_EQ(p.send(boss, note("cloud")), 403);
    json open = note("cloud", "public");
    open["private"] = false;
    CHECK_EQ(p.send(boss, open), 0);
    CHECK_EQ(p.inbox(cloud)["messages"].size(), static_cast<std::size_t>(1));
    open["private"] = "no";
    CHECK_EQ(p.send(boss, open), 400);
}

TEST(hub_a_permission_taken_back_holds_for_what_already_waits) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    json out;
    CHECK_EQ(p.send(boss, note("a", "secret plan"), &out), 0);
    CHECK(p.it->change("a", {{"private_ok", false}}).ok());
    const json box = p.inbox(a);
    CHECK_EQ(box["messages"].size(), static_cast<std::size_t>(0));
    CHECK_EQ(box["withheld"].get<int>(), 1);
    json gone;
    CHECK(p.it->acknowledge(a, {{"seqs", {out["seq"]}}}, gone).ok());
    CHECK_EQ(gone["acknowledged"].get<int>(), 0);  // it cannot throw away what it was not given
    CHECK(p.it->change("a", {{"private_ok", true}}).ok());
    CHECK_EQ(p.inbox(a)["messages"].size(), static_cast<std::size_t>(1));
    // The role in the hands of somebody without the permission shows nothing private either.
    CHECK_EQ(p.send(a, note("orchestrator")), 0);
    p.add("cloud", false);
    p.lead("cloud");
    CHECK_EQ(p.send(a, note("orchestrator")), 403);
    CHECK_EQ(p.it->overview()["waiting_for_orchestrator"].get<int>(), 1);
}

TEST(hub_gives_a_message_until_it_is_acknowledged) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    json one, two, out;
    CHECK_EQ(p.send(boss, note("a", "1"), &one), 0);
    CHECK_EQ(p.send(boss, note("a", "2"), &two), 0);
    CHECK(two["seq"].get<std::uint64_t>() > one["seq"].get<std::uint64_t>());
    CHECK_EQ(p.inbox(a)["messages"].size(), static_cast<std::size_t>(2));
    CHECK_EQ(p.inbox(a)["messages"].size(), static_cast<std::size_t>(2));
    CHECK(p.it->acknowledge(boss, {{"seqs", {one["seq"]}}}, out).ok());
    CHECK_EQ(out["acknowledged"].get<int>(), 0);  // somebody else's message
    CHECK(p.it->acknowledge(a, {{"seqs", {one["seq"]}}}, out).ok());
    CHECK_EQ(out["acknowledged"].get<int>(), 1);
    CHECK_EQ(p.inbox(a)["messages"][0]["text"].get<std::string>(), std::string("2"));
    for (const json& bad : {json::object(), json{{"seqs", json::array()}}, json{{"seqs", {"1"}}}, json{{"seqs", {-1}}}}) {
        CHECK_EQ(p.it->acknowledge(a, bad, out).http, 400);
    }
}

TEST(hub_a_send_tried_again_is_one_message) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    json body = note("orchestrator", "done");
    body["client_id"] = "r-1";
    json first, again;
    CHECK_EQ(p.send(a, body, &first), 0);
    CHECK_EQ(p.send(a, body, &again), 0);
    CHECK_EQ(first["seq"].get<std::uint64_t>(), again["seq"].get<std::uint64_t>());
    CHECK_EQ(again["repeated"].get<bool>(), true);
    CHECK_EQ(p.inbox(boss)["messages"].size(), static_cast<std::size_t>(1));
    body["text"] = "something else";
    CHECK_EQ(p.send(a, body), 409);
}

TEST(hub_refuses_when_a_box_is_full_and_drops_nothing) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    for (std::size_t i = 0; i < hub::kMaxWaiting; ++i) CHECK_EQ(p.send(boss, note("a", std::to_string(i))), 0);
    CHECK_EQ(p.send(boss, note("a", "too many")), 429);
    const json box = p.inbox(a);
    CHECK_EQ(box["messages"].size(), hub::kMaxInbox);
    CHECK_EQ(box["more"].get<bool>(), true);
    CHECK_EQ(box["messages"][0]["text"].get<std::string>(), std::string("0"));
}

TEST(hub_limits_how_fast_a_participant_sends) {
    Place p;
    p.add("boss");
    const auto a = p.add("a");
    const auto b = p.add("b");
    p.lead("boss");
    json out;
    for (std::size_t i = 0; i < hub::kRateLimit; ++i) CHECK_EQ(p.it->send(a, note("orchestrator"), out).http, 0);
    CHECK_EQ(p.it->send(a, note("orchestrator"), out).http, 429);
    CHECK_EQ(p.it->send(b, note("orchestrator"), out).http, 0);  // each its own
}

TEST(hub_checks_the_text) {
    Place p;
    p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    CHECK_EQ(p.send(a, note("orchestrator", "")), 400);
    CHECK_EQ(p.send(a, note("orchestrator", std::string("a\x1b[31m"))), 400);
    CHECK_EQ(p.send(a, note("orchestrator", "\xff")), 400);
    CHECK_EQ(p.send(a, note("orchestrator", std::string(hub::kMaxTextBytes + 1, 'x'))), 413);
    CHECK_EQ(p.send(a, note("orchestrator", "two\nlines")), 0);
    CHECK_EQ(p.send(a, {{"to", "orchestrator"}, {"kind", "order"}, {"text", "x"}}), 400);
    CHECK_EQ(p.send(a, json::array()), 400);
}

TEST(hub_logs_the_whole_text_until_the_person_turns_that_off) {
    Place p;
    p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    CHECK_EQ(p.send(a, note("orchestrator", "first words")), 0);
    CHECK(p.log().find("first words") != std::string::npos);
    CHECK(p.it->configure({{"log_text", false}}).ok());
    CHECK_EQ(p.send(a, note("orchestrator", "later words")), 0);
    const std::string log = p.log();
    CHECK(log.find("later words") == std::string::npos);
    CHECK(log.find("\"bytes\":11") != std::string::npos);
    CHECK(log.find("\"event\":\"role\"") != std::string::npos);
#ifndef _WIN32
    const auto rights = fs::status(p.log_dir).permissions();
    CHECK((rights & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
}

TEST(hub_shows_the_person_the_last_messages) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    json first, out;
    CHECK_EQ(p.send(boss, note("a", "one"), &first), 0);
    CHECK_EQ(p.send(a, note("orchestrator", "two")), 0);
    json seen = p.it->recent()["messages"];
    CHECK_EQ(seen.size(), static_cast<std::size_t>(2));
    CHECK_EQ(seen[0]["text"].get<std::string>(), std::string("two"));
    CHECK_EQ(seen[0]["waiting"].get<bool>(), true);
    CHECK(p.it->acknowledge(a, {{"seqs", {first["seq"]}}}, out).ok());
    CHECK_EQ(p.it->recent()["messages"][1]["waiting"].get<bool>(), false);  // read, and still shown
    CHECK_EQ(p.it->recent()["messages"][1]["read"].get<bool>(), true);
    // What went with its receiver was not read.
    p.add("gone");
    CHECK_EQ(p.send(boss, note("gone", "lost")), 0);
    CHECK(p.it->remove("gone").ok());
    const json lost = p.it->recent()["messages"][0];
    CHECK_EQ(lost["read"].get<bool>() || lost["waiting"].get<bool>(), false);
    // Turned off, the texts go: those from now on, and those from before.
    CHECK(p.it->configure({{"log_text", false}}).ok());
    CHECK_EQ(p.send(a, note("orchestrator", "three")), 0);
    seen = p.it->recent()["messages"];
    CHECK_EQ(seen.size(), static_cast<std::size_t>(4));
    for (const auto& one : seen) CHECK(one["text"].is_null());
    CHECK_EQ(p.inbox(boss)["messages"][1]["text"].get<std::string>(), std::string("three"));  // its receiver gets it
    for (std::size_t i = 0; i < hub::kMaxRecent; ++i) CHECK_EQ(p.send(a, note("orchestrator")), 0);
    CHECK_EQ(p.it->recent()["messages"].size(), hub::kMaxRecent);
}

TEST(hub_passes_nothing_on_that_the_log_does_not_know) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    minitest::remove_tree(p.log_dir);
    std::ofstream(p.log_dir) << "in the way";
    json body = note("orchestrator");
    body["client_id"] = "x";
    CHECK_EQ(p.send(a, body), 500);
    CHECK_EQ(p.inbox(boss)["messages"].size(), static_cast<std::size_t>(0));
    CHECK(!p.it->overview()["log_error"].get<std::string>().empty());
    fs::remove(p.log_dir);
    json out;
    CHECK_EQ(p.send(a, body, &out), 0);  // tried again, it goes out: it was never sent
    CHECK_EQ(out["repeated"].get<bool>(), false);
}

TEST(hub_keeps_participants_and_role_over_a_restart) {
    Place p;
    const auto a = p.add("a");
    p.lead("a");
    const auto term = p.term();
    p.restart();
    json out;
    CHECK(p.it->me(a, out).ok());
    CHECK_EQ(out["role"].get<std::string>(), std::string("orchestrator"));
    CHECK_EQ(p.term(), term);
}

TEST(hub_tells_only_the_orchestrator_who_there_is) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    json out;
    CHECK(p.it->me(a, out).ok());
    CHECK(!out.contains("participants"));
    CHECK(p.it->me(boss, out).ok());
    CHECK_EQ(out["participants"].size(), static_cast<std::size_t>(1));
}

TEST(hub_survives_a_broken_config) {
    Place p;
    p.add("a");
    CHECK(ai_desktop::config::mutate([](json& doc) -> ai_desktop::config::Status {
              doc["hub"]["participants"].push_back({{"id", "x"}, {"secret_sha256", "short"}});
              doc["hub"]["participants"].push_back(7);
              doc["hub"]["orchestrator"] = "gone";
              doc["hub"]["term"] = "many";
              return {};
          }).ok());
    const json seen = p.it->overview();
    CHECK_EQ(seen["participants"].size(), static_cast<std::size_t>(1));
    CHECK(seen["orchestrator"].is_null());
}

namespace {
// One question of the waiter; its answer.
json asks(Place& p, const std::string& who, const std::string& waiter, bool start = false, bool all = false) {
    json body = {{"waiter", waiter}};
    if (start) body["start"] = true;
    if (all) body["all"] = true;
    json out;
    CHECK_EQ(p.it->wait(who, body, out).http, 0);
    return out;
}
}  // namespace

TEST(hub_wakes_a_session_once_for_a_message) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    CHECK_EQ(asks(p, a, "w1", true)["state"], "waiting");
    CHECK_EQ(p.send(boss, note("a", "do not show me")), 0);
    const json mail = asks(p, a, "w1");
    CHECK_EQ(mail, json({{"state", "mail"}, {"unread", 1}, {"from", {"boss"}}}));  // no text
    // The turn ends and it was left unread: that is no reason to wake it again and again.
    CHECK_EQ(asks(p, a, "w2", true)["state"], "waiting");
    CHECK_EQ(p.send(boss, note("a")), 0);
    CHECK_EQ(asks(p, a, "w2")["unread"], 2);
    // A new session knows of nothing.
    CHECK_EQ(asks(p, a, "w3", true)["state"], "waiting");
    CHECK_EQ(asks(p, a, "w4", true, true)["unread"], 2);
    // What it saw in its inbox by itself needs no wake-up.
    CHECK_EQ(p.send(boss, note("a")), 0);
    p.inbox(a);
    CHECK_EQ(asks(p, a, "w5", true)["state"], "waiting");
}

TEST(hub_lets_only_the_newest_waiter_wait) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    asks(p, a, "old", true);
    asks(p, a, "new", true);
    CHECK_EQ(p.send(boss, note("a")), 0);
    CHECK_EQ(asks(p, a, "old")["state"], "superseded");
    CHECK_EQ(asks(p, a, "new")["state"], "mail");
    CHECK_EQ(asks(p, a, "old")["state"], "superseded");  // also when the newest has ended
    p.restart();  // the hub forgot who waits: the one that still asks goes on
    CHECK_EQ(asks(p, a, "new")["state"], "waiting");
    json out;
    for (const json& bad : {json{{"waiter", ""}}, json{{"waiter", 1}}, json{{"waiter", "x"}, {"start", 1}}, json{{"waiter", "x"}, {"id", "a"}},
                            json{{"waiter", std::string(65, 'x')}}}) {
        CHECK_EQ(p.it->wait(a, bad, out).http, 400);
    }
    CHECK_EQ(p.it->wait("Bearer x", {{"waiter", "x"}}, out).http, 401);
}

TEST(hub_wakes_for_what_the_session_may_read_only) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    const auto b = p.add("b");
    p.lead("boss");
    CHECK_EQ(p.send(boss, note("a")), 0);
    CHECK(p.it->change("a", {{"private_ok", false}}).ok());
    CHECK_EQ(asks(p, a, "w", true)["state"], "waiting");
    CHECK(p.it->change("a", {{"private_ok", true}}).ok());
    CHECK_EQ(asks(p, a, "w")["state"], "mail");
    // What was sent to the role wakes whoever holds it, also the next one after it woke the one before.
    CHECK_EQ(p.send(b, note("orchestrator")), 0);
    CHECK_EQ(asks(p, a, "w")["state"], "waiting");
    CHECK_EQ(asks(p, boss, "w", true)["state"], "mail");
    p.lead("a");
    CHECK_EQ(asks(p, a, "w")["state"], "role");  // first that it holds it now
    CHECK_EQ(asks(p, a, "w")["state"], "mail");
}

TEST(hub_tells_again_when_nobody_looked) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    CHECK_EQ(p.send(boss, note("a")), 0);
    CHECK_EQ(asks(p, a, "w", true)["state"], "mail");
    p.steady += hub::kTellAgain - std::chrono::seconds(1);
    CHECK_EQ(asks(p, a, "w")["state"], "waiting");
    p.steady += std::chrono::seconds(1);
    CHECK_EQ(asks(p, a, "w")["state"], "mail");
    p.inbox(a);  // it looked, and keeps it for later
    p.steady += 2 * hub::kTellAgain;
    CHECK_EQ(asks(p, a, "w")["state"], "waiting");
}

TEST(hub_wakes_no_session_without_end) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    for (std::size_t i = 0; i < hub::kMaxWakes; ++i) {
        CHECK_EQ(p.send(boss, note("a")), 0);
        CHECK_EQ(asks(p, a, "w")["state"], "mail");
    }
    CHECK_EQ(p.send(boss, note("a")), 0);
    CHECK_EQ(asks(p, a, "w")["state"], "waiting");
    p.steady += std::chrono::hours(1);
    CHECK_EQ(asks(p, a, "w")["state"], "mail");  // late, not lost
}

TEST(hub_says_which_session_can_be_woken) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    const auto wakeable = [&] { return p.it->overview()["participants"][1]["wakeable"].get<bool>(); };
    CHECK(!wakeable());
    asks(p, a, "w", true);
    CHECK(wakeable());
    json me;
    CHECK(p.it->me(boss, me).ok());
    CHECK_EQ(me["participants"][0]["wakeable"], true);
    p.steady += hub::kWaiterGone;
    CHECK(!wakeable());
    asks(p, a, "w");
    CHECK_EQ(p.send(boss, note("a")), 0);
    CHECK_EQ(asks(p, a, "w")["state"], "mail");
    CHECK(!wakeable());  // it works now, and listens again when its turn ends
}

TEST(hub_recommends_accounts_not_participants) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.add("b");
    p.add("llama", false, "local");
    p.lead("boss");
    // Two sessions of one account: what one reports counts for both. Another one without a label is its own.
    for (const char* id : {"boss", "a"}) CHECK(p.it->change(id, {{"account", "private label"}}).ok());
    bool changed = false;
    const auto window = [&](double used) { return json{{"used_percentage", used}, {"resets_at", p.moment.epoch + 3600}}; };
    CHECK(p.it->report(a, {{"five_hour", window(80)}}, changed).ok());
    CHECK(changed);
    CHECK(p.it->report(a, {{"five_hour", window(80)}}, changed).ok());
    CHECK(!changed);
    CHECK(p.it->rule("boss", {{"threshold", 75}}).ok());

    json out;
    CHECK_EQ(p.it->candidates(a, out).http, 403);
    CHECK(p.it->candidates(boss, out).ok());
    const json& list = out["accounts"];
    CHECK_EQ(list.size(), static_cast<std::size_t>(3));
    CHECK_EQ(list[0]["participants"][0]["id"], "b");
    CHECK_EQ(list[0]["state"], "unknown");
    CHECK_EQ(list[1]["state"], "unlimited");
    CHECK_EQ(list[2]["state"], "held");
    CHECK_EQ(list[2]["orchestrates"], true);
    CHECK_EQ(list[2]["participants"], json::array({{{"id", "a"}, {"wakeable", false}}}));  // not itself
    CHECK(out.dump().find("private label") == std::string::npos);

    // Strategy and rules are kept, the rule of an account without participants is not.
    CHECK(p.it->plan({{"strategy", "fill-first"}}).ok());
    CHECK_EQ(p.it->plan({{"strategy", "x"}}).http, 400);
    CHECK_EQ(p.it->rule("nobody", {{"threshold", 75}}).http, 404);
    p.restart();
    json all = p.it->accounts();
    CHECK_EQ(all["strategy"], "fill-first");
    const auto rule_of = [&](const std::string& label) {
        const json now = p.it->accounts();
        for (const auto& one : now["accounts"]) {
            if (one["account"] == label && one["provider"] == "claude") return one["rule"]["threshold"].get<int>();
        }
        return 0;
    };
    CHECK_EQ(rule_of("private label"), 75);
    CHECK(p.it->remove("a").ok());
    CHECK_EQ(rule_of("private label"), 75);
    // Another label keeps the rule.
    CHECK(p.it->change("boss", {{"account", "new label"}}).ok());
    CHECK_EQ(rule_of("new label"), 75);
    CHECK(p.it->change("boss", {{"account", "private label"}}).ok());
    CHECK_EQ(rule_of("private label"), 75);
    CHECK(p.it->remove("boss").ok());
    p.add("boss");
    CHECK(p.it->change("boss", {{"account", "private label"}}).ok());
    CHECK_EQ(rule_of("private label"), 100);
}

TEST(hub_hears_from_the_waiter_how_the_turn_ended) {
    Place p;
    const auto a = p.add("a");
    json out;
    const auto state = [&] { return p.it->accounts()["accounts"][0]["state"].get<std::string>(); };
    CHECK(p.it->wait(a, {{"waiter", "w"}, {"start", true}, {"reached", true}}, out).ok());
    CHECK_EQ(state(), std::string("full"));
    CHECK(p.it->wait(a, {{"waiter", "w"}}, out).ok());  // the questions after it say nothing about it
    CHECK_EQ(state(), std::string("full"));
    CHECK(p.it->wait(a, {{"waiter", "v"}, {"start", true}, {"reached", false}}, out).ok());
    CHECK_EQ(state(), std::string("unknown"));
}

namespace {

json task(const std::string& to, std::uint64_t term, const std::string& text = "do it") {
    return {{"to", to}, {"kind", "task"}, {"text", text}, {"term", term}, {"private", false}};
}

}  // namespace

TEST(hub_hands_the_role_over_with_a_report) {
    Place p;
    const auto boss = p.add("boss");
    const auto next = p.add("next");
    const auto worker = p.add("worker", false);
    const auto ask = [&](const json& id, std::uint64_t term) { return p.it->ask_handover({{"participant", id}, {"if_term", term}}).http; };
    json out;
    CHECK_EQ(ask("next", p.term()), 409);  // nobody holds it
    p.lead("boss");
    const std::uint64_t term = p.term();
    json first;
    CHECK_EQ(p.send(boss, task("worker", term, "running work"), &first), 0);
    CHECK_EQ(p.it->hand_over(boss, {{"term", term}, {"report", "r"}}, out).http, 409);  // the user did not ask

    CHECK_EQ(ask("next", term - 1), 409);
    CHECK_EQ(ask("boss", term), 400);
    CHECK_EQ(ask("stranger", term), 404);
    CHECK_EQ(ask("next", term), 0);
    // The role stays until the report is there, but nothing new goes out, also after a restart.
    CHECK_EQ(p.it->overview()["orchestrator"], "boss");
    CHECK_EQ(p.it->overview()["handover"]["to"], "next");
    CHECK_EQ(p.send(boss, task("worker", term)), 409);
    CHECK_EQ(p.send(boss, note("worker")), 403);  // private, as ever
    CHECK_EQ(p.send(next, task("worker", term)), 409);
    CHECK(p.it->me(boss, out).ok());
    CHECK_EQ(out["handover"]["to"], "next");
    CHECK_EQ(out["open_tasks"][0]["seq"], first["seq"]);

    CHECK_EQ(p.it->hand_over(next, {{"term", term}, {"report", "r"}}, out).http, 409);
    CHECK_EQ(p.it->hand_over(boss, {{"term", term - 1}, {"report", "r"}}, out).http, 409);
    CHECK_EQ(p.it->hand_over(boss, {{"term", term}, {"report", ""}}, out).http, 400);
    CHECK_EQ(p.it->hand_over(boss, {{"term", term}}, out).http, 400);
    CHECK(p.it->hand_over(boss, {{"term", term}, {"report", "worker runs one thing"}}, out).ok());
    const json seq = out["seq"];
    CHECK_EQ(out["repeated"], false);
    CHECK(p.it->hand_over(boss, {{"term", term}, {"report", "worker runs one thing"}}, out).ok());  // the answer got lost
    CHECK_EQ(out["seq"], seq);
    CHECK_EQ(out["repeated"], true);
    CHECK_EQ(p.it->overview()["orchestrator"], "next");
    CHECK_EQ(p.term(), term + 1);
    CHECK_EQ(p.send(boss, task("worker", term)), 409);
    CHECK_EQ(p.send(boss, task("worker", term + 1)), 409);

    // The next one reads the report before it hands out anything, and sees what runs.
    CHECK_EQ(p.send(next, task("worker", term + 1)), 409);
    const json box = p.inbox(next);
    CHECK_EQ(box["messages"].size(), static_cast<std::size_t>(1));
    CHECK_EQ(box["messages"][0]["kind"], "handover");
    CHECK_EQ(box["messages"][0]["text"], "worker runs one thing");
    CHECK(p.it->me(next, out).ok());
    CHECK_EQ(out["open_tasks"].size(), static_cast<std::size_t>(1));
    CHECK_EQ(out["open_tasks"][0]["text"], "running work");
    CHECK_EQ(p.send(next, task("worker", term + 1)), 0);
    // Only the report of the one that got the task ends it.
    json report = {{"to", "orchestrator"}, {"kind", "report"}, {"text", "done"}, {"reply_to", first["seq"]}};
    CHECK_EQ(p.send(boss, report), 0);
    CHECK(p.it->me(next, out).ok());
    CHECK_EQ(out["open_tasks"].size(), static_cast<std::size_t>(2));
    CHECK_EQ(p.send(worker, report), 0);
    CHECK(p.it->me(next, out).ok());
    CHECK_EQ(out["open_tasks"].size(), static_cast<std::size_t>(1));
    CHECK(p.log().find("\"handover_asked\"") != std::string::npos);
    CHECK_EQ(p.send(next, {{"to", "boss"}, {"kind", "handover"}, {"text", "x"}}), 400);  // no message like others
}

TEST(hub_changes_the_role_on_call_only_after_a_yes_of_the_person) {
    Place p;
    const auto boss = p.add("boss");
    const auto next = p.add("next");
    const auto worker = p.add("worker");
    p.lead("boss");
    const std::uint64_t term = p.term();
    json out, question;
    const auto ask = [&](const std::string& who, const json& body) { return p.it->request_role(who, body, out, question).http; };
    const auto pending = [&] { return p.it->overview()["request"]; };
    CHECK_EQ(p.it->request_role("Bearer " + std::string(64, '0'), json::object(), out, question).http, 401);
    CHECK_EQ(ask(worker, {{"to", "stranger"}}), 404);
    CHECK_EQ(ask(worker, {{"to", "boss"}}), 409);
    CHECK_EQ(ask(worker, {{"to", 1}}), 400);
    CHECK_EQ(ask(worker, {{"to", "next"}, {"confirm", true}}), 400);
    CHECK(pending().is_null());

    // Asking moves nothing and holds nothing back, and no session can say yes: the page is the only place.
    CHECK_EQ(ask(worker, {{"to", "next"}}), 0);
    CHECK(question.is_null());
    CHECK_EQ(pending()["by"], "worker");
    CHECK_EQ(pending()["to"], "next");
    CHECK(!pending().contains("code"));
    CHECK_EQ(p.it->overview()["orchestrator"], "boss");
    CHECK(p.it->overview()["handover"].is_null());
    CHECK_EQ(p.it->hand_over(boss, {{"term", term}, {"report", "r"}}, out).http, 409);
    CHECK_EQ(p.send(boss, task("worker", term)), 0);
    for (const auto& who : {boss, next, worker}) CHECK_EQ(p.it->answer_role(who, "", true, out).http, 403);
    CHECK_EQ(ask(next, json::object()), 409);  // one question at a time

    // No: not heard again for a while. Another one is.
    CHECK(p.it->decline_role().ok());
    CHECK_EQ(p.it->decline_role().http, 409);
    CHECK_EQ(ask(worker, {{"to", "next"}}), 429);
    CHECK_EQ(ask(next, json::object()), 0);
    CHECK_EQ(pending()["to"], "next");
    p.steady += hub::kRequestStands;
    CHECK(pending().is_null());  // too old
    CHECK_EQ(ask(worker, {{"to", "next"}}), 0);

    // Yes, as the page says it: the handover with a report, as ever.
    CHECK(p.it->ask_handover({{"participant", "next"}, {"if_term", term}}).ok());
    CHECK(pending().is_null());
    CHECK_EQ(ask(worker, {{"to", "worker"}}), 409);  // one is under way
    CHECK(p.it->ask_handover({{"participant", nullptr}, {"if_term", term}}).ok());
    CHECK(pending().is_null());  // taking the handover back does not bring the question back
    // It is over when the role changes otherwise.
    CHECK_EQ(ask(worker, {{"to", "next"}}), 0);
    p.lead("worker");
    CHECK(pending().is_null());
    CHECK(p.log().find("\"role_requested\"") != std::string::npos);
    CHECK(p.log().find("\"role_declined\"") != std::string::npos);
}

TEST(hub_takes_the_yes_from_the_chat_only_when_the_person_allowed_it) {
    Place p;
    const auto boss = p.add("boss");
    const auto next = p.add("next");
    json out, question;
    const auto ask = [&](const std::string& who, const json& body) { return p.it->request_role(who, body, out, question).http; };
    const auto say = [&](const std::string& who, const std::string& code, bool yes) { return p.it->answer_role(who, code, yes, out).http; };
    CHECK_EQ(p.it->overview()["chat_confirm"], false);
    CHECK(p.it->configure({{"chat_confirm", true}}).ok());
    p.restart();
    CHECK_EQ(p.it->overview()["chat_confirm"], true);

    // Nobody holds it: a yes gives it.
    CHECK_EQ(ask(next, {{"to", "boss"}}), 0);
    const std::string first = question["code"];
    CHECK(question["text"].get<std::string>().find("Neu: boss\nAngefragt von: next") != std::string::npos);
    CHECK(question["text"].get<std::string>().find("Next: boss\nAsked by: next") != std::string::npos);
    CHECK_EQ(ask(next, {{"to", "boss"}}), 0);
    CHECK_EQ(question["code"], first);  // the same question
    CHECK_EQ(say(boss, first, true), 409);  // not the one that asked
    CHECK_EQ(say(next, std::string(64, '0'), true), 409);
    CHECK_EQ(say(next, first, true), 0);
    CHECK_EQ(p.it->overview()["orchestrator"], "boss");
    CHECK_EQ(say(next, first, true), 409);  // once
    CHECK(p.log().find("\"by\":\"chat\"") != std::string::npos);

    // Another question, so an answer to the one before is none.
    CHECK_EQ(ask(boss, {{"to", "next"}}), 0);
    const std::string second = question["code"];
    CHECK_EQ(say(boss, second, false), 0);
    CHECK_EQ(p.it->overview()["orchestrator"], "boss");
    CHECK_EQ(say(boss, second, true), 409);
    CHECK_EQ(ask(boss, {{"to", "next"}}), 429);

    p.steady += hub::kRequestAgain;
    CHECK_EQ(ask(boss, {{"to", "next"}}), 0);
    const std::string third = question["code"];
    CHECK(p.it->configure({{"chat_confirm", false}}).ok());
    CHECK_EQ(say(boss, third, true), 403);  // turned off meanwhile
    CHECK(p.it->configure({{"chat_confirm", true}}).ok());
    CHECK_EQ(say(boss, third, true), 0);
    CHECK_EQ(p.it->overview()["orchestrator"], "boss");  // it stays until the report is there
    CHECK_EQ(p.it->overview()["handover"]["to"], "next");
}

TEST(hub_handover_ends_with_every_other_change_of_the_role) {
    Place p;
    const auto boss = p.add("boss");
    const auto next = p.add("next", false);
    p.add("third");
    p.lead("boss");
    json out;
    const auto ask = [&](const json& id) { CHECK(p.it->ask_handover({{"participant", id}, {"if_term", p.term()}}).ok()); };
    const auto pending = [&] { return !p.it->overview()["handover"].is_null(); };
    ask("next");
    p.restart();
    CHECK(pending());
    CHECK_EQ(p.it->overview()["orchestrator"], "boss");
    // A private report does not go where private messages do not go; the role stays.
    CHECK_EQ(p.it->hand_over(boss, {{"term", p.term()}, {"report", "r"}}, out).http, 403);
    CHECK_EQ(p.it->overview()["orchestrator"], "boss");
    ask(nullptr);
    CHECK(!pending());
    CHECK_EQ(p.send(boss, task("next", p.term())), 0);
    ask("third");
    CHECK(p.it->remove("third").ok());
    CHECK(!pending());
    ask("next");
    p.lead("next");  // at once: the old one does not answer
    CHECK(!pending());
    CHECK_EQ(p.send(next, task("boss", p.term())), 0);
    ask("boss");
    CHECK(p.it->remove("next").ok());
    CHECK(!pending());
    CHECK_EQ(p.it->overview()["orchestrator"], json(nullptr));
}

TEST(hub_the_role_does_not_move_when_the_report_cannot_be_written_down) {
    Place p;
    const auto boss = p.add("boss");
    p.add("next");
    p.lead("boss");
    CHECK(p.it->ask_handover({{"participant", "next"}, {"if_term", p.term()}}).ok());
    fs::remove_all(p.log_dir);
    std::ofstream(p.log_dir) << "a file in its place";
    json out;
    CHECK_EQ(p.it->hand_over(boss, {{"term", p.term()}, {"report", "r"}}, out).http, 500);
    CHECK_EQ(p.it->overview()["orchestrator"], "boss");
    CHECK(!p.it->overview()["handover"].is_null());
}

TEST(hub_a_report_that_was_not_sent_ends_no_task) {
    Place p;
    const auto boss = p.add("boss");
    const auto a = p.add("a");
    p.lead("boss");
    json sent, out;
    CHECK_EQ(p.send(boss, task("a", p.term()), &sent), 0);
    fs::remove_all(p.log_dir);
    std::ofstream(p.log_dir) << "a file in its place";
    CHECK_EQ(p.send(a, {{"to", "orchestrator"}, {"kind", "report"}, {"text", "done"}, {"reply_to", sent["seq"]}}), 500);
    CHECK(p.it->me(boss, out).ok());
    CHECK_EQ(out["open_tasks"].size(), static_cast<std::size_t>(1));
}

TEST(hub_wakes_who_the_role_is_about) {
    Place p;
    const auto boss = p.add("boss");
    const auto next = p.add("next");
    p.lead("boss");
    json out;
    const auto state = [&](const std::string& who, bool all = false) {
        CHECK(p.it->wait(who, {{"waiter", "w"}, {"start", true}, {"all", all}}, out).ok());
        return out["state"].get<std::string>();
    };
    CHECK_EQ(state(boss), std::string("waiting"));  // nobody was there when it got the role: it looks itself
    CHECK_EQ(state(next), std::string("waiting"));
    CHECK(p.it->ask_handover({{"participant", "next"}, {"if_term", p.term()}}).ok());
    CHECK_EQ(state(boss), std::string("role"));
    CHECK_EQ(state(boss), std::string("waiting"));  // once
    CHECK_EQ(state(boss, true), std::string("role"));  // a new session knows of nothing
    p.steady += hub::kTellAgain;
    CHECK_EQ(state(boss), std::string("role"));  // it never looked
    CHECK(p.it->me(boss, out, false).ok());       // the MCP server asks for itself
    p.steady += hub::kTellAgain;
    CHECK_EQ(state(boss), std::string("role"));
    CHECK(p.it->me(boss, out).ok());
    p.steady += hub::kTellAgain;
    CHECK_EQ(state(boss, true), std::string("waiting"));
    CHECK_EQ(state(next), std::string("waiting"));
    p.restart();  // it is still to hand over
    CHECK_EQ(state(boss), std::string("role"));
    CHECK_EQ(state(next), std::string("waiting"));
    p.lead("next");
    CHECK_EQ(state(boss), std::string("role"));
    CHECK_EQ(state(next), std::string("role"));
}

TEST(hub_shows_the_beginning_of_an_open_task) {
    Place p;
    const auto boss = p.add("boss");
    p.add("a");
    p.lead("boss");
    CHECK_EQ(p.send(boss, task("a", p.term(), std::string(hub::kTaskHeadBytes - 1, 'x') + "\u00e4 and more")), 0);
    json secret = task("a", p.term(), "private one");
    secret["private"] = true;
    CHECK_EQ(p.send(boss, secret), 0);
    json out;
    CHECK(p.it->me(boss, out).ok());
    CHECK_EQ(out["open_tasks"][0]["text"], std::string(hub::kTaskHeadBytes - 1, 'x') + "\u2026");
    CHECK_EQ(out["open_tasks"][1]["text"], "private one");
    CHECK(p.it->change("boss", {{"private_ok", false}}).ok());
    CHECK(p.it->me(boss, out).ok());
    CHECK_EQ(out["open_tasks"][1]["text"], json(nullptr));
}

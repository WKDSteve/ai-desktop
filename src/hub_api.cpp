// The HTTP routes of the hub: those of the person at the dashboard, and those of a participant with its secret.

#include "hub_api.hpp"

#include <filesystem>
#include <utility>

#include "api.hpp"
#include "config.hpp"
#include "hub.hpp"
#include "jobs_api.hpp"
#include "mcp.hpp"
#include "session.hpp"

namespace ai_desktop::hub_api {

using json = nlohmann::json;

namespace {

constexpr const char* kParticipant = "/hub/participants/([a-z0-9-]{1,40})";
// A text of 32 KiB, escaped at its worst (\u00XX for a line feed is six bytes for one), and the fields around it.
constexpr std::size_t kMaxBodyBytes = 6 * hub::kMaxTextBytes + 4 * 1024;

// Never destroyed: a request may still be under way while the process ends.
hub::Hub* g_hub = nullptr;

bool own_host(const httplib::Request& req, httplib::Response& res, int port) {
    if (jobs_api::is_own_host(req.get_header_value("Host"), port)) return true;
    api::send_error(res, 403, "unknown host");
    return false;
}

// Changing the hub, or reading its messages, takes a session of the dashboard: the control secret, which every app of
// the family holds, is not enough.
bool person(const httplib::Request& req, httplib::Response& res, int port) {
    if (!own_host(req, res, port)) return false;
    if (!session::token_matches(req.get_header_value("Authorization"))) {
        api::send_error(res, 401, "this is for the dashboard only: its session is required");
        return false;
    }
    return true;
}

// A participant is a program. A browser always names the page that sent a request, and a page cannot take that away.
// Sec-Fetch-Mode alone is no browser: the fetch() of Node sends it too, and many clients run on that.
bool program(const httplib::Request& req, httplib::Response& res, int port) {
    if (!own_host(req, res, port)) return false;
    if (req.has_header("Origin") || req.has_header("Sec-Fetch-Site")) {
        api::send_error(res, 403, "the hub takes no messages from a web page");
        return false;
    }
    return true;
}

bool is_json(const httplib::Request& req, httplib::Response& res) {
    if (req.get_header_value("Content-Type").rfind("application/json", 0) != 0) {
        api::send_error(res, 415, "Content-Type must be application/json");
        return false;
    }
    if (req.body.size() > kMaxBodyBytes) {
        api::send_error(res, 413, "the body is too large");
        return false;
    }
    return true;
}

bool parse(const httplib::Request& req, httplib::Response& res, json& body) {
    if (!is_json(req, res)) return false;
    body = json::parse(req.body, nullptr, false);
    if (!body.is_object()) {
        api::send_error(res, 400, "the body must be a JSON object");
        return false;
    }
    return true;
}

// Every answer of the hub says who is there or holds text of others: no cache keeps it.
void answer(httplib::Response& res, const config::Status& st, int status, const json& body) {
    res.set_header("Cache-Control", "no-store");
    if (st.ok()) {
        api::send_json(res, status, body);
        return;
    }
    if (st.http == 429) res.set_header("Retry-After", "60");
    api::send_error(res, st.http, st.message);
}

}  // namespace

void register_routes(httplib::Server& server, Hooks hooks) {
    g_hub = new hub::Hub(std::filesystem::u8path(config::directory()) / "hub-log", hub::system_clock());
    const int port = hooks.port;
    const auto changed = [event = hooks.event](const std::string& what) { event("hub", "hub", what); };

    // --- the person ---

    server.Get("/hub", [](const httplib::Request&, httplib::Response& res) { answer(res, {}, 200, g_hub->overview()); });

    // With the texts of the messages, so not for the control secret, which every app of the family holds.
    server.Get("/hub/recent", [port](const httplib::Request& req, httplib::Response& res) {
        if (person(req, res, port)) answer(res, {}, 200, g_hub->recent());
    });
    server.Put("/hub", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->configure(body);
        if (st.ok()) changed("switches");
        answer(res, st, 200, g_hub->overview());
    });
    server.Put("/hub/orchestrator", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->assign(body);
        if (st.ok()) changed("role");
        answer(res, st, 200, g_hub->overview());
    });
    server.Put("/hub/handover", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->ask_handover(body);
        if (st.ok()) changed("role");
        answer(res, st, 200, g_hub->overview());
    });
    server.Post("/hub/participants", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        std::string secret;
        const auto st = g_hub->add(body, secret);
        if (st.ok()) changed("participants");
        answer(res, st, 201, st.ok() ? json{{"id", body["id"]}, {"secret", secret}} : json());
    });
    server.Put(kParticipant, [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->change(req.matches[1].str(), body);
        if (st.ok()) changed("participants");
        answer(res, st, 200, g_hub->overview());
    });
    server.Post(std::string(kParticipant) + "/secret", [port, changed](const httplib::Request& req, httplib::Response& res) {
        if (!person(req, res, port)) return;
        const std::string id = req.matches[1].str();
        std::string secret;
        const auto st = g_hub->renew(id, secret);
        if (st.ok()) changed("participants");
        answer(res, st, 200, {{"id", id}, {"secret", secret}});
    });
    server.Delete(kParticipant, [port, changed](const httplib::Request& req, httplib::Response& res) {
        if (!person(req, res, port)) return;
        const auto st = g_hub->remove(req.matches[1].str());
        if (!st.ok()) {
            answer(res, st, 0, {});
            return;
        }
        changed("participants");
        res.status = 204;
    });

    // With the labels of the accounts: for the person only.
    server.Get("/hub/accounts", [port](const httplib::Request& req, httplib::Response& res) {
        if (person(req, res, port)) answer(res, {}, 200, g_hub->accounts());
    });
    server.Put("/hub/accounts", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->plan(body);
        if (st.ok()) changed("accounts");
        answer(res, st, 200, g_hub->accounts());
    });
    server.Put(std::string(kParticipant) + "/rule", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->rule(req.matches[1].str(), body);
        if (st.ok()) changed("accounts");
        answer(res, st, 200, g_hub->accounts());
    });

    // --- a participant ---

    server.Get("/hub/me", [port](const httplib::Request& req, httplib::Response& res) {
        if (!program(req, res, port)) return;
        json out;
        const auto st = g_hub->me(req.get_header_value("Authorization"), out);
        answer(res, st, 200, out);
    });
    server.Get("/hub/messages", [port](const httplib::Request& req, httplib::Response& res) {
        if (!program(req, res, port)) return;
        json out;
        const auto st = g_hub->inbox(req.get_header_value("Authorization"), out);
        answer(res, st, 200, out);
    });
    server.Post("/hub/messages", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!program(req, res, port) || !parse(req, res, body)) return;
        json out;
        const auto st = g_hub->send(req.get_header_value("Authorization"), body, out);
        if (st.ok()) changed("message");
        answer(res, st, 201, out);
    });
    server.Post("/hub/messages/ack", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!program(req, res, port) || !parse(req, res, body)) return;
        json out;
        const auto st = g_hub->acknowledge(req.get_header_value("Authorization"), body, out);
        if (st.ok()) changed("message");
        answer(res, st, 200, out);
    });

    server.Post("/hub/wait", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!program(req, res, port) || !parse(req, res, body)) return;
        json out;
        const auto st = g_hub->wait(req.get_header_value("Authorization"), body, out);
        // Not every second: only when a session starts or stops to listen.
        if (st.ok() && (body.value("start", false) || out["state"] == "mail" || out["state"] == "role")) changed("participants");
        answer(res, st, 200, out);
    });

    server.Post("/hub/handover", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!program(req, res, port) || !parse(req, res, body)) return;
        json out;
        const auto st = g_hub->hand_over(req.get_header_value("Authorization"), body, out);
        if (st.ok()) changed("role");
        answer(res, st, 200, out);
    });
    server.Post("/hub/report", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!program(req, res, port) || !parse(req, res, body)) return;
        bool news = false;
        const auto st = g_hub->report(req.get_header_value("Authorization"), body, news);
        if (st.ok() && news) changed("accounts");
        answer(res, st, 200, json::object());
    });
    server.Get("/hub/candidates", [port](const httplib::Request& req, httplib::Response& res) {
        if (!program(req, res, port)) return;
        json out;
        const auto st = g_hub->candidates(req.get_header_value("Authorization"), out);
        answer(res, st, 200, out);
    });

    // --- the same for an MCP client ---

    server.Post("/mcp", [port, changed, version = hooks.version](const httplib::Request& req, httplib::Response& res) {
        if (!program(req, res, port) || !is_json(req, res)) return;
        const mcp::Reply reply = mcp::handle(*g_hub,
                                             {req.get_header_value("Authorization"),
                                              req.get_header_value("MCP-Protocol-Version"),
                                              req.get_header_value("Mcp-Method"), req.get_header_value("Mcp-Name"), req.body},
                                             version);
        if (reply.changed) changed("message");
        res.set_header("Cache-Control", "no-store");
        res.status = reply.http;
        if (!reply.body.is_null()) api::send_json(res, reply.http, reply.body);
    });
    // There is no stream to open and no session to end; an older client asks for both and goes on without them.
    const auto post_only = [](const httplib::Request&, httplib::Response& res) {
        res.set_header("Allow", "POST");
        api::send_error(res, 405, "only POST");
    };
    server.Get("/mcp", post_only);
    server.Delete("/mcp", post_only);
}

}  // namespace ai_desktop::hub_api

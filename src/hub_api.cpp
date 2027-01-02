// The HTTP routes of the hub: those of the person at the dashboard, and those of a participant with its secret.

#include "hub_api.hpp"

#include <chrono>
#include <filesystem>
#include <mutex>
#include <utility>

#include "api.hpp"
#include "config.hpp"
#include "control_secret.hpp"
#include "hub.hpp"
#include "hub_archive.hpp"
#include "hub_door.hpp"
#include "jobs_api.hpp"
#include "mcp.hpp"
#include "mobile_auth.hpp"
#include "session.hpp"

namespace ai_desktop::hub_api {

using json = nlohmann::json;

namespace {

constexpr const char* kParticipant = "/hub/participants/([a-z0-9-]{1,40})";
// A text of 32 KiB, escaped at its worst (\u00XX for a line feed is six bytes for one), and the fields around it.
constexpr std::size_t kMaxBodyBytes = 6 * hub::kMaxTextBytes + 4 * 1024;

// Never destroyed: a request may still be under way while the process ends.
hub::Hub* g_hub = nullptr;

// Never destroyed either: its thread may be in the middle of a push.
hub_archive::Keeper* g_keeper = nullptr;
constexpr std::chrono::minutes kArchiveEvery{10};
constexpr std::chrono::seconds kArchiveEnd{5};

using Gate = std::function<bool(const httplib::Request&, httplib::Response&)>;

std::mutex g_door_mutex;  // the door is opened and closed by one request after the other
Door g_door;
std::function<void(httplib::Server&)> g_open_door;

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
bool no_page(const httplib::Request& req, httplib::Response& res) {
    if (!req.has_header("Origin") && !req.has_header("Sec-Fetch-Site")) return true;
    api::send_error(res, 403, "the hub takes no messages from a web page");
    return false;
}

bool program(const httplib::Request& req, httplib::Response& res, int port) {
    return own_host(req, res, port) && no_page(req, res);
}

// Through the door for other computers: its Host was looked at already (hub_door.cpp).
bool remote_program(const httplib::Request& req, httplib::Response& res) {
    if (!no_page(req, res)) return false;
    const auto st = g_hub->may_be_remote(req.get_header_value("Authorization"));
    if (!st.ok()) api::send_error(res, st.http, st.message);
    return st.ok();
}

// The door-only login state of mobile devices: challenges and short-lived tokens. In memory; nothing on disk.
mobile_auth::Store g_mobile;

// A mobile device talks to the door from a PWA -- a web page -- so, unlike a participant program, a browser Origin is
// allowed here, but only the door's own origin (the PWA the door itself serves; PWA-01, one origin per app). Any other
// page is refused. A non-browser client (the tests, a native shell) sends no Origin and passes.
bool mobile_origin_ok(const httplib::Request& req, httplib::Response& res) {
    const std::string origin = req.get_header_value("Origin");
    if (origin.empty()) return true;
    const std::string host = req.get_header_value("Host");
    if (origin == "https://" + host || origin == "http://" + host) return true;
    api::send_error(res, 403, "this route serves the ai mobil app of the hub, not another web page");
    return false;
}

// The tiers in order; a device at `have` may do what `need` asks when it is that tier or higher.
bool tier_allows(const std::string& have, const std::string& need) {
    const auto rank = [](const std::string& t) { return t == "approve" ? 3 : t == "ask" ? 2 : t == "read" ? 1 : 0; };
    return rank(need) > 0 && rank(have) >= rank(need);
}

// An authenticated mobile route: same-origin, a valid door token, and at least the tier the route needs. On success
// `device` and `tier` name the caller. The token is checked by mobile_auth, never against the management API.
bool mobile_token(const httplib::Request& req, httplib::Response& res, const std::string& need, std::string& device,
                  std::string& tier) {
    if (!mobile_origin_ok(req, res)) return false;
    if (!g_mobile.token_holder(req.get_header_value("Authorization"), device, tier)) {
        api::send_error(res, 401, "a device token is required; sign in again");
        return false;
    }
    if (!tier_allows(tier, need)) {
        api::send_error(res, 403, "this device is not allowed to '" + need + "'; the person sets the tier in the dashboard");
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

// The door stands as the config says, after every change of it.
void follow_door() {
    std::lock_guard<std::mutex> lock(g_door_mutex);
    const hub::Remote wanted = g_hub->remote();
    if (!wanted.open) {
        g_door.close();
        return;
    }
    // Asked at every request: a new address, or a door just closed, holds at once.
    g_door.open(wanted.port, kMaxBodyBytes, g_open_door, [] {
        const hub::Remote now = g_hub->remote();
        return now.open ? now.host() : std::string();
    });
}

// With whether the door really stands open, and why not.
json overview() {
    json out = g_hub->overview();
    std::lock_guard<std::mutex> lock(g_door_mutex);
    out["remote"]["listening"] = g_door.is_open();
    out["remote"]["error"] = g_door.error();
    return out;
}

json archive_state() {
    json out = hub_archive::to_json(g_hub->archive());
    out.update(g_keeper->state());
    return out;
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

// The routes of a participant. `gate` lets a request in, or answers it.
static void participant_routes(httplib::Server& server, const Gate& gate, const std::function<void(const std::string&)>& changed,
                               const std::string& version) {
    server.Get("/hub/me", [gate](const httplib::Request& req, httplib::Response& res) {
        if (!gate(req, res)) return;
        json out;
        const auto st = g_hub->me(req.get_header_value("Authorization"), out);
        answer(res, st, 200, out);
    });
    server.Get("/hub/messages", [gate](const httplib::Request& req, httplib::Response& res) {
        if (!gate(req, res)) return;
        json out;
        const auto st = g_hub->inbox(req.get_header_value("Authorization"), out);
        answer(res, st, 200, out);
    });
    server.Post("/hub/messages", [gate, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!gate(req, res) || !parse(req, res, body)) return;
        json out;
        const auto st = g_hub->send(req.get_header_value("Authorization"), body, out);
        if (st.ok()) changed("message");
        answer(res, st, 201, out);
    });
    server.Post("/hub/messages/ack", [gate, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!gate(req, res) || !parse(req, res, body)) return;
        json out;
        const auto st = g_hub->acknowledge(req.get_header_value("Authorization"), body, out);
        if (st.ok()) changed("message");
        answer(res, st, 200, out);
    });

    server.Post("/hub/wait", [gate, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!gate(req, res) || !parse(req, res, body)) return;
        json out;
        const auto st = g_hub->wait(req.get_header_value("Authorization"), body, out);
        // Not every second: only when a session starts or stops to listen.
        if (st.ok() && (body.value("start", false) || out["state"] == "mail" || out["state"] == "role")) changed("participants");
        answer(res, st, 200, out);
    });

    server.Post("/hub/handover", [gate, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!gate(req, res) || !parse(req, res, body)) return;
        json out;
        const auto st = g_hub->hand_over(req.get_header_value("Authorization"), body, out);
        if (st.ok()) changed("role");
        answer(res, st, 200, out);
    });
    server.Post("/hub/report", [gate, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!gate(req, res) || !parse(req, res, body)) return;
        bool news = false;
        const auto st = g_hub->report(req.get_header_value("Authorization"), body, news);
        if (st.ok() && news) changed("accounts");
        answer(res, st, 200, json::object());
    });
    server.Get("/hub/candidates", [gate](const httplib::Request& req, httplib::Response& res) {
        if (!gate(req, res)) return;
        json out;
        const auto st = g_hub->candidates(req.get_header_value("Authorization"), out);
        answer(res, st, 200, out);
    });

    // --- the same for an MCP client ---

    server.Post("/mcp", [gate, changed, version](const httplib::Request& req, httplib::Response& res) {
        if (!gate(req, res) || !is_json(req, res)) return;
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

// The routes of a mobile device (ai mobil), door-only. Login first: the device asks for a challenge, signs it with its
// non-exportable key, and gets a short-lived token (mobile_auth). The token reaches only these routes, never the
// management API. hello/login carry no token yet, so they are open behind the door's host check and the same-origin
// gate; a wrong id, challenge or signature all answer a uniform 401, so the id is no enumeration oracle.
static void mobile_routes(httplib::Server& server, int port, const std::function<void(const std::string&)>& changed) {
    server.Post("/hub/m/hello", [](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!mobile_origin_ok(req, res) || !parse(req, res, body)) return;
        const std::string id = body.value("id", std::string());
        if (id.empty()) {
            api::send_error(res, 400, "'id' is required");
            return;
        }
        // A challenge is handed out for the claimed id whether or not a device of that id exists: login fails uniformly.
        const std::string challenge = g_mobile.issue_challenge(id, mobile_auth::Purpose::Login, "");
        if (challenge.empty()) {
            api::send_error(res, 503, "no random source for a challenge");
            return;
        }
        answer(res, {}, 200, {{"challenge", challenge}});
    });
    // The device redeems a pairing code (MOB-04): it was made at the dashboard for this device's id, name and tier, so
    // the device supplies only its own public key. No token yet -- the code is the proof, once and for a minute; after
    // this the device signs in (hello/login) and registers its passkey.
    server.Post("/hub/m/pair", [changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!mobile_origin_ok(req, res) || !parse(req, res, body)) return;
        const std::string code = body.value("code", std::string());
        const std::string pubkey = body.value("pubkey", std::string());
        if (code.empty() || pubkey.empty()) {
            api::send_error(res, 400, "'code' and 'pubkey' are required");
            return;
        }
        std::string id, name, tier;
        if (!g_mobile.take_pairing(code, id, name, tier)) {
            api::send_error(res, 401, "pairing failed: the code is unknown, already used, or expired");
            return;
        }
        // The id, name and tier come from the code the person made, never from the device: the device cannot name
        // itself or pick its own tier. Only the public key is the device's.
        json make = {{"id", id}, {"pubkey", pubkey}, {"tier", tier}};
        if (!name.empty()) make["name"] = name;
        const auto st = g_hub->set_device(make);
        if (st.ok()) {
            g_mobile.forget_device(id);
            changed("participants");
        }
        answer(res, st, 201, {{"paired", true}, {"id", id}});
    });
    server.Post("/hub/m/login", [](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!mobile_origin_ok(req, res) || !parse(req, res, body)) return;
        const std::string id = body.value("id", std::string());
        const std::string challenge = body.value("challenge", std::string());
        const std::string signature_b64 = body.value("signature", std::string());
        const auto fail = [&res] { api::send_error(res, 401, "login failed"); };
        std::string message, signature;
        if (id.empty() || challenge.empty() ||
            !mobile_auth::b64url_decode(signature_b64, signature) ||
            !g_mobile.take_challenge(id, mobile_auth::Purpose::Login, "", challenge, message)) {
            fail();
            return;
        }
        std::string pubkey, tier;
        const auto st = g_hub->device_auth(id, pubkey, tier);
        if (st.http == 403) {  // the hub is off -- observable anyway, and the device should know to wait
            api::send_error(res, 403, st.message);
            return;
        }
        if (!st.ok() || !mobile_auth::verify_es256(pubkey, message, signature)) {
            fail();
            return;
        }
        const std::string token = g_mobile.issue_token(id, tier);
        if (token.empty()) {
            api::send_error(res, 503, "no random source for a token");
            return;
        }
        answer(res, {}, 200, {{"token", token}, {"tier", tier}, {"id", id}});
    });
    // Read tier: a device-safe snapshot and the non-private recent messages (MOB-02 filters at the hub).
    server.Get("/hub/m/overview", [](const httplib::Request& req, httplib::Response& res) {
        std::string device, tier;
        if (!mobile_token(req, res, "read", device, tier)) return;
        answer(res, {}, 200, g_hub->mobile_overview());
    });
    server.Get("/hub/m/history", [](const httplib::Request& req, httplib::Response& res) {
        std::string device, tier;
        if (!mobile_token(req, res, "read", device, tier)) return;
        answer(res, {}, 200, g_hub->mobile_history());
    });
    // Ask tier: the hub asks its model with its OWN authority (the control secret). Only 'text' and an optional 'model'
    // are allowed -- 'project' (and anything else) is forbidden at the door, so the phone can never make the model read
    // or write a file. Usage is counted on the /ask path. The phone never learns the control secret.
    server.Post("/hub/m/ask", [port](const httplib::Request& req, httplib::Response& res) {
        std::string device, tier;
        if (!mobile_token(req, res, "ask", device, tier)) return;
        json body;
        if (!parse(req, res, body)) return;
        for (const auto& field : body.items()) {
            if (field.key() != "text" && field.key() != "model") {
                api::send_error(res, 403, "a phone may only send 'text' (and an optional 'model'); '" + field.key() +
                                              "' is not allowed at the door");
                return;
            }
        }
        const auto t = body.find("text");
        if (t == body.end() || !t->is_string() || t->get<std::string>().empty()) {
            api::send_error(res, 400, "'text' is required");
            return;
        }
        const std::string text = t->get<std::string>();
        if (text.size() > hub::kMaxTextBytes) {
            api::send_error(res, 413, "the question is too long");
            return;
        }
        json ask = {{"prompt", text}, {"timeout_ms", 300000}};
        if (const auto m = body.find("model"); m != body.end() && m->is_string()) ask["model"] = *m;
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(2, 0);
        client.set_read_timeout(310, 0);
        const auto up = client.Post("/ask", {{"Authorization", "Bearer " + control_secret::read(std::filesystem::u8path(config::directory()))}},
                                    ask.dump(-1, ' ', false, json::error_handler_t::replace), "application/json");
        if (!up) {
            api::send_error(res, 502, "the model could not be reached");
            return;
        }
        const json reply = json::parse(up->body, nullptr, false);
        if (up->status != 200 || !reply.is_object()) {
            const std::string why = reply.is_object() ? reply.value("error", json::object()).value("message", "") : "";
            api::send_error(res, up->status == 0 ? 502 : up->status, why.empty() ? "the model did not answer" : why);
            return;
        }
        answer(res, {}, 200, {{"text", reply.value("text", "")}});
    });
    // A device registers its WebAuthn passkey (a separate credential from the login key) after signing in. Any tier may
    // hold a passkey, but only the approve tier ever uses it.
    server.Post("/hub/m/passkey", [](const httplib::Request& req, httplib::Response& res) {
        std::string device, tier;
        if (!mobile_token(req, res, "read", device, tier)) return;
        json body;
        if (!parse(req, res, body)) return;
        const auto st = g_hub->set_device_passkey(device, body.value("pubkey", std::string()));
        answer(res, st, 200, st.ok() ? json{{"registered", true}} : json());
    });
    // The approve tier. The hub reads the waiting request ITSELF and binds the challenge to its {by, term}; the phone
    // names no target, so a tampered body cannot move the role to another participant. hello returns what waits so the
    // phone can show it.
    server.Post("/hub/m/approve/hello", [](const httplib::Request& req, httplib::Response& res) {
        std::string device, tier;
        if (!mobile_token(req, res, "approve", device, tier)) return;
        std::string by, to;
        std::uint64_t term = 0;
        if (const auto st = g_hub->pending_request(by, to, term); !st.ok()) {
            api::send_error(res, st.http, st.message);
            return;
        }
        const std::string scope = by + "\n" + std::to_string(term);
        const std::string challenge = g_mobile.issue_challenge(device, mobile_auth::Purpose::Approve, scope);
        if (challenge.empty()) {
            api::send_error(res, 503, "no random source for a challenge");
            return;
        }
        answer(res, {}, 200, {{"challenge", challenge}, {"by", by}, {"to", to}, {"term", term}});
    });
    server.Post("/hub/m/approve", [changed](const httplib::Request& req, httplib::Response& res) {
        std::string device, tier;
        if (!mobile_token(req, res, "approve", device, tier)) return;
        json body;
        if (!parse(req, res, body)) return;
        const std::string decision = body.value("decision", std::string());
        if (decision != "yes" && decision != "no") {
            api::send_error(res, 400, "'decision' must be 'yes' or 'no'");
            return;
        }
        // The hub decides what is being approved from its OWN state, not from the body.
        std::string by, to;
        std::uint64_t term = 0;
        if (const auto st = g_hub->pending_request(by, to, term); !st.ok()) {
            api::send_error(res, st.http, st.message);
            return;
        }
        const std::string scope = by + "\n" + std::to_string(term);
        // Take the challenge bound to this device and the request that waits now; one-time, and if the request changed
        // since the phone asked, the scope no longer matches and the confirmation is refused.
        const std::string challenge = body.value("challenge", std::string());
        std::string challenge_bytes;
        if (challenge.empty() || !g_mobile.take_challenge(device, mobile_auth::Purpose::Approve, scope, challenge, challenge_bytes)) {
            api::send_error(res, 409, "no fresh confirmation for the request that waits now; ask for a challenge again");
            return;
        }
        std::string pubkey;
        std::uint64_t stored_count = 0;
        if (const auto st = g_hub->device_passkey(device, pubkey, stored_count); !st.ok()) {
            api::send_error(res, st.http, st.message);
            return;
        }
        std::string client_data, auth_data, signature;
        if (!mobile_auth::b64url_decode(body.value("clientDataJSON", std::string()), client_data) ||
            !mobile_auth::b64url_decode(body.value("authenticatorData", std::string()), auth_data) ||
            !mobile_auth::b64url_decode(body.value("signature", std::string()), signature)) {
            api::send_error(res, 400, "clientDataJSON, authenticatorData and signature must be base64url");
            return;
        }
        const std::string host = req.get_header_value("Host");
        const std::string origin = "https://" + host;
        const std::string rp_id = host.substr(0, host.find(':'));  // the rpId is the host without the port
        const auto checked = mobile_auth::verify_webauthn_assertion(pubkey, challenge, origin, rp_id, client_data, auth_data, signature);
        if (!checked.ok) {
            api::send_error(res, 403, "the device confirmation did not verify");
            return;
        }
        // A counter that did not advance means a replayed or cloned authenticator (unless the authenticator keeps none).
        if (!(checked.sign_count == 0 && stored_count == 0) && checked.sign_count <= stored_count) {
            api::send_error(res, 403, "the device confirmation was already used");
            return;
        }
        g_hub->advance_sign_count(device, checked.sign_count);
        // Only now, with a verified fresh user-verified confirmation, does the hub act -- with its OWN authority, not
        // the phone's: it calls assign()/decline_role() directly, never the management API, so the phone holds no
        // session token and no control secret. `term` guards against a role that moved since (MOB-07).
        const auto st = decision == "yes" ? g_hub->assign({{"participant", to}, {"if_term", term}}) : g_hub->decline_role(term);
        if (st.ok()) changed("role");
        answer(res, st, 200, {{"decision", decision}, {"by", by}, {"to", to}});
    });
}

void register_routes(httplib::Server& server, Hooks hooks) {
    g_hub = new hub::Hub(std::filesystem::u8path(config::directory()) / "hub-log", hub::system_clock());
    const int port = hooks.port;
    const auto changed = [event = hooks.event](const std::string& what) { event("hub", "hub", what); };
    g_keeper = new hub_archive::Keeper(
        [](bool& did) -> std::string {
            const auto settings = g_hub->archive();
            did = settings.on;
            return settings.on ? hub_archive::save(settings, g_hub->durable(), g_hub->log_dir()) : "";
        },
        hub::system_clock().iso, [changed] { changed("archive"); }, kArchiveEvery);

    // --- the person ---

    server.Get("/hub", [](const httplib::Request&, httplib::Response& res) { answer(res, {}, 200, overview()); });

    // With the texts of the messages, so not for the control secret, which every app of the family holds.
    server.Get("/hub/recent", [port](const httplib::Request& req, httplib::Response& res) {
        if (person(req, res, port)) answer(res, {}, 200, g_hub->recent());
    });
    server.Put("/hub", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->configure(body);
        if (st.ok()) {
            follow_door();
            changed("switches");
        }
        answer(res, st, 200, overview());
    });
    server.Put("/hub/remote", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        if (const auto it = body.find("port"); it != body.end() && *it == port) {
            answer(res, {400, "this port is the one of ai-desktop itself: the door needs its own"}, 0, {});
            return;
        }
        const auto st = g_hub->set_remote(body);
        if (st.ok()) {
            follow_door();
            changed("switches");
        }
        answer(res, st, 200, overview());
    });
    // It names a folder of this computer: for the person only.
    server.Get("/hub/archive", [port](const httplib::Request& req, httplib::Response& res) {
        if (person(req, res, port)) answer(res, {}, 200, archive_state());
    });
    server.Put("/hub/archive", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        auto settings = g_hub->archive();
        auto st = hub_archive::change(body, settings);
        if (st.ok() && settings.on) {
            if (const auto why = hub_archive::check(settings); !why.empty()) st = {400, why};
        }
        if (st.ok()) st = g_hub->keep_archive(settings);
        if (st.ok()) {
            g_keeper->ask();
            changed("archive");
        }
        answer(res, st, 200, archive_state());
    });
    server.Post("/hub/archive", [port](const httplib::Request& req, httplib::Response& res) {
        if (!person(req, res, port)) return;
        if (!g_hub->archive().on) {
            answer(res, {409, "the archive is turned off"}, 0, {});
            return;
        }
        g_keeper->ask();
        answer(res, {}, 202, archive_state());
    });
    server.Put("/hub/orchestrator", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->assign(body);
        if (st.ok()) changed("role");
        answer(res, st, 200, overview());
    });
    // No to what a session asked for; the yes is the route above or the one below.
    server.Delete("/hub/request", [port, changed](const httplib::Request& req, httplib::Response& res) {
        if (!person(req, res, port)) return;
        const auto st = g_hub->decline_role();
        if (st.ok()) changed("role");
        answer(res, st, 200, overview());
    });
    server.Put("/hub/handover", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->ask_handover(body);
        if (st.ok()) changed("role");
        answer(res, st, 200, overview());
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
        answer(res, st, 200, overview());
    });
    server.Post(std::string(kParticipant) + "/secret", [port, changed](const httplib::Request& req, httplib::Response& res) {
        if (!person(req, res, port)) return;
        const std::string id = req.matches[1].str();
        std::string secret;
        const auto st = g_hub->renew(id, secret);
        if (st.ok()) changed("participants");
        answer(res, st, 200, {{"id", id}, {"secret", secret}});
    });
    // Enroll a mobile device or change its tier -- the person at the dashboard only. A re-pair or a tier change ends the
    // device's current door session at once (its old tokens are dropped).
    server.Post("/hub/participants/device", [port, changed](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const auto st = g_hub->set_device(body);
        if (st.ok()) {
            if (const auto id = body.find("id"); id != body.end() && id->is_string()) g_mobile.forget_device(*id);
            changed("participants");
        }
        answer(res, st, 201, overview());
    });
    // The person opens a pairing (MOB-04): names the new device's id, display name and tier, gets a one-time code to
    // show as a QR. The participant is created only when the device redeems it at the door with its public key.
    server.Post("/hub/pair", [port](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!person(req, res, port) || !parse(req, res, body)) return;
        const std::string id = body.value("id", std::string());
        const std::string name = body.value("name", std::string());
        std::string tier = body.value("tier", std::string("read"));  // least privilege when the person names none
        if (id.empty()) {
            api::send_error(res, 400, "'id' is required: the device's id");
            return;
        }
        if (tier != "read" && tier != "ask" && tier != "approve") {
            api::send_error(res, 400, "'tier' must be 'read', 'ask' or 'approve'");
            return;
        }
        const std::string code = g_mobile.issue_pairing(id, name, tier);
        if (code.empty()) {
            api::send_error(res, 503, "no random source for a pairing code");
            return;
        }
        answer(res, {}, 200, {{"code", code}, {"id", id}, {"tier", tier}, {"expires_in", mobile_auth::kPairingLifetime.count()}});
    });
    server.Delete(kParticipant, [port, changed](const httplib::Request& req, httplib::Response& res) {
        if (!person(req, res, port)) return;
        const std::string removed_id = req.matches[1].str();
        const auto st = g_hub->remove(removed_id);
        if (st.ok()) g_mobile.forget_device(removed_id);  // a removed device holds no session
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

    participant_routes(server, [port](const httplib::Request& req, httplib::Response& res) { return program(req, res, port); },
                       changed, hooks.version);

    g_open_door = [changed, version = hooks.version, port](httplib::Server& door) {
        participant_routes(door, remote_program, changed, version);
        mobile_routes(door, port, changed);  // ai mobil: door-only, browser-facing
    };
}

void start() {
    follow_door();
    g_keeper->start();
}

void stop() {
    {
        std::lock_guard<std::mutex> lock(g_door_mutex);
        g_door.close();
    }
    g_keeper->stop(kArchiveEnd);
}

}  // namespace ai_desktop::hub_api

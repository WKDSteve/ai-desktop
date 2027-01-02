// The hub: sessions of different accounts and providers pass messages to each other through ai-desktop.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "config.hpp"
#include "hub_archive.hpp"
#include "hub_limits.hpp"
#include "jobs.hpp"
#include "nlohmann/json.hpp"

// Pure logic, no HTTP (the routes are in hub_api.cpp, the contract and the threat model in docs/HUB.md).
//
// What the hub itself enforces, whatever a message says:
// - who sent it: the sender is the participant whose secret came with the request, never a field of the message;
// - who may send to whom: a participant writes to the orchestrator only, the orchestrator to every participant;
// - who may hand out work: a message of the kind "task" needs the role and its current term, so a session that lost the
//   role (and does not know it yet) is refused;
// - that the role changes hands once: only the person says to whom, and the one that holds it gives it away with its
//   report, or the person takes it away at once; every change counts the term up, in one write of the config;
// - who may come from another computer: only a participant the person allowed that, and only while the door is open;
// - what is private: a message counts as private unless its sender says otherwise, and is given only to a participant the
//   person allowed that;
// - that it starts nothing: no message makes ai-desktop run anything.
//
// Participants, the role and the switches are kept in config.json (of a secret only its SHA-256). Messages wait in memory
// until they are acknowledged and are gone when ai-desktop ends.
namespace ai_desktop::hub {

constexpr std::size_t kMaxParticipants = 32;
constexpr std::size_t kMaxIdBytes = 40;
constexpr std::size_t kMaxNameBytes = 80;
constexpr std::size_t kMaxTextBytes = 32 * 1024;
constexpr std::size_t kMaxClientIdBytes = 64;
// Unread messages of one box; the sender is refused when it is full, nothing is ever dropped for a newer one.
constexpr std::size_t kMaxWaiting = 200;
// How many messages one look into the inbox gives.
constexpr std::size_t kMaxInbox = 50;
// How many of the last messages the person sees in the dashboard, also after they were read.
constexpr std::size_t kMaxRecent = 50;
// How many of a sender's own message ids are remembered, for a send that is tried again.
constexpr std::size_t kMaxRemembered = 200;
// A participant sends at most this many messages in a minute.
constexpr std::size_t kRateLimit = 30;
// A participant is woken at most this many times in an hour: each time costs it a turn, and two sessions that keep
// answering each other would never end. What comes in above that wakes it when the hour allows it again.
constexpr std::size_t kMaxWakes = 20;
// A session that was woken and has not looked into its inbox since (its account was at its limit) is told again.
constexpr std::chrono::minutes kTellAgain{10};
// The waiter of a session asks every second; one that has not asked for this long is gone.
constexpr std::chrono::seconds kWaiterGone{30};
constexpr std::size_t kMaxWaiterBytes = 64;
// Tasks nobody reported on yet, and how much of the text of one the next orchestrator sees.
constexpr std::size_t kMaxOpenTasks = 100;
constexpr std::size_t kTaskHeadBytes = 200;
// What a session gives when it hands over the role; no kind a participant can send.
constexpr const char* kHandover = "handover";

// A session asks the person for a change of the role (request_role): how long the question stands, and how long the
// session is not heard with another one after a no.
constexpr std::chrono::minutes kRequestStands{15};
constexpr std::chrono::minutes kRequestAgain{10};

// The name of the role as an address: whoever holds it reads the message, also when it changes hands in between.
constexpr const char* kOrchestrator = "orchestrator";

struct Clock {
    std::function<std::string()> iso;          // UTC, YYYY-MM-DDTHH:MM:SSZ
    std::function<std::int64_t()> epoch_ms;
    std::function<std::chrono::steady_clock::time_point()> steady;
    std::function<limits::Moment()> moment;    // now, with the local day and time of this computer
};
Clock system_clock();

// The door for sessions on other computers of the tailnet (docs/HUB.md): closed until the person opens it.
struct Remote {
    bool open = false;
    // "https://<name>.<tailnet>.ts.net:<port>", as Tailscale Serve names it; "" = none yet.
    std::string address;
    int port = 8091;  // on 127.0.0.1, where Tailscale Serve hands the requests on
    // The Host header of a request that came through it.
    std::string host() const;
};
// What the person pasted, as an address of Remote; "" with the reason in `why`.
std::string tailnet_address(const std::string& text, std::string& why);

// An id of a participant: [a-z0-9] and single inner '-'.
bool valid_id(const std::string& id);

// SHA-256 as 64 lower-case hex digits.
std::string sha256_hex(const std::string& bytes);

class Hub {
public:
    // The log lies in `log_dir`, one file a month.
    Hub(std::filesystem::path log_dir, Clock clock);

    // --- the person (the dashboard) ---

    // Switches, role and participants, without any secret and without the text of a message.
    nlohmann::json overview();
    // The last messages since ai-desktop started, the newest first, each with whether it was read or still waits;
    // neither: it went with its receiver. Their text only when it was logged: what the person did not want kept is not
    // shown later either.
    nlohmann::json recent();
    // {"enabled"?: bool, "log_text"?: bool, "chat_confirm"?: bool}
    config::Status configure(const nlohmann::json& body);
    // {"open"?, "address"?, "port"?}
    config::Status set_remote(const nlohmann::json& body);
    // The door as it should be now: closed too while the hub is turned off.
    Remote remote();
    // The archive (hub_archive.hpp): where the durable copy goes, and what of the config is in it.
    hub_archive::Settings archive();
    config::Status keep_archive(const hub_archive::Settings& settings);
    nlohmann::json durable();
    const std::filesystem::path& log_dir() const { return log_dir_; }
    // {"id", "name"?, "provider", "account"?, "private_ok"?, "remote_ok"?}; `secret` gets the secret, which is shown this once.
    config::Status add(const nlohmann::json& body, std::string& secret);
    // {"name"?, "account"?, "private_ok"?, "remote_ok"?}
    config::Status change(const std::string& id, const nlohmann::json& body);
    // A new secret; the old one stops working at once.
    config::Status renew(const std::string& id, std::string& secret);
    // Its unread messages go with it; those sent to the role stay for the next one that holds it.
    config::Status remove(const std::string& id);
    // {"participant": "<id>" | null, "if_term": n}: 409 when the role changed since the person looked.
    config::Status assign(const nlohmann::json& body);
    // {"participant": "<id>" | null, "if_term": n}: asks the one that holds the role to hand it over to this one, or takes
    // that back. The role stays where it is until it did (hand_over), but it hands out no new task.
    config::Status ask_handover(const nlohmann::json& body);
    // No to what a session asked for (request_role). The yes is assign or ask_handover with the one it named.
    // `if_term` guards against a request that moved since the caller looked: non-zero and not the waiting request's
    // term gives 409, so a late no cannot decline a newer request (parity with assign's if_term). 0 means no guard.
    config::Status decline_role(std::uint64_t if_term = 0);

    // --- a mobile device (ai mobil): a participant with a public key and a tier, no bearer secret ---

    // Enroll a device, or re-pair one / change its tier. {"id", "name"?, "pubkey" (SPKI base64url), "tier" (read|ask|
    // approve)}. The person does this at the dashboard; a device never sets its own tier. 409 if the id is a non-device
    // participant. On success the caller drops the device's old door tokens (re-pair and tier change end a session).
    config::Status set_device(const nlohmann::json& body);
    // The device's public key and tier for a login, or an error (404 unknown/not a device, 403 hub off). The id is not a
    // secret, so the login route answers a uniform 401 on 404 to give no enumeration oracle.
    config::Status device_auth(const std::string& id, std::string& pubkey, std::string& tier);
    // A device-safe snapshot of the hub for the read tier: no account labels and no private flags (those are the
    // person's, MOB-02). The role, the term, who is there, what waits.
    nlohmann::json mobile_overview();
    // The recent messages a device may read (read tier): the non-private ones only; a private message never leaves the
    // hub (MOB-02), not even its presence.
    nlohmann::json mobile_history();
    // Register (or replace) a device's WebAuthn passkey for approvals; the device does this after login. `pubkey` is the
    // credential public key (SPKI base64url). Resets the signature counter. 404 if the id is not a device.
    config::Status set_device_passkey(const std::string& id, const std::string& pubkey);
    // The device's passkey public key and the last signature counter seen, or 404 if it has none yet.
    config::Status device_passkey(const std::string& id, std::string& pubkey, std::uint64_t& sign_count);
    // Record a later signature counter after a verified assertion (kept monotonic; the caller has checked it is greater).
    config::Status advance_sign_count(const std::string& id, std::uint64_t sign_count);
    // The role request waiting for the person, if one stands: who asked, who would hold the role, and the term it is
    // bound to. The approve flow reads this so the hub assigns to the request's OWN target, never to an id the phone
    // names. 404 if none waits.
    config::Status pending_request(std::string& by, std::string& to, std::uint64_t& term);

    // The accounts with their numbers, rules and which should get the next work (docs/HUB.md). Participants with the same
    // provider and account label share an account; one without a label is an account of its own.
    nlohmann::json accounts();
    // One of {"strategy": "most-free-first" | "fill-first" | "mixed"}, {"save_preset": name}, {"apply_preset": name} or
    // {"delete_preset": name}. A preset is the strategy with the rules of all accounts, kept under a name.
    config::Status plan(const nlohmann::json& body);
    // The rule of the account of this participant (limits::change).
    config::Status rule(const std::string& id, const nlohmann::json& body);

    // --- a participant (its secret, as "Bearer <hex>") ---

    // Whether the one with this secret may come through the door. Asked before anything else it wants there.
    config::Status may_be_remote(const std::string& authorization);

    // `looked`: false when the session does not see the answer, so what changed about its role is still news to it.
    config::Status me(const std::string& authorization, nlohmann::json& out, bool looked = true);
    // {"to", "kind", "text", "private"?, "reply_to"?, "client_id"?, "term"?}
    config::Status send(const std::string& authorization, const nlohmann::json& body, nlohmann::json& out);
    config::Status inbox(const std::string& authorization, nlohmann::json& out);
    // {"seqs": [n, ...]}: these were read and need not be given again.
    config::Status acknowledge(const std::string& authorization, const nlohmann::json& body, nlohmann::json& out);
    // Whether there is something to wake the session for. {"waiter": "<id of the waiting process>", "start"?: bool,
    // "all"?: bool, "reached"?: bool}; `start` makes it the one waiter of the participant, `all` counts also what was told
    // before (a new session knows of nothing). Answers {"state": "waiting" | "superseded" | "mail" | "role", "unread"?, "from"?}: who wrote and
    // how many, never a text; "role": the person changed something about its role (me). `reached`: how the last turn ended, at the limit of the account or not.
    config::Status wait(const std::string& authorization, const nlohmann::json& body, nlohmann::json& out);
    // The numbers of its own account (limits::report); `changed`: whether they differ from what was known.
    config::Status report(const std::string& authorization, const nlohmann::json& body, bool& changed);
    // {"term": n, "report": "...", "private"?: bool}: gives the role to the one the person named, with the report as its
    // first message. Tried again with the same term it answers as the first time.
    config::Status hand_over(const std::string& authorization, const nlohmann::json& body, nlohmann::json& out);
    // {"to"?: "<id>"}, itself when left out: asks the person to give the role to this one. Nothing moves and nothing is
    // held back by it. `question`: what to show the person in the chat, null unless they allowed the answer there;
    // {"text", "code"}.
    config::Status request_role(const std::string& authorization, const nlohmann::json& body, nlohmann::json& out,
                                nlohmann::json& question);
    // The answer from the chat to the question with this code; 403 unless the person allowed that in the dashboard.
    config::Status answer_role(const std::string& authorization, const std::string& code, bool yes, nlohmann::json& out);
    // For the orchestrator only: which participants should get the next work. Without the labels of the accounts.
    config::Status candidates(const std::string& authorization, nlohmann::json& out);

private:
    struct Participant {
        std::string id;
        std::string name;
        std::string provider;
        std::string account;
        std::string secret_sha256;
        std::string created;
        bool private_ok = false;
        bool remote_ok = false;  // may come from another computer
        // A mobile device (ai mobil) is a participant that holds a non-exportable WebCrypto key instead of a bearer
        // secret: `device_pubkey` is that key (SPKI, base64url), and `mobile_tier` is how far it may reach at the door
        // ("read" < "ask" < "approve"). Both empty for an ordinary participant. A device never has a bearer secret, so
        // it never matches known(); it reaches only the door's mobile routes, through a token it signs for (mobile_auth).
        std::string device_pubkey;
        std::string mobile_tier;
        // The device's WebAuthn passkey for approvals (MOB-03): a SEPARATE credential from the login key, registered
        // after login. `passkey_pubkey` is its public key (SPKI base64url, ES256); `passkey_sign_count` is the last
        // signature counter seen, kept monotonic to catch a replayed or cloned authenticator. Empty until registered:
        // a device cannot approve before it has a passkey.
        std::string passkey_pubkey;
        std::uint64_t passkey_sign_count = 0;
        bool is_device() const { return !device_pubkey.empty(); }
    };
    struct Preset {
        std::string strategy = limits::kDefaultStrategy;
        std::map<std::string, limits::Rule> rules;  // by the key of the account; only those that are not the default
    };
    struct State {
        bool enabled = false;
        bool log_text = true;
        bool chat_confirm = false;  // a yes to request_role may come from the chat
        Remote remote;
        hub_archive::Settings archive;
        std::string orchestrator;  // "" = nobody
        std::uint64_t term = 0;    // counts every change of the role
        std::string handover;      // to whom the orchestrator is asked to hand over; "" = it is not
        std::string handover_since;
        void give(const std::string& id);  // the one way the role changes hands
        std::vector<Participant> participants;
        std::string strategy = limits::kDefaultStrategy;
        std::map<std::string, limits::Rule> rules;  // by the key of the account
        std::map<std::string, Preset> presets;      // by name
        Preset current() const;                     // the strategy and the rules as they are now
        const Participant* find(const std::string& id) const;
        // The one whose secret this is; null for anybody else.
        const Participant* known(const std::string& authorization) const;
    };
    // What a session asked the person for. In memory only: a question from before a start is asked again.
    struct Request {
        std::string by;  // "" = there is none
        std::string to;
        std::uint64_t term = 0;
        std::string since;
        std::string code;
        std::chrono::steady_clock::time_point at{};
    };
    struct Message {
        std::uint64_t seq = 0;
        std::string from;
        std::string provider;
        std::string to;  // an id, or kOrchestrator
        std::string kind;
        std::string text;
        std::string created;
        std::uint64_t reply_to = 0;
        std::uint64_t term = 0;  // the term of the role its sender held; 0 = it did not hold the role
        bool is_private = true;
        bool read = false;  // only kept in recent_
        // Who knows of it: the participant that looked at it or was woken for it. The role may change hands since.
        std::string told;
        bool looked = false;
        std::chrono::steady_clock::time_point told_at{};
    };
    struct Sent {
        std::string client_id;
        std::string fingerprint;
        std::uint64_t seq = 0;
    };
    struct Task {
        std::uint64_t seq = 0;
        std::uint64_t term = 0;
        std::string to;
        std::string created;
        std::string head;
        bool is_private = true;
    };
    // What is known of a participant while ai-desktop runs.
    struct Live {
        std::deque<Message> box;
        std::deque<Sent> sent;
        std::string last_seen;
        jobs::RateLimiter limiter{kRateLimit, std::chrono::minutes(1)};
        std::string waiter;  // the last process that said it waits; it stays the one also after it woke the session
        bool listens = false;
        std::chrono::steady_clock::time_point asked{};
        jobs::RateLimiter wakes{kMaxWakes, std::chrono::hours(1)};
        // The person changed something about its role, and the session has not looked since (me, inbox).
        bool role_news = false;
        bool role_told = false;
        std::chrono::steady_clock::time_point role_told_at{};
        // The person said no to its request_role.
        bool refused = false;
        std::chrono::steady_clock::time_point refused_at{};
    };

    static State read(const nlohmann::json& document);
    static State load();
    static config::Status store(const std::function<config::Status(State&)>& edit);
    static nlohmann::json message_json(const Message& message);
    static std::string account_of(const Participant& participant);
    // The accounts in the order they should be used, each with its participants; `person`: with labels and rules.
    nlohmann::json ranked(const State& state, bool person) const;

    config::Status enter(const std::string& authorization, State& state, Participant& who);
    Live& live(const std::string& id);
    bool wakeable(const std::string& id) const;
    void tell_role(const std::string& id);
    static nlohmann::json handover_json(const State& state);
    // Whether the request still stands: not too old, and the role as it was when it was made.
    bool stands(const State& state) const;
    nlohmann::json request_json(const State& state) const;
    // assign and ask_handover with the lock held; `where` the person said so goes to the log.
    config::Status give_role(const std::string& id, std::uint64_t if_term, const char* where);
    config::Status want_handover(const std::string& id, std::uint64_t if_term, const char* where);
    // Writes the message down and puts it into the box; `receiver`: who holds the role, for one to the role.
    config::Status post(Message m, std::deque<Message>& box, const std::string* receiver, bool log_text, std::uint64_t& seq);
    std::string log(nlohmann::json line);
    void log_or_say(nlohmann::json line);

    const std::filesystem::path log_dir_;
    const Clock clock_;
    std::mutex mutex_;  // taken before the lock of the config, never the other way round
    std::map<std::string, std::unique_ptr<Live>> live_;
    std::map<std::string, limits::Numbers> numbers_;  // by the key of the account
    std::deque<Message> role_box_;  // what was sent to the role, whoever holds it
    std::deque<Message> recent_;
    std::deque<Task> tasks_;  // handed out, not reported on
    Message handed_;          // the last handover, for one that is tried again
    Request request_;
    std::uint64_t last_seq_ = 0;
    std::string log_error_;
};

}  // namespace ai_desktop::hub

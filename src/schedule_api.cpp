// The HTTP routes of the scheduled runs, and the threads that look at the clock and ask the model.

#include "schedule_api.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <thread>
#include <utility>

#include "agent.hpp"
#include "api.hpp"
#include "jobs_api.hpp"
#include "ollama_client.hpp"
#include "process.hpp"
#include "session.hpp"
#include "stop.hpp"

namespace ai_desktop::schedule_api {

using json = nlohmann::json;

namespace {

constexpr const char* kId = "/schedule/([0-9a-f]{16})";
constexpr std::size_t kMaxBodyBytes = 64 * 1024;
constexpr std::chrono::seconds kLook{10};

// Never destroyed: the detached threads below may still use it while the process ends.
schedule::Scheduler* g_scheduler = nullptr;
std::atomic<bool> g_closed{false};

// `tasks list` of the vault in TASKS_VAULT: read-only, never through a shell.
bool open_tasks(std::string& document, std::string* error) {
    const agent::TasksCommand tasks = agent::find_tasks();
    if (!tasks.ok()) {
        *error = tasks.error;
        return false;
    }
    const char* vault = std::getenv("TASKS_VAULT");
    if (vault == nullptr || *vault == '\0') {
        *error = "TASKS_VAULT is not set: ai-desktop does not know which tasks are meant";
        return false;
    }
    process::Spec spec;
    spec.program = tasks.program;
    spec.args = tasks.prefix;
    spec.args.insert(spec.args.end(), {"list", "--ready", "--sort=prio-effort", "--format=json", "--limit=40",
                                       std::string("--vault=") + vault});
    std::string why;
    const int code = process::run_capture(spec, std::chrono::seconds(30), 1024 * 1024, document, &why);
    if (code != 0) {
        *error = "the tasks command failed (" + std::to_string(code) + ")" + (why.empty() ? "" : ": " + why);
        return false;
    }
    return true;
}

// Changing takes a session of the dashboard: the control secret, which every app of the family holds, is not enough.
bool person(const httplib::Request& req, httplib::Response& res, int port) {
    if (!jobs_api::is_own_host(req.get_header_value("Host"), port)) {
        api::send_error(res, 403, "unknown host");
        return false;
    }
    if (!session::token_matches(req.get_header_value("Authorization"))) {
        api::send_error(res, 401, "scheduled runs are changed in the dashboard only: its session is required");
        return false;
    }
    return true;
}

bool parse_body(const httplib::Request& req, httplib::Response& res, json& body, bool& confirm) {
    if (req.body.size() > kMaxBodyBytes) {
        api::send_error(res, 413, "the body is too large");
        return false;
    }
    body = req.body.empty() ? json::object() : json::parse(req.body, nullptr, false);
    if (!body.is_object()) {
        api::send_error(res, 400, "the body must be a JSON object");
        return false;
    }
    confirm = false;
    if (const auto it = body.find("confirm_cloud"); it != body.end()) {
        if (!it->is_boolean()) {
            api::send_error(res, 400, "'confirm_cloud' must be true or false");
            return false;
        }
        confirm = it->get<bool>();
        body.erase(it);
    }
    return true;
}

// The answer to a failed call; with `needs`, the page asks the person about that model.
void refuse(httplib::Response& res, const config::Status& st, const std::string& needs) {
    if (needs.empty()) {
        api::send_error(res, st.http, st.message);
        return;
    }
    api::send_json(res, st.http, {{"error", {{"message", st.message}}}, {"status", "needs_confirmation"}, {"model", needs}});
}

void send_entry(httplib::Response& res, const std::string& id) {
    json out;
    if (const auto st = g_scheduler->get(id, out); !st.ok()) {
        api::send_error(res, st.http, st.message);
        return;
    }
    res.set_header("Cache-Control", "no-store");
    api::send_json(res, 200, out);
}

}  // namespace

void register_routes(httplib::Server& server, Hooks hooks) {
    schedule::Hooks inner;
    inner.now = [] { return std::time(nullptr); };
    inner.steady = [] { return std::chrono::steady_clock::now(); };
    inner.local = schedule::local_time;
    inner.default_model = [] { return ollama::default_model(); };
    inner.ask = hooks.ask;
    inner.open_tasks = open_tasks;
    inner.changed = [event = hooks.event](const std::string& id) { event("schedule", "schedule", id); };
    inner.work = [] { std::thread([] { g_scheduler->work(); }).detach(); };
    g_scheduler = new schedule::Scheduler(std::move(inner));
    const int port = hooks.port;

    server.Get("/schedule", [](const httplib::Request&, httplib::Response& res) {
        res.set_header("Cache-Control", "no-store");
        api::send_json(res, 200, g_scheduler->list());
    });
    server.Get(kId, [](const httplib::Request& req, httplib::Response& res) { send_entry(res, req.matches[1].str()); });

    server.Put("/schedule", [port](const httplib::Request& req, httplib::Response& res) {
        json body;
        bool confirm = false;
        if (!person(req, res, port) || !parse_body(req, res, body, confirm)) return;
        if (body.size() != 1 || !body.contains("enabled") || !body["enabled"].is_boolean()) {
            api::send_error(res, 400, "the body must be {\"enabled\": true or false}");
            return;
        }
        if (const auto st = g_scheduler->enable(body["enabled"].get<bool>()); !st.ok()) {
            api::send_error(res, st.http, st.message);
            return;
        }
        api::send_json(res, 200, g_scheduler->list());
    });

    const auto save = [port](const httplib::Request& req, httplib::Response& res, const std::string& id) {
        json body;
        bool confirm = false;
        if (!person(req, res, port) || !parse_body(req, res, body, confirm)) return;
        json out;
        std::string needs;
        if (const auto st = g_scheduler->save(id, body, confirm, out, &needs); !st.ok()) {
            refuse(res, st, needs);
            return;
        }
        api::send_json(res, id.empty() ? 201 : 200, out);
    };
    server.Post("/schedule", [save](const httplib::Request& req, httplib::Response& res) { save(req, res, ""); });
    server.Put(kId, [save](const httplib::Request& req, httplib::Response& res) { save(req, res, req.matches[1].str()); });

    server.Delete(kId, [port](const httplib::Request& req, httplib::Response& res) {
        if (!person(req, res, port)) return;
        if (const auto st = g_scheduler->remove(req.matches[1].str()); !st.ok()) {
            api::send_error(res, st.http, st.message);
            return;
        }
        res.status = 204;
    });
    server.Post(std::string(kId) + "/run", [port](const httplib::Request& req, httplib::Response& res) {
        json body;
        bool confirm = false;
        if (!person(req, res, port) || !parse_body(req, res, body, confirm)) return;
        std::string needs;
        const std::string id = req.matches[1].str();
        if (const auto st = g_scheduler->run_now(id, confirm, &needs); !st.ok()) {
            refuse(res, st, needs);
            return;
        }
        send_entry(res, id);
    });
    server.Post(std::string(kId) + "/cancel", [port](const httplib::Request& req, httplib::Response& res) {
        if (!person(req, res, port)) return;
        const std::string id = req.matches[1].str();
        if (const auto st = g_scheduler->cancel(id); !st.ok()) {
            api::send_error(res, st.http, st.message);
            return;
        }
        send_entry(res, id);
    });
}

void start() {
    std::thread([] {
        while (!g_closed) {
            try {
                g_scheduler->tick();
            } catch (const std::exception& e) {
                std::cerr << "ai-desktop: the schedule could not be read: " << e.what() << "\n";
            } catch (...) {
                std::cerr << "ai-desktop: the schedule could not be read\n";
            }
            std::this_thread::sleep_for(kLook);
        }
    }).detach();
}

void shutdown() {
    g_closed = true;
    if (g_scheduler != nullptr) {
        g_scheduler->close();
    }
}

}  // namespace ai_desktop::schedule_api

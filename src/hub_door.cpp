// The door of the hub for sessions on other computers: which requests come in at all.

#include "hub_door.hpp"

#include <utility>

#include "api.hpp"
#include "exclusive_port.hpp"

namespace ai_desktop::hub_api {

namespace {

// "" or why this request is not answered. A proxy stands in front: what it and httplib could read differently is refused.
std::string malformed(const httplib::Request& req) {
    for (const auto& [name, value] : req.headers) {
        if (value.find_first_of("\r\n") != std::string::npos) return "a header has a line break";
    }
    for (const char* once : {"Host", "Content-Length", "Transfer-Encoding", "Authorization"}) {
        if (req.get_header_value_count(once) > 1) return "a header is there twice";
    }
    if (req.has_header("Transfer-Encoding")) {
        if (req.has_header("Content-Length")) return "Transfer-Encoding and Content-Length together";
        if (req.get_header_value("Transfer-Encoding") != "chunked") return "unknown Transfer-Encoding";
    }
    return "";
}

}  // namespace

void Door::open(int port, std::size_t max_body, const std::function<void(httplib::Server&)>& routes, Host host) {
    if (is_open() && port_ == port) return;
    close();
    auto server = std::make_unique<httplib::Server>();
    server->new_task_queue = [] { return new httplib::ThreadPool(4); };
    // One request for a connection: what is left of one is never read as the beginning of the next.
    server->set_keep_alive_max_count(1);
    server->set_payload_max_length(max_body);
    server->set_socket_options(exclusive_port);
    server->set_pre_routing_handler([host = std::move(host)](const httplib::Request& req, httplib::Response& res) {
        using Next = httplib::Server::HandlerResponse;
        if (const std::string why = malformed(req); !why.empty()) {
            api::send_error(res, 400, why);
            return Next::Handled;
        }
        // Tailscale marks what came from the internet through Funnel.
        if (req.has_header("Tailscale-Funnel-Request")) {
            api::send_error(res, 403, "the hub is not for the internet");
            return Next::Handled;
        }
        const std::string wanted = host();
        if (wanted.empty()) {  // just closed: a session waits until it is open again
            api::send_error(res, 503, "the hub is closed for other computers");
            return Next::Handled;
        }
        if (req.get_header_value("Host") != wanted) {
            api::send_error(res, 403, "unknown host: this is not the address that stands on the page Hub of ai-desktop");
            return Next::Handled;
        }
        return Next::Unhandled;
    });
    routes(*server);
    port_ = port;
    if (!server->bind_to_port("127.0.0.1", port)) {
        error_ = "port " + std::to_string(port) + " of this computer is taken";
        return;
    }
    server_ = std::move(server);
    thread_ = std::thread([it = server_.get()] { it->listen_after_bind(); });
    server_->wait_until_ready();
}

void Door::close() {
    error_.clear();
    if (server_) server_->stop();
    if (thread_.joinable()) thread_.join();
    server_.reset();
}

}  // namespace ai_desktop::hub_api

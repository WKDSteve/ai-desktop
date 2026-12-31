// The door of the hub for sessions on other computers: a second server on 127.0.0.1 that knows the routes of the
// participants and nothing else of ai-desktop.

#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "httplib.h"

// ai-desktop listens on loopback only, here too. Tailscale Serve, which the person starts, takes the requests of the
// tailnet over HTTPS and hands them on to this port. The dashboard, the jobs and the models are on another port, so no
// mistake in a check of a route can open them to another computer.
namespace ai_desktop::hub_api {

class Door {
public:
    // The Host a request must name right now; "" lets nobody in.
    using Host = std::function<std::string()>;

    Door() = default;
    Door(const Door&) = delete;
    Door& operator=(const Door&) = delete;
    ~Door() { close(); }

    // Listens on this port of 127.0.0.1; one that does already stays, one on another port is closed first.
    void open(int port, std::size_t max_body, const std::function<void(httplib::Server&)>& routes, Host host);
    // Comes back when the last request is answered.
    void close();
    bool is_open() const { return server_ && server_->is_running(); }
    // Why it is not open though it should be.
    const std::string& error() const { return error_; }

private:
    std::unique_ptr<httplib::Server> server_;
    std::thread thread_;
    int port_ = 0;
    std::string error_;
};

}  // namespace ai_desktop::hub_api

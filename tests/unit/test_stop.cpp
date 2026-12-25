// A request that was stopped before it was sent, or right after its connection was made, reaches no model.

#include <atomic>
#include <string>
#include <thread>

#include "httplib.h"
#include "minitest.hpp"
#include "stop.hpp"

using ai_desktop::send_stoppable;
using ai_desktop::Stop;

namespace {

// A server that counts the requests whose body arrived.
struct Echo {
    httplib::Server server;
    std::atomic<int> answered{0};
    int port = 0;
    std::thread thread;

    Echo() {
        server.Post("/", [this](const httplib::Request& req, httplib::Response& res) {
            ++answered;
            res.set_content(req.body, "text/plain");
        });
        port = server.bind_to_any_port("127.0.0.1");
        thread = std::thread([this] { server.listen_after_bind(); });
        server.wait_until_ready();
    }
    ~Echo() {
        server.stop();
        thread.join();
    }
};

httplib::Request request(const std::string& body) {
    httplib::Request req;
    req.method = "POST";
    req.path = "/";
    req.set_header("Content-Type", "text/plain");
    req.body = body;
    return req;
}

}  // namespace

TEST(stop_leaves_a_request_alone_that_nobody_stops) {
    Echo echo;
    httplib::Client client("127.0.0.1", echo.port);
    const Stop stop;
    const std::string body(300000, 'x');
    const auto res = send_stoppable(client, request(body), &stop);
    CHECK(res);
    CHECK(res && res->body == body);
    CHECK(echo.answered == 1);
}

TEST(stop_before_the_request_sends_nothing) {
    Echo echo;
    httplib::Client client("127.0.0.1", echo.port);
    Stop stop;
    stop.stop();
    CHECK(stop.stopped());
    CHECK(!send_stoppable(client, request("hello"), &stop));
    CHECK(echo.answered == 0);
    // The client itself is fine: the next request, which nobody stopped, is answered.
    const Stop other;
    const auto res = send_stoppable(client, request("again"), &other);
    CHECK(res && res->body == "again");
    CHECK(echo.answered == 1);
}

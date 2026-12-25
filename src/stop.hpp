// Stopping a request to a model that is under way: the connection ends, so the provider stops writing (and billing).

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "httplib.h"

namespace ai_desktop {

// What a client answers for a request that was stopped.
constexpr const char* kStopped = "stopped";

struct StopState {
    std::atomic<bool> stopped{false};
    std::mutex mutex;
    std::function<void()> close;
};

// One request that can be stopped from another thread, at any moment: before it is sent (then nothing is sent), while
// the model thinks, or in the middle of the answer.
class Stop {
public:
    void stop() {
        state_->stopped = true;
        // On a thread of its own: httplib's stop() waits for a connection that is still being made (as long as the
        // connect timeout), and the caller answers a click of the person.
        std::thread([state = state_] {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->close) {
                state->close();
            }
        }).detach();
    }
    bool stopped() const { return state_->stopped; }

    // `close` ends the request while this object lives. The destructor waits for a close() under way, so the client goes
    // back to its pool only after it.
    class Guard {
    public:
        Guard(const Stop& stop, std::function<void()> close) : state_(stop.state_) {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->close = std::move(close);
        }
        ~Guard() {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->close = nullptr;
        }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;

    private:
        std::shared_ptr<StopState> state_;
    };

private:
    friend class Guard;
    std::shared_ptr<StopState> state_ = std::make_shared<StopState>();
};

// client.send(req), ended by `stop` (may be null).
inline httplib::Result send_stoppable(httplib::Client& client, httplib::Request req, const Stop* stop) {
    if (stop == nullptr) {
        return client.send(req);
    }
    // stop() of the client reaches a request once it is in flight. A stop just before that is caught by the two checks:
    // the body is not written, and an answer is not read.
    if (!req.body.empty()) {
        auto body = std::make_shared<const std::string>(std::move(req.body));
        req.body.clear();
        req.content_length_ = body->size();
        req.content_provider_ = [body, stop](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
            return !stop->stopped() && sink.write(body->data() + offset, length);
        };
    }
    if (req.content_receiver) {
        req.content_receiver = [inner = std::move(req.content_receiver), stop](const char* data, std::size_t length,
                                                                              std::uint64_t offset, std::uint64_t total) {
            return !stop->stopped() && inner(data, length, offset, total);
        };
    }
    const Stop::Guard guard(*stop, [&client] { client.stop(); });
    return client.send(req);
}

// client.Post() with a JSON body, ended by `stop` (may be null).
inline httplib::Result post_stoppable(httplib::Client& client, const std::string& path, httplib::Headers headers,
                                      std::string body, const Stop* stop) {
    httplib::Request req;
    req.method = "POST";
    req.path = path;
    req.headers = std::move(headers);
    req.set_header("Content-Type", "application/json");
    req.body = std::move(body);
    return send_stoppable(client, std::move(req), stop);
}

}  // namespace ai_desktop

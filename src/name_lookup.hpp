// Asking the system for the address of a host name, with a limit on the wait.
//
// getaddrinfo() has no timeout, and the timeouts of cpp-httplib cover the connection, not the name: with a resolver
// that does not answer, a request to a model would hold its thread for as long as the system likes.

#pragma once

#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace ai_desktop {

// Each lookup runs on a thread of its own, at most one per name at a time: whoever asks for a name whose lookup still
// hangs waits for that one. The answer is not kept, the next question asks the system again.
class NameLookup {
public:
    using Lookup = std::function<bool(const std::string&)>;  // true: the name has an address
    enum class Result { kFound, kNotFound, kPending };

    explicit NameLookup(Lookup lookup) : state_(std::make_shared<State>()) { state_->lookup = std::move(lookup); }

    // kPending: no answer within `limit`. That says nothing about the host, least of all that it is this machine.
    Result within(const std::string& name, std::chrono::milliseconds limit) {
        std::shared_future<bool> answer;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            auto running = state_->running.find(name);
            if (running != state_->running.end()) {
                answer = running->second;
            } else {
                auto promise = std::make_shared<std::promise<bool>>();
                answer = promise->get_future().share();
                try {
                    // Detached, and the owner of what it uses: it may outlive the caller and this object.
                    std::thread([state = state_, name, promise] {
                        bool found = false;
                        try {
                            found = state->lookup(name);
                        } catch (...) {
                        }
                        {
                            std::lock_guard<std::mutex> done(state->mutex);
                            state->running.erase(name);
                        }
                        promise->set_value(found);
                    }).detach();
                } catch (const std::system_error&) {
                    return Result::kPending;  // no thread to be had: not asked, so not known
                }
                state_->running.emplace(name, answer);
            }
        }
        if (answer.wait_for(limit) != std::future_status::ready) {
            return Result::kPending;
        }
        return answer.get() ? Result::kFound : Result::kNotFound;
    }

private:
    struct State {
        Lookup lookup;
        std::mutex mutex;
        std::map<std::string, std::shared_future<bool>> running;
    };
    std::shared_ptr<State> state_;
};

}  // namespace ai_desktop

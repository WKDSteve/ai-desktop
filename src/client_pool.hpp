// A pool of reusable clients (connections) per key, handed out as exclusive leases. Generic, so the unit tests can
// use it without httplib; src/http_pool.hpp fills it with httplib clients.

#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace ai_desktop {

// Replaces a thread_local map of clients. Job runs and catalog fetches use short-lived threads, and the destructor of a
// thread_local object that runs when such a thread ends (MinGW's tls_atexit) crashed the server now and then (heap
// corruption, access violation) on Windows. Here no thread owns a client, so a thread that ends has nothing to
// destroy. A lease is exclusive: one thread works with the client at a time, and the client goes back to the pool
// when the lease ends. The pool is bounded: the key set (URLs) is user-controlled, and a long-running server must not
// accumulate connections for endpoints that were removed long ago.
template <class Client>
class ClientPool {
public:
    class Lease {
    public:
        Lease(ClientPool* pool, std::string key, std::unique_ptr<Client> client)
            : pool_(pool), key_(std::move(key)), client_(std::move(client)) {}
        Lease(Lease&&) = default;
        Lease& operator=(Lease&&) = delete;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease() {
            if (client_) {
                pool_->give_back(key_, std::move(client_));
            }
        }
        Client& operator*() const { return *client_; }
        Client* operator->() const { return client_.get(); }

    private:
        ClientPool* pool_;
        std::string key_;
        std::unique_ptr<Client> client_;
    };

    // An idle client of `key`, else one made by `make()` (a std::unique_ptr<Client>).
    template <class Make>
    Lease lease(const std::string& key, Make make) {
        std::unique_ptr<Client> client;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto found = idle_.find(key);
            if (found != idle_.end() && !found->second.empty()) {
                client = std::move(found->second.back());
                found->second.pop_back();
            }
        }
        if (!client) {
            client = make();
        }
        return Lease(this, key, std::move(client));
    }

private:
    static constexpr std::size_t kMaxIdlePerKey = 8;
    static constexpr std::size_t kMaxKeys = 16;

    void give_back(const std::string& key, std::unique_ptr<Client> client) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (idle_.size() >= kMaxKeys && idle_.find(key) == idle_.end()) {
            idle_.clear();  // nothing holds a reference to an idle client
        }
        auto& list = idle_[key];
        if (list.size() < kMaxIdlePerKey) {
            list.push_back(std::move(client));
        }
    }

    std::mutex mutex_;
    std::map<std::string, std::vector<std::unique_ptr<Client>>> idle_;
};

}  // namespace ai_desktop

// One keep-alive HTTP client per worker thread and base URL, shared by the model backend clients.

#pragma once

#include <chrono>
#include <map>
#include <memory>
#include <string>

#include "client_pool.hpp"
#include "httplib.h"

namespace ai_desktop {

// A keep-alive client for one base URL, borrowed from a process-wide pool (src/client_pool.hpp) instead of a
// connection (and, for TLS, a handshake) per /ask and /ask/stream request. It is no thread_local: a thread that ends
// owns no client, which is what crashed the Windows build when short-lived job threads ended.
//
// Keying by base URL is what lets the Ollama host and user-defined OpenAI-compatible endpoints change while the
// server runs: a new URL simply gets a new client. `base_url` is "scheme://host[:port]" with no path.
using ClientLease = ClientPool<httplib::Client>::Lease;

inline ClientLease client_for(const std::string& base_url, int timeout_ms) {
    // Never destroyed: a thread still using a lease while the process exits must not find the pool gone.
    static ClientPool<httplib::Client>* const pool = new ClientPool<httplib::Client>();
    ClientLease lease = pool->lease(base_url, [&] { return std::make_unique<httplib::Client>(base_url); });
    lease->set_keep_alive(true);
    lease->set_connection_timeout(std::chrono::milliseconds(timeout_ms));
    lease->set_read_timeout(std::chrono::milliseconds(timeout_ms));
    return lease;
}

}  // namespace ai_desktop

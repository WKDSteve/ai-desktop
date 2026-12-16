#include <string>
#include <thread>
#include <vector>

#include "client_pool.hpp"
#include "minitest.hpp"

using ai_desktop::ClientPool;

namespace {
auto make_int() {
    return [] { return std::make_unique<int>(0); };
}
}  // namespace

// A client goes back to the pool when its lease ends, and a thread that ends owns nothing: a client used by a
// short-lived thread (a job run, a catalog fetch) is found again by the next thread. (A thread_local map did the
// opposite: its destructor ran when the thread ended, and crashed the Windows build now and then.)
TEST(client_pool_client_outlives_the_thread_that_used_it) {
    ClientPool<int> pool;
    const int* first = nullptr;
    std::thread([&] {
        auto lease = pool.lease("a", make_int());
        first = &*lease;
    }).join();
    CHECK(first != nullptr);
    auto lease = pool.lease("a", make_int());
    CHECK(&*lease == first);
}

TEST(client_pool_lease_is_exclusive_and_keyed) {
    ClientPool<int> pool;
    auto a = pool.lease("a", make_int());
    auto b = pool.lease("a", make_int());
    auto c = pool.lease("b", make_int());
    CHECK(&*a != &*b);
    CHECK(&*a != &*c);
}

TEST(client_pool_many_short_threads) {
    ClientPool<int> pool;
    std::vector<std::thread> threads;
    for (int i = 0; i < 64; ++i) {
        threads.emplace_back([&pool, i] {
            auto lease = pool.lease(std::to_string(i % 4), make_int());
            ++*lease;
        });
    }
    for (auto& t : threads) {
        t.join();
    }
    CHECK(true);
}

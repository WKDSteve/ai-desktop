#include "resolve.hpp"

#include <chrono>
#include <memory>
#include <mutex>
#include <utility>

#include "httplib.h"
#include "net_util.hpp"

namespace ai_desktop::resolve {

namespace {

bool has_address(const std::string& name) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (getaddrinfo(name.c_str(), nullptr, &hints, &found) != 0) {
        return false;
    }
    freeaddrinfo(found);
    return true;
}

struct Names {
    std::mutex mutex;
    std::shared_ptr<NameLookup> lookup = std::make_shared<NameLookup>(has_address);
};

// Never destroyed: a lookup may still hang while the process exits.
Names& names() {
    static Names* const all = new Names;
    return *all;
}

}  // namespace

std::string failure(const std::string& origin, const std::string& label, int limit_ms) {
    const std::string name = connect_name(origin);
    if (name.empty()) {
        return label + ": the address is none like https://host:port";
    }
    if (is_loopback_host(name)) {
        return "";
    }
    std::shared_ptr<NameLookup> lookup;
    {
        std::lock_guard<std::mutex> lock(names().mutex);
        lookup = names().lookup;
    }
    switch (lookup->within(name, std::chrono::milliseconds(limit_ms))) {
        case NameLookup::Result::kFound:
            return "";
        case NameLookup::Result::kNotFound:
            return label + ": no address found for " + name;
        case NameLookup::Result::kPending:
            break;
    }
    return label + ": no answer yet to the question for the address of " + name;
}

void use_lookup(NameLookup::Lookup lookup) {
    auto next = std::make_shared<NameLookup>(lookup ? std::move(lookup) : NameLookup::Lookup(has_address));
    std::lock_guard<std::mutex> lock(names().mutex);
    names().lookup = std::move(next);
}

}  // namespace ai_desktop::resolve

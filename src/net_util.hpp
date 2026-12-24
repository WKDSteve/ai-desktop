// Small URL helpers: the host of a URL and whether it names the machine itself.

#pragma once

#include <regex>
#include <string>

namespace ai_desktop {

// Host part of "scheme://host[:port][/path]" (brackets kept for IPv6). Empty for an address with credentials: in
// `http://127.0.0.1:x@other.example` the host is what follows the `@`, and no address of ours has any.
inline std::string host_of(const std::string& url) {
    size_t start = url.find("://");
    start = (start == std::string::npos) ? 0 : start + 3;
    if (url.substr(start, url.find_first_of("/?#", start) - start).find('@') != std::string::npos) return "";
    if (start < url.size() && url[start] == '[') {
        size_t close = url.find(']', start);
        return url.substr(start, close == std::string::npos ? std::string::npos : close - start + 1);
    }
    size_t end = url.find_first_of(":/", start);
    return url.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

// The host name cpp-httplib (0.15) connects to for the address `origin`, by its own pattern. Empty when the address does
// not match: httplib then takes the whole text, scheme and all, for a host name and sends that to the resolver.
inline std::string connect_name(const std::string& origin) {
    static const std::regex pattern(R"((?:([a-z]+):\/\/)?(?:\[([\d:]+)\]|([^:/?#]+))(?::(\d+))?)");
    std::smatch match;
    if (!std::regex_match(origin, match, pattern)) return "";
    return match[2].matched ? match[2].str() : match[3].str();
}

// True for the machine itself: localhost (any case), an IPv4 literal in 127.0.0.0/8 (four numbers of 0 to 255, so
// `127.evil.example` is no loopback), `::1` with or without brackets. Everything else, an empty or unreadable value,
// `0.0.0.0` and another machine included, is false: when in doubt the host does not count as this machine.
inline bool is_loopback_host(const std::string& host) {
    std::string h;
    for (const char c : host) h.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    if (h == "localhost" || h == "[::1]" || h == "::1") return true;
    int parts = 0;
    int value = 0;
    int digits = 0;
    int first = -1;
    for (std::size_t i = 0; i <= h.size(); ++i) {
        if (i == h.size() || h[i] == '.') {
            if (digits == 0) return false;
            if (parts == 0) first = value;
            ++parts;
            value = 0;
            digits = 0;
            continue;
        }
        if (h[i] < '0' || h[i] > '9') return false;
        value = value * 10 + (h[i] - '0');
        if (++digits > 3 || value > 255) return false;
    }
    return parts == 4 && first == 127;
}

}  // namespace ai_desktop

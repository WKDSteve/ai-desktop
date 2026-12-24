// Whether the host of an address can be found, asked with a limit on the wait (name_lookup.hpp). Every client of a
// machine other than this one asks here before its request.

#pragma once

#include <string>

#include "name_lookup.hpp"

namespace ai_desktop::resolve {

// How long a question to a model waits for the address of its host: two tries of a usual resolver (5 s each).
constexpr int kNameTimeoutMs = 10000;

// Empty when the host of `origin` ("scheme://host[:port]") has an address or is this machine; else the error to report,
// "<label>: ...". It names the host only, never the whole address.
std::string failure(const std::string& origin, const std::string& label, int limit_ms);

// Tests only: another resolver than that of the system; an empty function brings the system's back.
void use_lookup(NameLookup::Lookup lookup);

}  // namespace ai_desktop::resolve

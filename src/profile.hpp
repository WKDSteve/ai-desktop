// The profile of a project: its AGENTS.md (else CLAUDE.md) and USER.md, put before the system text of a request.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "config.hpp"

namespace ai_desktop::profile {

// The most bytes the files of one profile may have together. They go along with every request, and a local model has
// 32768 tokens by default: 32 KiB are about a quarter of that.
constexpr std::size_t kMaxBytes = 32 * 1024;

struct Profile {
    std::vector<std::string> files;  // the names that were read, in their order; never a path
    std::string text;                // what goes before the system text
};

// Reads the profile of `project`, the absolute path of a folder on this machine. Only the names above are read, right
// in that folder, and only when they lie in it: a link that leads out of the project (a cloned repository may hold
// one) is refused. 400 with a message for a person, or ok.
config::Status load(const std::string& project, Profile& out);

// Does a folder on the way to `project` have the name of a private area (or can the settings not say)? Then its
// profile stays on this machine. Both the path as given and the one it leads to are looked at.
bool is_private(const std::string& project);

// The profile, then the caller's own system text.
std::string with_system(const Profile& profile, const std::string& system);

}  // namespace ai_desktop::profile

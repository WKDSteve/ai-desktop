// The time of this computer.

#pragma once

#include <ctime>

namespace ai_desktop {

// `t` in the time zone the system is set to. On Windows the variable TZ does not count: Git Bash and others set names like
// Europe/Vienna, which the C runtime there does not know and takes for a zone without an offset.
std::tm system_local_time(std::time_t t);

}  // namespace ai_desktop

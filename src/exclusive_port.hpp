// The socket options of a server that wants its port for itself.

#pragma once

#include "httplib.h"

namespace ai_desktop {

// The port is this server's alone. cpp-httplib's default lets a second server bind it as well (SO_REUSEADDR on
// Windows, where the SO_EXCLUSIVEADDRUSE set after it then fails; SO_REUSEPORT elsewhere): two servers took turns
// at the requests, and the second wrote over the hub.json of the first. SO_EXCLUSIVEADDRUSE alone on Windows;
// SO_REUSEADDR alone elsewhere, which only allows a restart while old connections wait in TIME_WAIT.
inline void exclusive_port(socket_t sock) {
    int yes = 1;
#ifdef _WIN32
    setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof(yes));
#else
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const void*>(&yes), sizeof(yes));
#endif
}

}  // namespace ai_desktop

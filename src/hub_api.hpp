// The HTTP routes of the hub: those of the person at the dashboard, and those of a participant with its secret.

#pragma once

#include <functional>
#include <string>

#include "httplib.h"

// The routes (docs/HUB.md). GET /hub takes the session of the dashboard or the control secret, everything else only the
// session: no app of the family adds a participant or gives the role away.
//   GET    /hub                            switches, role and participants; no secret, no text of a message
//   GET    /hub/recent                     the last messages with their text; the session only
//   PUT    /hub                            {"enabled"?, "log_text"?}
//   PUT    /hub/remote                     {"open"?, "address"?, "port"?}: the door for other computers
//   GET    /hub/archive                    where the durable copy goes, when it last went well; the session only
//   PUT    /hub/archive                    {"on"?, "folder"?, "name"?, "texts"?}
//   POST   /hub/archive                    do it now
//   PUT    /hub/orchestrator               {"participant": id | null, "if_term": n}
//   POST   /hub/participants               a new one; the answer holds its secret, this once
//   PUT    /hub/participants/<id>          {"name"?, "account"?, "private_ok"?, "remote_ok"?}
//   POST   /hub/participants/<id>/secret   a new secret, the old one stops at once
//   DELETE /hub/participants/<id>          put it away
// With the secret of a participant, never from a web page. These, and no other route of ai-desktop, also answer at the
// door for other computers (hub_door.hpp):
//   GET    /hub/me                         who am I, do I hold the role, in which term
//   POST   /hub/messages                   send
//   GET    /hub/messages                   what waits for me
//   POST   /hub/messages/ack               {"seqs": [n, ...]}
//   POST   /hub/wait                       is there something to wake the session for; `ai-desktop hub-wait` asks
//   POST   /mcp                            the same as tools of an MCP server (src/mcp.hpp)
namespace ai_desktop::hub_api {

struct Hooks {
    int port = 0;
    std::string version;  // of ai-desktop, named to an MCP client
    // An event for the dashboard (the event queue of /events); it names no text of a message.
    std::function<void(const std::string& type, const std::string& agent, const std::string& message)> event;
};

void register_routes(httplib::Server& server, Hooks hooks);
// After the port of ai-desktop is bound: opens the door and keeps the archive when the person wants that.
void start();
// Before the process ends.
void stop();

}  // namespace ai_desktop::hub_api

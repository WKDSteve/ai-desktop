// The hub as an MCP server: the tools a session uses to read and send messages (docs/HUB.md, "Connect a session").

#pragma once

#include <string>

#include "hub.hpp"
#include "nlohmann/json.hpp"

// Streamable HTTP with one JSON answer per request, no stream and no session of the protocol. Two kinds of clients are
// served, by what a request brings along:
// - modern (2026-07-28): every request names its version and capabilities in `_meta`, and mirrors its method in headers;
// - legacy (2025-06-18, 2025-11-25): it starts with `initialize`. Nothing is kept from that, the secret comes every time.
namespace ai_desktop::mcp {

struct Request {
    std::string authorization;
    std::string protocol_version;  // MCP-Protocol-Version, "" = not sent
    std::string method;            // Mcp-Method
    std::string name;              // Mcp-Name
    std::string body;
};

struct Reply {
    int http = 200;
    nlohmann::json body;   // null = no body
    bool changed = false;  // a message was sent or acknowledged
};

// `version` is the one of ai-desktop.
Reply handle(hub::Hub& hub, const Request& request, const std::string& version);

}  // namespace ai_desktop::mcp

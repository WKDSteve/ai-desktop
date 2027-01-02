// `ai-desktop hub-local`: a local model as a participant of the hub (docs/HUB.md, "A local model").
//
// A model cannot speak MCP, so this command takes its part: it reads the box of its participant, asks a model of
// Ollama on this computer and sends the answer back to the role. The model gets no tools and no files: whatever the
// text of a message says, the only thing that can come of it is a reply.

#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "nlohmann/json.hpp"

namespace httplib {
class Client;
}

namespace ai_desktop::hub_local {

// The longest text the hub takes (hub.hpp, kMaxTextBytes; test_hub_local.cpp holds them together).
inline constexpr std::size_t kMaxReplyBytes = 32 * 1024;

struct Options {
    std::string model;  // "" = the default model of ai-desktop
    bool once = false;  // answer what waits, then end
    int per_hour = 20;  // how many answers in an hour, so two sessions that keep asking each other come to an end
};

// The text of a model made fit for the hub: no control characters but a line break and a tab, cut at a whole character
// to `limit` bytes.
std::string clean_reply(const std::string& text, std::size_t limit = kMaxReplyBytes);

// The message to send back for `message` of the box, or nothing when it asks for none: only a task and a question are
// answered, a report, an answer, a note or a block never, so no two models answer each other's answers. It goes to the
// role, refers to the message and is as private as it was.
std::optional<nlohmann::json> reply_for(const nlohmann::json& message, const std::string& text);

// What the model is told before the text of a message.
std::string system_prompt(const std::string& from);

// A client of a hub the secret may go to, or nothing while none answers.
using Connect = std::function<std::unique_ptr<httplib::Client>()>;

// Runs the command with the secret of its participant. Returns an exit code of cli.hpp; without `once` it ends only
// when the hub refuses it or whoever started it is gone.
int run(const Options& options, const std::string& secret, const Connect& connect);

}  // namespace ai_desktop::hub_local

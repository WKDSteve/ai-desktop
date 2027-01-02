// `ai-desktop hub-local` and `hub-cloud`: a model as a participant of the hub (docs/HUB.md, "A model as a
// participant").
//
// A model cannot speak MCP, so the command takes its part: it reads the box of its participant, asks the model and
// sends the answer back to the role. The model gets no tools and no files: whatever the text of a message says, the
// only thing that can come of it is a reply. `hub-local` asks a model of Ollama on this computer. `hub-cloud` asks
// through POST /ask of ai-desktop, with its keys, its model rule and its usage log, and answers public messages only.

#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "model_client.hpp"
#include "nlohmann/json.hpp"

namespace httplib {
class Client;
}

namespace ai_desktop::hub_local {

// The longest text the hub takes (hub.hpp, kMaxTextBytes; test_hub_local.cpp holds them together).
inline constexpr std::size_t kMaxReplyBytes = 32 * 1024;

// What hub-cloud asks when no model is named: the cheapest of Anthropic, for light work in bulk.
inline constexpr const char* kCloudModel = "claude-haiku-5-5";

struct Options {
    std::string model;  // "" = the default model of ai-desktop, or kCloudModel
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

// Asks a model that may be anywhere: for hub-cloud.
using Ask = std::function<AskResult(const std::string& prompt, const std::string& system, const std::string& model)>;

// A client of a hub the secret may go to, or nothing while none answers.
using Connect = std::function<std::unique_ptr<httplib::Client>()>;

// Runs the command with the secret of its participant. Returns an exit code of cli.hpp; without `once` it ends only
// when the hub refuses it or whoever started it is gone.
// With `cloud` the command is hub-cloud; without it hub-local, and no text leaves this computer.
int run(const Options& options, const std::string& secret, const Connect& connect, const Ask& cloud = {});

}  // namespace ai_desktop::hub_local

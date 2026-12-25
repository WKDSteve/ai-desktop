// The HTTP routes of the scheduled runs, and the threads that look at the clock and ask the model.

#pragma once

#include <functional>
#include <string>

#include "httplib.h"
#include "schedule.hpp"

// The routes (docs/SCHEDULE.md). Reading takes the session of the dashboard or the control secret, changing only the
// session: no app of the family turns a scheduled run on.
//   GET    /schedule              the switch and the entries, without the texts of their answers
//   PUT    /schedule              {"enabled": bool}: the switch of the whole
//   POST   /schedule              a new entry
//   GET    /schedule/<id>         one entry with the texts of its last runs
//   PUT    /schedule/<id>         change it (the fields given)
//   DELETE /schedule/<id>         put it away (a run under way ends)
//   POST   /schedule/<id>/run     run it once, now
//   POST   /schedule/<id>/cancel  end its run
namespace ai_desktop::schedule_api {

struct Hooks {
    int port = 0;
    // One answer of exactly this route, not streamed; `stop` ends the request. Also writes the usage log.
    std::function<schedule::Answer(const models::Route& route, const std::string& model, const std::string& prompt,
                                   const std::string& system, const Stop& stop)>
        ask;
    // An event for the dashboard (the event queue of /events).
    std::function<void(const std::string& type, const std::string& agent, const std::string& message)> event;
};

void register_routes(httplib::Server& server, Hooks hooks);

// Starts to look at the clock; call it once the port is bound: a second start that finds the port taken must run nothing.
void start();

// At the end of ai-desktop: ends the run under way and starts none any more.
void shutdown();

}  // namespace ai_desktop::schedule_api

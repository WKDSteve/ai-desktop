// The pool machines of testing.nvim for the dashboard's "Machines" tile (docs/JOBS.md is not involved: nothing here
// starts a job). Read-only: ai-desktop asks `testing machines --json` (document `testing-machines/1`, testing.nvim owns
// it) and passes on only what the tile shows.

#pragma once

#include <string>

#include "agent.hpp"
#include "nlohmann/json.hpp"

namespace ai_desktop::machines {

// Parses the document and returns the tile's own form: {"machines": [{id, label, state, checked, current?: {what,
// repo}, stats?: {runs_7d, busy_s_7d, green_7d}}]}. Only words of a fixed alphabet reach the page (`state` is one of
// online, asleep, offline, unknown; text is ASCII `[A-Za-z0-9._ :/+-]`, at most 64 bytes, the rest is dropped), numbers
// are whole and bounded, at most 32 machines, and no other field is passed on: whatever the document carried beyond
// these (an address, a user, a MAC) never leaves this function. False (and `error`) for another schema or form.
bool parse(const std::string& text, nlohmann::json& out, std::string* error);

// Asks `testing machines --json` (8 s at most, never a wake: reading the list wakes nothing). False (and `error`) when
// there is no testing command (`none` set), it fails or its answer is no document.
bool ask(const agent::TasksCommand& testing, nlohmann::json& out, bool* none, std::string* error);

}  // namespace ai_desktop::machines

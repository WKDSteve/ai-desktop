// The path-xp job: proposes the XP of the points of a learning path and the rewards of its levels, with its prompt,
// limits and the check of the answer.

#pragma once

#include <string>

#include <nlohmann/json.hpp>

#include "config.hpp"
#include "draft.hpp"
#include "jobs.hpp"

// A job of the kind `path-xp` (docs/JOBS.md "XP and rewards of a learning path"): the caller sends what the model may
// know of the path as `markdown` (its goal, its points with their numbers, its levels) and the numbers of the points and
// the levels it wants something for as `choices`. It runs as a draft does: one answer, no tools, one JSON object between
// the markers, checked here and kept as the `draft` of the job (or `draft_error`). The caller shows the values, the person
// changes and takes them: ai-desktop writes nothing.
namespace ai_desktop::path_xp {

constexpr const char* kKind = "path-xp";
constexpr const char* kBegin = "<!-- xp:begin -->";
constexpr const char* kEnd = "<!-- xp:end -->";
// The schema of the checked answer (the `draft` of a job).
constexpr const char* kSchema = "tasks-path-xp/1";

// Limits of `choices`: the points of a path, and its levels (20, and the line of the whole path).
constexpr std::size_t kMaxPoints = 1000;
constexpr std::size_t kMaxLevels = 21;
// The most XP proposed for one point (tasks.nvim takes more; a proposal that high is a mistake).
constexpr int kMaxXp = 1000;
// The most characters of a reason and of a reward (the latter is what tasks.nvim writes).
constexpr std::size_t kMaxTextChars = 200;

// Checks the `choices` of a request: `points` (a list of the numbers of the points, each a string of 1 to 6 digits) and
// `levels` (a list of the levels, `1` to `20` or `done`), either may be absent or empty but not both, nothing else. 400
// with a message, or ok.
config::Status parse_choices(const nlohmann::json& value, nlohmann::json& out);

// The prompt: what to judge, the answer's form, the text of the path as data. Rewards are asked for only with levels.
std::string prompt(const jobs::Request& request);

// The system text of the one answer.
std::string system();

// The object of the model checked: `{ schema, points: [{ point, xp, why? }], rewards: [{ level, reward }], dropped }`.
// An entry about a point or level that is not among the choices, one given twice, XP that are no whole number from 1 to
// kMaxXp and a reward that is no line of a level are left out and named in `dropped` by their place; a reason that is no
// line goes, its XP stay. An answer without one value is invalid (`error`).
draft::Result check(const nlohmann::json& raw, const nlohmann::json& choices);

// The last block between the markers in the output of a run, parsed and checked.
draft::Result extract(const std::string& output, const nlohmann::json& choices);

}  // namespace ai_desktop::path_xp

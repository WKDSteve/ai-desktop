// The path-questions job: proposes questions for the self check of a learning path, with its prompt, limits and the
// check of the answer.

#pragma once

#include <string>

#include <nlohmann/json.hpp>

#include "config.hpp"
#include "draft.hpp"
#include "jobs.hpp"

// A job of the kind `path-questions` (docs/JOBS.md "Questions of a learning path"): the caller sends what the model may
// know of the path as `markdown` (its goal, its points with their numbers, the questions it has) and the numbers of the
// points and how many questions it wants as `choices`. It runs as a draft does: one answer, no tools, one JSON object
// between the markers, checked here and kept as the `draft` of the job (or `draft_error`). The caller shows the
// questions, the person takes them one by one: ai-desktop writes nothing.
namespace ai_desktop::questions {

constexpr const char* kKind = "path-questions";
constexpr const char* kBegin = "<!-- questions:begin -->";
constexpr const char* kEnd = "<!-- questions:end -->";
// The schema of the checked answer (the `draft` of a job).
constexpr const char* kSchema = "tasks-path-questions/1";

// Limits of `choices`: the points of a path, and how many questions one job proposes.
constexpr std::size_t kMaxPoints = 1000;
constexpr int kMaxCount = 20;
// The most characters of a question (what tasks.nvim writes).
constexpr std::size_t kMaxQuestionChars = 300;

// Checks the `choices` of a request: `points` (a non-empty list of the numbers of the points, each a string of 1 to 6
// digits) and `count` (1 to 20), nothing else. 400 with a message, or ok.
config::Status parse_choices(const nlohmann::json& value, nlohmann::json& out);

// The prompt: what to do, how many, the answer's form, the text of the path as data.
std::string prompt(const jobs::Request& request);

// The system text of the one answer.
std::string system();

// The object of the model checked: `{ schema, questions: [{ question, point? }], dropped }`. An entry that is no
// question (not a line of text, too long, a control character, one given twice, more than were asked for) is left out
// and named in `dropped` by its place; a point that is not among the choices is left out, the question stays. An answer
// without one question is invalid (`error`).
draft::Result check(const nlohmann::json& raw, const nlohmann::json& choices);

// The last block between the markers in the output of a run, parsed and checked.
draft::Result extract(const std::string& output, const nlohmann::json& choices);

}  // namespace ai_desktop::questions

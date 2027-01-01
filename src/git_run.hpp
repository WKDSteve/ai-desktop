// git as ai-desktop runs it: never asking for anything, with a time limit.

#pragma once

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace ai_desktop::git_run {

struct Git {
    int code = -3;
    std::string out;
    std::string error;
    bool ok() const { return code == 0; }
};

// git on PATH, or empty.
std::filesystem::path git_program();

// git in `dir` (`-C`), never asking for anything (no terminal prompt, no credential window, no
// askpass program), and without a GIT_DIR
// or GIT_WORK_TREE ai-desktop itself might have been started with.
Git git(const std::filesystem::path& program, const std::filesystem::path& dir, std::vector<std::string> args,
        std::chrono::seconds timeout);

std::string trimmed(const std::string& text);
// The first line of what git said, short and without control characters.
std::string first_line(const std::string& text);
// The same of the first line that is neither a warning nor a hint: why git failed. "" when there is none.
std::string reason(const std::string& text);

}  // namespace ai_desktop::git_run

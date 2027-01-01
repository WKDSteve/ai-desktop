// git as ai-desktop runs it: never asking for anything, with a time limit.

#include "git_run.hpp"

#include <sstream>

#include "jobs.hpp"
#include "process.hpp"

namespace ai_desktop::git_run {

namespace fs = std::filesystem;

constexpr std::size_t kMaxGitOut = 256 * 1024;

fs::path git_program() {
#ifdef _WIN32
    return process::find_on_path({"git.exe"});
#else
    return process::find_on_path({"git"});
#endif
}

std::string trimmed(const std::string& text) {
    const std::size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return "";
    }
    return text.substr(begin, text.find_last_not_of(" \t\r\n") - begin + 1);
}

std::string first_line(const std::string& text) {
    const std::string all = trimmed(text);
    const std::string line = all.substr(0, all.find_first_of("\r\n"));
    return jobs::sanitize(line.substr(0, 200));
}

std::string reason(const std::string& text) {
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        line = trimmed(line);
        if (!line.empty() && line.rfind("warning:", 0) != 0 && line.rfind("hint:", 0) != 0) return first_line(line);
    }
    return "";
}

Git git(const fs::path& program, const fs::path& dir, std::vector<std::string> args, std::chrono::seconds timeout) {
    Git result;
    if (program.empty()) {
        result.error = "git is not on PATH";
        return result;
    }
    process::Spec spec;
    spec.program = program;
    // An empty core.askPass is a program that is not there, and git then does not look at SSH_ASKPASS either.
    spec.args = {"-C", dir.u8string(), "-c", "core.askPass="};
    spec.args.insert(spec.args.end(), args.begin(), args.end());
    spec.env = {{"GIT_TERMINAL_PROMPT", "0"}, {"GCM_INTERACTIVE", "never"},      {"GIT_ASKPASS", ""},
                {"SSH_ASKPASS", ""},         {"SSH_ASKPASS_REQUIRE", "never"}, {"GIT_DIR", ""},
                {"GIT_WORK_TREE", ""},       {"GIT_INDEX_FILE", ""}};
    result.code = process::run_capture(spec, timeout, kMaxGitOut, result.out, &result.error);
    return result;
}

}  // namespace ai_desktop::git_run

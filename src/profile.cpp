// The profile of a project: its AGENTS.md (else CLAUDE.md) and USER.md, put before the system text of a request.

#include "profile.hpp"

#include <algorithm>
#include <filesystem>
#include <system_error>

#include "nlohmann/json.hpp"

#include "jobs.hpp"
#include "replace_file.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ai_desktop::profile {

namespace fs = std::filesystem;

namespace {

bool is_slash(char c) {
    return c == '/' || c == '\\';
}

// Where `path` really is, every link on the way followed. Windows is asked itself: fs::canonical of the MinGW library
// gives the path of a symbolic link or a junction back as it is, so a link out of the project went unnoticed.
fs::path real_path(const fs::path& path, std::error_code& ec) {
    ec.clear();
#ifdef _WIN32
    const HANDLE handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        const bool missing = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        ec = std::make_error_code(missing ? std::errc::no_such_file_or_directory : std::errc::permission_denied);
        return {};
    }
    std::wstring text(32768, L'\0');
    const DWORD length = GetFinalPathNameByHandleW(handle, text.data(), static_cast<DWORD>(text.size()), 0);
    CloseHandle(handle);
    if (length == 0 || length >= text.size()) {
        ec = std::make_error_code(std::errc::io_error);
        return {};
    }
    text.resize(length);
    const std::wstring unc = L"\\\\?\\UNC\\";
    const std::wstring verbatim = L"\\\\?\\";
    if (text.rfind(unc, 0) == 0) {
        text = L"\\\\" + text.substr(unc.size());
    } else if (text.rfind(verbatim, 0) == 0) {
        text.erase(0, verbatim.size());
    }
    return text;
#else
    return fs::canonical(path, ec);
#endif
}

// `file` lies in `folder` (both real paths).
bool inside(const fs::path& file, const fs::path& folder) {
    const fs::path way = file.lexically_relative(folder);
    return !way.empty() && *way.begin() != "..";
}

bool is_utf8(const std::string& text) {
    try {
        (void)nlohmann::json(text).dump();  // throws on any other encoding, as the request to the model would
        return true;
    } catch (const nlohmann::json::exception&) {
        return false;
    }
}

std::string cannot_read(const std::string& name) {
    return "the profile of the project: " + name + " cannot be read";
}

// Reads one file of the profile into `text`; it stays empty when there is none.
config::Status read_one(const fs::path& folder, const std::string& name, std::string& text) {
    text.clear();
    std::error_code ec;
    const fs::path file = real_path(folder / name, ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory) {
            return {};
        }
        return {400, cannot_read(name)};
    }
    if (!inside(file, folder)) {
        return {400, "the profile of the project: " + name + " is a link that leads out of the project"};
    }
    if (!fs::is_regular_file(file, ec)) {
        return ec ? config::Status{400, cannot_read(name)} : config::Status{};
    }
    // Looked at before reading, so a huge file is not taken into memory first.
    const auto size = fs::file_size(file, ec);
    if (ec) {
        return {400, cannot_read(name)};
    }
    if (size > kMaxBytes) {
        return {400, "the profile of the project is too large: " + name + " has " + std::to_string(size) +
                         " bytes, at most " + std::to_string(kMaxBytes) + " are allowed for all its files together"};
    }
    if (files::read(file, text) != files::Read::ok) {
        return {400, cannot_read(name)};
    }
    if (text.rfind("\xEF\xBB\xBF", 0) == 0) {
        text.erase(0, 3);
    }
    if (!is_utf8(text)) {
        return {400, "the profile of the project: " + name + " is not UTF-8 text"};
    }
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
        text.clear();
    }
    return {};
}

}  // namespace

config::Status load(const std::string& project, Profile& out) {
    out = Profile{};
    if (std::any_of(project.begin(), project.end(), [](unsigned char c) { return c < 0x20; })) {
        return {400, "'project' has a control character"};
    }
    // Two slashes name another machine on Windows: only looking there would send it the login of the person.
    if (project.size() >= 2 && is_slash(project[0]) && is_slash(project[1])) {
        return {400, "'project' must be a folder on this machine, not a network path"};
    }
    const fs::path given = fs::u8path(project);
    if (!given.is_absolute()) {
        return {400, "'project' must be the absolute path of a folder"};
    }
    std::error_code ec;
    const fs::path folder = real_path(given, ec);
    if (ec || !fs::is_directory(folder, ec)) {
        return {400, "'project' is not a folder"};
    }

    std::string agents;
    std::string claude;
    std::string user;
    config::Status st;
    if (!(st = read_one(folder, "AGENTS.md", agents)).ok()) return st;
    if (agents.empty() && !(st = read_one(folder, "CLAUDE.md", claude)).ok()) return st;
    if (!(st = read_one(folder, "USER.md", user)).ok()) return st;

    std::size_t bytes = 0;
    const auto add = [&](const std::string& name, const std::string& text) {
        if (text.empty()) {
            return;
        }
        bytes += text.size();
        out.files.push_back(name);
        out.text += (out.text.empty() ? "" : "\n\n") + ("Project profile, from " + name + ":\n\n") + text;
    };
    add("AGENTS.md", agents);
    add("CLAUDE.md", claude);
    add("USER.md", user);
    if (out.files.empty()) {
        return {400, "the project has no profile: no text in AGENTS.md, CLAUDE.md or USER.md"};
    }
    if (bytes > kMaxBytes) {
        out = Profile{};
        return {400, "the profile of the project is too large: its files have " + std::to_string(bytes) +
                         " bytes together, at most " + std::to_string(kMaxBytes) + " are allowed"};
    }
    return {};
}

bool is_private(const std::string& project) {
    const fs::path given = fs::u8path(project);
    std::error_code ec;
    const fs::path real = real_path(given, ec);
    for (const auto& path : {given, real}) {
        for (const auto& part : path) {
            if (jobs::is_private(part.u8string(), false)) {
                return true;
            }
        }
    }
    return false;
}

std::string with_system(const Profile& profile, const std::string& system) {
    if (profile.text.empty() || system.empty()) {
        return profile.text + system;
    }
    return profile.text + "\n\n" + system;
}

}  // namespace ai_desktop::profile

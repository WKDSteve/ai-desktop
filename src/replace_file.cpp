// The one way ai-desktop replaces a file that matters: a new file beside it, then a rename, never a delete first.

#include "replace_file.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <exception>
#include <fstream>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace ai_desktop::files {

namespace {

// The waits between the tries of a move: 310 ms together.
constexpr std::chrono::milliseconds kWaits[] = {
    std::chrono::milliseconds(10), std::chrono::milliseconds(20), std::chrono::milliseconds(40),
    std::chrono::milliseconds(80), std::chrono::milliseconds(160),
};
constexpr auto kLeftOverAge = std::chrono::hours(1);

unsigned long process_id() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(::getpid());
#endif
}

// Different for every call of every process, so two writers never share the file.
fs::path beside(const fs::path& path, const std::string& suffix) {
    static std::atomic<unsigned long> next{0};
    fs::path name = path;
    name += "." + std::to_string(process_id()) + "." + std::to_string(next++) + suffix;
    return name;
}

// "<name>.<digits>.<digits><suffix>": a name beside() makes, and nothing else.
bool is_beside(const std::string& file, const std::string& name, const std::string& suffix) {
    if (file.size() <= name.size() + suffix.size() || file.compare(0, name.size(), name) != 0 ||
        file.compare(file.size() - suffix.size(), suffix.size(), suffix) != 0) {
        return false;
    }
    const std::string middle = file.substr(name.size(), file.size() - name.size() - suffix.size());
    const std::size_t dot = middle.find('.', 1);
    const auto digits = [](const std::string& text) {
        return !text.empty() &&
               std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    };
    return middle[0] == '.' && dot != std::string::npos && digits(middle.substr(1, dot - 1)) &&
           digits(middle.substr(dot + 1));
}

// Files beside `path` that a crash, or a program that held one, left behind. They can hold a key, so they do not stay.
void sweep(const fs::path& path, const std::string& suffix) {
    std::error_code ec;
    const std::string name = path.filename().u8string();
    const auto now = fs::file_time_type::clock::now();
    for (fs::directory_iterator it(path.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        std::string file;
        try {
            file = it->path().filename().u8string();
        } catch (const std::exception&) {
            continue;  // a name that is no Unicode: not one of ours
        }
        if (!is_beside(file, name, suffix)) {
            continue;
        }
        std::error_code ignored;
        const auto written = fs::last_write_time(it->path(), ignored);
        if (!ignored && now - written >= kLeftOverAge) {
            fs::remove(it->path(), ignored);
        }
    }
}

std::string write_new(const fs::path& file, const std::string& bytes, Rights rights) {
    {
        std::ofstream create(file, std::ios::binary | std::ios::trunc);
        if (!create) {
            return "cannot write " + file.u8string();
        }
    }
#ifndef _WIN32
    if (rights != Rights::standard) {
        // Before the first byte: there is no moment where a key sits in a file others can read.
        const fs::perms perms = rights == Rights::owner_only
                                    ? fs::perms::owner_read | fs::perms::owner_write
                                    : fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                          fs::perms::others_read | fs::perms::others_exec;
        std::error_code ec;
        fs::permissions(file, perms, fs::perm_options::replace, ec);
        // A file system without rights (a FAT stick) may still hold a starter, but no key.
        if (ec && rights == Rights::owner_only) {
            return "cannot set the rights of " + file.u8string() + ": " + ec.message();
        }
    }
#else
    (void)rights;
#endif
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    return out ? "" : "failed while writing " + file.u8string();
}

}  // namespace

std::error_code move_over(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
    // Not fs::rename: whether that replaces a file that exists depends on the standard library.
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return {};
    }
    return {static_cast<int>(GetLastError()), std::system_category()};
#else
    std::error_code ec;
    fs::rename(from, to, ec);
    return ec;
#endif
}

std::string replace(const fs::path& path, const std::string& bytes, const ReplaceOptions& options) {
    sweep(path, options.suffix);
    const fs::path file = beside(path, options.suffix);
    std::error_code ignored;
    if (std::string error = write_new(file, bytes, options.rights); !error.empty()) {
        fs::remove(file, ignored);
        return error;
    }
    const auto move = [&] { return options.move ? options.move(file, path) : move_over(file, path); };
    std::error_code ec = move();
    for (const auto wait : kWaits) {
        if (!ec) {
            break;
        }
        std::this_thread::sleep_for(wait);
        ec = move();
    }
    if (ec) {
        fs::remove(file, ignored);
        return "cannot replace " + path.u8string() + ", it is left as it was: " + ec.message() + " (" +
               std::to_string(ec.value()) + ")";
    }
    return "";
}

}  // namespace ai_desktop::files

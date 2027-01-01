// Reads and replaces a file that matters (settings, keys): what cannot be read or replaced is left as it was.

#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <system_error>

namespace ai_desktop::files {

enum class Rights {
    standard,    // what the umask (POSIX) or the folder (Windows) gives
    owner_only,  // POSIX 0600, set before the first byte goes in; Windows: what the folder gives
    program,     // POSIX 0755; Windows: what the folder gives
};

struct ReplaceOptions {
    Rights rights = Rights::standard;
    // The end of the name of the file beside: "<name>.<pid>.<n><suffix>".
    std::string suffix = ".tmp";
    // Moves the new file over the old one; move_over() when empty. A test stands in for a locked file here.
    std::function<std::error_code(const std::filesystem::path& from, const std::filesystem::path& to)> move;
};

// Renames `from` over `to`, which may exist. Both are left as they were when it fails.
std::error_code move_over(const std::filesystem::path& from, const std::filesystem::path& to);

// Puts `bytes` at `path` (its folder exists): written to a new file beside it, then moved over it. The old file is
// never removed: it stays, byte for byte, until the new one has its place. A move that is refused (a virus scanner
// that looks at one of the two files) is tried again for about 0.3 s. Returns "" or, for a person, why it failed;
// the file beside is then gone, or, while another program holds it, goes with a write an hour or more later.
std::string replace(const std::filesystem::path& path, const std::string& bytes, const ReplaceOptions& options = {});

// Adds `bytes` at the end of `path`, which is made when it is missing. A file another program keeps closed to others is
// tried again for about 0.3 s. Returns "" or why it failed.
std::string append(const std::filesystem::path& path, const std::string& bytes);

enum class Read {
    ok,
    missing,     // there is no such file
    unreadable,  // it is there (or may be) and cannot be read: never a reason to write over it
};

// The bytes of `path` in `text` (empty unless ok). With `patient`, a file another program keeps closed to others is
// tried again for about 0.3 s.
Read read(const std::filesystem::path& path, std::string& text, bool patient = true);

// Moves `path` to a free name beside it, "<name>.corrupt-<time>" (never over an earlier one), and gives that name in
// `aside`. Returns "" or why it failed; the file is then still in its place.
std::string set_aside(const std::filesystem::path& path, std::filesystem::path& aside);

// Is there a file beside `path` that set_aside() once moved away? `name` gets the newest one's file name; it stays
// empty when the folder is there and cannot be listed, which counts as yes.
bool was_set_aside(const std::filesystem::path& path, std::string& name);

}  // namespace ai_desktop::files

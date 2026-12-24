// Writes a whole file beside its place and moves it there, so a failure leaves the old file as it was.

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

}  // namespace ai_desktop::files

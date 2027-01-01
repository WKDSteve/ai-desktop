// The process that started this one, on Windows: known by its number only, which another one may have by now.

#include "parent.hpp"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

namespace ai_desktop::process {

namespace {

// When the process was created, in ticks of 100 ns; 0 = unknown.
unsigned long long created(HANDLE process) {
    FILETIME start{};
    FILETIME end{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetProcessTimes(process, &start, &end, &kernel, &user)) return 0;
    return (static_cast<unsigned long long>(start.dwHighDateTime) << 32) | start.dwLowDateTime;
}

}  // namespace

Parent::Parent() {
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(all, &entry); more; more = Process32NextW(all, &entry)) {
        if (entry.th32ProcessID != GetCurrentProcessId()) continue;
        look(entry.th32ParentProcessID);
        break;
    }
    CloseHandle(all);
}

void Parent::look(unsigned long pid) {
    handle_ = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!handle_ && GetLastError() == ERROR_ACCESS_DENIED) handle_ = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!handle_) {
        // There is no such process: it ended before this one could look. Any other error says nothing about it.
        gone_ = GetLastError() == ERROR_INVALID_PARAMETER;
        return;
    }
    // Younger than this one: the parent has ended, and a stranger got its number.
    gone_ = created(handle_) > created(GetCurrentProcess());
}

Parent::~Parent() {
    if (handle_) CloseHandle(handle_);
}

bool Parent::gone() const { return gone_ || (handle_ && WaitForSingleObject(handle_, 0) == WAIT_OBJECT_0); }

}  // namespace ai_desktop::process

#endif

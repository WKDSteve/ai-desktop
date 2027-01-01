// The process that started this one: on Windows its number may belong to another one by now.

#include "minitest.hpp"
#include "parent.hpp"

using ai_desktop::process::Parent;

TEST(parent_that_lives_is_not_gone) {
    const Parent parent;
    CHECK(!parent.gone());
}

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// A process started later than this one cannot have started it: it only has the number.
TEST(parent_whose_number_a_younger_process_has_is_gone) {
    wchar_t command[] = L"cmd.exe /d /c pause";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    // Suspended: it lives until it is ended below.
    const BOOL started = CreateProcessW(nullptr, command, nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CHECK(started != 0);
    if (!started) return;
    CHECK(WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT);
    {
        const Parent stranger(pi.dwProcessId);
        CHECK(stranger.gone());
    }
    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}
#endif

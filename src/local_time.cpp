// The time of this computer, on Windows asked of the system and not of the C runtime.

#include "local_time.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ai_desktop {

std::tm system_local_time(std::time_t t) {
    std::tm out{};
#ifdef _WIN32
    ULARGE_INTEGER ticks;  // of 100 ns, since 1601
    ticks.QuadPart = (static_cast<ULONGLONG>(t) + 11644473600ULL) * 10000000ULL;
    FILETIME file{ticks.LowPart, ticks.HighPart};
    SYSTEMTIME utc{};
    SYSTEMTIME local{};
    if (!FileTimeToSystemTime(&file, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) {
        localtime_s(&out, &t);
        return out;
    }
    out.tm_year = local.wYear - 1900;
    out.tm_mon = local.wMonth - 1;
    out.tm_mday = local.wDay;
    out.tm_hour = local.wHour;
    out.tm_min = local.wMinute;
    out.tm_sec = local.wSecond;
    out.tm_wday = local.wDayOfWeek;
    out.tm_isdst = -1;
#else
    localtime_r(&t, &out);
#endif
    return out;
}

}  // namespace ai_desktop

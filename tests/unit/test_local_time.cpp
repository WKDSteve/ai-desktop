// The time of this computer does not depend on a TZ that Windows does not know.

#include <cstdlib>
#include <ctime>
#include <string>

#include "local_time.hpp"
#include "minitest.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

TEST(local_time_on_windows_is_that_of_the_system_whatever_TZ_says) {
    const char* before = std::getenv("TZ");
    const std::string old = before ? before : "";
    // Two zones far apart: at least one of them is not that of this computer.
    for (const char* zone : {"AAA11", "BBB-7"}) {
        minitest::set_env("TZ", zone);
        _tzset();
        SYSTEMTIME first{};
        SYSTEMTIME second{};
        std::tm got{};
        do {  // both in the same minute
            GetLocalTime(&first);
            got = ai_desktop::system_local_time(std::time(nullptr));
            GetLocalTime(&second);
        } while (first.wMinute != second.wMinute);
        CHECK_EQ(got.tm_hour * 60 + got.tm_min, first.wHour * 60 + first.wMinute);
        CHECK_EQ(got.tm_wday, static_cast<int>(first.wDayOfWeek));
        CHECK_EQ(got.tm_mday, static_cast<int>(first.wDay));
        CHECK_EQ(got.tm_mon + 1, static_cast<int>(first.wMonth));
        CHECK_EQ(got.tm_year + 1900, static_cast<int>(first.wYear));
    }
    minitest::set_env("TZ", old);
    _tzset();
}
#endif

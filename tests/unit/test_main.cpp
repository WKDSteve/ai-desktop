#include <iostream>

#ifdef _WIN32
#include <windows.h>
#endif

#include "minitest.hpp"

#ifdef _WIN32
namespace {

bool below_normal() {
    const DWORD now = GetPriorityClass(GetCurrentProcess());
    return now == BELOW_NORMAL_PRIORITY_CLASS || now == IDLE_PRIORITY_CLASS;
}

}  // namespace

// `testing ci commit` runs lowered, and the children of the tests inherit that: they then get no CPU while processes of
// normal priority fill every core, and any time limit of a test can pass (tests/helpers/priority.mjs says more).
TEST(the_tests_do_not_run_below_normal_priority) { CHECK(!below_normal()); }
#endif

int main() {
#ifdef _WIN32
    if (below_normal()) SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
#endif
    // The rule about models the person set on this machine must not decide what a test may start.
    minitest::set_env("AI_MODEL_RULE_FILE",
                      (std::filesystem::temp_directory_path() / "ai-desktop-unit-no-such-rule.json").u8string());
    int ran = 0;
    for (const auto& test : minitest::cases()) {
        const int before = minitest::failures();
        std::cout << "[ RUN  ] " << test.name << "\n";
        test.body();
        ++ran;
        std::cout << (minitest::failures() == before ? "[  OK  ] " : "[ FAIL ] ") << test.name << "\n";
    }
    std::cout << "\n" << ran << " tests, " << minitest::failures() << " failed checks\n";
    return minitest::failures() == 0 ? 0 : 1;
}

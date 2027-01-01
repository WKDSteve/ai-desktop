// The process that started this one.

#pragma once

#ifndef _WIN32
#include <unistd.h>
#endif

namespace ai_desktop::process {

// Whether the process that started this one has ended (it was killed, and could not end its hooks).
class Parent {
public:
    Parent(const Parent&) = delete;
    Parent& operator=(const Parent&) = delete;
#ifdef _WIN32
    Parent();
    // The same when `pid` is the number this process was given for its parent. Exposed for the unit tests.
    explicit Parent(unsigned long pid) { look(pid); }
    ~Parent();
    bool gone() const;

private:
    void look(unsigned long pid);

    void* handle_ = nullptr;
    bool gone_ = false;
#else
    Parent() = default;
    bool gone() const { return getppid() != pid_; }

private:
    const pid_t pid_ = getppid();
#endif
};

}  // namespace ai_desktop::process

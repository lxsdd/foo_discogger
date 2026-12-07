#pragma once
#include <algorithm>
#include <chrono>
#include <thread>
#include <mutex>

// Pure, SDK-independent bounded sleep. The caller's abort callback is
// checked before waiting, between slices and after the final slice.
namespace discogger_net {
template <typename Abort>
void interruptible_wait(unsigned milliseconds, Abort& abort) {
    using clock = std::chrono::steady_clock;
    abort.check();
    const auto deadline = clock::now() + std::chrono::milliseconds(milliseconds);
    for (;;) {
        abort.check();
        const auto now = clock::now();
        if (now >= deadline) break;
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        const auto slice = (std::min)(remaining, std::chrono::milliseconds(50));
        std::this_thread::sleep_for(slice.count() > 0 ? slice : std::chrono::milliseconds(1));
    }
    abort.check();
}
// Wait for a short state transaction without making cancellation depend on
// another request's progress. An abort after acquisition releases by RAII.
template <typename Abort>
std::unique_lock<std::mutex> interruptible_lock(std::mutex& mutex, Abort& abort) {
    std::unique_lock<std::mutex> lock(mutex, std::defer_lock);
    abort.check();
    while (!lock.try_lock()) interruptible_wait(10, abort);
    abort.check();
    return lock;
}
} // namespace discogger_net

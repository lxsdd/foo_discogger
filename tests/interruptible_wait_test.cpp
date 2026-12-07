#include "../interruptible_wait.h"
#include <cassert>
#include <chrono>
#include <stdexcept>
#include <atomic>

struct abort_signal : std::runtime_error { abort_signal() : std::runtime_error("cancel") {} };
struct probe {
    int checks = 0;
    int abort_after = 0;
    void check() { ++checks; if (abort_after && checks >= abort_after) throw abort_signal(); }
};
int main() {
    probe zero;
    discogger_net::interruptible_wait(0, zero);
    assert(zero.checks >= 2);
    probe completed;
    discogger_net::interruptible_wait(60, completed);
    assert(completed.checks >= 3);
    probe cancelled;
    cancelled.abort_after = 2;
    bool threw = false;
    const auto start = std::chrono::steady_clock::now();
    try { discogger_net::interruptible_wait(40000, cancelled); }
    catch (const abort_signal&) { threw = true; }
    assert(threw);
    assert(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));

    std::mutex mutex;
    // Both early and post-acquisition cancellation release ownership.
    for (int abort_at : {1, 2}) {
        probe abort_lock;
        abort_lock.abort_after = abort_at;
        threw = false;
        try { auto lock = discogger_net::interruptible_lock(mutex, abort_lock); }
        catch (const abort_signal&) { threw = true; }
        assert(threw);
        assert(mutex.try_lock());
        mutex.unlock();
    }
    // A queued request must cancel while the owner still holds the mutex.
    struct concurrent_probe {
        std::atomic<bool> cancel{false};
        std::atomic<unsigned> checks{0};
        void check() { ++checks; if (cancel.load()) throw abort_signal(); }
    } queued;
    std::atomic<bool> cancelled_lock{false};
    std::unique_lock<std::mutex> owner(mutex);
    std::thread waiter([&] {
        try { auto lock = discogger_net::interruptible_lock(mutex, queued); }
        catch (const abort_signal&) { cancelled_lock = true; }
    });
    while (!queued.checks.load()) std::this_thread::yield();
    queued.cancel = true;
    waiter.join();
    assert(cancelled_lock.load());
    owner.unlock();

    // Repeated handoff protects a shared non-atomic counter, including throw.
    unsigned counter = 0;
    auto increment = [&] {
        probe ok;
        for (unsigned i = 0; i < 1000; ++i) {
            auto lock = discogger_net::interruptible_lock(mutex, ok);
            ++counter;
        }
    };
    std::thread first(increment), second(increment);
    first.join(); second.join();
    assert(counter == 2000);
    try { probe ok; auto lock = discogger_net::interruptible_lock(mutex, ok); throw abort_signal(); }
    catch (const abort_signal&) {}
    assert(mutex.try_lock());
    mutex.unlock();
}

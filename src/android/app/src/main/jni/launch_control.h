// Licensed under GPLv2 or any later version
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

// Reserve before dispatching the Java worker. Stop invalidates even a worker that
// has not entered JNI yet. No UI call waits for the title or renderer lock.
class LaunchControl {
public:
    using Ticket = std::uint64_t;

    Ticket Interrupt() {
        std::lock_guard lock(mutex);
        stopped = true;
        return ++generation;
    }

    // A late Activity/Fragment teardown belongs to its original launch only.
    // Compare and invalidate under the same lock as Activate and Interrupt.
    bool Cancel(Ticket ticket) {
        std::lock_guard lock(mutex);
        if (ticket == 0 || !Current(ticket)) {
            return false;
        }
        stopped = true;
        ++generation;
        return true;
    }

    bool Current(Ticket ticket) const {
        return ticket == generation.load();
    }

    bool Activate(Ticket ticket) {
        std::lock_guard lock(mutex);
        if (!Current(ticket)) {
            return false;
        }
        stopped = false;
        return true;
    }

    // Cancellation does not acquire the surface mutex. Bound the wait even if
    // notify_all races the interval between testing the predicate and sleeping.
    template <class Lock, class Ready>
    bool WaitForSurface(Ticket ticket, std::condition_variable_any& cv, Lock& lock, Ready ready,
                        std::chrono::steady_clock::time_point deadline =
                            std::chrono::steady_clock::time_point::max()) const {
        using namespace std::chrono;
        while (Current(ticket) && !ready()) {
            const auto now = steady_clock::now();
            if (now >= deadline) {
                break;
            }
            const auto next = now + milliseconds{100};
            cv.wait_until(lock, next < deadline ? next : deadline);
        }
        return Current(ticket);
    }

    std::atomic<bool> stopped{true};

private:
    std::mutex mutex;
    std::atomic<Ticket> generation{};
};

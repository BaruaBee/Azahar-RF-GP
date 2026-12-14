// Licensed under GPLv2 or any later version
#include <cassert>
#include <future>
#include <iostream>
#include <thread>
#include "../../../src/android/app/src/main/jni/launch_control.h"

using namespace std::chrono_literals;

int main() {
    LaunchControl control;
    std::condition_variable_any cv;
    std::recursive_mutex mutex;
    auto stale = control.Interrupt();
    auto ticket = control.Interrupt();
    // Activity A and its Fragment can both finish after B reserved its launch.
    assert(!control.Cancel(0) && !control.Cancel(stale));
    assert(control.Current(ticket) && !control.Activate(stale) && control.stopped);
    assert(control.Activate(ticket) && !control.stopped);
    assert(!control.Cancel(stale) && !control.stopped);
    assert(control.Cancel(ticket) && control.stopped && !control.Cancel(ticket));
    ticket = control.Interrupt();
    assert(control.Activate(ticket) && !control.stopped);
    {
        std::unique_lock lock{mutex};
        assert(control.WaitForSurface(ticket, cv, lock, [] { return false; },
                                      std::chrono::steady_clock::now() + 5ms));
        assert(control.WaitForSurface(ticket, cv, lock, [] { return true; }));
    }
    // Stop while waiting, including the case where the notify was missed.
    for (bool notify : {true, false}) {
        std::promise<void> waiting;
        auto entered = waiting.get_future();
        auto result = std::async(std::launch::async, [&] {
            std::unique_lock lock{mutex};
            bool signalled = false;
            return control.WaitForSurface(ticket, cv, lock, [&] {
                if (!signalled) {
                    waiting.set_value();
                    signalled = true;
                }
                return false;
            });
        });
        entered.wait();
        auto next = control.Interrupt();
        if (notify) cv.notify_all();
        assert(result.wait_for(2s) == std::future_status::ready && !result.get());
        assert(control.stopped && !control.Activate(ticket));
        ticket = next;
    }
    for (int i = 0; i < 200; ++i) {
        auto queued = control.Interrupt();
        std::thread worker([&] { control.Activate(queued); });
        assert(control.Cancel(queued));
        worker.join();
        assert(control.stopped);
        auto old = control.Interrupt();
        std::thread late([&] { control.Cancel(old); });
        const auto replacement = control.Interrupt();
        assert(control.Activate(replacement));
        late.join();
        assert(control.Current(replacement) && !control.stopped);
    }
    ticket = control.Interrupt();
    assert(control.Activate(ticket));
    bool ready = false;
    std::unique_lock lock{mutex};
    std::thread restore([&] {
        std::scoped_lock held{mutex};
        ready = true;
        cv.notify_all();
    });
    assert(control.WaitForSurface(ticket, cv, lock, [&] { return ready; }));
    assert(lock.owns_lock() && ready);
    lock.unlock();
    restore.join();
    std::cout << "Launch cancellation, lost notification, replacement and surface recovery OK\n";
}

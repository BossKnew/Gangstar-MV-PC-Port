#pragma once
#include "d3d12/renderer.hpp"
#include "ipc/win.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <thread>

namespace desktop {
// The console-less simulation process has no foreground window of its own.
// Keep simulation above normal while playing. Give the thread that owns
// the presentation deadline one more step within the normal process class.
// Respect an explicit power policy and let Windows choose the processors.
class FrameThread {
    HANDLE thread{};
    const int requested;
    bool priority{}, speed{};

  public:
    explicit FrameThread(int level = THREAD_PRIORITY_ABOVE_NORMAL) : requested(level) {}
    void update(HANDLE handle, bool active) {
        if (!active)
            handle = nullptr;
        if (handle == thread)
            return;
        THREAD_POWER_THROTTLING_STATE policy{THREAD_POWER_THROTTLING_CURRENT_VERSION};
        if (thread) {
            if (priority && GetThreadPriority(thread) == requested)
                SetThreadPriority(thread, THREAD_PRIORITY_NORMAL);
            if (speed)
                SetThreadInformation(thread, ThreadPowerThrottling, &policy, sizeof policy);
        }
        thread = handle;
        priority = speed = false;
        if (!thread)
            return;
        if (GetThreadPriority(thread) == THREAD_PRIORITY_NORMAL)
            priority = SetThreadPriority(thread, requested) != FALSE;
        if (GetThreadInformation(thread, ThreadPowerThrottling, &policy, sizeof policy) &&
            !policy.ControlMask) {
            policy.ControlMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
            policy.StateMask = 0;
            speed = SetThreadInformation(thread, ThreadPowerThrottling, &policy, sizeof policy) != FALSE;
        }
    }
    ~FrameThread() { update(nullptr, false); }
};

class FramePacer {
    using Clock = std::chrono::steady_clock;
    Clock::time_point last{};
    win::Handle timer{CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE)};

  public:
    static constexpr unsigned limit(unsigned selected, gpu::WindowActivity activity) {
        if (activity == gpu::WindowActivity::minimized)
            return std::min(selected, 10u);
        if (activity == gpu::WindowActivity::background)
            return std::min(selected, 30u);
        return selected;
    }

  private:
    Clock::time_point waitUntil(Clock::time_point due, bool precise) {
        using namespace std::chrono;
        auto now = Clock::now();
        if (last != Clock::time_point{} && now < due) {
            // Give up the whole interval when inactive. Only the foreground
            // presentation path needs a short spin for sub-millisecond timing.
            const auto margin = precise ? microseconds(750) : microseconds::zero();
            if (due - now > margin) {
                LARGE_INTEGER delay{};
                delay.QuadPart =
                    -std::max<int64_t>(1, duration_cast<nanoseconds>(due - now - margin).count() / 100);
                if (timer.get() && SetWaitableTimer(timer.get(), &delay, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(timer.get(), INFINITE);
                else
                    std::this_thread::sleep_until(due - margin);
            }
            while ((now = Clock::now()) < due && precise)
                YieldProcessor();
        }
        return now;
    }

  public:
    // Allow the native swap chain to retire a queued frame only while
    // there is limiter time to spare. Leave the last millisecond to wait().
    unsigned queueBudget(unsigned fps) const {
        using namespace std::chrono;
        if (last == Clock::time_point{})
            return 0;
        const auto left = last + nanoseconds(1'000'000'000 / fps) - Clock::now();
        return unsigned(std::clamp<int64_t>(duration_cast<milliseconds>(left).count() - 1, 0, 4));
    }

    // Leave at most 6 ms of the foreground limiter for the next simulation
    // tick. Only wait() advances the clock, once per actual presentation.
    uint32_t prepareInput(unsigned fps) {
        using namespace std::chrono;
        if (last == Clock::time_point{})
            return 0;
        const auto due = last + nanoseconds(1'000'000'000 / fps);
        const auto now = waitUntil(due - microseconds(wire::maxInputLeadUs), false);
        return uint32_t(std::clamp<int64_t>(duration_cast<microseconds>(due - now).count(),
                                            0, wire::maxInputLeadUs));
    }

    // Target the start of Present. A blocking VSync counts toward the next one.
    void wait(unsigned selected, gpu::WindowActivity activity) {
        using namespace std::chrono;
        const auto due = last + nanoseconds(1'000'000'000 / limit(selected, activity));
        const auto now = waitUntil(due, activity == gpu::WindowActivity::foreground);
        // Retain the cadence across small wake-up errors. Don't burst through
        // overdue frames after loading, a slow render or a window resize.
        last = last == Clock::time_point{} || now - due > milliseconds(1) ? now : due;
    }
};
} // namespace desktop

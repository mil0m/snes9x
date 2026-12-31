#include "std_chrono_throttle.hpp"
#ifdef __APPLE__
#include <condition_variable>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <mutex>
#include <pthread.h>
#endif
#include <thread>

using namespace std::chrono;

void Throttle::set_frame_rate(double frame_rate)
{
    max_frame_rate = frame_rate;
    frame_duration = 1.0 / max_frame_rate;
    frame_duration_us = microseconds(int64_t(frame_duration * 1000000.0));
}

microseconds Throttle::remaining()
{
    auto now = time_point_cast<microseconds>(steady_clock::now());
    auto diff = (now - then);
    return frame_duration_us - diff;
}

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
void Throttle::wait_for_frame()
{
    static UINT (WINAPI *NtDelayExecution)(BOOL, LARGE_INTEGER *) = nullptr;
    static UINT (WINAPI *NtQueryTimerResolution) (ULONG *, ULONG *, ULONG *) = nullptr;
    static UINT (WINAPI *NtSetTimerResolution) (ULONG, BOOL, ULONG *) = nullptr;
    static int timer_resolution = 12500;

    if (NtDelayExecution == nullptr)
    {
        HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");

        if (ntdll)
        {
            NtDelayExecution = reinterpret_cast<typeof NtDelayExecution>(GetProcAddress(ntdll, "NtDelayExecution"));
            NtQueryTimerResolution = reinterpret_cast<typeof NtQueryTimerResolution>(GetProcAddress(ntdll, "NtQueryTimerResolution"));
            NtSetTimerResolution   = reinterpret_cast<typeof NtSetTimerResolution>(GetProcAddress(ntdll, "NtSetTimerResolution"));
        }

        if (NtQueryTimerResolution)
        {
            ULONG min, max, current;
            NtQueryTimerResolution(&min, &max, &current);

            if (NtSetTimerResolution)
                NtSetTimerResolution(max, true, &current);

            timer_resolution = current * 5 / 4;
        }
    }

    auto time_to_wait = remaining();

    if (time_to_wait < -(frame_duration_us / 8))
    {
        reset();
        return;
    }

    if (NtDelayExecution)
    {
        if (time_to_wait.count() * 10 > timer_resolution)
        {
            LARGE_INTEGER li;
            li.QuadPart = -(time_to_wait.count() * 10 - timer_resolution);
            NtDelayExecution(false, &li);
        }
    }

    time_to_wait = remaining();
    while (time_to_wait.count() > 0)
    {
        std::this_thread::yield();
        time_to_wait = remaining();
    }
}
#endif

#ifdef __APPLE__
// With the lid closed macOS lets every ordinary thread's sleep run late, by five times its length and more
// (16 ms took 90 to 120), and the game played on at 14 frames a second for whoever plays from the remote
// page. Real-time threads are exempt. This one does nothing but sleep and wake the caller, so
// what runs the game keeps its ordinary priority.
static void sleep_on_time(microseconds time)
{
    struct Clock
    {
        std::mutex mutex;
        std::condition_variable asked, over;
        uint64_t until = 0; // in mach time; 0: nobody waits
        Clock()
        {
            std::thread([this] {
                mach_timebase_info_data_t base;
                mach_timebase_info(&base);
                auto ms = [&](double n) { return uint32_t(n * 1e6 * base.denom / base.numer); };
                thread_time_constraint_policy_data_t policy = { ms(16), ms(0.5), ms(2), 1 };
                thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                                  (thread_policy_t) &policy, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
                std::unique_lock<std::mutex> lock(mutex);
                while (true)
                {
                    asked.wait(lock, [&] { return until != 0; });
                    uint64_t deadline = until;
                    lock.unlock();
                    mach_wait_until(deadline);
                    lock.lock();
                    until = 0;
                    over.notify_all();
                }
            }).detach();
        }
    };
    static Clock &clock = *new Clock; // never gone: its thread runs as long as the program
    static std::mutex one_at_a_time;
    std::lock_guard<std::mutex> turn(one_at_a_time);
    mach_timebase_info_data_t base;
    mach_timebase_info(&base);
    std::unique_lock<std::mutex> lock(clock.mutex);
    clock.until = mach_absolute_time() + uint64_t(time.count()) * 1000 * base.denom / base.numer;
    clock.asked.notify_one();
    clock.over.wait(lock, [&] { return clock.until == 0; });
}
#elif !defined(_WIN32)
static void sleep_on_time(microseconds time) { std::this_thread::sleep_for(time); }
#endif

#if !defined(_WIN32)
void Throttle::wait_for_frame()
{
    auto time_to_wait = remaining();

    if (time_to_wait < -frame_duration_us)
    {
        reset();
        return;
    }

    if (time_to_wait.count() > 1000)
        sleep_on_time(time_to_wait - 1000us);

    time_to_wait = remaining();
    while (time_to_wait.count() > 0)
    {
        std::this_thread::yield();
        time_to_wait = remaining();
    }
}
#endif

double Throttle::get_late_frames()
{
    if (frame_duration_us == 0us)
        return 0.0;
    return remaining() / -frame_duration_us;
}

void Throttle::wait_for_frame_and_rebase_time()
{
    wait_for_frame();
    advance();
}

void Throttle::advance()
{
    then += frame_duration_us;
}

void Throttle::reset()
{
    auto now = time_point_cast<microseconds>(steady_clock::now());
    then = now;
}

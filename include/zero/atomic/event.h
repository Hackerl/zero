#ifndef ZERO_ATOMIC_EVENT_H
#define ZERO_ATOMIC_EVENT_H

#include <atomic>
#include <chrono>
#include <optional>
#include <expected>
#include <system_error>

namespace zero::atomic {
    class Event {
#ifdef __APPLE__
        using Value = std::uint64_t;
#else
        using Value = int;
#endif

    public:
        explicit Event(bool manual = false, bool initialState = false);

        // Waits until the event is set. Without a timeout, waits indefinitely.
        //
        // The timeout must be greater than 0 and at most 4294967 ms (about 71 minutes), because the
        // platform primitives behind it do not agree outside this range:
        // - macOS: __ulock_wait treats a timeout of 0 as an infinite wait, and takes the timeout in
        //   microseconds as uint32_t, so larger values are truncated.
        // - Windows: WaitOnAddress takes the timeout in milliseconds as DWORD, so larger values wrap
        //   around, and 0xFFFFFFFF is INFINITE.
        // - Linux: a negative timeout fails with EINVAL.
        // Behavior outside this range is unspecified.
        //
        // The timeout is not a strict upper bound: it is restarted after a wakeup that does not
        // consume the event (e.g. another waiter takes it first).
        std::expected<void, std::error_code> wait(std::optional<std::chrono::milliseconds> timeout = std::nullopt);

        void set();
        void reset();
        [[nodiscard]] bool isSet() const;

    private:
        bool mManual;
        std::atomic<Value> mState;
        std::atomic<int> mWaiterCount;
    };
}

#endif //ZERO_ATOMIC_EVENT_H

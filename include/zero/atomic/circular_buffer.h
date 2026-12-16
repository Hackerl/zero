#ifndef ZERO_ATOMIC_CIRCULAR_BUFFER_H
#define ZERO_ATOMIC_CIRCULAR_BUFFER_H

#include <thread>
#include <limits>
#include <cstddef>
#include <atomic>
#include <memory>
#include <optional>
#include <cassert>

namespace zero::atomic {
    // T must not throw when it is assigned to or moved from a slot (between reserve() and commit(),
    // and between acquire() and release()). If it does, the slot stays in the Putting or Taking state
    // and the next thread that reaches it spins forever. Throwing here essentially means running out
    // of memory, which is not recoverable anyway.
    template<typename T>
    class CircularBuffer {
        enum class State {
            Idle,
            Putting,
            Valid,
            Taking
        };

    public:
        explicit CircularBuffer(const std::size_t capacity)
            : mModulo{std::numeric_limits<std::size_t>::max() / capacity * capacity}, mCapacity{capacity},
              mBuffer{std::make_unique<T[]>(capacity)}, mState{std::make_unique<std::atomic<State>[]>(capacity)} {
            assert(mCapacity > 1);
        }

        std::optional<std::size_t> reserve() {
            auto index = mTail.load();

            do {
                if (full())
                    return std::nullopt;
            }
            while (!mTail.compare_exchange_weak(index, (index + 1) % mModulo));

            index %= mCapacity;

            // The slot is still being taken by a consumer of the previous lap. Yield so that, when there are more
            // threads than cores, the thread we are waiting on can run.
            while (true) {
                if (auto expected = State::Idle; mState[index].compare_exchange_weak(expected, State::Putting))
                    return index;

                std::this_thread::yield();
            }
        }

        void commit(const std::size_t index) {
            mState[index] = State::Valid;
        }

        std::optional<std::size_t> acquire() {
            auto index = mHead.load();

            do {
                if (empty())
                    return std::nullopt;
            }
            while (!mHead.compare_exchange_weak(index, (index + 1) % mModulo));

            index %= mCapacity;

            // The producer that reserved this slot has not committed yet. Yield for the same reason as in reserve().
            while (true) {
                if (auto expected = State::Valid; mState[index].compare_exchange_weak(expected, State::Taking))
                    return index;

                std::this_thread::yield();
            }
        }

        void release(const std::size_t index) {
            mState[index] = State::Idle;
        }

        T &operator[](const std::size_t index) {
            return mBuffer[index];
        }

        [[nodiscard]] std::size_t size() const {
            return (mTail % mCapacity + mCapacity - mHead % mCapacity) % mCapacity;
        }

        [[nodiscard]] std::size_t capacity() const {
            return mCapacity;
        }

        // Head must be loaded before tail. Head never passes tail, so if tail still equals the loaded head, the
        // buffer was empty when head was loaded. Loading tail first lets other consumers move head up to it while
        // producers add new elements, so a non-empty buffer is reported as empty.
        [[nodiscard]] bool empty() const {
            const auto head = mHead.load();
            return head == mTail;
        }

        // Tail and head are loaded separately, and other threads can move both between the two loads, which makes a
        // nearly empty buffer look full. Reloading tail and retrying until it is unchanged gives a consistent pair.
        [[nodiscard]] bool full() const {
            std::size_t tail, head;

            do {
                tail = mTail;
                head = mHead;
            }
            while (mTail != tail);

            return (tail + 1) % mCapacity == head % mCapacity;
        }

    private:
        std::size_t mModulo;
        std::size_t mCapacity;
        std::atomic<std::size_t> mHead;
        std::atomic<std::size_t> mTail;
        std::unique_ptr<T[]> mBuffer;
        std::unique_ptr<std::atomic<State>[]> mState;
    };
}

#endif //ZERO_ATOMIC_CIRCULAR_BUFFER_H

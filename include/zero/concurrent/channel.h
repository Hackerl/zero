#ifndef ZERO_CONCURRENT_CHANNEL_H
#define ZERO_CONCURRENT_CHANNEL_H

#include <chrono>
#include <optional>
#include <condition_variable>
#include <zero/error.h>
#include <zero/atomic/circular_buffer.h>

namespace zero::concurrent {
    template<typename T>
    struct ChannelCore {
        struct Context {
            // Set under the mutex by a thread about to wait, cleared under the mutex by the thread that notifies. It is
            // read outside the mutex too, so that a successful operation with nobody waiting skips the lock. Its own
            // cache line keeps that read off the line the buffer's head and tail live on.
            alignas(64) std::atomic<bool> waiting{false};
            std::condition_variable cv;
            std::atomic<std::size_t> refCount;
        };

        explicit ChannelCore(const std::size_t capacity) : buffer{capacity + 1} {
        }

        std::mutex mutex;
        std::atomic<bool> closed;
        alignas(64) atomic::CircularBuffer<T> buffer;
        Context sender;
        Context receiver;

        // No wakeup is lost although waiting is read without the mutex. The notifier changes the buffer (a CAS on head
        // or tail) and then loads waiting; a waiter stores waiting = true and then reloads head and tail to check the
        // buffer again before it sleeps. All four are seq_cst, so at least one side sees the other: either the waiter
        // sees the change and does not sleep, or the notifier sees true and takes the mutex, which the waiter holds
        // until it is inside wait. This relies on the buffer's CAS and loads staying seq_cst, and on waiting = true
        // being stored before that check.
        void notifySender() {
            if (!sender.waiting)
                return;

            {
                const std::lock_guard guard{mutex};

                if (!sender.waiting)
                    return;

                sender.waiting = false;
            }

            sender.cv.notify_all();
        }

        void notifyReceiver() {
            if (!receiver.waiting)
                return;

            {
                const std::lock_guard guard{mutex};

                if (!receiver.waiting)
                    return;

                receiver.waiting = false;
            }

            receiver.cv.notify_all();
        }

        void close() {
            {
                const std::lock_guard guard{mutex};

                if (closed)
                    return;

                closed = true;
            }

            notifySender();
            notifyReceiver();
        }
    };

    Z_DEFINE_ERROR_CODE_EX(
        TrySendError,
        "zero::concurrent::Sender::trySend",
        Disconnected, "Sending on a disconnected channel", Z_DEFAULT_ERROR_CONDITION,
        Full, "Sending on a full channel", std::errc::operation_would_block
    )

    Z_DEFINE_ERROR_CODE_EX(
        SendError,
        "zero::concurrent::Sender::send",
        Disconnected, "Sending on a disconnected channel", Z_DEFAULT_ERROR_CONDITION,
        Timeout, "Send operation timed out", std::errc::timed_out
    )

    template<typename T>
    class Sender {
    public:
        explicit Sender(std::shared_ptr<ChannelCore<T>> core) : mCore{std::move(core)} {
            ++mCore->sender.refCount;
        }

        Sender(const Sender &rhs) : mCore{rhs.mCore} {
            ++mCore->sender.refCount;
        }

        Sender(Sender &&rhs) = default;

        Sender &operator=(const Sender &rhs) {
            Sender tmp{rhs};
            std::swap(mCore, tmp.mCore);
            return *this;
        }

        Sender &operator=(Sender &&rhs) noexcept {
            Sender tmp{std::move(rhs)};
            std::swap(mCore, tmp.mCore);
            return *this;
        }

        ~Sender() {
            if (!mCore)
                return;

            if (--mCore->sender.refCount > 0)
                return;

            mCore->close();
        }

        template<typename U = T>
        std::expected<void, TrySendError> trySend(U &&element) {
            if (mCore->closed)
                return std::unexpected{TrySendError::Disconnected};

            const auto index = mCore->buffer.reserve();

            if (!index)
                return std::unexpected{TrySendError::Full};

            mCore->buffer[*index] = std::forward<U>(element);
            mCore->buffer.commit(*index);

            mCore->notifyReceiver();
            return {};
        }

        std::expected<void, std::pair<T, TrySendError>> trySendEx(T &&element) {
            if (mCore->closed)
                return std::unexpected{std::pair{std::move(element), TrySendError::Disconnected}};

            const auto index = mCore->buffer.reserve();

            if (!index)
                return std::unexpected{std::pair{std::move(element), TrySendError::Full}};

            mCore->buffer[*index] = std::move(element);
            mCore->buffer.commit(*index);

            mCore->notifyReceiver();
            return {};
        }

        template<typename U = T>
        std::expected<void, SendError>
        send(U &&element, const std::optional<std::chrono::milliseconds> timeout = std::nullopt) {
            if (mCore->closed)
                return std::unexpected{SendError::Disconnected};

            while (true) {
                const auto index = mCore->buffer.reserve();

                if (index) {
                    mCore->buffer[*index] = std::forward<U>(element);
                    mCore->buffer.commit(*index);
                    mCore->notifyReceiver();
                    return {};
                }

                std::unique_lock lock{mCore->mutex};

                if (mCore->closed)
                    return std::unexpected{SendError::Disconnected};

                // Publish before checking again, see ChannelCore.
                mCore->sender.waiting = true;

                if (!mCore->buffer.full())
                    continue;

                if (!timeout) {
                    mCore->sender.cv.wait(lock);
                    continue;
                }

                if (mCore->sender.cv.wait_for(lock, *timeout) == std::cv_status::timeout)
                    return std::unexpected{SendError::Timeout};
            }
        }

        std::expected<void, std::pair<T, SendError>>
        sendEx(T &&element, const std::optional<std::chrono::milliseconds> timeout = std::nullopt) {
            if (mCore->closed)
                return std::unexpected{std::pair{std::move(element), SendError::Disconnected}};

            while (true) {
                const auto index = mCore->buffer.reserve();

                if (index) {
                    mCore->buffer[*index] = std::move(element);
                    mCore->buffer.commit(*index);
                    mCore->notifyReceiver();
                    return {};
                }

                std::unique_lock lock{mCore->mutex};

                if (mCore->closed)
                    return std::unexpected{std::pair{std::move(element), SendError::Disconnected}};

                // Publish before checking again, see ChannelCore.
                mCore->sender.waiting = true;

                if (!mCore->buffer.full())
                    continue;

                if (!timeout) {
                    mCore->sender.cv.wait(lock);
                    continue;
                }

                if (mCore->sender.cv.wait_for(lock, *timeout) == std::cv_status::timeout)
                    return std::unexpected{std::pair{std::move(element), SendError::Timeout}};
            }
        }

        void close() {
            mCore->close();
        }

        [[nodiscard]] std::size_t size() const {
            return mCore->buffer.size();
        }

        [[nodiscard]] std::size_t capacity() const {
            return mCore->buffer.capacity() - 1;
        }

        [[nodiscard]] bool empty() const {
            return mCore->buffer.empty();
        }

        [[nodiscard]] bool full() const {
            return mCore->buffer.full();
        }

        [[nodiscard]] bool closed() const {
            return mCore->closed;
        }

    private:
        std::shared_ptr<ChannelCore<T>> mCore;
    };

    Z_DEFINE_ERROR_CODE_EX(
        TryReceiveError,
        "zero::concurrent::Receiver::tryReceive",
        Disconnected, "Receiving on an empty and disconnected channel", Z_DEFAULT_ERROR_CONDITION,
        Empty, "Receiving on an empty channel", std::errc::operation_would_block
    )

    Z_DEFINE_ERROR_CODE_EX(
        ReceiveError,
        "zero::concurrent::Receiver::receive",
        Disconnected, "Receiving on an empty and disconnected channel", Z_DEFAULT_ERROR_CONDITION,
        Timeout, "Receive operation timed out", std::errc::timed_out
    )

    template<typename T>
    class Receiver {
    public:
        explicit Receiver(std::shared_ptr<ChannelCore<T>> core) : mCore{std::move(core)} {
            ++mCore->receiver.refCount;
        }

        Receiver(const Receiver &rhs) : mCore{rhs.mCore} {
            ++mCore->receiver.refCount;
        }

        Receiver(Receiver &&rhs) = default;

        Receiver &operator=(const Receiver &rhs) {
            Receiver tmp{rhs};
            std::swap(mCore, tmp.mCore);
            return *this;
        }

        Receiver &operator=(Receiver &&rhs) noexcept {
            Receiver tmp{std::move(rhs)};
            std::swap(mCore, tmp.mCore);
            return *this;
        }

        ~Receiver() {
            if (!mCore)
                return;

            if (--mCore->receiver.refCount > 0)
                return;

            mCore->close();
        }

        std::expected<T, TryReceiveError> tryReceive() {
            auto index = mCore->buffer.acquire();

            if (!index) {
                if (!mCore->closed)
                    return std::unexpected{TryReceiveError::Empty};

                // A sender may have committed an element and closed the channel after the first attempt.
                // Closing happens after the commit, so once `closed` is observed, one more attempt sees it.
                index = mCore->buffer.acquire();

                if (!index)
                    return std::unexpected{TryReceiveError::Disconnected};
            }

            auto element = std::move(mCore->buffer[*index]);
            mCore->buffer.release(*index);

            mCore->notifySender();
            return element;
        }

        std::expected<T, ReceiveError> receive(const std::optional<std::chrono::milliseconds> timeout = std::nullopt) {
            while (true) {
                const auto index = mCore->buffer.acquire();

                if (index) {
                    auto element = std::move(mCore->buffer[*index]);
                    mCore->buffer.release(*index);
                    mCore->notifySender();
                    return element;
                }

                std::unique_lock lock{mCore->mutex};

                // Publish before checking again, see ChannelCore.
                mCore->receiver.waiting = true;

                if (!mCore->buffer.empty())
                    continue;

                if (mCore->closed)
                    return std::unexpected{ReceiveError::Disconnected};

                if (!timeout) {
                    mCore->receiver.cv.wait(lock);
                    continue;
                }

                if (mCore->receiver.cv.wait_for(lock, *timeout) == std::cv_status::timeout)
                    return std::unexpected{ReceiveError::Timeout};
            }
        }

        [[nodiscard]] std::size_t size() const {
            return mCore->buffer.size();
        }

        [[nodiscard]] std::size_t capacity() const {
            return mCore->buffer.capacity() - 1;
        }

        [[nodiscard]] bool empty() const {
            return mCore->buffer.empty();
        }

        [[nodiscard]] bool full() const {
            return mCore->buffer.full();
        }

        [[nodiscard]] bool closed() const {
            return mCore->closed;
        }

    private:
        std::shared_ptr<ChannelCore<T>> mCore;
    };

    Z_DEFINE_ERROR_CONDITION_EX(
        ChannelError,
        "zero::concurrent::channel",
        Disconnected,
        "Channel disconnected",
        [](const std::error_code &ec) {
            return ec == make_error_code(TrySendError::Disconnected) ||
                ec == make_error_code(SendError::Disconnected) ||
                ec == make_error_code(TryReceiveError::Disconnected) ||
                ec == make_error_code(ReceiveError::Disconnected);
        }
    )

    template<typename T>
    using Channel = std::pair<Sender<T>, Receiver<T>>;

    template<typename T>
    Channel<T> channel(const std::size_t capacity = 1) {
        const auto core = std::make_shared<ChannelCore<T>>(capacity);
        return {Sender<T>{core}, Receiver<T>{core}};
    }
}

Z_DECLARE_ERROR_CODES(
    zero::concurrent::TrySendError,
    zero::concurrent::SendError,
    zero::concurrent::TryReceiveError,
    zero::concurrent::ReceiveError
)

Z_DECLARE_ERROR_CONDITION(zero::concurrent::ChannelError)

#endif //ZERO_CONCURRENT_CHANNEL_H

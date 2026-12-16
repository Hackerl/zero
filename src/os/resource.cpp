#include <zero/os/resource.h>
#include <zero/expect.h>
#include <zero/defer.h>
#include <utility>

#ifdef _WIN32
#include <zero/os/windows/error.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <zero/os/unix/error.h>
#endif

#ifdef _WIN32
#define INVALID_RESOURCE INVALID_HANDLE_VALUE
#else
#define INVALID_RESOURCE (-1)
#endif

zero::os::Resource::Resource(const Native native) : mNative{native} {
}

zero::os::Resource::Resource(Resource &&rhs) noexcept : mNative{std::exchange(rhs.mNative, INVALID_RESOURCE)} {
}

zero::os::Resource &zero::os::Resource::operator=(Resource &&rhs) noexcept {
    Resource tmp{std::move(rhs)};
    std::swap(mNative, tmp.mNative);
    return *this;
}

zero::os::Resource::~Resource() {
    if (!valid())
        return;

    // close() throws on failure, and an exception escaping the destructor terminates the process.
    // This is intentional: close() only fails in rare cases (EBADF means the caller wrapped an
    // invalid descriptor; EIO/ENOSPC/EDQUOT only show up on NFS-like filesystems), and crashing
    // surfaces the problem instead of hiding it. Callers that need to handle a failure should
    // call close() explicitly and catch the exception. The handle is already invalidated by then,
    // so the destructor will not close it a second time.
    close();
}

zero::os::Resource zero::os::Resource::duplicateFrom(const Native native) {
    Resource resource{native};
    Z_DEFER(std::ignore = resource.release());
    return resource.duplicate();
}

zero::os::Resource::Native zero::os::Resource::get() const {
    return mNative;
}

zero::os::Resource::Native zero::os::Resource::operator*() const {
    return get();
}

bool zero::os::Resource::valid() const {
#ifdef _WIN32
    return mNative != nullptr && mNative != INVALID_RESOURCE;
#else
    return mNative >= 0;
#endif
}

zero::os::Resource::operator bool() const {
    return valid();
}

bool zero::os::Resource::isInheritable() const {
#ifdef _WIN32
    DWORD flags{};

    error::guard(windows::expected([&] {
        return GetHandleInformation(mNative, &flags);
    }));

    return flags & HANDLE_FLAG_INHERIT;
#else
    const auto flags = error::guard(unix::expected([this] {
        return fcntl(mNative, F_GETFD);
    }));
    return !(flags & FD_CLOEXEC);
#endif
}

zero::os::Resource zero::os::Resource::duplicate(const bool inheritable) const {
#ifdef _WIN32
    HANDLE handle{};

    error::guard(windows::expected([&] {
        return DuplicateHandle(
            GetCurrentProcess(),
            mNative,
            GetCurrentProcess(),
            &handle,
            0,
            inheritable,
            DUPLICATE_SAME_ACCESS
        );
    }));

    return Resource{handle};
#else
    // F_DUPFD_CLOEXEC sets the flag atomically, so another thread that forks meanwhile cannot inherit the copy.
    return Resource{
        error::guard(unix::expected([&] {
            return fcntl(mNative, inheritable ? F_DUPFD : F_DUPFD_CLOEXEC, 0);
        }))
    };
#endif
}

// ReSharper disable once CppMemberFunctionMayBeConst
void zero::os::Resource::setInheritable(const bool inheritable) {
#ifdef _WIN32
    error::guard(windows::expected([&] {
        return SetHandleInformation(mNative, HANDLE_FLAG_INHERIT, inheritable ? HANDLE_FLAG_INHERIT : 0);
    }));
#else
    auto flags = error::guard(unix::expected([this] {
        return fcntl(mNative, F_GETFD);
    }));

    if (inheritable)
        flags &= ~FD_CLOEXEC;
    else
        flags |= FD_CLOEXEC;

    error::guard(unix::expected([&] {
        return fcntl(mNative, F_SETFD, flags);
    }));
#endif
}

zero::os::Resource::Native zero::os::Resource::release() {
    return std::exchange(mNative, INVALID_RESOURCE);
}

// ReSharper disable once CppMemberFunctionMayBeConst
void zero::os::Resource::close() {
#ifdef _WIN32
    error::guard(windows::expected([this] {
        return CloseHandle(std::exchange(mNative, INVALID_RESOURCE));
    }));
#else
    error::guard(unix::expected([this] {
        return ::close(std::exchange(mNative, INVALID_RESOURCE));
    }).or_else([](const auto &ec) -> std::expected<int, std::error_code> {
        if (ec != std::errc::interrupted)
            return std::unexpected{ec};

        return {};
    }));
#endif
}

zero::os::IOResource::IOResource(const Resource::Native native) : mResource{native} {
}

zero::os::IOResource::IOResource(Resource resource) : mResource{std::move(resource)} {
}

zero::io::FileDescriptor zero::os::IOResource::fd() const {
    return *mResource;
}

bool zero::os::IOResource::valid() const {
    return mResource.valid();
}

zero::os::IOResource::operator bool() const {
    return valid();
}

bool zero::os::IOResource::isInheritable() const {
    return mResource.isInheritable();
}

zero::os::IOResource zero::os::IOResource::duplicate(const bool inheritable) const {
    return IOResource{mResource.duplicate(inheritable)};
}

std::expected<std::size_t, std::error_code> zero::os::IOResource::read(const std::span<std::byte> data) {
#ifdef _WIN32
    DWORD n{};

    Z_EXPECT(windows::expected([&] {
        return ReadFile(*mResource, data.data(), static_cast<DWORD>(data.size()), &n, nullptr);
    }).or_else([](const auto &ec) -> std::expected<void, std::error_code> {
        if (ec != std::errc::broken_pipe)
            return std::unexpected{ec};

        return {};
    }));

    return n;
#else
    return unix::ensure([&] {
        return ::read(*mResource, data.data(), data.size());
    });
#endif
}

std::expected<std::size_t, std::error_code> zero::os::IOResource::write(const std::span<const std::byte> data) {
#ifdef _WIN32
    DWORD n{};
    Z_EXPECT(windows::expected([&] {
        return WriteFile(*mResource, data.data(), static_cast<DWORD>(data.size()), &n, nullptr);
    }));
    return n;
#else
    return unix::ensure([&] {
        return ::write(*mResource, data.data(), data.size());
    });
#endif
}

std::expected<std::uint64_t, std::error_code>
zero::os::IOResource::seek(const std::int64_t offset, const Whence whence) {
#ifdef _WIN32
    LARGE_INTEGER pos{};

    Z_EXPECT(windows::expected([&] {
        return SetFilePointerEx(
            *mResource,
            LARGE_INTEGER{.QuadPart = offset},
            &pos,
            whence == Whence::Begin ? FILE_BEGIN : whence == Whence::Current ? FILE_CURRENT : FILE_END
        );
    }));

    return pos.QuadPart;
#else
    const auto pos = unix::expected([&] {
#ifdef _LARGEFILE64_SOURCE
        return lseek64(
#else
        return lseek(
#endif
            *mResource,
            offset,
            whence == Whence::Begin ? SEEK_SET : whence == Whence::Current ? SEEK_CUR : SEEK_END
        );
    });
    Z_EXPECT(pos);

    return *pos;
#endif
}

std::expected<void, std::error_code> zero::os::IOResource::close() {
    mResource.close();
    return {};
}

void zero::os::IOResource::setInheritable(const bool inheritable) {
    mResource.setInheritable(inheritable);
}

zero::io::FileDescriptor zero::os::IOResource::release() {
    return mResource.release();
}

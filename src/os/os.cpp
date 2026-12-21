#include <zero/os/os.h>
#include <array>

#ifdef _WIN32
#include <atomic>
#include <windows.h>
#include <lmcons.h>
#include <zero/os/windows/error.h>
#include <zero/strings.h>
#elifdef __linux__
#include <pwd.h>
#include <memory>
#include <climits>
#include <fcntl.h>
#include <unistd.h>
#include <zero/os/unix/error.h>
#elifdef __APPLE__
#include <pwd.h>
#include <memory>
#include <unistd.h>
#include <sys/param.h>
#include <zero/os/unix/error.h>
#endif

std::string zero::os::hostname() {
#ifdef _WIN32
    DWORD size{64};

    while (true) {
        const auto buffer = std::make_unique<WCHAR[]>(size);

        const auto result = windows::expected([&] {
            return GetComputerNameExW(ComputerNameDnsHostname, buffer.get(), &size);
        });

        if (result)
            return error::guard(strings::encode(buffer.get()));

        if (const auto &error = result.error(); error != std::error_code{ERROR_MORE_DATA, std::system_category()})
            throw error::StacktraceError<std::system_error>{error};
    }
#elifdef __linux__
    std::array<char, HOST_NAME_MAX + 1> buffer{};

    error::guard(unix::expected([&] {
        return gethostname(buffer.data(), buffer.size());
    }));

    return buffer.data();
#elifdef __APPLE__
    std::array<char, MAXHOSTNAMELEN> buffer{};

    error::guard(unix::expected([&] {
        return gethostname(buffer.data(), buffer.size());
    }));

    return buffer.data();
#else
#error "unsupported platform"
#endif
}

std::expected<std::string, std::error_code> zero::os::username() {
#ifdef _WIN32
    std::array<WCHAR, UNLEN + 1> buffer{};
    auto size = static_cast<DWORD>(buffer.size());

    error::guard(windows::expected([&] {
        return GetUserNameW(buffer.data(), &size);
    }));

    return error::guard(strings::encode(buffer.data()));
#elif defined(__linux__) || defined(__APPLE__)
    const auto uid = geteuid();

    errno = 0;
    auto max = sysconf(_SC_GETPW_R_SIZE_MAX);

    if (max == -1) {
        if (errno != 0)
            throw error::StacktraceError<std::system_error>{errno, std::system_category()};

        max = 1024;
    }

    auto size = static_cast<std::size_t>(max);

    passwd pwd{};
    passwd *ptr{};

    while (true) {
        const auto buffer = std::make_unique<char[]>(size);
        const auto n = getpwuid_r(uid, &pwd, buffer.get(), size, &ptr);

        if (n == 0) {
            if (!ptr)
                return std::unexpected{GetUsernameError::NoSuchEntry};

            return pwd.pw_name;
        }

        if (n == EINTR)
            continue;

        if (n != ERANGE)
            throw error::StacktraceError<std::system_error>{n, std::system_category()};

        size *= 2;
    }
#else
#error "unsupported platform"
#endif
}

std::pair<zero::os::IOResource, zero::os::IOResource>
zero::os::pipe() {
#ifdef _WIN32
    return pipe(false, false);
#else
    std::array<int, 2> fds{};

#ifdef __APPLE__
    // macOS has no pipe2, so another thread that forks between pipe and fcntl may still inherit the descriptors.
    error::guard(unix::expected([&] {
        return ::pipe(fds.data());
    }));

    IOResource reader{fds[0]}, writer{fds[1]};

    reader.setInheritable(false);
    writer.setInheritable(false);

    return std::pair{std::move(reader), std::move(writer)};
#else
    error::guard(unix::expected([&] {
        return pipe2(fds.data(), O_CLOEXEC);
    }));

    return std::pair{IOResource{fds[0]}, IOResource{fds[1]}};
#endif
#endif
}

#ifdef _WIN32
std::pair<zero::os::IOResource, zero::os::IOResource>
zero::os::pipe(const bool readerOverlapped, const bool writerOverlapped) {
    static std::atomic<unsigned int> number;
    const auto name = fmt::format(R"(\\?\pipe\zero\anonymous\{}-{})", GetCurrentProcessId(), number++);

    auto handle = CreateNamedPipeA(
        name.c_str(),
        PIPE_ACCESS_INBOUND | (readerOverlapped ? FILE_FLAG_OVERLAPPED : 0),
        PIPE_TYPE_BYTE | PIPE_WAIT,
        1,
        0,
        0,
        0,
        nullptr
    );

    if (handle == INVALID_HANDLE_VALUE)
        throw error::StacktraceError<std::system_error>{static_cast<int>(GetLastError()), std::system_category()};

    IOResource first{handle};

    handle = CreateFileA(
        name.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | (writerOverlapped ? FILE_FLAG_OVERLAPPED : 0),
        nullptr
    );

    if (handle == INVALID_HANDLE_VALUE)
        throw error::StacktraceError<std::system_error>{static_cast<int>(GetLastError()), std::system_category()};

    return std::pair{std::move(first), IOResource{handle}};
}
#endif

#ifndef _WIN32
Z_DEFINE_ERROR_CATEGORY_INSTANCE(zero::os::GetUsernameError)
#endif

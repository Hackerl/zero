#ifndef ZERO_OS_WINDOWS_PROCESS_H
#define ZERO_OS_WINDOWS_PROCESS_H

#include <list>
#include <chrono>
#include <optional>
#include <filesystem>
#include <zero/os/resource.h>

namespace zero::os::windows::process {
    struct CPUTime {
        double user{};
        double system{};
    };

    struct MemoryStat {
        std::uint64_t rss{};
        std::uint64_t vms{};
    };

    struct IOStat {
        std::uint64_t readCount{};
        std::uint64_t readBytes{};
        std::uint64_t writeCount{};
        std::uint64_t writeBytes{};
    };

    class Process {
    public:
        Z_DEFINE_ERROR_CODE_INNER_EX(
            Error,
            "zero::os::windows::process::Process",
            ProcessStillActive, "Process still active", std::errc::operation_would_block,
            WaitProcessTimeout, "Process wait timed out", std::errc::timed_out
        )

        Process(Resource resource, DWORD pid);

        static Process from(HANDLE handle);

    private:
        [[nodiscard]] std::expected<std::uintptr_t, std::error_code> parameters() const;

    public:
        [[nodiscard]] const Resource &handle() const;

        [[nodiscard]] DWORD pid() const;
        [[nodiscard]] std::expected<DWORD, std::error_code> ppid() const;

        [[nodiscard]] std::expected<std::string, std::error_code> name() const;
        [[nodiscard]] std::expected<std::filesystem::path, std::error_code> cwd() const;
        [[nodiscard]] std::expected<std::filesystem::path, std::error_code> exe() const;
        [[nodiscard]] std::expected<std::vector<std::string>, std::error_code> cmdline() const;
        [[nodiscard]] std::expected<std::map<std::string, std::string>, std::error_code> envs() const;
        [[nodiscard]] std::expected<std::chrono::system_clock::time_point, std::error_code> startTime() const;

        [[nodiscard]] std::expected<CPUTime, std::error_code> cpu() const;
        [[nodiscard]] std::expected<MemoryStat, std::error_code> memory() const;
        [[nodiscard]] std::expected<IOStat, std::error_code> io() const;

        [[nodiscard]] std::expected<DWORD, std::error_code> exitCode() const;

        // The timeout must not be negative and at most 4294967294 ms (INFINITE - 1, about 49.7 days), because it is
        // passed to WaitForSingleObject as DWORD: larger values wrap around, and 0xFFFFFFFF is INFINITE.
        // Behavior outside this range is unspecified. No timeout means waiting forever.
        [[nodiscard]] std::expected<void, std::error_code> wait(std::optional<std::chrono::milliseconds> timeout) const;

        [[nodiscard]] std::expected<std::string, std::error_code> user() const;

        std::expected<void, std::error_code> terminate(DWORD code);

    private:
        Resource mResource;
        DWORD mPID;
    };

    Process self();
    std::expected<Process, std::error_code> open(DWORD pid);
    std::list<DWORD> all();
}

Z_DECLARE_ERROR_CODE(zero::os::windows::process::Process::Error)

#endif //ZERO_OS_WINDOWS_PROCESS_H

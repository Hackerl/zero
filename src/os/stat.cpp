#include <zero/os/stat.h>
#include <zero/error.h>

#ifdef _WIN32
#include <windows.h>
#include <zero/os/windows/error.h>
#elifdef __linux__
#include <unistd.h>
#include <zero/os/unix/error.h>
#include <zero/os/linux/procfs/procfs.h>
#elifdef __APPLE__
#include <unistd.h>
#include <sys/sysctl.h>
#include <mach/mach.h>
#include <zero/os/unix/error.h>
#include <zero/os/macos/error.h>
#endif

zero::os::stat::CPUTime zero::os::stat::cpu() {
#ifdef _WIN32
    FILETIME idle{}, kernel{}, user{};

    error::guard(windows::expected([&] {
        return GetSystemTimes(&idle, &kernel, &user);
    }));

    CPUTime time{
        .user = static_cast<double>(user.dwHighDateTime) * 429.4967296 + static_cast<double>(user.dwLowDateTime) * 1e-7,
        .system = static_cast<double>(kernel.dwHighDateTime) * 429.4967296 + static_cast<double>(kernel.dwLowDateTime) * 1e-7,
        .idle = static_cast<double>(idle.dwHighDateTime) * 429.4967296 + static_cast<double>(idle.dwLowDateTime) * 1e-7,
    };

    time.system = time.system - time.idle;
    return time;
#elifdef __linux__
    const auto stat = linux::procfs::stat();
    const auto ticks = static_cast<double>(error::guard(unix::expected([] {
        return sysconf(_SC_CLK_TCK);
    })));

    return CPUTime{
        .user = static_cast<double>(stat.total.user) / ticks,
        .system = static_cast<double>(stat.total.system) / ticks,
        .idle = static_cast<double>(stat.total.idle) / ticks
    };
#elifdef __APPLE__
    host_cpu_load_info_data_t data{};
    mach_msg_type_number_t count{HOST_CPU_LOAD_INFO_COUNT};

    if (const auto status = host_statistics(
        mach_host_self(),
        HOST_CPU_LOAD_INFO,
        reinterpret_cast<host_info_t>(&data),
        &count
    ); status != KERN_SUCCESS)
        throw error::StacktraceError<std::system_error>{static_cast<macos::Error>(status)};

    const auto ticks = static_cast<double>(error::guard(unix::expected([] {
        return sysconf(_SC_CLK_TCK);
    })));

    return CPUTime{
        .user = data.cpu_ticks[CPU_STATE_USER] / ticks,
        .system = data.cpu_ticks[CPU_STATE_SYSTEM] / ticks,
        .idle = data.cpu_ticks[CPU_STATE_IDLE] / ticks
    };
#endif
}

zero::os::stat::MemoryStat zero::os::stat::memory() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);

    error::guard(windows::expected([&] {
        return GlobalMemoryStatusEx(&status);
    }));

    return MemoryStat{
        .total = status.ullTotalPhys,
        .used = status.ullTotalPhys - status.ullAvailPhys,
        .available = status.ullAvailPhys,
        .free = status.ullAvailPhys,
        .usedPercent = static_cast<double>(status.dwMemoryLoad)
    };
#elifdef __linux__
    const auto memory = linux::procfs::memory();

    MemoryStat stat;

    stat.total = memory.memoryTotal * 1024;
    stat.free = memory.memoryFree * 1024;

    const auto buffers = memory.buffers * 1024;
    const auto cached = memory.cached * 1024;
    const auto reclaimable = stat.free + buffers + cached;

    // A kernel never reports these values, they come from a virtualized /proc/meminfo (e.g. lxcfs).
    if (stat.total == 0 || reclaimable > stat.total)
        throw error::StacktraceError<std::runtime_error>{
            fmt::format(
                "Inconsistent /proc/meminfo: total {}, free {}, buffers {}, cached {}",
                stat.total,
                stat.free,
                buffers,
                cached
            )
        };

    stat.used = stat.total - reclaimable;
    stat.usedPercent = static_cast<double>(stat.used) / static_cast<double>(stat.total) * 100.0;

    if (const auto &available = memory.memoryAvailable) {
        stat.available = *available * 1024;
        return stat;
    }

    stat.available = cached + stat.free;
    return stat;
#elifdef __APPLE__
    vm_statistics_data_t data{};
    mach_msg_type_number_t count{HOST_VM_INFO_COUNT};

    if (const auto status = host_statistics(
        mach_host_self(),
        HOST_VM_INFO,
        reinterpret_cast<host_info_t>(&data),
        &count
    ); status != KERN_SUCCESS)
        throw error::StacktraceError<std::system_error>{static_cast<macos::Error>(status)};

    std::uint64_t total{};
    auto size = sizeof(total);

    error::guard(unix::expected([&] {
        std::array mib{CTL_HW, HW_MEMSIZE};
        return sysctl(mib.data(), mib.size(), &total, &size, nullptr, 0);
    }));

    MemoryStat stat;

    stat.total = total;
    stat.available = (data.inactive_count + data.free_count) * vm_kernel_page_size;
    stat.free = data.free_count * vm_kernel_page_size;
    stat.used = stat.total - stat.available;
    stat.usedPercent = static_cast<double>(stat.used) / static_cast<double>(stat.total) * 100.0;

    return stat;
#endif
}

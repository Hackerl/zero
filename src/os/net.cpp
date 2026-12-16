#include <zero/os/net.h>
#include <zero/error.h>

#ifdef _WIN32
#include <memory>
#include <cassert>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <zero/strings.h>
#elifdef __linux__
#include <cstring>
#include <net/if.h>
#include <ifaddrs.h>
#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <zero/defer.h>
#include <zero/os/unix/error.h>
#ifdef __ANDROID__
#include <unistd.h>
#include <zero/os/resource.h>
#endif
#elifdef __APPLE__
#include <cstring>
#include <net/if.h>
#include <ifaddrs.h>
#include <arpa/inet.h>
#include <net/if_dl.h>
#include <zero/defer.h>
#include <zero/os/unix/error.h>
#endif

std::string zero::os::net::stringify(const std::span<const std::byte, 4> ip) {
    std::array<char, INET_ADDRSTRLEN> address{};

    if (!inet_ntop(AF_INET, ip.data(), address.data(), address.size())) {
#ifdef _WIN32
        throw error::StacktraceError<std::system_error>{WSAGetLastError(), std::system_category()};
#else
        throw error::StacktraceError<std::system_error>{errno, std::system_category()};
#endif
    }

    return address.data();
}

std::string zero::os::net::stringify(const std::span<const std::byte, 16> ip) {
    std::array<char, INET6_ADDRSTRLEN> address{};

    if (!inet_ntop(AF_INET6, ip.data(), address.data(), address.size())) {
#ifdef _WIN32
        throw error::StacktraceError<std::system_error>{WSAGetLastError(), std::system_category()};
#else
        throw error::StacktraceError<std::system_error>{errno, std::system_category()};
#endif
    }

    return address.data();
}

std::expected<zero::os::net::IPv4, std::error_code> zero::os::net::parseIPv4(const std::string &str) {
    IPv4 ipv4{};

    const auto result = inet_pton(AF_INET, str.c_str(), ipv4.data());

    // 0 means the string is not a valid address, -1 means a system error.
    if (result == 0)
        return std::unexpected{ParseIPError::InvalidAddress};

    if (result < 0) {
#ifdef _WIN32
        return std::unexpected{std::error_code{WSAGetLastError(), std::system_category()}};
#else
        return std::unexpected{std::error_code{errno, std::system_category()}};
#endif
    }

    return ipv4;
}

std::expected<zero::os::net::IPv6, std::error_code> zero::os::net::parseIPv6(const std::string &str) {
    IPv6 ipv6{};

    const auto result = inet_pton(AF_INET6, str.c_str(), ipv6.data());

    // 0 means the string is not a valid address, -1 means a system error.
    if (result == 0)
        return std::unexpected{ParseIPError::InvalidAddress};

    if (result < 0) {
#ifdef _WIN32
        return std::unexpected{std::error_code{WSAGetLastError(), std::system_category()}};
#else
        return std::unexpected{std::error_code{errno, std::system_category()}};
#endif
    }

    return ipv6;
}

std::expected<zero::os::net::IP, std::error_code> zero::os::net::parseIP(const std::string &str) {
    if (const auto result = parseIPv4(str))
        return *result;

    return parseIPv6(str);
}

std::map<std::string, zero::os::net::Interface> zero::os::net::interfaces() {
#ifdef _WIN32
    ULONG size{10240};
    auto buffer = std::make_unique<std::byte[]>(size);

    while (true) {
        const auto result = GetAdaptersAddresses(
            AF_UNSPEC,
            0,
            nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.get()),
            &size
        );

        if (result == ERROR_SUCCESS)
            break;

        // There is no adapter at all.
        if (result == ERROR_NO_DATA)
            return {};

        if (result != ERROR_BUFFER_OVERFLOW)
            throw error::StacktraceError<std::system_error>{static_cast<int>(result), std::system_category()};

        buffer = std::make_unique<std::byte[]>(size);
    }

    std::map<std::string, Interface> interfaces;

    for (auto adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES *>(buffer.get()); adapter;
         adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp)
            continue;

        if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;

        std::array<WCHAR, NDIS_IF_MAX_STRING_SIZE + 1> buf{};

        if (const auto result = ConvertInterfaceLuidToNameW(&adapter->Luid, buf.data(), buf.size());
            result != ERROR_SUCCESS)
            throw error::StacktraceError<std::system_error>{static_cast<int>(result), std::system_category()};

        const auto name = error::guard(strings::encode(buf.data()));

        std::vector<Address> addresses;

        for (const auto *addr = adapter->FirstUnicastAddress; addr; addr = addr->Next) {
            switch (addr->Address.lpSockaddr->sa_family) {
            case AF_INET: {
                IfAddress4 address;

                std::memcpy(
                    address.ip.data(),
                    &reinterpret_cast<const sockaddr_in *>(addr->Address.lpSockaddr)->sin_addr,
                    4
                );

                address.prefix = addr->OnLinkPrefixLength;
                addresses.emplace_back(address);
                break;
            }

            case AF_INET6: {
                IfAddress6 address;

                std::memcpy(
                    address.ip.data(),
                    &reinterpret_cast<const sockaddr_in6 *>(addr->Address.lpSockaddr)->sin6_addr,
                    16
                );

                address.prefix = addr->OnLinkPrefixLength;
                addresses.emplace_back(address);
                break;
            }

            default:
                break;
            }
        }

        interfaces.emplace(
            name,
            Interface{
                .name = name,
                .mac = {
                    reinterpret_cast<const std::byte *>(adapter->PhysicalAddress),
                    reinterpret_cast<const std::byte *>(adapter->PhysicalAddress) + adapter->PhysicalAddressLength
                },
                .addresses = std::move(addresses)
            }
        );
    }

    return interfaces;
#elif defined(__linux__) || defined(__APPLE__)
    ifaddrs *addr{};

    error::guard(unix::expected([&] {
        return getifaddrs(&addr);
    }));
    Z_DEFER(freeifaddrs(addr));

    std::map<std::string, Interface> interfaces;

    for (const auto *p = addr; p; p = p->ifa_next) {
        if (!(p->ifa_flags & IFF_UP && p->ifa_flags & IFF_RUNNING))
            continue;

        if (p->ifa_flags & IFF_LOOPBACK)
            continue;

        if (!p->ifa_addr)
            continue;

        auto &[name, mac, addresses] = interfaces[p->ifa_name];
        name = p->ifa_name;

        switch (p->ifa_addr->sa_family) {
        case AF_INET: {
            IfAddress4 address;

            std::memcpy(address.ip.data(), &reinterpret_cast<const sockaddr_in *>(p->ifa_addr)->sin_addr, 4);

            // The netmask may be null, e.g. for point-to-point interfaces, the prefix is 0 then.
            IPv4 mask{};

            if (const auto *netmask = p->ifa_netmask)
                std::memcpy(mask.data(), &reinterpret_cast<const sockaddr_in *>(netmask)->sin_addr, 4);

            std::uint8_t prefix{0};

            for (auto b: mask) {
                while (std::to_integer<int>(b)) {
                    if (std::to_integer<int>(b & std::byte{1}))
                        ++prefix;

                    b >>= 1;
                }
            }

            address.prefix = prefix;
            addresses.emplace_back(address);
            break;
        }

        case AF_INET6: {
            IfAddress6 address;
            std::memcpy(address.ip.data(), &reinterpret_cast<const sockaddr_in6 *>(p->ifa_addr)->sin6_addr, 16);

            IPv6 mask{};

            if (const auto *netmask = p->ifa_netmask)
                std::memcpy(mask.data(), &reinterpret_cast<const sockaddr_in6 *>(netmask)->sin6_addr, 16);

            std::uint8_t prefix{0};

            for (auto b: mask) {
                while (std::to_integer<int>(b)) {
                    if (std::to_integer<int>(b & std::byte{1}))
                        ++prefix;

                    b >>= 1;
                }
            }

            address.prefix = prefix;
            addresses.emplace_back(address);
            break;
        }

#ifdef __APPLE__
        case AF_LINK: {
            const auto address = reinterpret_cast<const sockaddr_dl *>(p->ifa_addr);

            mac.assign(
                reinterpret_cast<const std::byte *>(LLADDR(address)),
                reinterpret_cast<const std::byte *>(LLADDR(address)) + address->sdl_alen
            );

            break;
        }
#else
        case AF_PACKET: {
            const auto address = reinterpret_cast<const sockaddr_ll *>(p->ifa_addr);

            mac.assign(
                reinterpret_cast<const std::byte *>(address->sll_addr),
                reinterpret_cast<const std::byte *>(address->sll_addr) + address->sll_halen
            );

            break;
        }
#endif

        default:
            break;
        }
    }

#ifdef __ANDROID__
    Resource resource{
        error::guard(unix::expected([&] {
            return socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_IP);
        }))
    };

    for (auto &[name, mac, addresses]: interfaces | std::views::values) {
        ifreq request{};

        request.ifr_addr.sa_family = AF_INET;
        std::strncpy(request.ifr_name, name.c_str(), IFNAMSIZ);

        error::guard(unix::expected([&] {
            return ioctl(*resource, SIOCGIFHWADDR, &request);
        }));

        mac.assign(
            reinterpret_cast<const std::byte *>(request.ifr_hwaddr.sa_data),
            reinterpret_cast<const std::byte *>(request.ifr_hwaddr.sa_data) + 6
        );
    }
#endif

    return interfaces;
#else
#error "unsupported platform"
#endif
}

Z_DEFINE_ERROR_CATEGORY_INSTANCE(zero::os::net::ParseIPError)

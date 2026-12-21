#ifndef ZERO_OS_H
#define ZERO_OS_H

#include "resource.h"

namespace zero::os {
    std::string hostname();

#ifndef _WIN32
    Z_DEFINE_ERROR_CODE(
        GetUsernameError,
        "zero::os::username",
        NoSuchEntry, "No such entry"
    )
#endif

    std::expected<std::string, std::error_code> username();

    // Both ends are not inheritable; call setInheritable(true) on the one a child process should get.
    // On Windows both ends are synchronous, the same as pipe(false, false).
    std::pair<IOResource, IOResource> pipe();

#ifdef _WIN32
    // Anonymous pipes on Windows do not support overlapped, so named pipes are used to simulate it. An overlapped end
    // must be read or written with an OVERLAPPED structure, which IOResource does not pass, so only ask for it when the
    // end is given to an asynchronous runtime such as libuv.
    std::pair<IOResource, IOResource> pipe(bool readerOverlapped, bool writerOverlapped);
#endif
}

#ifndef _WIN32
Z_DECLARE_ERROR_CODE(zero::os::GetUsernameError)
#endif

#endif //ZERO_OS_H

# os — OS Abstractions

Headers:
- `#include <zero/os/os.h>` — hostname, username, pipe
- `#include <zero/os/process.h>` — process management
- `#include <zero/os/net.h>` — network interfaces
- `#include <zero/os/stat.h>` — system CPU/memory stats
- `#include <zero/os/resource.h>` — RAII OS handles

Namespaces: `zero::os`, `zero::os::process`, `zero::os::net`, `zero::os::stat`

---

## System Utilities (`os.h`)

```cpp
std::string host = zero::os::hostname();   // throws on failure
auto user = zero::os::username();          // expected<string, error_code>

// Create a pipe (read end, write end)
auto [reader, writer] = zero::os::pipe(); // throws on failure
```

On Windows, the pipe uses named pipes so that an end can be overlapped. `pipe()` makes both ends synchronous; `pipe(readerOverlapped, writerOverlapped)` makes the chosen ends overlapped, for handing them to an asynchronous runtime such as libuv. `IOResource` reads and writes without an `OVERLAPPED` structure, so do not use it on an overlapped end. This overload exists only on Windows.

**Inheritance:** descriptors and handles that zero creates are not inheritable (`FD_CLOEXEC` on POSIX), including both ends of `pipe()` and the result of `duplicate()`. To pass one to a child process, call `setInheritable(true)` or `duplicate(true)` and give it to `Command::inheritedResource`. The standard streams set with `Command::Stdio` need nothing: `spawn` hands the child its own copy. Files opened through `std::fstream`, which `filesystem::read`, `filesystem::write` and the log `FileSink` use, are an exception, since the standard library cannot open them close-on-exec.

---

## Resource / IOResource (`resource.h`)

`Resource` is a RAII wrapper around an OS handle (file descriptor on Unix, `HANDLE` on Windows).

All `Resource` methods throw on failure — these operations have no expected failure modes when the handle is valid.

```cpp
zero::os::Resource r = ...;
Resource::duplicateFrom(fd); // static: duplicate a native handle into a new owned Resource
r.get();             // Native — underlying handle
r.valid();           // bool
r.duplicate();       // Resource (throws on failure)
r.isInheritable();   // bool (throws on failure)
r.setInheritable(true);
r.close();           // void (throws on failure)
auto fd = r.release(); // release ownership
```

`IOResource` extends `Resource` with `IReader`, `IWriter`, `ICloseable`, `ISeekable`, `IFileDescriptor`. Unlike `Resource::close()`, `IOResource::close()` implements `ICloseable` and returns `expected<void, error_code>`. `ICloseable::close()` returns `expected` because higher-level closeable types (e.g. TLS) may produce expected errors during shutdown. `Resource::close()` does not implement `ICloseable` — any failure closing a raw OS handle indicates a programming error (e.g. `EBADF`) or an extreme system-level condition (e.g. `EIO`), never an expected runtime condition, so errors are thrown as exceptions. Signal interruption is handled internally; per POSIX, if `close` is interrupted by a signal the file descriptor is already closed and this is not treated as an error.

The destructor calls `close()`, so a failure there throws out of a destructor and terminates the process. This is intentional: `close()` only fails in rare cases (`EBADF` means the caller wrapped an invalid descriptor; `EIO`/`ENOSPC`/`EDQUOT` only show up on NFS-like filesystems), and crashing surfaces the problem instead of hiding it. A caller that needs to handle the failure should call `close()` explicitly and catch the exception. The handle is already invalidated by then, so the destructor does not close it a second time. Move assignment closes the handle the target previously held.

---

## Process Management (`process.h`)

> iOS builds define `ZERO_PROCESS_PARTIAL_API` — only `currentProcessID()` is available.

### Querying Processes

```cpp
using namespace zero::os::process;

// Current process
Process me = self(); // throws

// Open by PID
auto proc = open(1234); // expected<Process, error_code>

// List all PIDs
std::list<ID> pids = all(); // throws
```

### Process Information

```cpp
proc->pid();        // ID
proc->ppid();       // expected<ID, error_code>
proc->name();       // expected<string, error_code>
proc->exe();        // expected<path, error_code>
proc->cwd();        // expected<path, error_code>
proc->cmdline();    // expected<vector<string>, error_code>
proc->envs();       // expected<map<string,string>, error_code>
proc->startTime();  // expected<time_point, error_code>
proc->cpu();        // expected<CPUTime{user,system}, error_code>
proc->memory();     // expected<MemoryStat{rss,vms}, error_code>
proc->io();         // expected<IOStat{readBytes,writeBytes}, error_code>
proc->user();       // expected<string, error_code>
proc->kill();       // expected<void, error_code>
```

### Spawning Processes

`Command` is a builder that configures how a child process is launched.

```cpp
using namespace zero::os::process;

// Simple run-and-wait
auto status = Command{"/usr/bin/ls"}
    .arg("-la")
    .currentDirectory("/tmp")
    .status();

// Capture output — output() defaults stdin to null, stdout and stderr to piped
auto out = Command{"/usr/bin/echo"}
    .arg("hello")
    .output();
// out->status, out->out (vector<byte>), out->err

// Full control via ChildProcess
auto child = Command{"/path/to/prog"}
    .arg("--flag")
    .env("KEY", "VALUE")
    .stdInput(Command::Stdio::piped())
    .stdOutput(Command::Stdio::piped())
    .spawn();

if (child) {
    child->stdInput()->write(input_data);
    child->stdInput()->close();
    auto bytes = child->stdOutput()->readAll();
    ExitStatus es = child->wait();
    es.success(); // bool
    es.code();    // optional<int>
}
```

`Stdio` factory methods: `null()`, `inherit()`, `piped()`, `piped(parentOverlapped, childOverlapped)`, `from(IOResource)`.

On Windows, `piped()` makes both ends of the pipe synchronous. `piped(parentOverlapped, childOverlapped)` chooses whether the parent's end and the child's end are overlapped. Ask for an overlapped child end only when the child reads its stdio with overlapped I/O. This overload exists only on Windows.

**POSIX-only options:** `setSID()`, `arg0(name)`, `processGroup(pgid)`, `uid(uid)`, `gid(gid)`, `groups(gids)`, `preExec(f)`.

**Dropping privileges:** `uid(uid)` without `groups(gids)` clears the child's supplementary groups, so a child of root does not stay in group 0. Call `groups(gids)` to give the child a specific list instead. Without the privilege to change the groups (`CAP_SETGID`), they are left as they are.

**`preExec` callback:** it runs in the child process after `fork` and before `exec`. In a multithreaded program the child may only call async-signal-safe functions, so the callback must not allocate or take locks. It must not throw. Report a failure by returning an error whose category is `std::system_category()`, and `spawn` returns it to the caller. An exception unwinds out of `spawn` inside the child, which then runs the caller's code as a second parent while the parent sees a successful `exec`.

**Windows-only options:** `creationFlags(DWORD)`, `showWindow(WORD)`, `rawAttribute(attr, value, size)`, `rawArgs(string)`.

**Environment variable names on Windows** are case-insensitive: `env("path", "...")` overrides an inherited `PATH` instead of adding a second variable. Do not set or remove the same variable under different spellings on one `Command` (for example `env("Path", a)` and `env("PATH", b)`): the settings of a `Command` are kept case-sensitively and applied in the byte order of their names, so the result does not depend on the order of the calls.

**Inherited resources:** on POSIX, resources passed with `inheritedResource` / `inheritedResources` must have a descriptor greater than 2, because the child's descriptors 0 to 2 are set up by `Stdio`; a debug build asserts this. Descriptors that `spawn` creates internally are moved above 2 even when the parent has closed its own stdin, stdout or stderr.

**`SIGCHLD` on POSIX:** the process module reaps children with `waitpid`, so `SIGCHLD` must not be set to `SIG_IGN` and the handler must not use `SA_NOCLDWAIT`. In both cases the kernel reaps a child by itself, and `waitpid` fails with `ECHILD`, so `wait`, `tryWait` and everything built on them cannot report the exit status. `spawn` can also throw `ECHILD` from its own cleanup when `exec` fails. Restore the default disposition (`SIG_DFL`) or install a handler without `SA_NOCLDWAIT` before using this module.

**Scripts without `#!` on POSIX:** an executable script whose first line is not `#!` is not guaranteed to run. When `setSID()`, `uid()`, `gid()`, `groups()` or `preExec()` is set, `spawn` forks and calls `execvp`, which on glibc falls back to running the script with `/bin/sh`. Otherwise `spawn` calls `posix_spawnp`, which does not fall back, and on musl neither does. In those cases `spawn` fails with `ENOEXEC`. Give the script a `#!` line, or run it through `Command{"/bin/sh"}.arg(path)`.

**Windows command line escaping:** `arg` escapes with the rules of `CommandLineToArgvW`, which is what programs using the C runtime expect. A program that parses its command line with other rules may interpret an escaped argument differently. `cmd.exe` is the common case, also when it runs a batch file (`.bat`, `.cmd`): `\"` does not escape a quote for it, so the quote can end early and `&`, `|`, `<`, `>` and `^` are then interpreted, and `%VAR%` is expanded even inside quotes. An untrusted argument can run arbitrary commands this way, so do not pass untrusted input to such a program with `arg`. Escape the arguments yourself according to its rules and pass them with `rawArgs`: the command line is then the program, which the library still escapes, followed by this string as is. `rawArgs` takes precedence over `arg` and `args`, do not use them together.

### PseudoConsole (PTY)

```cpp
auto pty = PseudoConsole::make(/*rows=*/24, /*cols=*/80);
if (pty) {
    pty->resize(40, 120);
    auto child = pty->spawn(Command{"/bin/bash"});
    auto &master = pty->master(); // IOResource for reading/writing PTY
}
```

On Windows, `make(rows, cols, true)` makes both ends of `master()` overlapped, for handing them to an asynchronous runtime such as libuv. The default is synchronous. The ends given to the pseudo console are always synchronous, as `CreatePseudoConsole` requires.

`spawn` takes over the child's standard streams and redirects all three to the pseudo console. On POSIX it also installs its own `preExec` to make the pseudo console the controlling terminal. The `Command` passed in must not set `stdInput`, `stdOutput`, `stdError` or, on POSIX, `preExec`: such a setting would be overwritten, and a debug build asserts this.

---

## Network Interfaces (`net.h`)

```cpp
auto ifaces = zero::os::net::interfaces(); // map<string, Interface> — throws

for (auto &[name, iface] : ifaces) {
    // iface.mac, iface.addresses (vector<Address>)
    for (auto &addr : iface.addresses) {
        // std::visit to handle IfAddress4 or IfAddress6
    }
}
```

On Windows a machine without any network adapter gives an empty map. On Unix an address whose netmask is missing (for example on a point-to-point interface) gets a prefix length of 0.

IP type aliases: `IPv4 = std::array<std::byte, 4>`, `IPv6 = std::array<std::byte, 16>`, `IP = std::variant<IPv4, IPv6>`.

Constants: `LocalhostIPv4`, `BroadcastIPv4`, `UnspecifiedIPv4`, `LocalhostIPv6`, `UnspecifiedIPv6`.

`stringify(span<byte,4>)` → dotted-decimal; `stringify(span<byte,16>)` → colon-hex.

---

## System Statistics (`stat.h`)

```cpp
auto cpu = zero::os::stat::cpu();       // CPUTime{user, system, idle} — throws
auto mem = zero::os::stat::memory();    // MemoryStat{total, used, available, free, usedPercent} — throws
```

On Linux, `memory()` throws `std::runtime_error` when `/proc/meminfo` is inconsistent (total is 0, or free + buffers + cached exceeds total), which a virtualized `/proc` such as lxcfs can produce.

---

## Notes

- `self()`, `all()`, `hostname()`, `pipe()`, `interfaces()`, `cpu()`, `memory()` all throw on failure (they return the result type directly, not `expected`). Use them where failure is truly exceptional.
- `open(pid)` returns `expected` because targeting an arbitrary PID is a routine fallible operation.
- Process information methods on `Process` all return `expected` — platform APIs for these can fail (e.g., permission denied).

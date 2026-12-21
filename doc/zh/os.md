# os — OS 抽象

头文件：
- `#include <zero/os/os.h>` — 主机名、用户名、管道
- `#include <zero/os/process.h>` — 进程管理
- `#include <zero/os/net.h>` — 网络接口
- `#include <zero/os/stat.h>` — 系统 CPU/内存统计
- `#include <zero/os/resource.h>` — RAII OS 句柄

命名空间：`zero::os`、`zero::os::process`、`zero::os::net`、`zero::os::stat`

---

## 系统工具 (`os.h`)

```cpp
std::string host = zero::os::hostname();   // 失败时抛异常
auto user = zero::os::username();          // expected<string, error_code>

// 创建管道（读端，写端）
auto [reader, writer] = zero::os::pipe(); // 失败时抛异常
```

在 Windows 上，管道使用命名管道实现，以便某一端可以是重叠（overlapped）的。`pipe()` 的两端都是同步的；`pipe(readerOverlapped, writerOverlapped)` 让指定的一端为重叠句柄，用于交给 libuv 等异步运行时。`IOResource` 读写时不传 `OVERLAPPED` 结构，不要用它读写重叠的一端。这个重载只在 Windows 上提供。

**继承：** zero 创建的描述符和句柄默认不可继承（POSIX 上设置 `FD_CLOEXEC`），包括 `pipe()` 的两端和 `duplicate()` 的结果。要传给子进程，先调用 `setInheritable(true)` 或 `duplicate(true)`，再交给 `Command::inheritedResource`。通过 `Command::Stdio` 设置的标准流不需要处理，`spawn` 会给子进程单独的副本。例外是通过 `std::fstream` 打开的文件，标准库无法以 close-on-exec 方式打开它们，`filesystem::read`、`filesystem::write` 和日志的 `FileSink` 都用到了它。

---

## Resource / IOResource (`resource.h`)

`Resource` 是对 OS 句柄的 RAII 封装（Unix 上为文件描述符，Windows 上为 `HANDLE`）。

`Resource` 的所有方法失败时均抛异常——只要句柄有效，这些操作在正常情况下不会失败。

```cpp
zero::os::Resource r = ...;
Resource::duplicateFrom(fd); // 静态方法：复制原生句柄，返回独立的新 Resource（原句柄不受影响）
r.get();                  // Native——底层句柄
r.valid();                // bool
r.duplicate();            // Resource（失败时抛异常）
r.isInheritable();        // bool（失败时抛异常）
r.setInheritable(true);
r.close();                // void（失败时抛异常）
auto fd = r.release();    // 释放所有权
```

`IOResource` 在 `Resource` 基础上实现了 `IReader`、`IWriter`、`ICloseable`、`ISeekable`、`IFileDescriptor`。与 `Resource::close()` 不同，`IOResource::close()` 实现了 `ICloseable` 接口，返回 `expected<void, error_code>`。`ICloseable::close()` 返回 `expected` 是因为该接口是抽象的，上层实现（如 TLS）在关闭时可能产生预期内的错误。`Resource::close()` 不实现 `ICloseable`——关闭原生 OS 句柄时发生的任何失败均属于代码错误（如 `EBADF`）或极端的系统级错误（如 `EIO`），而非预期的运行时状况，因此以异常形式抛出。信号打断已在内部处理：根据 POSIX 标准，`close` 被信号打断时文件描述符已关闭，不视为错误。

析构函数会调用 `close()`，所以它在析构函数中失败时，异常会逃出析构函数并终止进程。这是有意为之：`close()` 只在少数情况下失败（`EBADF` 表示调用方包装了无效的描述符；`EIO`/`ENOSPC`/`EDQUOT` 只会出现在类似 NFS 的文件系统上），崩溃能暴露问题，而不是把它藏起来。需要处理失败的调用方应显式调用 `close()` 并捕获异常。此时句柄已经失效，析构函数不会再次关闭它。移动赋值会先关闭目标对象原先持有的句柄。

---

## 进程管理 (`process.h`)

> iOS 构建会定义 `ZERO_PROCESS_PARTIAL_API`，仅 `currentProcessID()` 可用。

### 查询进程

```cpp
using namespace zero::os::process;

// 当前进程
Process me = self(); // 失败时抛异常

// 按 PID 打开
auto proc = open(1234); // expected<Process, error_code>

// 列出所有 PID
std::list<ID> pids = all(); // 失败时抛异常
```

### 进程信息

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

### 启动进程

`Command` 是一个构建器，用于配置子进程的启动方式。

```cpp
using namespace zero::os::process;

// 运行并等待
auto status = Command{"/usr/bin/ls"}
    .arg("-la")
    .currentDirectory("/tmp")
    .status();

// 捕获输出——output() 默认将 stdin 设为 null，stdout 和 stderr 设为 piped
auto out = Command{"/usr/bin/echo"}
    .arg("hello")
    .output();
// out->status、out->out（vector<byte>）、out->err

// 完整控制（通过 ChildProcess）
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

`Stdio` 工厂方法：`null()`、`inherit()`、`piped()`、`piped(parentOverlapped, childOverlapped)`、`from(IOResource)`。

在 Windows 上，`piped()` 的两端都是同步的。`piped(parentOverlapped, childOverlapped)` 分别指定父进程一端和子进程一端是否为重叠句柄。只有子进程用重叠 I/O 读写标准流时，才让子进程一端为重叠句柄。这个重载只在 Windows 上提供。

**仅 POSIX：** `setSID()`、`arg0(name)`、`processGroup(pgid)`、`uid(uid)`、`gid(gid)`、`groups(gids)`、`preExec(f)`。

**降权：** 只设置 `uid(uid)` 而没有设置 `groups(gids)` 时，子进程的附加组会被清空，root 的子进程不会留在组 0 里。要给子进程指定附加组，就调用 `groups(gids)`。没有修改附加组的权限（`CAP_SETGID`）时，附加组保持不变。

**`preExec` 回调：** 它在子进程里、`fork` 之后 `exec` 之前运行。多线程程序中，子进程只能调用 async-signal-safe 函数，所以回调不能分配内存，也不能加锁。回调不能抛异常。出错时返回 category 为 `std::system_category()` 的错误，`spawn` 会把它返回给调用方。异常会在子进程里沿栈展开出 `spawn`，子进程随后把调用方的代码当作第二个父进程继续运行，而父进程看到的是 `exec` 成功。

**仅 Windows：** `creationFlags(DWORD)`、`showWindow(WORD)`、`rawAttribute(attr, value, size)`、`rawArgs(string)`。

**Windows 上的环境变量名**不区分大小写：`env("path", "...")` 会覆盖继承来的 `PATH`，而不是再添加一个变量。不要在同一个 `Command` 上用不同的大小写设置或删除同一个变量（例如 `env("Path", a)` 和 `env("PATH", b)`）：`Command` 自己保存的设置区分大小写，应用时按名字的字节序，结果与调用顺序无关。

**继承的资源：** 在 POSIX 上，用 `inheritedResource` / `inheritedResources` 传入的资源，其描述符必须大于 2，因为子进程的 0 到 2 号描述符由 `Stdio` 设置；调试构建会对此断言。`spawn` 内部创建的描述符，即使父进程关闭了自己的 stdin、stdout 或 stderr，也会被移到 2 号以上。

**POSIX 上的 `SIGCHLD`：** process 模块用 `waitpid` 回收子进程，所以 `SIGCHLD` 不能设为 `SIG_IGN`，处理函数也不能带 `SA_NOCLDWAIT`。这两种情况下内核会自己回收子进程，`waitpid` 返回 `ECHILD`，`wait`、`tryWait` 以及基于它们的接口都拿不到退出状态。`exec` 失败时，`spawn` 自己的清理路径也可能抛出 `ECHILD`。使用本模块之前，请恢复默认处理（`SIG_DFL`），或者安装不带 `SA_NOCLDWAIT` 的处理函数。

**POSIX 上没有 `#!` 的脚本：** 第一行不是 `#!` 的可执行脚本不保证能运行。设置了 `setSID()`、`uid()`、`gid()`、`groups()` 或 `preExec()` 时，`spawn` 会 fork 后调用 `execvp`，glibc 的 `execvp` 会退回用 `/bin/sh` 执行该脚本。其他情况下 `spawn` 调用 `posix_spawnp`，它不会退回；musl 上两者都不会退回。这些情况下 `spawn` 返回 `ENOEXEC` 错误。请给脚本加上 `#!` 行，或者通过 `Command{"/bin/sh"}.arg(path)` 运行它。

**Windows 命令行转义：** `arg` 按 `CommandLineToArgvW` 的规则转义，这是使用 C 运行库解析命令行的程序所期望的。用其他规则解析命令行的程序，可能会以不同的方式理解已转义的参数。常见的是 `cmd.exe`，执行批处理文件（`.bat`、`.cmd`）时也一样：`\"` 对它不是引号转义，引号可能提前闭合，之后的 `&`、`|`、`<`、`>`、`^` 会被解释，`%VAR%` 即使在引号内也会被展开。不可信的参数可以借此执行任意命令，所以不要用 `arg` 向这类程序传递不可信的输入。请自行按目标程序的规则转义，再用 `rawArgs` 传递：此时命令行是程序名（仍由库转义）加上这个字符串原样拼接。`rawArgs` 的优先级高于 `arg` 和 `args`，不要同时使用。

### PseudoConsole（伪终端）

```cpp
auto pty = PseudoConsole::make(/*rows=*/24, /*cols=*/80);
if (pty) {
    pty->resize(40, 120);
    auto child = pty->spawn(Command{"/bin/bash"});
    auto &master = pty->master(); // 用于读写 PTY 的 IOResource
}
```

在 Windows 上，`make(rows, cols, true)` 让 `master()` 的两端都是重叠句柄，用于交给 libuv 等异步运行时，默认是同步的。交给伪终端的两端始终是同步的，这是 `CreatePseudoConsole` 的要求。

`spawn` 会接管子进程的标准流，把三个都重定向到伪终端。在 POSIX 上，它还会安装自己的 `preExec`，让伪终端成为控制终端。传入的 `Command` 不能设置 `stdInput`、`stdOutput`、`stdError`，在 POSIX 上也不能设置 `preExec`：这些设置会被覆盖，调试构建会对此断言。

---

## 网络接口 (`net.h`)

```cpp
auto ifaces = zero::os::net::interfaces(); // map<string, Interface>，失败时抛异常

for (auto &[name, iface] : ifaces) {
    // iface.mac、iface.addresses（vector<Address>）
    for (auto &addr : iface.addresses) {
        // std::visit 处理 IfAddress4 或 IfAddress6
    }
}
```

在 Windows 上，没有任何网络适配器时返回空 map。在 Unix 上，缺少网络掩码的地址（例如点对点接口）前缀长度为 0。

IP 类型别名：`IPv4 = std::array<std::byte, 4>`、`IPv6 = std::array<std::byte, 16>`、`IP = std::variant<IPv4, IPv6>`。

常量：`LocalhostIPv4`、`BroadcastIPv4`、`UnspecifiedIPv4`、`LocalhostIPv6`、`UnspecifiedIPv6`。

`stringify(span<byte,4>)` → 点分十进制；`stringify(span<byte,16>)` → 冒号十六进制。

---

## 系统统计 (`stat.h`)

```cpp
auto cpu = zero::os::stat::cpu();     // CPUTime{user, system, idle}，失败时抛异常
auto mem = zero::os::stat::memory();  // MemoryStat{total, used, available, free, usedPercent}，失败时抛异常
```

在 Linux 上，`/proc/meminfo` 的内容不一致时（total 为 0，或 free + buffers + cached 超过 total），`memory()` 会抛出 `std::runtime_error`，虚拟化的 `/proc`（如 lxcfs）可能出现这种情况。

---

## 注意事项

- `self()`、`all()`、`hostname()`、`pipe()`、`interfaces()`、`cpu()`、`memory()` 在失败时抛异常（直接返回结果类型，而非 `expected`）。适用于失败属于真正异常情况的场景。
- `open(pid)` 返回 `expected`，因为对任意 PID 的操作是常规的可失败操作。
- `Process` 上的进程信息方法均返回 `expected`——平台 API 可能因权限不足等原因失败。

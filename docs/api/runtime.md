# API Reference: Cross-Platform OS Abstraction, ABI, Memory & Telemetry (`src/runtime/arch/`, `mem/`, `telemetry/`)

## Cross-Platform OS Abstraction (`OsAPI.hpp`)

All OS-level virtual memory, threading, futex synchronization, timers, process management, shared memory, and console output calls are unified under **`namespace OsAPI`**, implemented by **`src/runtime/arch/win64/OsAPIWin64*.cpp`** on Windows x64 and **`src/runtime/arch/gnulinux64/OsAPIGnuLinux64*.cpp`** on GNU/Linux x86_64:

### 1. Virtual Memory, NUMA Allocation & Guard Pages
* **`void* OsAPI::AllocNumaPages(size_t SizeBytes, uint8_t PreferredNumaNode)`**
  * **Usage:** Allocates page-aligned memory pinned to `PreferredNumaNode` (`VirtualAllocExNuma` on Windows; `mmap` + `SYS_mbind` `MPOL_PREFERRED` on GNU/Linux).
* **`bool OsAPI::ProtectPages(void* Address, size_t SizeBytes, PageProtect Protection)`**
  * **Usage:** Applies hardware page permissions (`PageProtect::NoAccess`, `PageProtect::ReadWrite`, or `PageProtect::Guard`) via `VirtualProtect` on Windows or `mprotect` on GNU/Linux.
* **`void OsAPI::FreePages(void* Address, size_t SizeBytes)`**
  * **Usage:** Releases virtual pages (`VirtualFree` on Windows; `munmap` on GNU/Linux).

### 2. Fatal Guard Traps & Immediate Process Exit
* **`bool OsAPI::InstallFatalGuardHandler(FatalGuardHandlerFn Handler)`**
  * **Usage:** Registers the process-wide hardware guard trap (`AddVectoredExceptionHandler` on Windows; `sigaction(SIGSEGV)` with a 64 KB `sigaltstack` on GNU/Linux) that invokes `Handler(FaultAddress)` when a task overflows into a guard page.
* **`[[noreturn]] void OsAPI::TerminateProcessImmediate(uint32_t ExitCode)`**
  * **Usage:** Terminates the process immediately via direct kernel syscall (`NtTerminateProcess` on Windows; `SYS_exit_group` on GNU/Linux) without touching user-mode stack frames or DLL/CRT teardown.

### 3. NUMA Topology & Pinned Worker Threads
* **`uint32_t OsAPI::GetPopulatedNumaNodes(uint8_t* OutNodeIds, uint32_t MaxNodes)`**
  * **Usage:** Discovers active NUMA node IDs (`GetNumaNodeProcessorMaskEx` on Windows; `/sys/devices/system/node/node<N>/cpulist` on GNU/Linux).
* **`OsHandle OsAPI::SpawnPinnedWorkerThread(ThreadEntryFn Entry, void* Argument, uint8_t NumaNodeId, uint32_t LocalWorkerIndex)`**
  * **Usage:** Spawns an OS worker thread, installs per-thread alternate signal stacks on Linux, and pins it to a logical CPU core within `NumaNodeId` (`SetThreadGroupAffinity` on Windows; `pthread_setaffinity_np` on GNU/Linux).
* **`void OsAPI::JoinAndCloseThread(OsHandle ThreadHandle)` / `YieldHardwareThread()` / `SleepMilliseconds(uint32_t Milliseconds)`**
  * **Usage:** Joins worker threads on shutdown, yields hardware threads (`SwitchToThread` / `sched_yield`), and sleeps OS threads outside task contexts (`Sleep` / `nanosleep`).

### 4. Sub-Microsecond Worker Parking & High-Resolution Timers
* **`void OsAPI::FutexWait32(volatile uint32_t* Address, uint32_t ExpectedValue, uint32_t TimeoutMs)` / `FutexWakeOne32(...)` / `FutexWakeAll32(...)`**
  * **Usage:** Parks and wakes idle worker threads in sub-microsecond time (`WaitOnAddress` / `WakeByAddress*` on Windows; `SYS_futex` `FUTEX_WAIT_PRIVATE` / `FUTEX_WAKE_PRIVATE` on GNU/Linux).
* **`uint64_t OsAPI::GetMonotonicMicroseconds()`**
  * **Usage:** Returns monotonic elapsed microseconds (`QueryPerformanceCounter` on Windows; `clock_gettime(CLOCK_MONOTONIC)` on GNU/Linux).
* **`OsHandle OsAPI::CreateHighResTimer()` / `bool WaitHighResTimer(OsHandle TimerHandle, uint32_t IntervalUs)` / `void CloseOsHandle(OsHandle Handle)`**
  * **Usage:** Creates and waits on high-resolution watchdog timers (`CreateWaitableTimerExW` on Windows; `timerfd_create` on GNU/Linux).

### 5. Process Groups, Shared Memory & Unbuffered Console
* **`uint32_t OsAPI::ParseCommandLineGroupId()` / `OsHandle CreateProcessGroupSupervisor()` / `OsHandle SpawnChildGroupProcess(...)` / `bool WaitChildProcess(...)`**
  * **Usage:** Cross-platform process-group primitives powering `ProcessGroupManager` (`CreateJobObjectW` + `CreateProcessW` on Windows; `fork`/`execv` + `PR_SET_PDEATHSIG(SIGKILL)` on GNU/Linux).
* **`bool OsAPI::OpenOrCreateSharedMemory(const char* Name, size_t SizeBytes, SharedMemoryRegion* OutRegion)` / `void CloseSharedMemory(SharedMemoryRegion* Region, const char* UnlinkNameOrNull)`**
  * **Usage:** Maps named cross-process shared memory (`CreateFileMappingW` + `MapViewOfFile` on Windows; `shm_open` + `ftruncate` + `mmap` on GNU/Linux).
* **`void OsAPI::WriteStdOut(const char* Text, uint32_t Length)`**
  * **Usage:** Unbuffered stdout write (`WriteFile` on Windows; `write(STDOUT_FILENO, ...)` on GNU/Linux).

---

## Entry Point Shim, Assembly Switch & ABI (`EntryPoint.hpp`, `switch_*.S`, `ExceptionABI.hpp`, `Win32ABI.hpp`)

* **`EntryPoint.hpp` (`mainCRTStartup` / `main()` Bridge)**
  * **Usage:** Include at the top of executable entry files (`Main.cpp`, `examples/*.cpp`, `docs/guide/step*.cpp`). On Windows (`-nostdlib -Wl,-e,mainCRTStartup`), `mainCRTStartup()` is the direct PE entry point; on GNU/Linux, `EntryPoint.hpp` defines `__stdcall` as empty, provides an inline `__main()` stub, and forwards standard `int main()` directly into `mainCRTStartup()`.
* **`extern "C" void OsAPI::switch_context(void* FromContext, void* ToContext)`**
  * **Usage:** Low-level x86-64 assembly context switch called by `SchedulerEngine::YieldCurrentTask()`.
  * **Windows x64 (`win64/switch_win64.S`):** Saves/restores callee-saved GPRs (`rbx`, `rbp`, `rdi`, `rsi`, `r12`–`r15`), `xmm6`–`xmm15`, `MXCSR`, and Windows TEB stack bounds (`gs:[0x08]`, `gs:[0x10]`, `gs:[0x1478]`), resuming via `ret` (Intel CET compatible).
  * **GNU/Linux x86_64 (`gnulinux64/switch_gnulinux64.S`):** Saves/restores System V AMD64 callee-saved GPRs (`rbx`, `rbp`, `r12`–`r15`), `MXCSR`, and x87 FPU control word (`xmm0`–`xmm15` are volatile in System V ABI).
* **`Win32ABI.hpp`**
  * **Usage:** Declares direct `__declspec(dllimport)` IAT bindings for `kernel32.dll`, `ntdll.dll`, and `synchronization.dll` on Windows without `<windows.h>`.
* **`ExceptionAbi::GetThreadGlobalsNoCache()` / `SwapTaskExceptionState(CxaExceptionGlobals* Outgoing, const CxaExceptionGlobals* Incoming)` / `IsCurrentlyUnwinding()`**
  * **Usage:** Preserves Itanium C++ ABI thread-local exception state (`__cxa_get_globals()`) across task switches on both Windows and GNU/Linux so C++ `try`/`throw`/`catch` blocks survive cross-core work-stealing.

---

## Hardware-Guarded Heap, Zero-CRT Stubs & Console Telemetry (`SlabAllocator.cpp`, `CrtStubs.cpp`, `ConsoleLogger.hpp`)

* **`void* malloc(size_t Size)` / `void free(void* Ptr)` / `void* realloc(void* Ptr, size_t NewSize)`**
  * **Usage:** Drop-in guarded heap symbols backed by `OsAPI::AllocNumaPages` with a **16 KB two-tier hardware tail guard (`12 KB Guard` + `4 KB NoAccess`)**. Right-aligns user allocations against the guard boundary so any out-of-bounds write faults immediately (`0x57AC0F10` on Windows / `0x10` on Linux). Enforces per-task ownership (`OwnerTask`), traps double-frees (`0xBADC0DE` / `0xDE`), and flips freed pages to `NoAccess` to catch use-after-free accesses immediately.
* **`operator new` / `operator new[]` / `operator delete` / `operator delete[]`**
  * **Usage:** Global C++ allocation and deallocation overloads (including sized-deallocation and `std::nothrow` variants) forwarding directly to the hardware-guarded `malloc` / `free` implementation.
* **`CrtStubs.cpp` (`memset`, `memcpy`, `memcmp`, `strlen`, `strcmp`, `strncmp`, `strchr`, `strtoul`, `pthread_mutex_*`, `abort`)**
  * **Usage:** Freestanding C/runtime symbols required by GCC and `libsupc++` under `-nostdlib` on Windows.
* **`ConsoleLogger::Initialize()` / `WriteText(const char* Text)` / `WriteUInt64(uint64_t Value)` / `WriteClusterTelemetry(NumaCluster* Cluster)`**
  * **Usage:** Cross-platform unbuffered console output formatter wrapping `OsAPI::WriteStdOut`. Call `WriteClusterTelemetry(&g_Cluster)` after `StopAllNodes()` to print per-worker switch counts, preempts, deferred preempts, and `RDTSC` nanosecond latencies.

Previous: **[CSP Channels & Synchronization](sync.md)** | Back to **[API Index](README.md)**

# Runtime Subsystem Internals

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

For the repository directory tree and documentation index, see **[docs/ARCHITECTURE.md](ARCHITECTURE.md)**.

---

## 1. Cross-Platform OS Abstraction & ABI (`src/runtime/arch/`)
See **[docs/api/runtime.md](api/runtime.md)** for full API usage details.

* **`OsAPI.hpp` & `EntryPoint.hpp`:** Isolates all OS primitives (NUMA page allocation, page protection, fatal guard traps, CPU affinity, futex parking, monotonic clocks, high-resolution timers, child processes, shared memory, and stdout) behind a unified C++20 interface, while `EntryPoint.hpp` bridges Windows `-nostdlib` (`mainCRTStartup`) and GNU/Linux (`main()`).
* **Windows x64 Backend (`src/runtime/arch/win64/`):**
  * **`Win32ABI.hpp`:** Declares direct `__declspec(dllimport)` IAT bindings for `kernel32.dll`, `ntdll.dll`, and `synchronization.dll` without `<windows.h>`.
  * **`switch_win64.S`:** Saves/restores Windows callee-saved GPRs (`rbx`, `rbp`, `rdi`, `rsi`, `r12`–`r15`), `xmm6`–`xmm15`, `MXCSR`, and TEB stack limits (`gs:[0x08]`, `gs:[0x10]`, `gs:[0x1478]`), resuming via `ret` (compatible with Intel CET / Windows Shadow Stacks).
  * **`OsAPIWin64*.cpp`:** Implements `VirtualAllocExNuma`, `VirtualProtect`, Vectored Exception Handling + `NtTerminateProcess`, `SetThreadGroupAffinity`, `WaitOnAddress`, `CreateWaitableTimerExW`, Job Objects (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`), and `CreateFileMappingW`.
* **GNU/Linux x86_64 Backend (`src/runtime/arch/gnulinux64/`):**
  * **`switch_gnulinux64.S`:** Saves/restores System V AMD64 callee-saved GPRs (`rbx`, `rbp`, `r12`–`r15`), `MXCSR`, and x87 FPU control word (`xmm0`–`xmm15` are volatile in System V ABI).
  * **`OsAPIGnuLinux64*.cpp`:** Implements `mmap` + `SYS_mbind` (`MPOL_PREFERRED`), `mprotect`, `SIGSEGV` + `sigaltstack` + `SYS_exit_group`, `/sys/devices/system/node` topology parsing + `pthread_setaffinity_np`, `SYS_futex`, `timerfd_create`, `fork`/`execv` + `PR_SET_PDEATHSIG(SIGKILL)`, and `shm_open`.
* **`ExceptionABI.hpp`:** Swaps Itanium C++ ABI thread-local exception state (`__cxa_get_globals()` `CaughtExceptions` and `UncaughtExceptions`) across context switches on both Windows and GNU/Linux so tasks can throw, yield/sleep mid-`catch` across work-stealing cores, and rethrow safely.

---

## 2. Zero-CRT Memory & Fault Guards (`src/runtime/mem/`)
See **[docs/api/runtime.md](api/runtime.md)** for full API usage details.

* **`SlabAllocator.cpp`:** Overrides `malloc`, `free`, `realloc`, and global C++ `operator new` / `operator delete` using `OsAPI::AllocNumaPages` terminated by a **16 KB hardware guard zone (`12 KB Guard` + `4 KB NoAccess`)**. User pointers are right-aligned against the guard boundary so buffer overflows trap immediately (`0x57AC0F10` on Windows / `0x10` on Linux). Each allocation records `OwnerTask` and an atomic `Magic` header (`0x51AB51ABU` ↔ `0xF3EEF3EEU`) on a dedicated metadata page that traps cross-task frees or double-frees (`0xBADC0DE` / `0xDE`) and locks freed payload pages to `NoAccess` to trap use-after-free accesses immediately.
* **`CrtStubs.cpp`:** Provides freestanding `memset`, `memcpy`, `memcmp`, string helpers, and atomic spinlock replacements for MinGW-w64 `pthread_mutex_*` hooks under `-nostdlib`.

---

## 3. Scheduler, Watchdog & NUMA Cluster (`src/runtime/core/`)
See **[docs/SCHEDULER_TOPOLOGY.md](SCHEDULER_TOPOLOGY.md)** for the three-tier ownership diagram and **[docs/api/core.md](api/core.md)** / **[docs/api/queues.md](api/queues.md)** for method references.

* **`TaskAndWorker.hpp/.cpp`:** Aligns `TaskContext` and `WorkerControl` to 64-byte cache lines to eliminate false sharing. Each task stack is allocated via `OsAPI::AllocNumaPages` with a **16 KB two-tier guard zone** (`4 KB NoAccess` floor + `12 KB Guard` tripwire) and initialized with an ABI-appropriate entry frame (`296 B` on Windows x64, `72 B` on System V AMD64).
* **`SchedulerExecution.cpp` & `SchedulerBootstrap.cpp`:** Tracks `PreemptDisabled` per task (preserving nested critical sections across cross-core steals) and `InContextSwitch` per worker. Resolves `WorkerControl*` in ~0.5 ns via TEB TLS on Windows and `thread_local` on Linux, and parks idle workers on `OsAPI::FutexWait32`.
* **`TriangularQueue.hpp/.cpp` & `SchedulingDiscipline.hpp/.cpp`:** Combines a lock-free MPSC `InboxHead` with an O(1) 64-bit bitmap `PriorityQueueStorage`. Supports non-blocking `TrySteal()` and runtime policy hot-swapping across `TriangularDiscipline` (expanding prefix sweep `[0]`, `[0..1]`, `[0..2]`, ...), `StrictPriorityDiscipline`, and `RoundRobinDiscipline`.

---

## 4. CSP Channels & Synchronization (`src/runtime/sync/`)
See **[docs/COMMUNICATION.md](COMMUNICATION.md)** for visual diagrams and **[docs/api/sync.md](api/sync.md)** for full method references.

* **`TaskChannel*`:** Bounded power-of-2 Vyukov MPMC ring buffers using per-slot sequence numbers. Blocked senders and receivers park via epoch-guarded `WakeTaskForEpoch` calls executed outside `WaitQueueBusy`.
* **`ChannelSelect::WaitAny`:** Stack-allocates a `SelectTicket` and `ReceiverWaitNode` array to multiplex up to 16 heterogeneous `TaskChannel` instances without heap allocation.

---

## 5. Hardware-Isolated Process Groups & Shared-Memory IPC (`src/runtime/ipc/`)
See **[docs/api/ipc.md](api/ipc.md)** for full API usage details.

* **`ProcessGroup.hpp/.cpp`:** Self-launches isolated child instances of the executable (`--group=<N>`) managed via Windows Job Objects or Linux `PR_SET_PDEATHSIG(SIGKILL)` for automatic cleanup on parent exit.
* **`SharedRingChannel.hpp`:** Maps a pointer-free Vyukov MPMC ring buffer across process boundaries via `OsAPI::OpenOrCreateSharedMemory`.

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

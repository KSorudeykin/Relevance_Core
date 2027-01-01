# Relevance Core  - Cross-Platform Zero-CRT NUMA Cooperative-Preemptive User-Space Runtime

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](LICENSE)
[![Windows x64 Zero-CRT CI](https://github.com/KSorudeykin/Relevance_Core/actions/workflows/ci-windows.yml/badge.svg)](https://github.com/KSorudeykin/Relevance_Core/actions/workflows/ci-windows.yml)
[![GNU/Linux x86_64 CI](https://github.com/KSorudeykin/Relevance_Core/actions/workflows/ci-gnulinux.yml/badge.svg)](https://github.com/KSorudeykin/Relevance_Core/actions/workflows/ci-gnulinux.yml)
[![Tutorial Guide CI](https://github.com/KSorudeykin/Relevance_Core/actions/workflows/ci-guide.yml/badge.svg)](https://github.com/KSorudeykin/Relevance_Core/actions/workflows/ci-guide.yml)

A dependency-free, Zero-CRT (`-nostdlib` on Windows) C++20 and x86-64 assembly user-space task runtime for **Windows x64** and **GNU/Linux x86_64**. Unified behind a clean **`OsAPI`** abstraction layer (`src/runtime/arch/OsAPI.hpp`), it combines **NUMA-pinned worker threads**, **CET-safe cooperative safepoint preemption**, **lock-free Vyukov MPMC CSP channels**, **cross-core C++ exception migration**, **hardware-isolated process groups**, **zero-MPI HPC cluster networking (`NetRingChannel` with RDMA / `io_uring` `SQPOLL` / Winsock2 `RIO`)**, and **hardware `RDTSC` nanosecond telemetry**.

* **Editor & IDE setup:** See **[docs/VSCODIUM_SETUP.md](docs/VSCODIUM_SETUP.md)** to configure VSCodium with `clangd`, `.clang-format`, `.clang-tidy`, and GDB debugging.
* **Build targets & verified benchmarks:** See **[docs/BUILD_AND_BENCHMARKS.md](docs/BUILD_AND_BENCHMARKS.md)** for prerequisites, all 32 automated verification targets, and `RDTSC` telemetry outputs.
* **New to the framework?** Follow the **[19-Step Cross-Platform Guide](docs/guide/README.md)** (from entry boot to `ChannelSelect`, custom scheduling disciplines, process-group isolation, and hardware-guarded heap safety).
* **API & method usage:** See **[docs/api/README.md](docs/api/README.md)** for full class method references across core, queues, sync, IPC, and runtime modules.
* **Scheduler topology:** See **[docs/SCHEDULER_TOPOLOGY.md](docs/SCHEDULER_TOPOLOGY.md)** for how `NumaCluster`, `SchedulerEngine`, and per-worker run queues divide work.
* **Inter-task & cross-process communication:** See **[docs/COMMUNICATION.md](docs/COMMUNICATION.md)** for channels, multiplexing, mutexes, atomics, preemption guards, and process groups.
* **Architecture, subsystems & code style:** See **[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)** for repository layout, **[docs/SUBSYSTEMS.md](docs/SUBSYSTEMS.md)** for subsystem design, **[docs/BENCHMARKS_TELEMETRY.md](docs/BENCHMARKS_TELEMETRY.md)** for benchmark phase definitions, and **[docs/CODE_STYLE.md](docs/CODE_STYLE.md)** for C++20 formatting and naming conventions.

---

## Key Highlights

* **Unified Cross-Platform OS Layer (`OsAPI`):**
  * **Windows x64 (`src/runtime/arch/win64/`):** 100% Zero-CRT (`-nostdlib`, `-Wl,-e,mainCRTStartup`), binding directly to `kernel32.dll`, `ntdll.dll`, `synchronization.dll`, and `ws2_32.dll` (`VirtualAllocExNuma`, `MEM_LARGE_PAGES`, `WaitOnAddress`, `CreateWaitableTimerExW`, `CreateJobObjectW`, `CreateFileMappingW`, `NtTerminateProcess`, and Winsock2 Registered I/O `RIO` rings).
  * **GNU/Linux x86_64 (`src/runtime/arch/gnulinux64/`):** Direct POSIX/Linux backend using `mmap` + `SYS_mbind`, `MAP_HUGETLB`, `mprotect`, `SYS_futex`, `timerfd_create`, `sigaltstack` + `SIGSEGV`, `fork`/`execv` + `PR_SET_PDEATHSIG`, `shm_open`, dynamic `dlopen("libibverbs.so.1")` InfiniBand/RoCEv2 RDMA Queue Pairs, and `io_uring` `SQPOLL` fixed-buffer rings.
* **Zero-MPI Distributed 1,000+ Node HPC Cluster Transport (`NetRingChannel<T>`):** Scales from 2 to 1,024 nodes using **2D Cartesian Torus (`Px x Py`) tile decomposition**, **4-way (`North`, `South`, `East`, `West`) overlapped halo exchanges**, **two-level local-sweep Pressure-Poisson projection**, and **$\mathcal{O}(\log_2 N)$ Binomial Tree reductions** over hardware RDMA, `io_uring` `SQPOLL`, or Winsock2 `RIO`.
* **CET-Safe x64 Context Switching (`switch_win64.S` & `switch_gnulinux64.S`):** Preserves ABI-specific callee-saved registers, `MXCSR`, and Windows TEB stack bounds (`gs:[0x08]`, `gs:[0x10]`, `gs:[0x1478]`) via standard `ret` without `SuspendThread` or `NtContinue`.
* **Cross-Core C++ Exception Migration (`ExceptionABI.hpp`):** Swaps Itanium C++ ABI thread-local exception state (`__cxa_get_globals()`) across context switches so tasks can throw, sleep mid-`catch` across work-stealing cores, and rethrow safely on both OSes.
* **Cooperative Safepoint Preemption:** High-resolution watchdog timer signals an L1 flag; tasks yield cleanly at `SchedulerEngine::Safepoint()` checkpoints (~0.5 ns fast path) or optional `-finstrument-functions` prologues while honoring per-task `PreemptDisabled` and active C++ stack unwinding.
* **Hardware-Guarded Stack & Heap Safety:** Both task stacks and heap allocations (`malloc`/`free`/`realloc` and `operator new`/`delete`) are backed by NUMA-local pages with a **16 KB two-tier guard zone (`4 KB NoAccess` + `12 KB Guard`)** trapped by VEH (`0x57AC0F10` on Windows) or `SIGSEGV` + `sigaltstack` (on Linux), plus per-task ownership checks, `Magic` double-free traps (`0xBADC0DE`), and immediate `NoAccess` quarantine on `free()`.
* **Automated Process-Group Isolation & Shared-Memory IPC:** `ProcessGroupManager` spawns hardware-isolated child processes (`CR3` page-table isolation) bound to a Windows Job Object or Linux `PR_SET_PDEATHSIG(SIGKILL)` and bridges them via `SharedRingChannel<T, N>`.
* **Lock-Free CSP Channels & Multiplexing:** Bounded Vyukov MPMC ring buffers (`TaskChannel<T, N>`) supporting `Send`, `Receive`, `TrySend`, `TryReceive`, `TaskMutex`, and multi-channel `ChannelSelect::WaitAny`.
* **Runtime Discipline Hot-Swapping:** Dynamically switches between `TriangularDiscipline`, `StrictPriorityDiscipline`, and `RoundRobinDiscipline` mid-flight across NUMA nodes.

---

## Quick Verification

* **Windows x64 (32 Targets):** `.\scripts\win64\verify_all.ps1`
* **GNU/Linux x86_64 (32 Targets):** `bash ./scripts/gnulinux64/verify_all.sh`

See **[docs/BUILD_AND_BENCHMARKS.md](docs/BUILD_AND_BENCHMARKS.md)** for individual build commands, examples, fault-guard traps, and full benchmark telemetry.

---

## License

Copyright (c) 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](LICENSE).

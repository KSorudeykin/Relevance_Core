# Runtime Architecture & Core Structure

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

For internal implementation details of each runtime module, see **[docs/SUBSYSTEMS.md](SUBSYSTEMS.md)**.  
For examples, test suites, build scripts, and CI workflows, see **[docs/EXAMPLES_AND_TESTS.md](EXAMPLES_AND_TESTS.md)**.  
For full per-method usage details across all subsystems, see **[docs/api/README.md](api/README.md)**.

---

## Core Runtime Directory Structure (`src/runtime/`)

```text
Relevance_Core/
├── docs/
│   ├── api/
│   │   ├── README.md                           # Subsystem API & method usage reference index
│   │   ├── core.md                             # NumaCluster & SchedulerEngine method reference
│   │   ├── ipc.md                              # ProcessGroupManager, SharedRingChannel, & NetRingChannel API
│   │   ├── queues.md                           # TaskContext, WorkerControl, Queues, & Watchdog API
│   │   ├── runtime.md                          # ABI, context switch, SlabAllocator, & telemetry API
│   │   └── sync.md                             # TaskChannel, ChannelSelect, & TaskMutex API
│   ├── guide/
│   │   ├── README.md                           # 19-Step Cross-Platform Guide index
│   │   └── step01.md/.cpp .. step19.md/.cpp    # 19 standalone, runnable step-by-step tutorials
│   ├── ARCHITECTURE.md                         # Core runtime layout & documentation map
│   ├── BENCHMARKS_TELEMETRY.md                 # Three-phase benchmark suite & RDTSC telemetry reference
│   ├── BUILD_AND_BENCHMARKS.md                 # Build targets, 32-target verification, & benchmark results
│   ├── CODE_STYLE.md                           # Kirill Sorudeykin's C++20 formatting & naming conventions
│   ├── COMMUNICATION.md                        # Inter-task & cross-process communication mechanisms
│   ├── EXAMPLES_AND_TESTS.md                   # Examples, tests, build scripts, & CI directory structure
│   ├── SCHEDULER_TOPOLOGY.md                   # Three-tier process, NUMA node, & worker hierarchy
│   ├── SUBSYSTEMS.md                           # Internal design of OsAPI, memory, scheduler, sync, & IPC
│   └── VSCODIUM_SETUP.md                       # VSCodium + clangd + GDB setup & workspace configuration
└── src/
    └── runtime/
        ├── arch/
        │   ├── EntryPoint.hpp                  # Cross-platform mainCRTStartup / main() entry shim
        │   ├── ExceptionABI.hpp                # Itanium C++ ABI TLS exception state swapper
        │   ├── OsAPI.hpp                       # Unified Windows x64 & GNU/Linux x86_64 OS interface
        │   ├── win64/
        │   │   ├── OsAPIWin64Ipc.cpp           # Win32 Job Objects, CreateProcessW, & CreateFileMappingW
        │   │   ├── OsAPIWin64Memory.cpp        # VirtualAllocExNuma, MemLargePages, VEH, & NtTerminateProcess
        │   │   ├── OsAPIWin64Net.cpp           # Non-blocking Winsock2 TCP cluster transport (1024 backlog)
        │   │   ├── OsAPIWin64RioOps.cpp        # Zero-syscall Winsock2 RIO send/receive & CQ polling
        │   │   ├── OsAPIWin64RioSetup.cpp      # Winsock2 RIO extension loader & buffer ring setup/teardown
        │   │   ├── OsAPIWin64Sync.cpp          # WaitOnAddress, WakeByAddress, QPC, & CreateWaitableTimerExW
        │   │   ├── OsAPIWin64Thread.cpp        # NUMA discovery, SetThreadGroupAffinity, & WriteFile
        │   │   ├── switch_win64.S              # Windows x64 ABI context switch (GPRs + XMM6-15 + TEB)
        │   │   ├── Win32ABI.hpp                # Direct kernel32/ntdll/synchronization DLL IAT bindings
        │   │   ├── Win32NetABI.hpp             # Direct ws2_32.dll & RIO extension table IAT bindings
        │   │   └── Win64NetInternal.hpp        # Internal Win64 RIO ring state & inline socket helpers
        │   └── gnulinux64/
        │       ├── GnuLinuxNetInternal.hpp     # Internal GNU/Linux io_uring & RDMA ring helpers
        │       ├── GnuLinuxRdmaABI.hpp         # Dynamic libibverbs (InfiniBand / RoCEv2) ABI structs
        │       ├── OsAPIGnuLinux64IoUringOps.cpp       # Zero-syscall RDMA & io_uring SQE/CQ polling
        │       ├── OsAPIGnuLinux64IoUringSetup.cpp     # RDMA-first + io_uring SQPOLL ring setup & teardown
        │       ├── OsAPIGnuLinux64Ipc.cpp      # fork/execv + PR_SET_PDEATHSIG & shm_open shared memory
        │       ├── OsAPIGnuLinux64Memory.cpp   # mmap + SYS_mbind, MAP_HUGETLB, & SIGSEGV + sigaltstack
        │       ├── OsAPIGnuLinux64Net.cpp      # Non-blocking POSIX TCP cluster transport (1024 backlog)
        │       ├── OsAPIGnuLinux64RdmaHandshake.cpp    # Out-of-band TCP QP handshake & RESET->INIT->RTR->RTS
        │       ├── OsAPIGnuLinux64RdmaInit.cpp # Dynamic dlopen(libibverbs.so.1) loader & QP/MR cleanup
        │       ├── OsAPIGnuLinux64RdmaOps.cpp  # Zero-syscall ibv_post_send, ibv_post_recv, & ibv_poll_cq
        │       ├── OsAPIGnuLinux64Sync.cpp     # SYS_futex parking, CLOCK_MONOTONIC, & timerfd
        │       ├── OsAPIGnuLinux64Thread.cpp   # /sys/devices/system/node discovery & pthread affinity
        │       └── switch_gnulinux64.S         # System V AMD64 ABI context switch (GPRs + MXCSR/x87 CW)
        ├── core/
        │   ├── NumaCluster.hpp/.cpp            # Multi-node NUMA discovery & cluster-wide orchestration
        │   ├── SchedulerBootstrap.cpp          # TaskBootstrapEntry, guard registration, & fast TLS lookup
        │   ├── SchedulerEngine.hpp/.cpp        # Per-NUMA-node worker pool, futex idle loop, & stealing
        │   ├── SchedulerExecution.cpp          # Safepoint polling, TaskSleepUs, & YieldCurrentTask
        │   ├── SchedulingDiscipline.hpp/.cpp   # O(1) bitmap queue + Triangular/Strict/RoundRobin policies
        │   ├── TaskAndWorker.hpp/.cpp          # 64B-aligned TaskContext & WorkerControl blocks
        │   ├── TriangularQueue.hpp/.cpp        # Lock-free MPSC inbox + TTAS priority storage + TrySteal
        │   └── WatchdogWin64.hpp/.cpp + WatchdogPreemptWin64.cpp # High-resolution watchdog & RDTSC calibration
        ├── ipc/
        │   ├── BinomialTreeReduce.hpp          # Generic O(log2 N) binomial tree cluster all-reduce
        │   ├── CartesianTorusMesh.hpp/.cpp     # Reusable 2D Px x Py torus mesh & zero-syscall ring setup
        │   ├── NetRingChannel.hpp              # Zero-syscall async RDMA / io_uring / RIO cluster ring channel
        │   ├── ProcessGroup.hpp/.cpp           # Cross-platform isolated child process group spawner
        │   └── SharedRingChannel.hpp           # Cross-process shared-memory Vyukov MPMC ring buffer
        ├── mem/
        │   ├── CrtStubs.cpp                    # Zero-CRT memory/string helpers & pthread mutex spinlocks
        │   └── SlabAllocator.cpp               # Hardware-guarded NUMA page allocator + double-free guard
        ├── sync/
        │   ├── TaskChannel.hpp                 # Bounded lock-free MPMC CSP channel template
        │   ├── TaskChannelBlocking.inl         # Epoch-guarded blocking Send() and Receive()
        │   ├── TaskChannelQueue.inl            # FIFO sender/receiver waiter queues
        │   ├── TaskChannelSelect.inl           # Vyukov MPMC ring buffer & ChannelSelect registration
        │   ├── TaskMutex.cpp                   # Fast-path atomic CAS cooperative mutex
        │   └── TaskSync.hpp/.cpp               # ChannelRuntimeBridge & ChannelSelect::WaitAny()
        └── telemetry/
            ├── ConsoleLogger.hpp               # Unbuffered cross-platform console formatter
            └── SchedulerTelemetry.cpp        # RDTSC cycle-to-nanosecond telemetry aggregation
```

---

## Architecture Documentation Map

* **[VSCodium Setup Guide (`docs/VSCODIUM_SETUP.md`)](VSCODIUM_SETUP.md)** — Installing VSCodium, Open VSX `clangd` / GDB extensions, `compile_commands.json`, and formatting tasks.
* **[Code Style Guide (`docs/CODE_STYLE.md`)](CODE_STYLE.md)** — C++20 formatting, Allman braces, `PascalCase` + `this->` conventions, aligned declarations, and file structure rules.
* **[Examples, Tests & Tooling (`docs/EXAMPLES_AND_TESTS.md`)](EXAMPLES_AND_TESTS.md)** — Directory layout of `examples/`, `tests/`, `scripts/`, `.github/workflows/`, and `.vscode/`.
* **[Build Targets & Benchmarks (`docs/BUILD_AND_BENCHMARKS.md`)](BUILD_AND_BENCHMARKS.md)** — Prerequisites, CLI build matrix, 32-target verification commands, and verified benchmark telemetry.
* **[Subsystem Internals (`docs/SUBSYSTEMS.md`)](SUBSYSTEMS.md)** — Low-level design of the unified `OsAPI` abstraction, Win64 & System V AMD64 context switches, hardware-guarded memory allocator, NUMA scheduler, CSP channels, and cross-process/cluster IPC.
* **[Scheduler Topology (`docs/SCHEDULER_TOPOLOGY.md`)](SCHEDULER_TOPOLOGY.md)** — How scheduling responsibilities split across `NumaCluster`, `SchedulerEngine`, and per-worker `WorkerControl` blocks.
* **[Inter-Task & Cross-Process Communication (`docs/COMMUNICATION.md`)](COMMUNICATION.md)** — Visual schematics and decision guide for all synchronization and IPC patterns.
* **[Benchmarks & Telemetry (`docs/BENCHMARKS_TELEMETRY.md`)](BENCHMARKS_TELEMETRY.md)** — Three-phase stress suite specifications and `RDTSC` telemetry column reference.

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

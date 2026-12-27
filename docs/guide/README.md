# 19-Step Zero-CRT Scheduler Guide

[![License: Apache 2.0](https://shields.io)](../../LICENSE)

Each step below is a self-contained, runnable lesson with plain-English explanations, schematics, and full C++20 code covering every feature of the Zero-CRT Win64 NUMA Cooperative-Preemptive Scheduler.

## Curriculum

1. **[Step 01: Zero-CRT Boot & Console Output](step01.md)** — `mainCRTStartup`, `__main`, `ConsoleLogger`, and `Win32Abi::ExitProcess`.
2. **[Step 02: Booting `NumaCluster` & Running Your First Task](step02.md)** — Spawning NUMA-pinned worker threads and running a `TaskContext`.
3. **[Step 03: Running Multiple Concurrent Tasks](step03.md)** — Parallel task execution, work-stealing, and `WaitOnAddress` synchronization.
4. **[Step 04: Cooperative Preemption (`Safepoint`)](step04.md)** — Sharing 1 OS worker thread across CPU-bound loops via `SchedulerEngine::Safepoint()`.
5. **[Step 05: Non-Blocking Task Sleep (`TaskSleepUs`)](step05.md)** — Parking tasks on the high-resolution timer without stalling OS threads.
6. **[Step 06: Critical Sections & Preemption Guards](step06.md)** — Protecting multi-word updates with `DisablePreemption()` and `EnablePreemption()`.
7. **[Step 07: Cooperative Mutexes (`TaskMutex`)](step07.md)** — Fast-path atomic CAS locks that park contended tasks cooperatively instead of spinning.
8. **[Step 08: Lock-Free CSP Message Passing (`TaskChannel`)](step08.md)** — Passing typed messages with bounded Vyukov MPMC channels (`Send`, `Receive`, `Close`).
9. **[Step 09: Non-Blocking Channel Polling (`TrySend` & `TryReceive`)](step09.md)** — Dropping overflow frames and draining batches without parking.
10. **[Step 10: Multi-Channel Multiplexing (`ChannelSelect::WaitAny`)](step10.md)** — Waiting simultaneously on heterogeneous data and control channels.
11. **[Step 11: Cross-Core C++ Exception Migration](step11.md)** — Throwing, sleeping mid-`catch` across work-stealing cores, and rethrowing safely.
12. **[Step 12: Live Scheduling Discipline Hot-Swapping](step12.md)** — Switching between `StrictPriority`, `RoundRobin`, and `Triangular` policies mid-flight.
13. **[Step 13: Hardware `RDTSC` Telemetry](step13.md)** — Reading cycle-accurate nanosecond context-switch and work-steal metrics.
14. **[Step 14: Dynamic Quantum Tuning (`SetClusterQuantumUs`)](step14.md)** — Tightening or relaxing the watchdog time-slice quantum (`2000 µs` → `100 µs`) mid-flight.
15. **[Step 15: Explicit Worker Preemption (`RequestWorkerPreempt`)](step15.md)** — Immediately signaling a target worker's L1 preemption flag (~10 ns) from a supervisor task.
16. **[Step 16: Multi-Node NUMA Placement & Remote Work-Stealing](step16.md)** — Targeting tasks to specific NUMA nodes (`PreferredNumaNode`) and observing local vs. remote stealing.
17. **[Step 17: Writing a Custom Scheduling Discipline (`ISchedulingDiscipline`)](step17.md)** — Subclassing `ISchedulingDiscipline` (`OnActivate`, `OnEnqueue`, `SelectNext`) to build your own scheduler policy.
18. **[Step 18: Hardware-Isolated Process Groups (`ProcessGroupManager` & `SharedRingChannel`)](step18.md)** — Spawning Job-Object-managed child processes with hardware MMU isolation and cross-process shared-memory ring channels.
19. **[Step 19: Hardware-Guarded Dynamic Memory (`malloc` / `new` & `PAGE_NOACCESS` Quarantine)](step19.md)** — Using NUMA-local `VirtualAllocExNuma` heap allocations with `12 KB PAGE_GUARD` overflow tripwires, per-task ownership checks, and `PAGE_NOACCESS` use-after-free quarantine.

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../../LICENSE).

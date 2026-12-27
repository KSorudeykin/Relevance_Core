# API & Method Usage Reference

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../../LICENSE)

Complete usage documentation for every public class method, assembly routine, and Zero-CRT runtime symbol in the **Zero-CRT Win64 NUMA Cooperative-Preemptive User-Space Scheduler**, organized by subsystem.

## Subsystem API Modules

1. **[Cluster & Scheduler (`docs/api/core.md`)](core.md)** — `NumaCluster` and `SchedulerEngine` lifecycle, safepoints, preemption guards, and task sleep.
2. **[Tasks, Workers, Queues & Watchdog (`docs/api/queues.md`)](queues.md)** — `TaskContext`, `WorkerControl`, `TriangularRunQueue`, `ISchedulingDiscipline`, and `Watchdog`.
3. **[CSP Channels & Synchronization (`docs/api/sync.md`)](sync.md)** — `TaskChannel<T, N>`, `ChannelSelect::WaitAny`, and `TaskMutex`.
4. **[Architecture, Memory & Telemetry (`docs/api/runtime.md`)](runtime.md)** — `switch_context` x64 assembly, `ExceptionAbi`, `SlabAllocator`, `CrtStubs`, and `ConsoleLogger`.
5. **[Process Groups & Shared-Memory IPC (`docs/api/ipc.md`)](ipc.md)** — `ProcessGroupManager` and cross-process `SharedRingChannel<T, N>`.

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../../LICENSE).

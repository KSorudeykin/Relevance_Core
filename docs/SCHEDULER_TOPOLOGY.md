# Scheduler Hierarchy & Execution Topology

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

This document explains how scheduling responsibilities are divided across the **process**, **NUMA node**, and **OS worker thread** levels in the Zero-CRT Win64 runtime.

---

## Three-Tier Ownership Hierarchy

Rather than running one global locked queue or duplicating heavy timer threads on every core, the runtime splits scheduling into three cache-friendly tiers:

```mermaid
flowchart TD
    Cluster["NumaCluster (1 per process)"]
    Engine0["SchedulerEngine (NUMA Node 0)<br/>Owns 1 High-Res Watchdog + Local Stealing"]
    Engine1["SchedulerEngine (NUMA Node N)<br/>Owns 1 High-Res Watchdog + Local Stealing"]

    W0["Worker 0 (OS Thread → Core 0)<br/>WorkerControl[0] + TriangularRunQueue[0]"]
    W1["Worker 1 (OS Thread → Core 1)<br/>WorkerControl[1] + TriangularRunQueue[1]"]
    W2["Worker 2 (OS Thread → Core 2)<br/>WorkerControl[2] + TriangularRunQueue[2]"]
    W3["Worker 3 (OS Thread → Core 3)<br/>WorkerControl[3] + TriangularRunQueue[3]"]

    Cluster --> Engine0
    Cluster --> Engine1
    Engine0 --> W0
    Engine0 --> W1
    Engine1 --> W2
    Engine1 --> W3
```

---

## Responsibility Breakdown by Tier

| Tier | Component | Cardinality | Responsibilities |
| :--- | :--- | :--- | :--- |
| **1. Process Level** | `NumaCluster` | **1 per process** | Discovers populated NUMA nodes (`GetNumaNodeProcessorMaskEx`), routes new tasks to `PreferredNumaNode`, hot-swaps policies cluster-wide, and coordinates cross-node work-stealing (`TryStealFromRemoteNodes`). |
| **2. NUMA Node Level** | `SchedulerEngine` | **1 per NUMA node** | Manages all worker threads pinned to that NUMA node, runs **one** shared high-resolution `Watchdog` timer thread for the node, and coordinates same-node work-stealing (`TryStealFromLocalWorkers`). |
| **3. OS Thread Level** | `WorkerControl` + `TriangularRunQueue` | **1 per OS worker thread** | Executes the scheduling loop (`YieldCurrentTask` / `RunWorkerIdleLoop`), owns a private lock-free `InboxHead` + `PriorityQueueStorage`, tracks `CurrentTask`, holds its own L1 `PreemptRequested` byte, and maintains its own `SleepListHead`. |

---

## How Each Worker Thread Finds Its Control Block

1. **Process-Wide TLS Slot (`g_GlobalWorkerTlsSlot`):** Allocated once via `Win32Abi::TlsAlloc()` during `SchedulerEngine::Initialize()`.
2. **Thread-Local Binding:** When each OS worker thread starts (`WorkerThreadEntry`), it pins itself to its assigned logical core (`SetThreadGroupAffinity`) and stores its `&Workers[Index]` pointer into `g_GlobalWorkerTlsSlot`.
3. **Zero-Syscall Fast Lookup (`GetCurrentWorkerFromTls()`):** Any task running on that OS thread resolves its `WorkerControl*` directly from the Windows x64 Thread Environment Block (`gs:[0x1480 + Slot * 8]`) in two instructions—giving `SchedulerEngine::Safepoint()` ~0.5 ns fast-path overhead.

---

## Task Migration & Memory Model

* **Shared Virtual Address Space:** All workers and tasks inside a `NumaCluster` share one process address space, allowing tasks to pass pointers and communicate over `TaskChannel<T, N>` without copying.
* **NUMA Stack Locality:** Each `TaskContext` allocates its stack on `PreferredNumaNode` via `VirtualAllocExNuma`. When stolen by another worker (`TrySteal()`), the task migrates seamlessly while preserving its per-task `PreemptDisabled` guard counter and `ExceptionState` TLS globals.

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

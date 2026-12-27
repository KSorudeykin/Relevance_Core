# Inter-Task Communication

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

Tasks inside the same `NumaCluster` share one virtual address space and communicate with zero OS syscalls. When task groups require **hardware MMU page-table (`CR3`) isolation**, `ProcessGroupManager` spawns isolated child processes bound to a Windows Job Object and bridges them via a named shared-memory ring buffer (`SharedRingChannel<T, N>`).

---

## 1. Lock-Free Message Passing (`TaskChannel<ItemType, Capacity>`)

The primary and fastest way for tasks to exchange data is via **`TaskChannel<T, N>`**—a bounded, lock-free Vyukov MPMC (Multi-Producer, Multi-Consumer) ring buffer.

* **Cooperative Blocking (`Send` / `Receive`):** If a channel is full, `Send()` marks the calling task `Blocked` and yields its worker thread (~28 ns) until a receiver frees a slot. If empty, `Receive()` parks the task until an item arrives or `Close()` is called.
* **Non-Blocking Polling (`TrySend` / `TryReceive`):** Immediately returns `true` or `false` without parking—ideal for dropping stale frames or draining bursts in a tight loop.
* **Broadcast Shutdown (`Close`):** Wakes all blocked senders and receivers so pipelines shut down cleanly without sentinel-value hacks.

```text
[Producer] ──Send(data)──► [Channel] ──Receive(data)──► [Consumer]
```

---

## 2. Multi-Channel Multiplexing (`ChannelSelect::WaitAny`)

When a single consumer task needs to listen to multiple producers or separate **Data** and **Control/Timeout** channels simultaneously:

* Pass an array of up to **16 `IChannelSelectable*` channels** (even with different payload types) into `ChannelSelect::WaitAny(channels, count)`.
* It parks the task with **zero heap allocations** and returns the `0`-based index of the very first channel that receives data or closes.

```text
[Channel 0] ──┐
              ├──► [WaitAny()] ──► First Ready Index
[Channel 1] ──┘
```

---

## 3. Shared State with Cooperative Mutex (`TaskMutex`)

When tasks must mutate a shared data structure in place rather than passing messages:

* **`TaskMutex`** uses a single atomic compare-and-swap (`CAS`) on the uncontended fast path (~5 ns).
* If contended, it appends the calling task to a FIFO queue and **yields the OS worker thread** to other runnable tasks instead of burning CPU cycles spinning.

```text
┌────────┐
│ Task A │ ──Lock()──► [Shared Data] ──Unlock()────────────────────► [Done]
│ ────── │
│ Task B │ ──Lock()──► [Sleeps] ─────────────► [Take Ownership] ──► [Shared Data]
└────────┘
```

---

## 4. Lock-Free Atomics & Shared Pointers

Because all tasks inside a `NumaCluster` share one process address space:

* Tasks can pass pointers to pre-allocated buffers over a `TaskChannel<BufferPtr, N>` (zero-copy transfer) or coordinate counters/flags directly using compiler intrinsics (`__atomic_load_n`, `__atomic_store_n`, `__atomic_add_fetch`, `__atomic_compare_exchange_n`).

```text
[Fill Buffer] ──► [Send(&Buffer)] ──► [Read Buffer] ──► [Flag = 1]
```

---

## 5. Preemption Guards for Single-Worker Critical Updates (`DisablePreemption` / `EnablePreemption`)

* Calling `Engine->DisablePreemption()` prevents the current task from yielding at `Safepoint()` while performing multi-word updates on its current worker, and `EnablePreemption()` immediately yields if a preemption was deferred. *(Note: This prevents cooperative preemption on the current worker, whereas `TaskMutex` protects data across multiple parallel workers.)*

```text
[DisablePreemption] ──► [Critical Code] ──► [EnablePreemption]
```

---

## 6. Hardware-Isolated Process Groups (`ProcessGroupManager` + `SharedRingChannel<T, N>`)

When two task groups must be isolated by hardware MMU page tables so a fault in one group cannot corrupt or crash another:

* **`ProcessGroupManager`** self-launches child processes (`--group=<N>`) bound to a Windows Job Object (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`).
* **`SharedRingChannel<T, N>`** maps a pointer-free Vyukov MPMC ring buffer across processes via `CreateFileMappingW` + `MapViewOfFile`.

```text
[Process: Group 1] ──Send(pkt)──► [SharedRingChannel] ──Receive(pkt)──► [Process: Group 2]
```

---

## Quick Decision Guide

| **Pattern** | **Use This Primitive** | **Why** |
| :--- | :--- | :--- |
| **1-to-1 or M-to-N producer/consumer pipeline** | `TaskChannel<T, N>` (`Send` / `Receive`) | Lock-free ring buffer (~4.55M msgs/sec) with automatic cooperative parking. |
| **Worker listening to Data + Stop/Timeout signals** | `ChannelSelect::WaitAny()` | Zero-allocation multiplexing across up to 16 heterogeneous channels. |
| **Shared struct/map modified by multiple workers** | `TaskMutex` (`Lock` / `Unlock`) | Parks contended tasks cooperatively without starving other tasks on the core. |
| **Simple counters, flags, or completion signals** | `__atomic_*` intrinsics | Zero overhead, single-instruction hardware synchronization. |
| **Hardware MMU isolation between task groups** | `ProcessGroupManager` + `SharedRingChannel` | Separate virtual address spaces (`CR3`) with Job Object lifetime guarantees. |

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

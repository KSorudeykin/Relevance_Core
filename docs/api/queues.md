# API Reference: Tasks, Workers, Queues & Watchdog (`src/runtime/core/`)

## `TaskContext` (`TaskAndWorker.hpp`)

* **`void Initialize(uint32_t Id, uint8_t TaskPriority, uint8_t NumaNode, void (*Function)(void*), void* Argument, size_t StackSize)`**
  * **Usage:** Call before `SubmitTaskToNode()` to allocate a NUMA-local stack (plus a 16 KB `4 KB PAGE_NOACCESS` + `12 KB PAGE_GUARD` safety floor) and construct the initial x64 return frame pointing to `TaskBootstrapEntry`. Declare `TaskContext` in `static`/global memory.
* **`void Destroy()`**
  * **Usage:** Releases the task's `VirtualAlloc` stack memory. **Only call after `StopAllNodes()`** (or after confirming `State == TaskState::Finished` and `OnCpu == 0`).

---

## `WorkerControl` (`TaskAndWorker.hpp`)

* **`void Initialize(uint32_t Index, uint8_t NodeId, uint32_t TlsSlot, SchedulerEngine* Engine, TriangularRunQueue* Queue)`**
  * **Usage:** Initializes per-worker control state, `WorkerTelemetry`, and the embedded `IdleTask`, then registers `this` in the thread's TLS slot.
* **`void RequestPreempt()` / `bool ConsumePreempt()` / `void SignalWake()`**
  * **Usage:** Per-worker atomic primitives used by `SchedulerEngine` and `Watchdog` to flag preemptions, clear consumed flags atomically, and wake parked workers via `WakeByAddressSingle`.

---

## `TriangularRunQueue` (`TriangularQueue.hpp`)

* **`void Initialize(uint32_t PriorityCount, ISchedulingDiscipline* InitialDiscipline)`**
  * **Usage:** Resets the lock-free `InboxHead` and `PriorityQueueStorage`, then activates `InitialDiscipline`.
* **`void SetDiscipline(ISchedulingDiscipline* NewDiscipline)`**
  * **Usage:** Stages a lock-free discipline hot-swap applied on the owning worker's next `DequeueNext()` call.
* **`void Enqueue(TaskContext* Task)`**
  * **Usage:** Lock-free MPSC atomic CAS push onto `InboxHead` (safe to call concurrently from any producer or worker).
* **`TaskContext* DequeueNext(TaskContext* CurrentRunningTask)`**
  * **Usage:** Called by the owning worker to drain `InboxHead` in FIFO order and select the next task via the active `ISchedulingDiscipline`.
* **`TaskContext* TrySteal()`**
  * **Usage:** Non-blocking single-CAS work-stealing attempt (`nullptr` immediately if the victim worker is busy).
* **`bool HasPendingWork() const`**
  * **Usage:** Lock-free check indicating whether tasks exist in either `InboxHead` or `Storage.ReadyBitmap`.

---

## `ISchedulingDiscipline` & Built-In Policies (`SchedulingDiscipline.hpp`)

* **`PriorityQueueStorage::Reset(uint32_t PriorityCount)` / `PushTail(TaskContext* Task)` / `PopHead(uint32_t PriorityIndex)`**
  * **Usage:** O(1) 64-bit bitmap and per-priority FIFO queue helpers used inside `ISchedulingDiscipline` implementations.
* **`OnActivate(PriorityQueueStorage* Storage)` / `OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task)` / `SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask)`**
  * **Usage:** Implement these three virtual methods when creating a custom scheduling policy (see [Step 17](../guide/step17.md)), or instantiate `TriangularDiscipline` (starvation-free expanding prefix sweep), `StrictPriorityDiscipline` (lowest priority index always wins), or `RoundRobinDiscipline` (equal bucket rotation).

---

## `Watchdog` (`WatchdogWin64.hpp`)

* **`static uint64_t ReadHardwareTsc()`**
  * **Usage:** Reads the 64-bit x86 invariant Time Stamp Counter (`rdtsc`) directly in user mode for nanosecond-resolution benchmarking.
* **`bool Start(SchedulerEngine* Engine, WorkerControl* WorkerArray, uint32_t Count, uint32_t InitialQuantumUs, uint32_t PollUs)` / `void Stop()`**
  * **Usage:** Calibrates TSC frequency against `QueryPerformanceCounter`, launches the high-priority `CreateWaitableTimerExW` thread, and stops it cleanly on shutdown.
* **`void SetQuantumUs(uint32_t NewQuantumUs)`**
  * **Usage:** Atomically updates the preemption quantum threshold (clamped to `>= 50 µs`).
* **`uint64_t NowUs() const` / `uint64_t CyclesToNanoseconds(uint64_t Cycles) const`**
  * **Usage:** Returns monotonic elapsed microseconds via `QueryPerformanceCounter` and converts raw `RDTSC` cycle deltas into nanoseconds.

Previous: **[Cluster & Scheduler](core.md)** | Next: **[CSP Channels & Synchronization](sync.md)**

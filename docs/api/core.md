# API Reference: Cluster & Per-Node Scheduler (`src/runtime/core/`)

## `NumaCluster` (`NumaCluster.hpp`)

* **`void Initialize(uint32_t PriorityCount, ISchedulingDiscipline* InitialDiscipline)`**
  * **Usage:** Call once at startup inside `mainCRTStartup()` before spawning workers. Discovers all populated NUMA nodes on the machine and sets up `PriorityCount` buckets (`1` to `16`, where `0` is highest urgency) using `InitialDiscipline`.
* **`bool StartAllNodes(uint32_t WorkersPerNode, uint32_t QuantumUs, uint32_t PollUs)`**
  * **Usage:** Call after `Initialize()` to spawn `WorkersPerNode` OS worker threads pinned to physical cores on each NUMA node, along with each node's high-resolution watchdog (`QuantumUs` = task time slice, `PollUs` = timer wake interval). Returns `false` if thread or timer creation fails.
* **`void StopAllNodes()`**
  * **Usage:** Call during shutdown after all application tasks have finished. Stops all watchdogs, wakes parked workers, and blocks until every OS worker thread exits. **Must be called before `TaskContext::Destroy()`.**
* **`void SetClusterDiscipline(ISchedulingDiscipline* NewDiscipline)`**
  * **Usage:** Call anytime at runtime to hot-swap the scheduling policy (`TriangularDiscipline`, `StrictPriorityDiscipline`, `RoundRobinDiscipline`, or a custom subclass) across all nodes without pausing threads or dropping queued tasks.
* **`void SetClusterQuantumUs(uint32_t NewQuantumUs)`**
  * **Usage:** Call at runtime to tighten or relax the preemption quantum (clamped to `>= 50 µs`) across all node watchdogs—useful when switching between throughput-heavy and low-latency phases.
* **`void SubmitTaskToNode(TaskContext* Task)`**
  * **Usage:** Call from the main thread or any running task to schedule an initialized `TaskContext` onto its `PreferredNumaNode` (wrapped modulo `ActiveNodeCount`).
* **`TaskContext* TryStealFromRemoteNodes(WorkerControl* ThiefWorker, uint8_t SourceNodeId)`**
  * **Usage:** Internal runtime hook called by an idle `SchedulerEngine` when all local node queues are empty to steal a runnable task from peer NUMA nodes.
* **`uint32_t GetActiveNodeCount() const`**
  * **Usage:** Query how many populated NUMA nodes are active in the cluster (e.g., to distribute tasks evenly via `Index % Cluster.GetActiveNodeCount()`).
* **`SchedulerEngine* GetNodeEngine(uint32_t NodeIndex)`**
  * **Usage:** Retrieve the per-node `SchedulerEngine*` for direct node-level inspection or telemetry queries (`nullptr` if `NodeIndex` is out of range).

---

## `SchedulerEngine` (`SchedulerEngine.hpp`)

* **`static WorkerControl* GetCurrentWorkerFromTls()`**
  * **Usage:** Call inside any running task to obtain the `WorkerControl*` of the OS worker thread currently executing it (from which you can access `Worker->OwnerEngine`). Returns `nullptr` if called from a non-worker OS thread.
* **`static inline void Safepoint()`**
  * **Usage:** Place inside long-running `for`/`while` loops (e.g., every `256` or `1024` iterations). Checks the calling worker's L1 `PreemptRequested` byte in ~0.5 ns and yields cooperatively if the watchdog expired the task's quantum.
* **`void Initialize(uint8_t AssignedNodeId, NumaCluster* Cluster, uint32_t PriorityCount, ISchedulingDiscipline* InitialDiscipline)`**
  * **Usage:** Per-node initialization invoked automatically by `NumaCluster::Initialize()`. Allocates the process-wide TEB TLS slot and resets per-worker queues.
* **`bool StartWorkers(uint32_t ThreadCount, uint32_t QuantumUs, uint32_t PollUs)` / `void StopWorkers()`**
  * **Usage:** Per-node worker lifecycle methods invoked by `NumaCluster::StartAllNodes()` and `StopAllNodes()` (or directly when managing a single node manually).
* **`void SetSchedulingDiscipline(ISchedulingDiscipline* NewDiscipline)` / `void SetWatchdogQuantumUs(uint32_t NewQuantumUs)`**
  * **Usage:** Node-scoped equivalents of `NumaCluster::SetClusterDiscipline()` and `SetClusterQuantumUs()`.
* **`void SubmitTask(TaskContext* Task)`**
  * **Usage:** Enqueues `Task` onto the next worker queue on this node in round-robin order and wakes the target worker via `WakeByAddressSingle`.
* **`TaskContext* TryStealFromLocalWorkers(WorkerControl* ThiefWorker)`**
  * **Usage:** Internal work-stealing method scanning sibling workers on the same NUMA node before falling back to remote NUMA nodes.
* **`void PollPreemption(WorkerControl* Worker)`**
  * **Usage:** Called by `Safepoint()` or `__cyg_profile_func_enter` to check `PreemptRequested`, verify `PreemptDisabled <= 0` and `!IsCurrentlyUnwinding()`, and trigger `YieldCurrentTask()`.
* **`void DisablePreemption()` / `void EnablePreemption()`**
  * **Usage:** Wrap short critical sections where a task must not be preempted mid-update. Supports nesting (`PreemptDisabled` is a counter stored per task, so it travels with the task even across work steals). `EnablePreemption()` immediately yields if a preemption was deferred while guarded.
* **`void RequestWorkerPreempt(WorkerControl* Target)`**
  * **Usage:** Call from a supervisor or producer task to immediately flag a target worker (`Target->PreemptRequested = 1`) in ~10 ns without waiting for the periodic watchdog timer.
* **`void TaskSleepUs(uint64_t Microseconds)`**
  * **Usage:** Call inside a task instead of `Win32Abi::Sleep()` to pause the task for `Microseconds`. Parks the user-space task on the watchdog's sleep list while freeing the OS worker thread to run other tasks.
* **`void FinishContextSwitch(WorkerControl* Worker)` / `void YieldCurrentTask()`**
  * **Usage:** Core context-switching engine methods. `YieldCurrentTask()` swaps registers, XMM state, TEB stack bounds, and C++ exception globals to the next task; `FinishContextSwitch()` records `RDTSC` cycles and re-enqueues or parks the outgoing task.
* **`uint32_t GetWorkerCount() const` / `uint8_t GetNodeId() const` / `uint64_t GetWorkerQuantumId(uint32_t WorkerIdx) const` / `uint64_t GetWorkerCooperativePreempts(uint32_t WorkerIdx) const` / `uint64_t GetWorkerDeferredPreempts(uint32_t WorkerIdx) const` / `void GetWorkerNanosecondMetrics(...) const`**
  * **Usage:** Telemetry accessors called after `StopWorkers()` (or atomically at runtime) to inspect switch counts, preempts, deferred preempts, and calibrated `RDTSC` nanosecond latencies.

Back to **[API Index](README.md)** | Next: **[Tasks, Workers, Queues & Watchdog](queues.md)**

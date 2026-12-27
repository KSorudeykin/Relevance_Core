# API Reference: Hardware-Isolated Process Groups & Shared-Memory IPC (`src/runtime/ipc/`)

## `ProcessGroupManager` (`ProcessGroup.hpp`)

* **`static uint32_t ParseCurrentGroupId()`**
  * **Usage:** Call at startup inside `mainCRTStartup()` to inspect `GetCommandLineW()` for `--group=<N>`. Returns `0` when running as the parent supervisor process, or the assigned `GroupId` (`1`, `2`, ...) when running inside a spawned child process.
* **`bool Initialize()`**
  * **Usage:** Creates an anonymous Windows Job Object configured with `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE` so that if the parent supervisor exits or crashes, Windows automatically terminates all spawned child group processes.
* **`bool SpawnGroup(uint32_t GroupId, const char* ChannelTag)`**
  * **Usage:** Self-launches an isolated child instance of the current executable (`GetModuleFileNameW`) with `--group=<GroupId> --tag=<ChannelTag>`, assigns it to the supervisor's Job Object, and inherits `StdOut` for unified console logging.
* **`uint32_t WaitAllGroups(uint32_t* OutFirstNonZeroExitCode)`**
  * **Usage:** Blocks until every spawned child process exits (5-second timeout per group) and returns the count of groups that failed or exited with a non-zero status, writing the first non-zero exit code to `*OutFirstNonZeroExitCode`.
* **`void Destroy()`**
  * **Usage:** Closes all child process handles and the Job Object handle.

---

## `SharedRingChannel<ItemType, Capacity>` (`SharedRingChannel.hpp`)

* **`bool OpenOrCreate(const char* MappingName, bool InitializeFresh)`**
  * **Usage:** Creates or opens a named Win32 shared-memory section (`Local\<MappingName>`) via `CreateFileMappingW` + `MapViewOfFile`. Pass `InitializeFresh = true` in the parent supervisor before spawning child groups, and `false` in child groups. (`Capacity` must be a power of 2 ≥ 2, and `ItemType` must be trivially copyable and pointer-free.)
* **`bool Send(const ItemType& Value)` / `bool TrySend(const ItemType& Value)`**
  * **Usage:** Pushes `Value` into the cross-process Vyukov MPMC ring buffer. `TrySend()` returns `false` immediately if full or closed; `Send()` polls cooperatively via `SchedulerEngine::Safepoint()` and `SwitchToThread()`.
* **`bool Receive(ItemType* OutValue)` / `bool TryReceive(ItemType* OutValue)`**
  * **Usage:** Pops the next item from the cross-process ring buffer into `*OutValue`. `TryReceive()` returns `false` immediately if empty; `Receive()` polls cooperatively until an item arrives or `Close()` is called.
* **`void Close()` / `void Destroy()`**
  * **Usage:** `Close()` atomically sets the shared `Closed` flag so peer processes drain remaining items and exit; `Destroy()` unmaps the view (`UnmapViewOfFile`) and closes the mapping handle.

Previous: **[Architecture, Memory & Telemetry](runtime.md)** | Back to **[API Index](README.md)**

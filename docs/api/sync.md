# API Reference: CSP Channels & Synchronization (`src/runtime/sync/`)

## `TaskChannel<ItemType, Capacity>` (`TaskChannel.hpp`)

* **`void Initialize()`**
  * **Usage:** Call once on a `static` `alignas(64)` channel instance before any producer or consumer task accesses it. (`Capacity` must be a power of 2 ≥ 2, and `ItemType` must be trivially copyable.)
* **`void Close()`**
  * **Usage:** Marks the channel closed and wakes all blocked senders and receivers. Subsequent `Send()`/`TrySend()` calls return `false`; `Receive()` drains remaining buffered items and then returns `false`.
* **`bool Send(const ItemType& Value)`**
  * **Usage:** Call inside a task to push `Value` into the channel. If full, parks the task cooperatively until a receiver consumes an item. Returns `false` if closed.
* **`bool TrySend(const ItemType& Value)`**
  * **Usage:** Non-blocking send; returns `true` if enqueued or `false` immediately if full or closed (ideal for dropping stale frames or avoiding stalls during cancellation).
* **`bool Receive(ItemType* OutValue)`**
  * **Usage:** Call inside a task to pop the next item into `*OutValue`. If empty, parks the task cooperatively until an item arrives or `Close()` is called. Returns `false` when closed and empty.
* **`bool TryReceive(ItemType* OutValue)`**
  * **Usage:** Non-blocking receive; pops an item and returns `true`, or returns `false` immediately if empty (commonly used in `while (Chan.TryReceive(&item))` loops after `ChannelSelect::WaitAny()`).
* **`bool IsReadyOrClosed()` / `bool TryRegisterSelectWaiter(ReceiverWaitNode* Node, SelectTicket* Ticket)` / `void UnregisterSelectWaiter(ReceiverWaitNode* Node)`**
  * **Usage:** `IChannelSelectable` interface methods invoked automatically by `ChannelSelect::WaitAny()`.

---

## `ChannelSelect` & `TaskMutex` (`TaskSync.hpp`)

* **`static int32_t ChannelSelect::WaitAny(IChannelSelectable** Channels, uint32_t ChannelCount)`**
  * **Usage:** Pass an array of up to 16 `IChannelSelectable*` channel pointers (even with different `ItemType`s). Parks the calling task without heap allocation until at least one channel is ready or closed, then returns its `0`-based index (`-1` on invalid arguments).
* **`void TaskMutex::Initialize()` / `void Lock()` / `void Unlock()`**
  * **Usage:** Cooperative mutual-exclusion lock for shared state that cannot be expressed via channels. Fast-paths uncontended locks with a single atomic CAS and cooperatively parks contended tasks on a FIFO queue instead of burning CPU cycles spinning.

Previous: **[Tasks, Workers, Queues & Watchdog](queues.md)** | Next: **[Architecture, Memory & Telemetry](runtime.md)**

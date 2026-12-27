# Benchmark Phases & Hardware RDTSC Telemetry Reference

[![License: Apache 2.0](https://shields.io)](../LICENSE)

This document describes the three-phase stress benchmark suite (`tests/benchmarks/`) and the cycle-accurate hardware `RDTSC` telemetry columns reported by `ConsoleLogger::WriteClusterTelemetry()`.

For subsystem internals and repository layout, see **[docs/ARCHITECTURE.md](ARCHITECTURE.md)**.

---

## Three-Phase Benchmark Suite (`tests/benchmarks/`)

Each test run (`debug`, `release`, and `release-pure`) executes three isolated verification phases back-to-back across all active NUMA nodes:

1. **Phase 1 (`BenchmarkChannelPhase.cpp`) — Isolated Channel & Select Throughput:**
   * Launches **4 concurrent producer tasks**, **2 `ChannelSelect::WaitAny` multiplexer consumers**, and **1 control supervisor** across `ControlChannel` and `DataChannel`.
   * Verifies exact control command counts, total packet delivery (`100,000` packets in Release builds, `4,000` in Debug), and mathematical sequence sums (`1,250,050,000` in Release), reporting sustained throughput in `msgs/sec` (`4,545,661 msgs/sec` in `-O2` Pure Safepoint mode).
2. **Phase 2 (`BenchmarkPreemptPhase.cpp`) — CPU-Bound Safepoint Preemption & C++ Exceptions:**
   * Stresses CPU-bound `SchedulerEngine::Safepoint()` loops (`16` tasks × `120M` iterations in Release) running concurrently alongside **8 C++ exception tasks** (`ExceptionMigrationRoutine`) that throw custom `TaskDomainException` objects, yield via `TaskSleepUs` mid-`catch` across work-stealing cores, and rethrow cleanly.
3. **Phase 3 (`BenchmarkDisciplinePhase.cpp`) — Runtime Discipline Hot-Swapping:**
   * Runs **16 mixed-priority tasks** evenly distributed across priorities `P0`, `P1`, `P2`, and `P3` while hot-swapping the cluster's scheduling discipline every `8 ms` (`StrictPriorityDiscipline` → `RoundRobinDiscipline` → `TriangularDiscipline`) mid-flight without dropping work or starving low-priority buckets.

---

## Hardware RDTSC Telemetry Columns (`src/runtime/telemetry/`)

At startup, each node's `Watchdog` calibrates the x86-64 invariant Time Stamp Counter (`RDTSC`) against `QueryPerformanceCounter` so every worker records cycle-accurate metrics with zero OS syscalls:

* **`Switches`:** Total scheduling quanta / context-switch evaluations completed on that worker (`WorkerControl::QuantumId`).
* **`Safepoint Preempts (Deferred)`:** Preemptions triggered by watchdog quantum expiry (`CooperativePreemptCount`). The parenthesized **`Deferred`** value (`DeferredPreemptCount`) counts safepoints skipped because the active task held `PreemptDisabled > 0` or was actively unwinding a C++ exception (`UncaughtExceptions != 0`).
* **`Switch (Min/Avg/Max ns)`:** Hardware `RDTSC` cycle delta measured from `YieldCurrentTask()` entry across `switch_context` and `FinishContextSwitch()`, converted to nanoseconds (`~28 ns` minimum).
* **`Steal (ns)`:** Average lock-free work-stealing latency (`TrySteal()`) across local and remote NUMA run queues.

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

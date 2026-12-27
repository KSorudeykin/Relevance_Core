?# Build Targets, Automated Verification & Benchmark Results

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

Back to **[README.md](../README.md)** | See also **[docs/BENCHMARKS_TELEMETRY.md](BENCHMARKS_TELEMETRY.md)**.

---

## Prerequisites

* **Windows x64:** Windows 10 / 11 with `synchronization.dll` (`WaitOnAddress`) and `ws2_32.dll`, MinGW-w64 GCC (`g++` with C++20 and `-mcx16`, e.g. WinLibs POSIX UCRT), and PowerShell 5.1+.
* **GNU/Linux x86_64:** Debian / Ubuntu (or any modern x86-64 distro) with `g++` (C++20 + `-mcx16`), `binutils`, `pthread`, and `librt`.

*(Update `$gpp` in `scripts/win64/build.ps1` and `gdbpath` in `.vscode/launch.json` if your Windows MinGW-w64 path differs.)*

---

## Build Targets & Running Verification Suites

### Full 32-Target Automated Verification
* **Windows x64:** `.\scripts\win64\verify_all.ps1` (or VS Code Task **Verify All (32 Targets)**)
* **GNU/Linux x86_64:** `bash ./scripts/gnulinux64/verify_all.sh`

### Individual Build & Run Targets

| Target | Windows CLI (`scripts/win64/build.ps1`) | GNU/Linux CLI (`scripts/gnulinux64/build.sh`) | Description |
| :--- | :--- | :--- | :--- |
| **Unit Test Suite (32 Tests)** | `.\scripts\win64\build.ps1 -Config unit -Run` | `bash ./scripts/gnulinux64/build.sh unit --run` | Runs 32 Zero-CRT unit tests across all 6 runtime subsystems. |
| **Debug Suite** | `.\scripts\win64\build.ps1 -Config debug -Run` | `bash ./scripts/gnulinux64/build.sh debug --run` | `-O0 -g` with `-finstrument-functions` enabled. |
| **Release (Instrumented)** | `.\scripts\win64\build.ps1 -Config release -Run` | `bash ./scripts/gnulinux64/build.sh release --run` | `-O2 -DNDEBUG` with `-finstrument-functions` enabled. |
| **Release (Pure Safepoint)** | `.\scripts\win64\build.ps1 -Config release-pure -Run` | `bash ./scripts/gnulinux64/build.sh release-pure --run` | `-O2 -DNDEBUG -DPURE_SAFEPOINT_BUILD` (zero prologue overhead). |
| **Example: BasicUsage** | `.\scripts\win64\build.ps1 -Config example -Run` | `bash ./scripts/gnulinux64/build.sh example --run` | Standalone `NumaCluster` + `TaskChannel` demo (`250,500` sum). |
| **Example: SelectCancellation** | `.\scripts\win64\build.ps1 -Config select-example -Run` | `bash ./scripts/gnulinux64/build.sh select-example --run` | 3-channel `ChannelSelect::WaitAny` + 25 ms timeout cancellation. |
| **Example: IsolatedGroups** | `.\scripts\win64\build.ps1 -Config isolated-example -Run` | `bash ./scripts/gnulinux64/build.sh isolated-example --run` | Parent supervisor + 2 isolated group processes (`5050` sum). |
| **Example: LocalMarketWorkflow** | `.\scripts\win64\build.ps1 -Config market-example -Run` | `bash ./scripts/gnulinux64/build.sh market-example --run` | Multi-stage branching + SLA timeout + 3 isolated groups (Shop, Payment, Warehouse). |
| **Example: NavierStokesWeno5** | `.\scripts\win64\build.ps1 -Config navier-stokes -Run` | `bash ./scripts/gnulinux64/build.sh navier-stokes --run` | 2D Incompressible Navier-Stokes 512x512 solver (WENO5-Z + SSP-RK3 + 8-level Geometric Multigrid). |
| **Example: KolmogorovHPC** | `.\scripts\win64\build.ps1 -Config kolmogorov-hpc -Run` | `bash ./scripts/gnulinux64/build.sh kolmogorov-hpc --run` | Zero-MPI distributed 2D Kolmogorov turbulence cluster (`256x256`, `NetRingChannel` halo exchange). |
| **Guard: Stack Overflow** | `.\scripts\win64\build.ps1 -Config overflow -Run` | `bash ./scripts/gnulinux64/build.sh overflow --run` | Triggers stack guard trap (`0x57AC0F10` Win64 / `0x10` Linux). |
| **Guard: Heap Overflow** | `.\scripts\win64\build.ps1 -Config heapoverflow -Run` | `bash ./scripts/gnulinux64/build.sh heapoverflow --run` | Triggers heap guard trap (`0x57AC0F10` Win64 / `0x10` Linux). |
| **Guard: Double Free** | `.\scripts\win64\build.ps1 -Config doublefree -Run` | `bash ./scripts/gnulinux64/build.sh doublefree --run` | Triggers guarded heap magic trap (`0xBADC0DE` Win64 / `0xDE` Linux). |

---

## Verified Benchmark Results (4 Workers / NUMA Node)

| Configuration | Channel Throughput (`msgs/sec`) | Min Switch (`ns`) | Avg Switch (`ns`) | Avg Steal (`ns`) | Safepoint Preempts (`Deferred`) | Exit Code |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **Release Pure Safepoint (`-O2`)** | **`4,545,661`** (`100k` in `21 ms`) | **`28 ns`** | **`121–182 ns`** | **`259–303 ns`** | `4,142` (`Deferred: 0`) | `0x0` |
| **Release Instrumented (`-O2`)** | **`3,936,542`** (`100k` in `25 ms`) | **`28 ns`** | `146–1,231 ns` | `266–300 ns` | `4,153` (`Deferred: 0`) | `0x0` |
| **Debug (`-O0`)** | `625,390` (`4k` in `6 ms`) | `37–38 ns` | `241–409 ns` | `208–383 ns` | `2,219` (`Deferred: 0`) | `0x0` |

### Sample Release Pure Safepoint (`-O2`) Console Output

```text
=== Release (-O2, Zero-Prologue Pure Safepoint) Three-Phase Benchmark ===

[Phase 1: Isolated Channel & Select Throughput]
Control Commands Received (Expected 6): 6
Data Packets Received (Expected 100000): 100000
Data Sequence Sum (Expected 1250050000): 1250050000
Phase 1 Wall Time (ms): 21
Isolated Channel Throughput (msgs/sec): 4545661

[Phase 2: CPU-Bound Safepoint Preemption & C++ Exceptions]
Cross-Core Exceptions Verified (Expected 8): 8
Cooperative Safepoint Loops Completed (Expected 16): 16
Phase 2 Wall Time (ms): 1121

[Phase 3: Runtime Discipline Hot-Swapping (Strict -> RoundRobin -> Triangular)]
Mixed-Priority Tasks Completed (Expected 16): 16
Live Discipline Policy Swaps Executed: 35
Work Units by Priority (P0 / P1 / P2 / P3): 3664 / 3664 / 3664 / 3664
Phase 3 Wall Time (ms): 511

[Hardware RDTSC & Cooperative Safepoint Preemption Telemetry]
  Node 0 | Worker 0 -> Switches: 2511 | Safepoint Preempts: 1028 (Deferred: 0) | Switch (Min/Avg/Max ns): 28/182/66235 | Steal (ns): 303
  Node 0 | Worker 1 -> Switches: 2729 | Safepoint Preempts: 1041 (Deferred: 0) | Switch (Min/Avg/Max ns): 28/129/56781 | Steal (ns): 267
  Node 0 | Worker 2 -> Switches: 2602 | Safepoint Preempts: 1027 (Deferred: 0) | Switch (Min/Avg/Max ns): 28/121/18759 | Steal (ns): 280
  Node 0 | Worker 3 -> Switches: 2709 | Safepoint Preempts: 1046 (Deferred: 0) | Switch (Min/Avg/Max ns): 28/138/69348 | Steal (ns): 259

=== Verification Completed Cleanly ===
Exit Code: 0x0
```

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

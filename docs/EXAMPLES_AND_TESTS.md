# Examples, Test Suites, Scripts & CI Structure

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

Back to **[docs/ARCHITECTURE.md](ARCHITECTURE.md)** | See **[docs/BUILD_AND_BENCHMARKS.md](BUILD_AND_BENCHMARKS.md)** for build commands and benchmark outputs.

---

## Examples, Verification & Tooling Layout

```text
Relevance_Core/
├── .github/
│   └── workflows/
│       ├── ci-gnulinux.yml                     # GNU/Linux x86_64 32-target verification CI
│       ├── ci-guide.yml                        # 19-step tutorial guide verification CI
│       └── ci-windows.yml                      # Windows x64 Zero-CRT build, example, & fault-guard CI
├── .vscode/
│   ├── launch.json                             # GDB launch targets (Debug, Release, Release Pure Safepoint)
│   ├── settings.json                           # clangd include paths & Explorer file nesting rules
│   └── tasks.json                              # VS Code build, benchmark, example, & fault-guard tasks
├── examples/
│   ├── basic_usage/
│   │   └── BasicUsage.hpp/.cpp                 # Standalone NumaCluster + TaskChannel example
│   ├── isolated_groups/
│   │   └── IsolatedGroups.cpp                  # Multi-process isolation + SharedRingChannel demo
│   ├── kolmogorov_hpc/
│   │   ├── KolmogorovCli.hpp                   # Zero-CRT 2D Cartesian CLI parser (--rank, --ranks, --px, --py, --north-ip, --east-ip, --parent-ip)
│   │   ├── KolmogorovConfig.hpp                # 256x256 64B-padded 2D tile grid, 2-sync Poisson, & forcing constants
│   │   ├── KolmogorovFlow.hpp                  # Umbrella cluster rank runner interface
│   │   ├── KolmogorovHalos.cpp                 # Async 4-way N/S/E/W velocity halo posting & local X wrap
│   │   ├── KolmogorovInternal.hpp              # Huge-page fluid arena, 4-way channels, & sense-reversing barrier
│   │   ├── KolmogorovAdvection.cpp               # Vectorized 2D tile WENO5-Z advection, diffusion, & Kolmogorov forcing
│   │   ├── KolmogorovArena.cpp                 # 2 MB huge-page NUMA fluid arena & 4-way ring channel state
│   │   ├── KolmogorovHardware.cpp              # Cross-platform online core+HT detection & TileTopology validator
│   │   ├── KolmogorovProjection.cpp            # Two-level Pressure-Poisson solver & Hodge-Helmholtz projection
│   │   ├── KolmogorovMain.cpp                  # Zero-MPI local coordinator & multi-node 2D Cartesian rank entry point
│   │   ├── KolmogorovPackets.hpp               # VelocityStripPacket & PressureRowPacket definitions
│   │   ├── KolmogorovPressureHalos.cpp         # 4-way N/S/E/W pressure ghost boundary exchange
│   │   ├── KolmogorovRankRunner.cpp            # Per-rank solver runner using CartesianTorusMesh & BinomialTreeReduce
│   │   ├── KolmogorovVelComplete.cpp           # 4-way velocity halo CQ reaping & ghost apron unpacking
│   │   └── KolmogorovWorker.cpp                # Huge-page arena allocator, overlapped 2D tile worker, & diagnostics
│   ├── local_market/
│   │   ├── LocalMarketMain.cpp                 # Multi-group Local Market Shop process dispatcher
│   │   ├── LocalMarketServices.cpp             # Isolated Payment (Group 1) & Warehouse Restock (Group 2) engines
│   │   ├── LocalMarketShopFloor.cpp            # Shop Floor (Group 0) orchestrator & IPC bridge setup
│   │   ├── LocalMarketShopTasks.cpp            # POS cashier, inventory branching router, audit mux, & SLA tasks
│   │   └── LocalMarketWorkflow.hpp             # Domain models & shared IPC declarations for Local Market Shop
│   ├── navier_stokes/
│   │   ├── NavierStokes.hpp                    # 512x512 grid, 8-level Multigrid, & cooperative barrier
│   │   ├── NavierStokesMain.cpp                # Entry point, slab partitioning, & RDTSC telemetry
│   │   ├── NavierStokesMgLevels.cpp            # Multigrid level views, Red-Black smoother, restrict, & prolongate
│   │   ├── NavierStokesProjection.cpp          # Geometric Multigrid V-Cycle & Hodge-Helmholtz projection
│   │   ├── NavierStokesWeno5Kernels.cpp        # WENO5-Z convective fluxes & 4th-order viscous Laplacian
│   │   └── NavierStokesWorker.cpp              # Per-slab SSP-RK3 worker task & divergence diagnostics
│   └── select_cancellation/
│       └── SelectCancellation.hpp/.cpp/Tasks.cpp # Multi-producer/multi-consumer ChannelSelect + timeout example
├── scripts/
│   ├── win64/
│   │   ├── build.ps1                           # Windows x64 PowerShell build & test runner (12 configs)
│   │   ├── deploy_cluster.ps1                  # Multi-node Windows/Azure SSH 2D Cartesian torus launcher
│   │   └── verify_all.ps1                      # Windows 32-target automated audit (9 suites + 3 guards + 19 steps)
│   └── gnulinux64/
│       ├── build.sh                            # GNU/Linux x86_64 Bash build & test runner (12 configs)
│       ├── deploy_cluster.sh                   # Multi-node GNU/Linux/Azure SSH 2D Cartesian torus launcher
│       └── verify_all.sh                       # GNU/Linux 32-target automated audit
└── tests/
    ├── benchmarks/
    │   ├── BenchmarkChannelPhase.cpp           # Phase 1: Isolated MPMC channel & Select throughput
    │   ├── BenchmarkPreemptPhase.cpp           # Phase 2: CPU-bound safepoint loops & C++ exceptions
    │   ├── BenchmarkDisciplinePhase.cpp        # Phase 3: Live scheduling policy hot-swapping
    │   ├── BenchmarkSuite.hpp                  # Three-phase benchmark interfaces & metrics structs
    │   └── ChannelBenchmark.hpp/.cpp           # Producer, supervisor, multiplexer, exception, & spin tasks
    ├── faults/
    │   └── FaultTests.hpp/.cpp                 # Destructive stack/heap overflow & double-free guard tests
    └── Main.cpp                                # Cross-platform mainCRTStartup / main entry point
```

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

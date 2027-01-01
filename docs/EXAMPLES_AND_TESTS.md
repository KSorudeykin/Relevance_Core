# Examples, Test Suites, Scripts & CI Structure

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

Back to **[docs/ARCHITECTURE.md](ARCHITECTURE.md)** | See **[docs/BUILD_AND_BENCHMARKS.md](BUILD_AND_BENCHMARKS.md)** for build commands and benchmark outputs.

---

## Examples, Verification & Tooling Layout

```text
Relevance_Core/
├── .github/
│   └── workflows/
│       ├── ci-gnulinux.yml                         # GNU/Linux x86_64 32-target verification CI
│       ├── ci-guide.yml                            # 19-step tutorial guide verification CI
│       └── ci-windows.yml                          # Windows x64 Zero-CRT build, example, & fault-guard CI
├── .vscode/
│   ├── launch.json                                 # GDB launch targets (Debug, Release, Release Pure Safepoint)
│   ├── settings.json                               # clangd include paths & Explorer file nesting rules
│   └── tasks.json                                  # VS Code build, benchmark, example, fault-guard, & Azure cluster/viz tasks
├── examples/
│   ├── basic_usage/
│   │   └── BasicUsage.hpp/.cpp                     # Standalone NumaCluster + TaskChannel example
│   ├── isolated_groups/
│   │   └── IsolatedGroups.cpp                      # Multi-process isolation + SharedRingChannel demo
│   ├── kolmogorov_hpc/
│   │   ├── KolmogorovAdvection.cpp                 # Vectorized 2D tile WENO5-Z advection, diffusion, & Kolmogorov forcing
│   │   ├── KolmogorovArena.cpp                     # 2 MB huge-page NUMA fluid arena & 4-way ring channel state
│   │   ├── KolmogorovCli.hpp                       # Zero-CRT CLI parser (--rank, --ranks, --px, --py, --nx, --ny, --steps, --max-sec, --viz-dir, --viz-stride)
│   │   ├── KolmogorovConfig.hpp                    # Cache-line-padded 2D tile strides, WENO5-Z constants, & scale presets
│   │   ├── KolmogorovDiagnostics.cpp               # Kolmogorov flow initializer & in-situ kinetic energy / enstrophy integrals
│   │   ├── KolmogorovFlow.hpp                      # Umbrella cluster rank runner interface
│   │   ├── KolmogorovHalos.cpp                     # Async 4-way N/S/E/W velocity halo posting & local X wrap
│   │   ├── KolmogorovHardware.cpp                  # Cross-platform online core+HT detection & CFL-scaled TileTopology validator
│   │   ├── KolmogorovInternal.hpp                  # Rank-internal sense-reversing barrier & solver kernel declarations
│   │   ├── KolmogorovMain.cpp                      # Zero-MPI local coordinator & multi-node 2D Cartesian rank entry point
│   │   ├── KolmogorovPackets.hpp                   # VelocityStripPacket & PressureRowPacket definitions
│   │   ├── KolmogorovPressureHalos.cpp             # 4-way N/S/E/W pressure ghost boundary exchange
│   │   ├── KolmogorovProjection.cpp                # Two-level Pressure-Poisson solver & Hodge-Helmholtz projection
│   │   ├── KolmogorovRankRunner.cpp                # Per-rank solver runner using CartesianTorusMesh & BinomialTreeReduce
│   │   ├── KolmogorovReport.cpp                    # Per-rank worker timing & Rank 0 global turbulence summary formatter
│   │   ├── KolmogorovState.hpp                     # TileTopology, WorkerSlabArgs, FluidFieldArena, & global field pointers
│   │   ├── KolmogorovVelComplete.cpp               # 4-way velocity halo CQ reaping & ghost apron unpacking
│   │   ├── KolmogorovVizExport.hpp/.cpp            # Zero-CRT per-rank binary tile snapshot header & exporter
│   │   └── KolmogorovWorker.cpp                    # Overlapped 2D tile worker task, --max-sec cutoff, & progress telemetry
│   ├── kolmogorov_viz/
│   │   ├── VizBmpCodec.cpp                         # Scientific colormaps & uncompressed 24-bit BMP binary encoder
│   │   ├── VizChartPlotter.cpp                     # Animated & final Kinetic Energy, Enstrophy, & per-node scaling chart plotter
│   │   ├── VizFieldPlotters.cpp                    # 2D Vorticity, Velocity+Quiver, & Pressure+Divergence spatial plotters
│   │   ├── VizGifCodec.cpp                         # Native C++20 multi-frame animated GIF89a binary encoder
│   │   ├── VizMain.cpp                             # Standalone C++20 multi-node visualization CLI entry point
│   │   ├── VizRender.hpp                           # Global stitched frame structures, codecs, & plotter interfaces
│   │   └── VizStitcher.cpp                         # Multi-node tile_r<R>_s<S>.bin collector & global domain stitcher
│   ├── local_market/
│   │   ├── LocalMarketMain.cpp                     # Multi-group Local Market Shop process dispatcher
│   │   ├── LocalMarketServices.cpp                 # Isolated Payment (Group 1) & Warehouse Restock (Group 2) engines
│   │   ├── LocalMarketShopFloor.cpp                # Shop Floor (Group 0) orchestrator & IPC bridge setup
│   │   ├── LocalMarketShopTasks.cpp                # POS cashier, inventory branching router, audit mux, & SLA tasks
│   │   └── LocalMarketWorkflow.hpp                 # Domain models & shared IPC declarations for Local Market Shop
│   ├── navier_stokes/
│   │   ├── NavierStokes.hpp                        # 512x512 grid, 8-level Multigrid, & cooperative barrier
│   │   ├── NavierStokesMain.cpp                    # Entry point, slab partitioning, & RDTSC telemetry
│   │   ├── NavierStokesMgLevels.cpp                # Multigrid level views, Red-Black smoother, restrict, & prolongate
│   │   ├── NavierStokesProjection.cpp              # Geometric Multigrid V-Cycle & Hodge-Helmholtz projection
│   │   ├── NavierStokesWeno5Kernels.cpp            # WENO5-Z convective fluxes & 4th-order viscous Laplacian
│   │   └── NavierStokesWorker.cpp                  # Per-slab SSP-RK3 worker task & divergence diagnostics
│   └── select_cancellation/
│       └── SelectCancellation.hpp/.cpp/Tasks.cpp   # Multi-producer/multi-consumer ChannelSelect + timeout example
├── scripts/
│   ├── win64/
│   │   ├── azure_cluster_build.ps1                 # Parallel SSH checkout & strict per-node compilation gate
│   │   ├── azure_cluster_launch.ps1                # 2FA/MFA-aware Azure cluster launcher (small, medium, large presets)
│   │   ├── azure_cluster_provision.ps1             # Ephemeral Azure Resource Group, VNet, NSG, VM provisioner, & bottom status bar
│   │   ├── azure_viz_collect.ps1                   # Parallel binary-safe SCP tile downloader & optional ffmpeg MP4 encoder
│   │   ├── build.ps1                               # Windows x64 PowerShell build & test runner
│   │   ├── build_manifest.ps1                      # Centralized Windows x64 compiler source & exclude manifest
│   │   ├── cleanup_azure_cluster.ps1               # Emergency manual cleanup for ephemeral Azure Resource Groups
│   │   ├── format_all_code.ps1                     # Windows C++20 code formatter entry point
│   │   ├── run_azure_kolmogorov.ps1                # End-to-end Azure cluster test & evaluation orchestrator
│   │   ├── run_azure_kolmogorov_viz.ps1            # End-to-end Azure multi-node visualization & animation orchestrator
│   │   ├── run_local_kolmogorov.ps1                # Parameterized local multi-rank loopback cluster runner
│   │   └── verify_all.ps1                          # Windows 32-target automated audit (10 suites + 3 guards + 19 steps)
│   └── gnulinux64/
│       ├── azure_cluster_helpers.sh                # Azure Resource Group/VNet/NSG/VM provisioning & teardown helpers
│       ├── build.sh                                # GNU/Linux x86_64 Bash build & test runner
│       ├── build_manifest.sh                       # Centralized GNU/Linux x86_64 compiler source & exclude manifest
│       ├── cleanup_azure_cluster.sh                # Emergency manual cleanup for ephemeral Azure Resource Groups
│       ├── format_all_code.sh                      # GNU/Linux C++20 code formatter entry point
│       ├── run_azure_kolmogorov.sh                 # GNU/Linux Azure cluster test & evaluation orchestrator
│       ├── run_azure_kolmogorov_viz.sh             # GNU/Linux Azure multi-node visualization & animation orchestrator
│       ├── run_local_kolmogorov.sh                 # Parameterized GNU/Linux local multi-rank loopback runner
│       └── verify_all.sh                           # GNU/Linux 32-target automated audit
└── tests/
    ├── benchmarks/
    │   ├── BenchmarkChannelPhase.cpp               # Phase 1: Isolated MPMC channel & Select throughput
    │   ├── BenchmarkPreemptPhase.cpp               # Phase 2: CPU-bound safepoint loops & C++ exceptions
    │   ├── BenchmarkDisciplinePhase.cpp            # Phase 3: Live scheduling policy hot-swapping
    │   ├── BenchmarkSuite.hpp                      # Three-phase benchmark interfaces & metrics structs
    │   └── ChannelBenchmark.hpp/.cpp               # Producer, supervisor, multiplexer, exception, & spin tasks
    ├── faults/
    │   └── FaultTests.hpp/.cpp                     # Destructive stack/heap overflow & double-free guard tests
    ├── unit/
    │   └── UnitTestMain.cpp + Test*.cpp            # 32 Zero-CRT unit tests across all 6 runtime subsystems
    └── Main.cpp                                    # Cross-platform mainCRTStartup / main entry point
```

---

## License

Copyright (c) 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://apache.org
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

//---------------------------------
// Architectural Layer: Navier-Stokes Solver Entry Point & Telemetry Reporter
// Purpose: Partitions the 512x512 domain across NUMA workers and reports cell-steps/sec and RDTSC latency metrics.

#include "EntryPoint.hpp"
#include "NavierStokes.hpp"

extern "C" void __main();

namespace
{
alignas(64) NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

TaskContext g_SolverTasks[NavierStokes::kWorkerTasks]; // TaskContext blocks executing horizontal domain slabs in Navier-Stokes

NavierStokes::SlabWorkerArgs
    g_SlabArgs[NavierStokes::kWorkerTasks]; // Horizontal slab bounds and local diagnostics for Navier-Stokes workers
} // namespace

//---------------------------------
// Zero-CRT process entry point bootstrapping globals, logger, and cluster execution
extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();
    Logger.WriteText("=== 2D Incompressible Navier-Stokes Solver (WENO5-Z + SSP-RK3 + 8-Level Geometric Multigrid) ===\r\n");

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(NavierStokes::kWorkerTasks, 1000, 200);

    NavierStokes::g_StepBarrier.Initialize(NavierStokes::kWorkerTasks);

    uint32_t ActiveNodes = g_Cluster.GetActiveNodeCount(); // Number of active populated NUMA nodes in the cluster

    uint32_t RowsPerSlab =
        NavierStokes::kNy / NavierStokes::kWorkerTasks; // Number of interior Y rows assigned to each of the 4 slab workers

    uint64_t StartUs = OsAPI::GetMonotonicMicroseconds(); // Monotonic start timestamp in microseconds

    for (uint32_t w = 0; w < NavierStokes::kWorkerTasks; w++) // Worker task index
    {
        uint8_t NodeId = static_cast<uint8_t>(w % ActiveNodes); // Target physical NUMA node ID assigned via modulo routing

        g_SlabArgs[w].WorkerId           = w;
        g_SlabArgs[w].JStart             = NavierStokes::kGhost + (w * RowsPerSlab);
        g_SlabArgs[w].JEnd               = (w + 1U == NavierStokes::kWorkerTasks) ? (NavierStokes::kGhost + NavierStokes::kNy)
                                                                                  : (NavierStokes::kGhost + ((w + 1U) * RowsPerSlab));
        g_SlabArgs[w].LocalKineticEnergy = 0.0;
        g_SlabArgs[w].LocalMaxDiv        = 0.0;

        g_SolverTasks[w].Initialize(100U + w, 0, NodeId, &NavierStokes::NavierStokesSlabWorker, &g_SlabArgs[w], 64 * 1024);

        g_Cluster.SubmitTaskToNode(&g_SolverTasks[w]);
    }

    for (uint32_t w = 0; w < NavierStokes::kWorkerTasks; w++) // Worker task index
    {
        while (__atomic_load_n(&g_SolverTasks[w].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }
    }

    uint64_t EndUs = OsAPI::GetMonotonicMicroseconds(); // Monotonic completion timestamp in microseconds

    g_Cluster.StopAllNodes();

    for (uint32_t w = 0; w < NavierStokes::kWorkerTasks; w++) // Worker task index
    {
        g_SolverTasks[w].Destroy();
    }

    double TotalKE      = 0.0; // Total cavity kinetic energy summed across all 4 horizontal slabs
    double GlobalMaxDiv = 0.0; // Global maximum velocity divergence across all 4 horizontal slabs

    for (uint32_t w = 0; w < NavierStokes::kWorkerTasks; w++) // Worker task index
    {
        TotalKE += g_SlabArgs[w].LocalKineticEnergy;

        if (g_SlabArgs[w].LocalMaxDiv > GlobalMaxDiv)
        {
            GlobalMaxDiv = g_SlabArgs[w].LocalMaxDiv;
        }
    }

    uint64_t KineticEnergyMicro =
        static_cast<uint64_t>(TotalKE * 1000000.0); // Integrated cavity kinetic energy scaled by 10^6 for integer display

    uint64_t MaxDivMicro =
        static_cast<uint64_t>(GlobalMaxDiv * 1000000.0); // Global maximum velocity divergence scaled by 10^6 for integer display

    uint64_t ElapsedMs = (EndUs > StartUs) ? ((EndUs - StartUs) / 1000ULL) : 1ULL; // Elapsed wall-clock duration in milliseconds

    uint64_t TotalCellUpdates =
        static_cast<uint64_t>(NavierStokes::kNx) * static_cast<uint64_t>(NavierStokes::kNy) *
        static_cast<uint64_t>(NavierStokes::kTimeSteps); // Total grid cell time-step updates executed (512 * 512 * 60)

    uint64_t MillionCellsPerSec = (ElapsedMs > 0) ? (TotalCellUpdates / (ElapsedMs * 1000ULL))
                                                  : 0ULL; // Achieved solver throughput in million cell-updates per second

    Logger.WriteText("Grid: 512x512 | Steps: 60 | MG Levels: 8 | Re: 1000 | Workers: 4\r\n");
    Logger.WriteText("Total Fluid Kinetic Energy (x10^6): ");
    Logger.WriteUInt64(KineticEnergyMicro);
    Logger.WriteText("\r\nInterior Max Divergence (x10^6): ");
    Logger.WriteUInt64(MaxDivMicro);
    Logger.WriteText("\r\nWall Time (ms): ");
    Logger.WriteUInt64(ElapsedMs);
    Logger.WriteText("\r\nThroughput (Million Cell-Steps/sec): ");
    Logger.WriteUInt64(MillionCellsPerSec);
    Logger.WriteText("\r\n");

    Logger.WriteClusterTelemetry(&g_Cluster);

    bool Stable = (KineticEnergyMicro > 0ULL && GlobalMaxDiv < 10.0 &&
                   NavierStokes::SqrtD(TotalKE) > 0.0); // True when kinetic energy is positive and divergence stays bounded

    OsAPI::TerminateProcessImmediate(Stable ? 0U : 1U);
}

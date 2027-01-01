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
// Architectural Layer: Overlapped 2D Tile Worker Task & In-Situ Turbulence Diagnostics
// Purpose: Orchestrates overlapped 4-way boundary/interior time steps, live progress telemetry, and worker timing.

#include "KolmogorovInternal.hpp"

namespace Kolmogorov
{
//---------------------------------
// Executes overlapped 4-way halo exchange, WENO5-Z advection, projection, and energy diagnostics
void KolmogorovSlabWorker(void* Arg)
{
    uint64_t WorkerStartUs = OsAPI::GetMonotonicMicroseconds(); // Monotonic start timestamp for this worker task

    WorkerSlabArgs* Slab = static_cast<WorkerSlabArgs*>(Arg); // Per-worker horizontal domain slab bounds and diagnostic outputs

    const TileTopology& Tile = Slab->Tile; // 2D Cartesian tile topology and scale descriptor

    uint32_t LocalSense = 0;                   // Per-worker sense-reversing barrier phase flag
    uint32_t LocalNx    = Tile.LocalNx;        // Interior X width of the local rank tile
    uint32_t LocalNy    = Tile.LocalNy;        // Interior Y height of the local rank tile
    uint32_t Workers    = Tile.WorkersPerRank; // Active intra-rank worker count synchronizing at barriers
    double   Dx         = Tile.Dx;             // Dynamic physical spatial grid cell spacing
    double   InvDx      = Tile.InvDx;          // Dynamic reciprocal spatial grid spacing

    // 1. Initialize 2D Kolmogorov shear flow using global (x, y) tile coordinates
    for (uint32_t j = Slab->JStart; j < Slab->JEnd; j++) // Grid row or secondary loop iteration index
    {
        double y = static_cast<double>(Tile.GlobalY0 + (j - kGhost)) * Dx; // Physical Y coordinate

        for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
        {
            double x = static_cast<double>(Tile.GlobalX0 + (i - kGhost)) * Dx; // Physical X coordinate

            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kMaxStrideX + i)

            g_U[c] = SinApprox(kForcingWavenum * y) + 0.05 * SinApprox(x);
            g_V[c] = 0.05 * SinApprox(y);
        }
    }

    if (Tile.Px == 1U)
    {
        WrapLocalPeriodicXRows(LocalNx, Slab->JStart, Slab->JEnd);
    }

    RankBarrierWait(&LocalSense, Workers);

    if (Slab->WorkerId == 0U)
    {
        PostVelocityBoundaryHalos(Tile);

        CompleteVelocityBoundaryHalos(Tile);
    }

    RankBarrierWait(&LocalSense, Workers);

    // 2D interior core bounds [IntIStart, IntIEnd) x [IntJStart, IntJEnd)
    uint32_t IntJStart = kGhost + kGhost;           // First interior Y row independent of North/South async halo arrival
    uint32_t IntJEnd   = kGhost + LocalNy - kGhost; // Last interior Y row (exclusive) independent of North/South halo arrival
    uint32_t IntIStart = (Tile.Px > 1U) ? (kGhost + kGhost) : kGhost; // First interior X column independent of East/West async halo arrival

    uint32_t IntIEnd = (Tile.Px > 1U) ? (kGhost + LocalNx - kGhost)
                                      : (kGhost + LocalNx); // Last interior X column (exclusive) independent of East/West halo arrival

    uint32_t MyIntJStart =
        (Slab->JStart < IntJStart) ? IntJStart : Slab->JStart; // Clamped starting Y row for this worker deep-interior compute pass

    uint32_t MyIntJEnd =
        (Slab->JEnd > IntJEnd) ? IntJEnd : Slab->JEnd; // Clamped ending Y row (exclusive) for this worker deep-interior pass

    uint32_t ReportStride = (Tile.TimeSteps >= 25U) ? (Tile.TimeSteps / 5U) : 0U; // Step interval for Rank 0 live progress logging

    // 2. Time-stepping loop with 4-way Compute-Communication Overlap
    for (uint32_t Step = 0; Step < Tile.TimeSteps; Step++) // Current simulation or iteration step index
    {
        // Stage A: Worker 0 computes N/S/E/W perimeter frame & posts async 4-way halos
        if (Slab->WorkerId == 0U)
        {
            ComputeAdvectionDiffusionBlock(Tile, kGhost, kGhost + LocalNx, kGhost, IntJStart);
            ComputeAdvectionDiffusionBlock(Tile, kGhost, kGhost + LocalNx, IntJEnd, kGhost + LocalNy);

            CommitVelocityBlock(kGhost, kGhost + LocalNx, kGhost, IntJStart);
            CommitVelocityBlock(kGhost, kGhost + LocalNx, IntJEnd, kGhost + LocalNy);

            if (Tile.Px > 1U && IntJStart < IntJEnd)
            {
                ComputeAdvectionDiffusionBlock(Tile, kGhost, IntIStart, IntJStart, IntJEnd);
                ComputeAdvectionDiffusionBlock(Tile, IntIEnd, kGhost + LocalNx, IntJStart, IntJEnd);

                CommitVelocityBlock(kGhost, IntIStart, IntJStart, IntJEnd);
                CommitVelocityBlock(IntIEnd, kGhost + LocalNx, IntJStart, IntJEnd);
            }

            if (Tile.Px == 1U)
            {
                WrapLocalPeriodicXRows(LocalNx, kGhost, IntJStart);
                WrapLocalPeriodicXRows(LocalNx, IntJEnd, kGhost + LocalNy);
            }

            PostVelocityBoundaryHalos(Tile);
        }

        // Stage B: Compute 2D interior core concurrently while 4-way halos are in flight
        if (MyIntJStart < MyIntJEnd && IntIStart < IntIEnd)
        {
            ComputeAdvectionDiffusionBlock(Tile, IntIStart, IntIEnd, MyIntJStart, MyIntJEnd);
        }

        RankBarrierWait(&LocalSense, Workers);

        if (MyIntJStart < MyIntJEnd && IntIStart < IntIEnd)
        {
            CommitVelocityBlock(IntIStart, IntIEnd, MyIntJStart, MyIntJEnd);
        }

        if (Tile.Px == 1U && MyIntJStart < MyIntJEnd)
        {
            WrapLocalPeriodicXRows(LocalNx, MyIntJStart, MyIntJEnd);
        }

        // Stage C: Reap 4-way CQ completions before Pressure-Poisson projection
        if (Slab->WorkerId == 0U)
        {
            CompleteVelocityBoundaryHalos(Tile);
        }

        RankBarrierWait(&LocalSense, Workers);

        SolvePressureAndProject(Tile, Slab->WorkerId, Slab->JStart, Slab->JEnd, &LocalSense);

        if (Tile.Px == 1U)
        {
            WrapLocalPeriodicXRows(LocalNx, Slab->JStart, Slab->JEnd);
        }

        RankBarrierWait(&LocalSense, Workers);

        if (Slab->WorkerId == 0U)
        {
            PostVelocityBoundaryHalos(Tile);

            CompleteVelocityBoundaryHalos(Tile);

            uint32_t CompletedStep = Step + 1U; // 1-based completed time step count

            if (Tile.RankId == 0U && ReportStride > 0U && (CompletedStep % ReportStride) == 0U && CompletedStep < Tile.TimeSteps)
            {
                uint64_t NowUs = OsAPI::GetMonotonicMicroseconds(); // Current monotonic timestamp for progress report

                ConsoleLogger StepLog; // Line-buffered atomic console logger for Rank 0 progress updates

                StepLog.Initialize();
                StepLog.WriteText("  [Rank 0 Progress] Step ");
                StepLog.WriteUInt64(CompletedStep);
                StepLog.WriteText(" / ");
                StepLog.WriteUInt64(Tile.TimeSteps);
                StepLog.WriteText(" | ElapsedMs=");
                StepLog.WriteUInt64((NowUs > WorkerStartUs) ? ((NowUs - WorkerStartUs) / 1000ULL) : 0ULL);
                StepLog.WriteText("\r\n");
            }
        }

        RankBarrierWait(&LocalSense, Workers);

        SchedulerEngine::Safepoint();
    }

    // 3. In-situ 2D Tile Kolmogorov Turbulence Diagnostics
    double KeSum   = 0.0;     // Worker-local kinetic energy integral over assigned rows
    double EnsSum  = 0.0;     // Worker-local enstrophy integral over assigned rows
    double CellVol = Dx * Dx; // Physical cell area (Dx * Dx) weighting kinetic energy and enstrophy

    for (uint32_t j = Slab->JStart; j < Slab->JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kMaxStrideX + i)

            double u = g_U[c]; // Horizontal velocity component at cell c
            double v = g_V[c]; // Vertical velocity component at cell c

            double dv_dx = (g_V[CellIdx(i + 1, j)] - g_V[CellIdx(i - 1, j)]) *
                           (0.5 * InvDx); // 2nd-order central cross-derivative dv/dx for vorticity curl

            double du_dy = (g_U[CellIdx(i, j + 1)] - g_U[CellIdx(i, j - 1)]) *
                           (0.5 * InvDx); // 2nd-order central cross-derivative du/dy for vorticity curl

            double omega = dv_dx - du_dy; // Cell-centered scalar vorticity curl (dv/dx - du/dy)

            KeSum  += 0.5 * (u * u + v * v) * CellVol;
            EnsSum += 0.5 * (omega * omega) * CellVol;
        }
    }

    uint64_t WorkerEndUs = OsAPI::GetMonotonicMicroseconds(); // Monotonic completion timestamp for this worker task

    Slab->OutKe        = KeSum;
    Slab->OutEnstrophy = EnsSum;
    Slab->OutElapsedUs = (WorkerEndUs > WorkerStartUs) ? (WorkerEndUs - WorkerStartUs) : 0ULL;
}
} // namespace Kolmogorov

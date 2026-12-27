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
// Purpose: Allocates huge-page fluid arenas, orchestrates overlapped 4-way boundary/interior compute, and integrates kinetic energy and enstrophy.

#include "KolmogorovInternal.hpp"

namespace Kolmogorov
{
FluidFieldArena* g_Arena = nullptr; // Pointer to the 2 MB huge-page NUMA-local FluidFieldArena

double* __restrict__ g_U     = nullptr; // Global restricted pointer to active horizontal velocity field U
double* __restrict__ g_V     = nullptr; // Global restricted pointer to active vertical velocity field V
double* __restrict__ g_U1    = nullptr; // Global restricted pointer to predictor horizontal velocity field U*
double* __restrict__ g_V1    = nullptr; // Global restricted pointer to predictor vertical velocity field V*
double* __restrict__ g_P     = nullptr; // Pressure field solved via Pressure-Poisson iterations
double* __restrict__ g_PNext = nullptr; // Ping-pong next-iteration pressure buffer inside FluidFieldArena
double* __restrict__ g_Div   = nullptr; // Velocity divergence RHS buffer inside FluidFieldArena

NetRingChannel<VelocityStripPacket> g_NorthVelChan; // Zero-syscall NetRingChannel exchanging North velocity ghost strips
NetRingChannel<VelocityStripPacket> g_SouthVelChan; // Zero-syscall NetRingChannel exchanging South velocity ghost strips
NetRingChannel<VelocityStripPacket> g_EastVelChan;  // Zero-syscall NetRingChannel exchanging East velocity ghost strips
NetRingChannel<VelocityStripPacket> g_WestVelChan;  // Zero-syscall NetRingChannel exchanging West velocity ghost strips

NetRingChannel<PressureRowPacket> g_NorthPrsChan; // Zero-syscall NetRingChannel exchanging North pressure ghost rows
NetRingChannel<PressureRowPacket> g_SouthPrsChan; // Zero-syscall NetRingChannel exchanging South pressure ghost rows
NetRingChannel<PressureRowPacket> g_EastPrsChan;  // Zero-syscall NetRingChannel exchanging East pressure ghost columns
NetRingChannel<PressureRowPacket> g_WestPrsChan;  // Zero-syscall NetRingChannel exchanging West pressure ghost columns

volatile uint32_t g_BarrierArrived = 0; // Atomic arrival counter for the intra-rank sense-reversing barrier
volatile uint32_t g_BarrierSense   = 0; // Atomic sense toggle releasing intra-rank workers at barrier completion

//---------------------------------
// Allocates the 2 MB huge-page NUMA-local fluid field arena and initializes field pointers
bool AllocateFluidArena(uint8_t NumaNodeId)
{
    g_Arena = static_cast<FluidFieldArena*>(OsAPI::AllocHugePages(sizeof(FluidFieldArena), NumaNodeId));

    if (g_Arena == nullptr)
    {
        return false;
    }

    uint8_t* Raw = reinterpret_cast<uint8_t*>(g_Arena); // Byte-granular pointer for zero-initializing huge-page arena

    for (size_t i = 0; i < sizeof(FluidFieldArena); i++) // Grid column or primary loop iteration index
    {
        Raw[i] = 0;
    }

    g_U     = g_Arena->U;
    g_V     = g_Arena->V;
    g_U1    = g_Arena->U1;
    g_V1    = g_Arena->V1;
    g_P     = g_Arena->P;
    g_PNext = g_Arena->PNext;
    g_Div   = g_Arena->Div;

    return true;
}

//---------------------------------
// Releases the 2 MB huge-page fluid field arena back to the operating system
void ReleaseFluidArena()
{
    if (g_Arena != nullptr)
    {
        OsAPI::FreeHugePages(g_Arena, sizeof(FluidFieldArena));
        g_Arena = nullptr;
    }
}

//---------------------------------
// Executes overlapped 4-way halo exchange, WENO5-Z advection, projection, and energy diagnostics
void KolmogorovSlabWorker(void* Arg)
{
    WorkerSlabArgs* Slab = static_cast<WorkerSlabArgs*>(Arg); // Per-worker horizontal domain slab bounds and diagnostic outputs

    const TileTopology& Tile = Slab->Tile; // 2D Cartesian tile topology descriptor

    uint32_t LocalSense = 0;            // Per-worker sense-reversing barrier phase flag
    uint32_t LocalNx    = Tile.LocalNx; // Interior X width of the local rank tile
    uint32_t LocalNy    = Tile.LocalNy; // Interior Y height of the local rank tile

    // 1. Initialize 2D Kolmogorov shear flow using global (x, y) tile coordinates
    for (uint32_t j = Slab->JStart; j < Slab->JEnd; j++) // Grid row or secondary loop iteration index
    {
        double y = static_cast<double>(Tile.GlobalY0 + (j - kGhost)) * kDx; // Physical Y coordinate

        for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
        {
            double x = static_cast<double>(Tile.GlobalX0 + (i - kGhost)) * kDx; // Physical X coordinate

            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            g_U[c] = SinApprox(kForcingWavenum * y) + 0.05 * SinApprox(x);
            g_V[c] = 0.05 * SinApprox(y);
        }
    }

    if (Tile.Px == 1U)
    {
        WrapLocalPeriodicXRows(LocalNx, Slab->JStart, Slab->JEnd);
    }

    RankBarrierWait(&LocalSense);

    if (Slab->WorkerId == 0U)
    {
        PostVelocityBoundaryHalos(Tile);

        CompleteVelocityBoundaryHalos(Tile);
    }

    RankBarrierWait(&LocalSense);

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

    // 2. Time-stepping loop with 4-way Compute-Communication Overlap
    for (uint32_t Step = 0; Step < kTimeSteps; Step++) // Current simulation or iteration step index
    {
        // Stage A: Worker 0 computes N/S/E/W perimeter frame & posts async 4-way halos
        if (Slab->WorkerId == 0U)
        {
            // North & South full-width boundary strips
            ComputeAdvectionDiffusionBlock(Tile, kGhost, kGhost + LocalNx, kGhost, IntJStart);
            ComputeAdvectionDiffusionBlock(Tile, kGhost, kGhost + LocalNx, IntJEnd, kGhost + LocalNy);

            CommitVelocityBlock(kGhost, kGhost + LocalNx, kGhost, IntJStart);
            CommitVelocityBlock(kGhost, kGhost + LocalNx, IntJEnd, kGhost + LocalNy);

            // West & East vertical boundary strips (when Px > 1)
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

        RankBarrierWait(&LocalSense);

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

        RankBarrierWait(&LocalSense);

        SolvePressureAndProject(Tile, Slab->WorkerId, Slab->JStart, Slab->JEnd, &LocalSense);

        if (Tile.Px == 1U)
        {
            WrapLocalPeriodicXRows(LocalNx, Slab->JStart, Slab->JEnd);
        }

        RankBarrierWait(&LocalSense);

        if (Slab->WorkerId == 0U)
        {
            PostVelocityBoundaryHalos(Tile);

            CompleteVelocityBoundaryHalos(Tile);
        }

        RankBarrierWait(&LocalSense);

        SchedulerEngine::Safepoint();
    }

    // 3. In-situ 2D Tile Kolmogorov Turbulence Diagnostics
    double KeSum   = 0.0;       // Worker-local kinetic energy integral over assigned rows
    double EnsSum  = 0.0;       // Worker-local enstrophy integral over assigned rows
    double CellVol = kDx * kDx; // Physical cell area (kDx * kDx) weighting kinetic energy and enstrophy

    for (uint32_t j = Slab->JStart; j < Slab->JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            double u = g_U[c]; // Horizontal velocity component at cell c
            double v = g_V[c]; // Vertical velocity component at cell c

            double dv_dx = (g_V[CellIdx(i + 1, j)] - g_V[CellIdx(i - 1, j)]) *
                           (0.5 * kInvDx); // 2nd-order central cross-derivative dv/dx for vorticity curl

            double du_dy = (g_U[CellIdx(i, j + 1)] - g_U[CellIdx(i, j - 1)]) *
                           (0.5 * kInvDx); // 2nd-order central cross-derivative du/dy for vorticity curl

            double omega = dv_dx - du_dy; // Cell-centered scalar vorticity curl (dv/dx - du/dy)

            KeSum  += 0.5 * (u * u + v * v) * CellVol;
            EnsSum += 0.5 * (omega * omega) * CellVol;
        }
    }

    Slab->OutKe        = KeSum;
    Slab->OutEnstrophy = EnsSum;
}
} // namespace Kolmogorov

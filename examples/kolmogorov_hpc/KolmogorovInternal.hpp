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
// Architectural Layer: Rank-Internal 2D Tile Huge-Page Arena & 4-Way Barrier Declarations
// Purpose: Declares the 2 MB huge-page fluid field arena, N/S/E/W NetRingChannels, and parameterized 2D tile slab arguments.

#ifndef KOLMOGOROV_INTERNAL_HPP
#define KOLMOGOROV_INTERNAL_HPP

#include "KolmogorovFlow.hpp"

namespace Kolmogorov
{
// 2D Cartesian tile coordinates, local grid dimensions, physical cell spacing, and worker count
struct TileTopology
{
    uint32_t RankId;         // Zero-based distributed cluster rank identifier
    uint32_t RankCount;      // Total rank count across the distributed cluster
    uint32_t Px;             // 2D Cartesian grid width in ranks (Px)
    uint32_t Py;             // 2D Cartesian grid height in ranks (Py)
    uint32_t TileX;          // Zero-based X tile coordinate of this rank
    uint32_t TileY;          // Zero-based Y tile coordinate of this rank
    uint32_t GlobalNx;       // Global domain width in grid cells
    uint32_t GlobalNy;       // Global domain height in grid cells
    uint32_t LocalNx;        // Interior cell width of this rank 2D tile
    uint32_t LocalNy;        // Interior cell height of this rank 2D tile
    uint32_t GlobalX0;       // Global X grid cell offset of this tile bottom-left corner
    uint32_t GlobalY0;       // Global Y grid cell offset of this tile bottom-left corner
    uint32_t WorkersPerRank; // Active intra-rank worker threads (physical cores + HT) on this rank
    uint32_t TimeSteps;      // Maximum explicit Navier-Stokes time steps configured for this run
    uint32_t MaxSeconds;     // Optional wall-clock cutoff in seconds (0 = infinite)
    double   Dx;             // Uniform physical spatial grid cell spacing (2*pi / GlobalNx)
    double   InvDx;          // Reciprocal spatial grid spacing (1 / Dx)
    double   InvDx2;         // Reciprocal squared spatial grid cell spacing (1 / Dx^2)
    double   Dt;             // CFL-scaled explicit time step size adapted to GlobalNx
};

// Per-worker horizontal row slice, execution duration, and local turbulence diagnostic outputs
struct WorkerSlabArgs
{
    TileTopology Tile;         // 2D Cartesian tile topology and physical scale descriptor
    uint32_t     WorkerId;     // Zero-based intra-rank worker task index
    uint32_t     JStart;       // Starting interior Y row index (inclusive) for this worker slab
    uint32_t     JEnd;         // Ending interior Y row index (exclusive) for this worker slab
    double       OutKe;        // Integrated kinetic energy computed over this worker row slice
    double       OutEnstrophy; // Integrated enstrophy computed over this worker row slice
    uint64_t     OutElapsedUs; // Elapsed wall-clock execution duration in microseconds for this worker slab
    uint32_t     OutStepsDone; // Actual explicit time steps completed before step limit or --max-sec cutoff
    bool         OutCutoffHit; // True if execution stopped early due to --max-sec wall-clock cutoff
};

// 2 MB huge-page NUMA-local arena holding U, V, U1, V1, P, PNext, and Div fields
struct FluidFieldArena
{
    double U[kMaxLocalCells];     // Horizontal velocity component at cell c
    double V[kMaxLocalCells];     // Vertical velocity component at cell c
    double U1[kMaxLocalCells];    // Predictor horizontal velocity field U* inside the 2 MB huge-page arena
    double V1[kMaxLocalCells];    // Predictor vertical velocity field V* inside the 2 MB huge-page arena
    double P[kMaxLocalCells];     // Current pressure field P inside the 2 MB huge-page arena
    double PNext[kMaxLocalCells]; // Ping-pong next-sweep pressure buffer PNext inside the 2 MB arena
    double Div[kMaxLocalCells];   // Cell-centered discrete velocity divergence (du/dx + dv/dy)
};

extern FluidFieldArena* g_Arena; // Pointer to the 2 MB huge-page NUMA-local FluidFieldArena

extern double* __restrict__ g_U;     // Restricted pointer to active horizontal velocity field U
extern double* __restrict__ g_V;     // Restricted pointer to active vertical velocity field V
extern double* __restrict__ g_U1;    // Restricted pointer to predictor horizontal velocity field U*
extern double* __restrict__ g_V1;    // Restricted pointer to predictor vertical velocity field V*
extern double* __restrict__ g_P;     // Restricted pointer to Pressure-Poisson field P
extern double* __restrict__ g_PNext; // Restricted pointer to ping-pong next-sweep pressure buffer PNext
extern double* __restrict__ g_Div;   // Restricted pointer to discrete velocity divergence field Div

// 4-Way Cartesian Torus Ring Channels (North, South, East, West)
extern NetRingChannel<VelocityStripPacket> g_NorthVelChan; // Zero-syscall NetRingChannel exchanging North velocity ghost strips
extern NetRingChannel<VelocityStripPacket> g_SouthVelChan; // Zero-syscall NetRingChannel exchanging South velocity ghost strips
extern NetRingChannel<VelocityStripPacket> g_EastVelChan;  // Zero-syscall NetRingChannel exchanging East velocity ghost strips
extern NetRingChannel<VelocityStripPacket> g_WestVelChan;  // Zero-syscall NetRingChannel exchanging West velocity ghost strips

extern NetRingChannel<PressureRowPacket> g_NorthPrsChan; // Zero-syscall NetRingChannel exchanging North pressure ghost rows
extern NetRingChannel<PressureRowPacket> g_SouthPrsChan; // Zero-syscall NetRingChannel exchanging South pressure ghost rows
extern NetRingChannel<PressureRowPacket> g_EastPrsChan;  // Zero-syscall NetRingChannel exchanging East pressure ghost columns
extern NetRingChannel<PressureRowPacket> g_WestPrsChan;  // Zero-syscall NetRingChannel exchanging West pressure ghost columns

extern volatile uint32_t g_BarrierArrived;       // Atomic arrival counter for intra-rank sense-reversing barrier
extern volatile uint32_t g_BarrierSense;         // Atomic sense-reversing phase flag releasing intra-rank workers
extern volatile uint32_t g_ClusterStopRequested; // Atomic cluster-wide stop flag propagated via torus halo tags
extern volatile uint32_t g_LocalStopStep;        // Synchronized target stop step index across all ranks

//---------------------------------
// Sense-reversing cooperative barrier synchronizing ParticipantCount worker tasks within a rank
inline void RankBarrierWait(uint32_t* LocalSense, uint32_t ParticipantCount)
{
    uint32_t Next = (*LocalSense == 0U) ? 1U : 0U; // Toggled sense phase value for current barrier generation

    *LocalSense = Next; // Per-worker sense-reversing barrier phase variable

    if (__atomic_add_fetch(&g_BarrierArrived, 1U, __ATOMIC_ACQ_REL) == ParticipantCount)
    {
        __atomic_store_n(&g_BarrierArrived, 0U, __ATOMIC_RELEASE);
        __atomic_store_n(&g_BarrierSense, Next, __ATOMIC_RELEASE);
    }
    else
    {
        uint32_t SpinCount = 0; // Bounded spin counter yielding across cores under oversubscription

        while (__atomic_load_n(&g_BarrierSense, __ATOMIC_ACQUIRE) != Next)
        {
            if (++SpinCount > 4096U)
            {
                OsAPI::SleepMilliseconds(0);
            }
            else
            {
                __asm__ __volatile__("pause" ::: "memory");
            }
        }
    }
}

uint32_t DetectHardwareThreadsPerNode();

bool BuildValidatedTileTopology(const ClusterCliOptions& Opts, TileTopology* OutTile);

bool AllocateFluidArena(uint8_t NumaNodeId);

void ReleaseFluidArena();

void WrapLocalPeriodicXRows(uint32_t LocalNx, uint32_t JStart, uint32_t JEnd);

void PostVelocityBoundaryHalos(const TileTopology& Tile);

void CompleteVelocityBoundaryHalos(const TileTopology& Tile);

void ExchangePressureHalos(const TileTopology& Tile, uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense);

void ComputeAdvectionDiffusionBlock(const TileTopology& Tile, uint32_t IStart, uint32_t IEnd, uint32_t JStart, uint32_t JEnd);

void CommitVelocityBlock(uint32_t IStart, uint32_t IEnd, uint32_t JStart, uint32_t JEnd);

void SolvePressureAndProject(const TileTopology& Tile, uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense);

void InitializeKolmogorovField(const TileTopology& Tile, uint32_t JStart, uint32_t JEnd);

void ComputeSlabDiagnostics(const TileTopology& Tile, uint32_t JStart, uint32_t JEnd, double* OutKe, double* OutEnstrophy);

void KolmogorovSlabWorker(void* Arg);

void LogRankConnected(ConsoleLogger* Logger, const TileTopology& Tile, uint32_t NorthRank, uint32_t EastRank);

void LogRankCompletion
(
    ConsoleLogger* Logger,            // Line-buffered console logger instance
    const TileTopology& Tile,         // 2D Cartesian tile topology descriptor
    const WorkerSlabArgs* WorkerArgs, // Array of per-worker diagnostic and timing outputs
    uint32_t ActualStepsDone,         // Actual explicit time steps completed on this rank
    bool HitMaxSecCutoff,             // True if solver exited early due to --max-sec cutoff
    uint64_t SolveElapsedUs           // Total rank solver wall-clock duration in microseconds
);

void LogGlobalSummary
(
    ConsoleLogger* Logger,    // Line-buffered console logger instance
    const TileTopology& Tile, // 2D Cartesian tile topology descriptor
    uint32_t ActualStepsDone, // Actual explicit time steps completed across cluster
    uint64_t SolveElapsedUs,  // Total solver wall-clock duration in microseconds
    double GlobalKe,          // Globally reduced kinetic energy across all ranks
    double GlobalEnstrophy    // Globally reduced enstrophy across all ranks
);
} // namespace Kolmogorov
#endif
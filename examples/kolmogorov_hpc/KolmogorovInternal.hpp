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
// Architectural Layer: Rank-Internal Barrier & Solver Kernel Declarations
// Purpose: Provides RankBarrierWait and declares halo, advection, projection, diagnostic, viz, and report routines.

#ifndef KOLMOGOROV_INTERNAL_HPP
#define KOLMOGOROV_INTERNAL_HPP

#include "KolmogorovState.hpp"

namespace Kolmogorov
{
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

bool ExportRankTileSnapshot(const TileTopology& Tile, const char* VizDir, uint32_t Step, uint64_t ElapsedUs);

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

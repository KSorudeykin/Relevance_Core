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
// Purpose: Declares the 2 MB huge-page fluid field arena, N/S/E/W NetRingChannels, and 2D tile slab arguments.

#ifndef KOLMOGOROV_INTERNAL_HPP
#define KOLMOGOROV_INTERNAL_HPP

#include "KolmogorovFlow.hpp"

namespace Kolmogorov
{
// 2D Cartesian tile coordinates, local grid dimensions, and global index offsets
struct TileTopology
{
    uint32_t RankId;    // Zero-based distributed cluster rank identifier
    uint32_t RankCount; // Total rank count across the distributed cluster
    uint32_t Px;        // 2D Cartesian grid width in ranks (Px)
    uint32_t Py;        // 2D Cartesian grid height in ranks (Py)
    uint32_t TileX;     // Zero-based X tile coordinate of this rank
    uint32_t TileY;     // Zero-based Y tile coordinate of this rank
    uint32_t LocalNx;   // Interior cell width of this rank 2D tile
    uint32_t LocalNy;   // Interior cell height of this rank 2D tile
    uint32_t GlobalX0;  // Global X grid cell offset of this tile bottom-left corner
    uint32_t GlobalY0;  // Global Y grid cell offset of this tile bottom-left corner
};

// Per-worker horizontal row slice and local turbulence diagnostic outputs
struct WorkerSlabArgs
{
    TileTopology Tile;         // 2D Cartesian tile topology descriptor
    uint32_t     WorkerId;     // Zero-based intra-rank worker task index
    uint32_t     JStart;       // Starting interior Y row index (inclusive) for this worker slab
    uint32_t     JEnd;         // Ending interior Y row index (exclusive) for this worker slab
    double       OutKe;        // Integrated kinetic energy computed over this worker row slice
    double       OutEnstrophy; // Integrated enstrophy computed over this worker row slice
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

extern volatile uint32_t g_BarrierArrived; // Atomic arrival counter for intra-rank sense-reversing barrier
extern volatile uint32_t g_BarrierSense;   // Atomic sense-reversing phase flag releasing intra-rank workers

bool AllocateFluidArena(uint8_t NumaNodeId);

void ReleaseFluidArena();

//---------------------------------
// Sense-reversing cooperative barrier synchronizing worker tasks within a single rank
inline void RankBarrierWait(uint32_t* LocalSense)
{
    uint32_t Next = (*LocalSense == 0U) ? 1U : 0U; // Next runnable TaskContext selected for context switch

    *LocalSense = Next; // Per-worker sense-reversing barrier phase variable

    if (__atomic_add_fetch(&g_BarrierArrived, 1U, __ATOMIC_ACQ_REL) == kWorkersPerRank)
    {
        __atomic_store_n(&g_BarrierArrived, 0U, __ATOMIC_RELEASE);
        __atomic_store_n(&g_BarrierSense, Next, __ATOMIC_RELEASE);
    }
    else
    {
        while (__atomic_load_n(&g_BarrierSense, __ATOMIC_ACQUIRE) != Next)
        {
            SchedulerEngine::Safepoint();

            __asm__ __volatile__("pause" ::: "memory");
        }
    }
}

void WrapLocalPeriodicXRows(uint32_t LocalNx, uint32_t JStart, uint32_t JEnd);

void PostVelocityBoundaryHalos(const TileTopology& Tile);

void CompleteVelocityBoundaryHalos(const TileTopology& Tile);

void ExchangePressureHalos(const TileTopology& Tile, uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense);

void ComputeAdvectionDiffusionBlock(const TileTopology& Tile, uint32_t IStart, uint32_t IEnd, uint32_t JStart, uint32_t JEnd);

void CommitVelocityBlock(uint32_t IStart, uint32_t IEnd, uint32_t JStart, uint32_t JEnd);

void SolvePressureAndProject(const TileTopology& Tile, uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense);

void KolmogorovSlabWorker(void* Arg);
} // namespace Kolmogorov

#endif

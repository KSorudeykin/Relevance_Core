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
// Architectural Layer: Rank-Internal 2D Tile Structures, Arena Pointers, & Ring Channels
// Purpose: Defines TileTopology, WorkerSlabArgs, FluidFieldArena, global field pointers, and N/S/E/W channels.

#ifndef KOLMOGOROV_STATE_HPP
#define KOLMOGOROV_STATE_HPP

#include "KolmogorovFlow.hpp"

namespace Kolmogorov
{
// 2D Cartesian tile coordinates, local grid dimensions, physical cell spacing, and worker count
struct TileTopology
{
    uint32_t    RankId;         // Zero-based distributed cluster rank identifier
    uint32_t    RankCount;      // Total rank count across the distributed cluster
    uint32_t    Px;             // 2D Cartesian grid width in ranks (Px)
    uint32_t    Py;             // 2D Cartesian grid height in ranks (Py)
    uint32_t    TileX;          // Zero-based X tile coordinate of this rank
    uint32_t    TileY;          // Zero-based Y tile coordinate of this rank
    uint32_t    GlobalNx;       // Global domain width in grid cells
    uint32_t    GlobalNy;       // Global domain height in grid cells
    uint32_t    LocalNx;        // Interior cell width of this rank 2D tile
    uint32_t    LocalNy;        // Interior cell height of this rank 2D tile
    uint32_t    GlobalX0;       // Global X grid cell offset of this tile bottom-left corner
    uint32_t    GlobalY0;       // Global Y grid cell offset of this tile bottom-left corner
    uint32_t    WorkersPerRank; // Active intra-rank worker threads (physical cores + HT) on this rank
    uint32_t    TimeSteps;      // Maximum explicit Navier-Stokes time steps configured for this run
    uint32_t    MaxSeconds;     // Optional wall-clock cutoff in seconds (0 = infinite)
    uint32_t    VizStride;      // Step interval for per-rank binary tile exports (0 = disabled)
    const char* VizDir;         // Output directory path for per-rank binary tile exports
    double      Dx;             // Uniform physical spatial grid cell spacing (2*pi / GlobalNx)
    double      InvDx;          // Reciprocal spatial grid spacing (1 / Dx)
    double      InvDx2;         // Reciprocal squared spatial grid cell spacing (1 / Dx^2)
    double      Dt;             // CFL-scaled explicit time step size adapted to GlobalNx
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
} // namespace Kolmogorov

#endif

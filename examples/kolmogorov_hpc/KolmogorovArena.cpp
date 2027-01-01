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
// Architectural Layer: Huge-Page NUMA Fluid Arena & 4-Way Ring Channel State
// Purpose: Owns the 2 MB huge-page fluid field arena, 4-way NetRingChannels, and sense-reversing barrier state.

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

volatile uint32_t g_BarrierArrived       = 0;          // Atomic arrival counter for the intra-rank sense-reversing barrier
volatile uint32_t g_BarrierSense         = 0;          // Atomic sense toggle releasing intra-rank workers at barrier completion
volatile uint32_t g_ClusterStopRequested = 0;          // Atomic cluster-wide stop flag propagated via torus halo tags
volatile uint32_t g_LocalStopStep        = 0xFFFFFFFFU; // Synchronized target stop step index across all ranks

//---------------------------------
// Allocates the 2 MB huge-page NUMA-local fluid field arena and initializes field pointers
bool AllocateFluidArena(uint8_t NumaNodeId)
{
    __atomic_store_n(&g_ClusterStopRequested, 0U, __ATOMIC_RELEASE);
    __atomic_store_n(&g_LocalStopStep, 0xFFFFFFFFU, __ATOMIC_RELEASE);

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
} // namespace Kolmogorov

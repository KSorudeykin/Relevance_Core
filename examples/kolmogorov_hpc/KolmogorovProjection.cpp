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
// Architectural Layer: Two-Level Pressure-Poisson Solver & Hodge-Helmholtz Projection
// Purpose: Computes velocity divergence, performs L2-cache-local Poisson relaxation sweeps, and projects divergence-free velocity.

#include "KolmogorovInternal.hpp"

namespace Kolmogorov
{
//---------------------------------
// Solves the 2D Pressure-Poisson equation via two-level sweeps and projects divergence-free velocity
void SolvePressureAndProject(const TileTopology& Tile, uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense)
{
    double* __restrict__ U     = g_U;     // Horizontal velocity component at cell c
    double* __restrict__ V     = g_V;     // Vertical velocity component at cell c
    double* __restrict__ P     = g_P;     // Restricted pointer to current Pressure-Poisson iterate field P
    double* __restrict__ PNext = g_PNext; // Restricted pointer to next Pressure-Poisson sweep buffer PNext
    double* __restrict__ Div   = g_Div;   // Cell-centered discrete velocity divergence (du/dx + dv/dy)

    uint32_t LocalNx = Tile.LocalNx;        // Interior X width of the local rank tile
    uint32_t Workers = Tile.WorkersPerRank; // Active intra-rank worker count synchronizing at barriers
    double   Dx2     = Tile.Dx * Tile.Dx;   // Squared dynamic spatial grid spacing (Dx^2)
    double   InvDx   = Tile.InvDx;          // Dynamic reciprocal spatial grid spacing (1 / Dx)
    double   Dt      = Tile.Dt;             // CFL-scaled explicit time step size adapted to GlobalNx

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kMaxStrideX + i)

            Div[c] = ((U[CellIdx(i + 1, j)] - U[CellIdx(i - 1, j)]) + (V[CellIdx(i, j + 1)] - V[CellIdx(i, j - 1)])) * (0.5 * InvDx / Dt);
        }
    }

    RankBarrierWait(LocalSense, Workers);

    for (uint32_t Outer = 0; Outer < kOuterPressureSyncs; Outer++) // Outer Pressure-Poisson halo synchronization iteration index
    {
        ExchangePressureHalos(Tile, WorkerId, JStart, JEnd, LocalSense);

        for (uint32_t Inner = 0; Inner < kInnerLocalSweeps; Inner++) // Inner local Jacobi/Gauss-Seidel relaxation sweep index
        {
            for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
            {
                for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
                {
                    uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kMaxStrideX + i)

                    PNext[c] =
                        0.25 * (P[CellIdx(i - 1, j)] + P[CellIdx(i + 1, j)] + P[CellIdx(i, j - 1)] + P[CellIdx(i, j + 1)] - (Dx2 * Div[c]));
                }
            }

            RankBarrierWait(LocalSense, Workers);

            for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
            {
                for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
                {
                    uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kMaxStrideX + i)

                    P[c] = PNext[c];
                }
            }

            RankBarrierWait(LocalSense, Workers);
        }
    }

    ExchangePressureHalos(Tile, WorkerId, JStart, JEnd, LocalSense);

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kMaxStrideX + i)

            U[c] -= Dt * (P[CellIdx(i + 1, j)] - P[CellIdx(i - 1, j)]) * (0.5 * InvDx);
            V[c] -= Dt * (P[CellIdx(i, j + 1)] - P[CellIdx(i, j - 1)]) * (0.5 * InvDx);
        }
    }
}
} // namespace Kolmogorov

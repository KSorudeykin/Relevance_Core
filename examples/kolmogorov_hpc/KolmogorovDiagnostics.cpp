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
// Architectural Layer: Kolmogorov Flow Initializer & In-Situ Turbulence Diagnostics
// Purpose: Initializes 2D periodic Kolmogorov shear velocity fields and integrates slab kinetic energy and enstrophy.

#include "KolmogorovInternal.hpp"

namespace Kolmogorov
{
//---------------------------------
// Initializes 2D Kolmogorov shear flow velocity fields on [JStart, JEnd) using global coordinates
void InitializeKolmogorovField(const TileTopology& Tile, uint32_t JStart, uint32_t JEnd)
{
    uint32_t LocalNx = Tile.LocalNx; // Interior X width of the local rank tile
    double   Dx      = Tile.Dx;      // Dynamic physical spatial grid cell spacing

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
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
        WrapLocalPeriodicXRows(LocalNx, JStart, JEnd);
    }
}


//---------------------------------
// Integrates local kinetic energy and vorticity enstrophy over slab rows [JStart, JEnd)
void ComputeSlabDiagnostics(const TileTopology& Tile, uint32_t JStart, uint32_t JEnd, double* OutKe, double* OutEnstrophy)
{
    uint32_t LocalNx = Tile.LocalNx;      // Interior X width of the local rank tile
    double   InvDx   = Tile.InvDx;        // Dynamic reciprocal spatial grid spacing
    double   CellVol = Tile.Dx * Tile.Dx; // Physical cell area (Dx * Dx) weighting kinetic energy and enstrophy
    double   KeSum   = 0.0;               // Worker-local kinetic energy integral over assigned rows
    double   EnsSum  = 0.0;               // Worker-local enstrophy integral over assigned rows

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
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

    *OutKe        = KeSum;
    *OutEnstrophy = EnsSum;
}
} // namespace Kolmogorov

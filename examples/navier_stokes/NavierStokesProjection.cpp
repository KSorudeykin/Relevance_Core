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
// Architectural Layer: Parallel Geometric Multigrid V-Cycle & Hodge-Helmholtz Projection
// Purpose: Solves the Pressure-Poisson equation across 8 grid levels and projects velocity onto divergence-free space.

#include "NavierStokes.hpp"

namespace NavierStokes
{
//---------------------------------
// Solves Pressure-Poisson via Parallel Geometric Multigrid V-Cycles & projects velocity
void SolveMultigridProjectionSlab(uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense)
{
    // 1. Compute velocity divergence RHS: div(u*) / dt
    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + kNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            double dux = (g_U[CellIdx(i + 1, j)] - g_U[CellIdx(i - 1, j)]) *
                         (0.5 * kInvDx); // 2nd-order central horizontal velocity derivative du/dx

            double dvy =
                (g_V[CellIdx(i, j + 1)] - g_V[CellIdx(i, j - 1)]) * (0.5 * kInvDx); // 2nd-order central vertical velocity derivative dv/dy

            g_DivU[c] = (dux + dvy) / kDt;
        }
    }

    g_StepBarrier.Wait(LocalSense);

    // 2. Execute kMgVCycles full Geometric Multigrid V-Cycles across kMgLevels
    for (uint32_t Cycle = 0; Cycle < kMgVCycles; Cycle++) // Geometric Multigrid V-cycle counter (0..kMgVCycles-1)
    {
        // Downward leg: Pre-smooth & Restrict from Level 0 down to Level kMgLevels - 2
        for (uint32_t L = 0; L + 1U < kMgLevels; L++) // Downward V-cycle restriction level index (0..kMgLevels-2)
        {
            MgLevelView Fine   = GetMgLevelView(L);      // Fine Geometric Multigrid level view descriptor
            MgLevelView Coarse = GetMgLevelView(L + 1U); // Coarse Geometric Multigrid level view descriptor

            uint32_t fRows  = Fine.Ny / kWorkerTasks;          // Fine-level Y rows per slab worker during downward V-cycle sweep
            uint32_t fStart = Fine.Ghost + (WorkerId * fRows); // Inclusive starting offset or boundary for f

            uint32_t fEnd = (WorkerId + 1U == kWorkerTasks)
                                ? (Fine.Ghost + Fine.Ny)
                                : (Fine.Ghost + ((WorkerId + 1U) * fRows)); // Exclusive upper bound or limit for f

            uint32_t cRows  = Coarse.Ny / kWorkerTasks;          // Coarse-level Y rows per slab worker during residual restriction
            uint32_t cStart = Coarse.Ghost + (WorkerId * cRows); // Inclusive starting offset or boundary for c

            uint32_t cEnd = (WorkerId + 1U == kWorkerTasks)
                                ? (Coarse.Ghost + Coarse.Ny)
                                : (Coarse.Ghost + ((WorkerId + 1U) * cRows)); // Exclusive upper bound or limit for c

            SmoothRedBlackSlab(Fine, fStart, fEnd, kMgPreSmooth, LocalSense);

            RestrictResidualSlab(Fine, Coarse, fStart, fEnd, cStart, cEnd, LocalSense);
        }

        // Coarsest Grid Solve (4x4 grid on Level kMgLevels - 1)
        {
            MgLevelView Coarsest = GetMgLevelView(kMgLevels - 1U); // Coarsest 4x4 Geometric Multigrid level view descriptor

            uint32_t rows  = Coarsest.Ny / kWorkerTasks;         // Coarsest-level Y rows per slab worker during bottom relaxation
            uint32_t start = Coarsest.Ghost + (WorkerId * rows); // Inclusive starting offset or boundary for

            uint32_t end = (WorkerId + 1U == kWorkerTasks)
                               ? (Coarsest.Ghost + Coarsest.Ny)
                               : (Coarsest.Ghost + ((WorkerId + 1U) * rows)); // Exclusive upper bound or limit for

            SmoothRedBlackSlab(Coarsest, start, end, kMgCoarseIter, LocalSense);
        }

        // Upward leg: Prolongate correction & Post-smooth back up to Level 0
        for (int32_t L = static_cast<int32_t>(kMgLevels) - 2; L >= 0;
             L--) // Upward V-cycle prolongation level index (kMgLevels-2 down to 0)
        {
            MgLevelView Fine   = GetMgLevelView(static_cast<uint32_t>(L));     // Fine Geometric Multigrid level view descriptor
            MgLevelView Coarse = GetMgLevelView(static_cast<uint32_t>(L + 1)); // Coarse Geometric Multigrid level view descriptor

            uint32_t fRows  = Fine.Ny / kWorkerTasks;          // Fine-level Y rows per slab worker during upward prolongation sweep
            uint32_t fStart = Fine.Ghost + (WorkerId * fRows); // Inclusive starting offset or boundary for f

            uint32_t fEnd = (WorkerId + 1U == kWorkerTasks)
                                ? (Fine.Ghost + Fine.Ny)
                                : (Fine.Ghost + ((WorkerId + 1U) * fRows)); // Exclusive upper bound or limit for f

            ProlongateAndCorrectSlab(Coarse, Fine, fStart, fEnd, LocalSense);

            SmoothRedBlackSlab(Fine, fStart, fEnd, kMgPostSmooth, LocalSense);
        }
    }

    // 3. Hodge-Helmholtz velocity projection onto divergence-free space
    ApplyNeumannSlab(GetMgLevelView(0U), JStart, JEnd);

    g_StepBarrier.Wait(LocalSense);

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + kNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            double dpx = (g_P[CellIdx(i + 1, j)] - g_P[CellIdx(i - 1, j)]) *
                         (0.5 * kInvDx); // 2nd-order central pressure gradient dP/dx at cell (i, j)

            double dpy = (g_P[CellIdx(i, j + 1)] - g_P[CellIdx(i, j - 1)]) *
                         (0.5 * kInvDx); // 2nd-order central pressure gradient dP/dy at cell (i, j)

            g_U[c] -= kDt * dpx;
            g_V[c] -= kDt * dpy;
        }
    }
}
} // namespace NavierStokes

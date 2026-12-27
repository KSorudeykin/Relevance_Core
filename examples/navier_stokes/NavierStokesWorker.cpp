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
// Architectural Layer: Navier-Stokes Domain Slab Worker Task
// Purpose: Executes 60 SSP-RK3 + Multigrid time steps across horizontal domain slabs and computes residual divergence.

#include "NavierStokes.hpp"

namespace NavierStokes
{
alignas(64) double g_U[kTotalCells];       // Primary horizontal velocity field U (512x512 + 3-cell ghost apron)
alignas(64) double g_V[kTotalCells];       // Primary vertical velocity field V (512x512 + 3-cell ghost apron)
alignas(64) double g_UStage1[kTotalCells]; // SSP-RK3 stage-1 intermediate horizontal velocity field
alignas(64) double g_VStage1[kTotalCells]; // SSP-RK3 stage-1 intermediate vertical velocity field
alignas(64) double g_UStage2[kTotalCells]; // SSP-RK3 stage-2 intermediate horizontal velocity field
alignas(64) double g_VStage2[kTotalCells]; // SSP-RK3 stage-2 intermediate vertical velocity field
alignas(64) double g_P[kTotalCells];       // Cavity pressure field solved by 8-level Geometric Multigrid
alignas(64) double g_DivU[kTotalCells];    // Intermediate velocity divergence driving the Pressure-Poisson RHS

alignas(64) CooperativeBarrier g_StepBarrier; // Sense-reversing cooperative barrier synchronizing all 4 slab workers

//---------------------------------
// Worker routine solving domain slab [JStart, JEnd) across SSP-RK3 + Multigrid Projection
void NavierStokesSlabWorker(void* Arg)
{
    SlabWorkerArgs* Slab = static_cast<SlabWorkerArgs*>(Arg); // Per-worker horizontal domain slab bounds and diagnostic outputs

    uint32_t LocalSense = 0; // Per-worker sense-reversing barrier phase flag

    for (uint32_t Step = 0; Step < kTimeSteps; Step++) // Current simulation or iteration step index
    {
        // 1. SSP-RK3 Stage 1
        ApplyVelocityBoundaryConditions(g_U, g_V, Slab->JStart, Slab->JEnd);

        g_StepBarrier.Wait(&LocalSense);

        ComputeConvectionDiffusionRHS(g_U, g_V, g_UStage1, g_VStage1, 0.0, 1.0, g_U, g_V, Slab->JStart, Slab->JEnd);

        g_StepBarrier.Wait(&LocalSense);

        // 2. SSP-RK3 Stage 2
        ApplyVelocityBoundaryConditions(g_UStage1, g_VStage1, Slab->JStart, Slab->JEnd);

        g_StepBarrier.Wait(&LocalSense);

        ComputeConvectionDiffusionRHS(g_UStage1, g_VStage1, g_UStage2, g_VStage2, 0.75, 0.25, g_U, g_V, Slab->JStart, Slab->JEnd);

        g_StepBarrier.Wait(&LocalSense);

        // 3. SSP-RK3 Stage 3 -> Intermediate Velocity u*
        ApplyVelocityBoundaryConditions(g_UStage2, g_VStage2, Slab->JStart, Slab->JEnd);

        g_StepBarrier.Wait(&LocalSense);

        ComputeConvectionDiffusionRHS(g_UStage2, g_VStage2, g_U, g_V, (1.0 / 3.0), (2.0 / 3.0), g_U, g_V, Slab->JStart, Slab->JEnd);

        ApplyVelocityBoundaryConditions(g_U, g_V, Slab->JStart, Slab->JEnd);

        g_StepBarrier.Wait(&LocalSense);

        // 4. Parallel Geometric Multigrid V-Cycle Pressure-Poisson Projection
        SolveMultigridProjectionSlab(Slab->WorkerId, Slab->JStart, Slab->JEnd, &LocalSense);

        SchedulerEngine::Safepoint();

        g_StepBarrier.Wait(&LocalSense);
    }

    // 5. Final slab kinetic energy & interior residual divergence diagnostics
    double   LocalKE  = 0.0;               // Slab-local kinetic energy integral computed after final time step
    double   MaxDiv   = 0.0;               // Maximum discrete velocity divergence observed across this slab
    double   CellArea = kDx * kDx;         // Physical grid cell area (kDx * kDx) weighting kinetic energy
    uint32_t JMinInt  = kGhost + 2U;       // First interior Y row (kGhost + 2) excluding wall boundary stencils
    uint32_t JMaxInt  = kGhost + kNy - 2U; // Last interior Y row (kGhost + kNy - 2) excluding lid boundary stencils

    for (uint32_t j = Slab->JStart; j < Slab->JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + kNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            double u = g_U[c]; // Horizontal velocity component at cell c
            double v = g_V[c]; // Vertical velocity component at cell c

            LocalKE += 0.5 * ((u * u) + (v * v)) * CellArea;

            if (j >= JMinInt && j < JMaxInt && i >= (kGhost + 2U) && i < (kGhost + kNx - 2U))
            {
                double div = AbsD(((g_U[CellIdx(i + 1, j)] - g_U[CellIdx(i - 1, j)]) + (g_V[CellIdx(i, j + 1)] - g_V[CellIdx(i, j - 1)])) *
                                  (0.5 * kInvDx)); // Cell-centered discrete velocity divergence magnitude |du/dx + dv/dy|

                if (div > MaxDiv)
                {
                    MaxDiv = div;
                }
            }
        }
    }

    Slab->LocalKineticEnergy = LocalKE;
    Slab->LocalMaxDiv        = MaxDiv;
}
} // namespace NavierStokes

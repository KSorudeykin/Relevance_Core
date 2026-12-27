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
// Architectural Layer: Geometric Multigrid Restriction, Prolongation, & Red-Black Smoother
// Purpose: Implements coarse-grid views, full-weighting residual restriction, bilinear prolongation, and Red-Black Gauss-Seidel sweeps.

#include "NavierStokes.hpp"

namespace
{
//---------------------------------
// Computes total grid cell count across all coarse Geometric Multigrid levels at compile time
constexpr size_t ComputeMgCoarseBufferCells()
{
    size_t   Total = 0;                 // Cumulative cell count across coarse Multigrid levels 1..7
    uint32_t Nx    = NavierStokes::kNx; // Grid width at the current Multigrid level during size summation
    uint32_t Ny    = NavierStokes::kNy; // Grid height at the current Multigrid level during size summation

    for (uint32_t L = 1; L < NavierStokes::kMgLevels; L++) // Coarse Multigrid level index (1..kMgLevels-1)
    {
        Nx    >>= 1U;
        Ny    >>= 1U;
        Total  += static_cast<size_t>(Nx + 2U) * static_cast<size_t>(Ny + 2U);
    }

    return (Total > 0) ? Total : 16ULL;
}

constexpr size_t kMgCoarseCells = ComputeMgCoarseBufferCells(); // Total cell count across coarse Multigrid levels 1..7

alignas(64) double g_MgPhiPool[kMgCoarseCells];            // Contiguous pressure correction buffer for coarse levels 1..7
alignas(64) double g_MgRhsPool[kMgCoarseCells];            // Contiguous restricted residual buffer for coarse levels 1..7
alignas(64) double g_MgResFine[NavierStokes::kTotalCells]; // Fine-grid Poisson residual buffer restricted onto level 1

//---------------------------------
// Computes the flat 1D array offset (j * StrideX + i) for a Geometric Multigrid level
inline uint32_t MgIdx(const NavierStokes::MgLevelView& Lv, uint32_t i, uint32_t j)
{
    return (j * Lv.StrideX) + i;
}
} // namespace

namespace NavierStokes
{
//---------------------------------
// Returns grid dimensions, spacing, and Phi/Rhs pointers for Multigrid level L
MgLevelView GetMgLevelView(uint32_t Level)
{
    if (Level == 0U)
    {
        return MgLevelView{g_P, g_DivU, kNx, kNy, kStrideX, kGhost, kDx};
    }

    size_t   Offset = 0;   // Flat cell offset into g_MgPhiPool/g_MgRhsPool for target Level
    uint32_t Nx     = kNx; // Interior grid width at the requested Multigrid Level
    uint32_t Ny     = kNy; // Interior grid height at the requested Multigrid Level
    double   H      = kDx; // Uniform spatial grid cell spacing

    for (uint32_t L = 1; L < Level; L++) // Loop index advancing offset from level 1 up to target Level
    {
        Nx     >>= 1U;
        Ny     >>= 1U;
        H       *= 2.0;
        Offset  += static_cast<size_t>(Nx + 2U) * static_cast<size_t>(Ny + 2U);
    }

    Nx >>= 1U;
    Ny >>= 1U;
    H   *= 2.0;

    return MgLevelView{&g_MgPhiPool[Offset], &g_MgRhsPool[Offset], Nx, Ny, Nx + 2U, 1U, H};
}

//---------------------------------
// Enforces homogeneous Neumann pressure boundary conditions along cavity walls
void ApplyNeumannSlab(const MgLevelView& Lv, uint32_t RowStart, uint32_t RowEnd)
{
    uint32_t g = Lv.Ghost; // Ghost cell offset index

    for (uint32_t j = RowStart; j < RowEnd; j++) // Grid row or secondary loop iteration index
    {
        Lv.Phi[MgIdx(Lv, g - 1U, j)]    = Lv.Phi[MgIdx(Lv, g, j)];
        Lv.Phi[MgIdx(Lv, g + Lv.Nx, j)] = Lv.Phi[MgIdx(Lv, g + Lv.Nx - 1U, j)];
    }

    if (RowStart == g)
    {
        for (uint32_t i = g; i < g + Lv.Nx; i++) // Grid column or primary loop iteration index
        {
            Lv.Phi[MgIdx(Lv, i, g - 1U)] = Lv.Phi[MgIdx(Lv, i, g)];
        }
    }

    if (RowEnd == g + Lv.Ny)
    {
        for (uint32_t i = g; i < g + Lv.Nx; i++) // Grid column or primary loop iteration index
        {
            Lv.Phi[MgIdx(Lv, i, g + Lv.Ny)] = Lv.Phi[MgIdx(Lv, i, g + Lv.Ny - 1U)];
        }
    }
}

//---------------------------------
// Performs parallel Red-Black Gauss-Seidel relaxation sweeps on a horizontal grid slab
void SmoothRedBlackSlab(const MgLevelView& Lv, uint32_t RowStart, uint32_t RowEnd, uint32_t Sweeps, uint32_t* LocalSense)
{
    uint32_t g  = Lv.Ghost;    // Ghost cell offset index
    double   h2 = Lv.H * Lv.H; // Squared grid spacing (h^2) at Multigrid level Lv

    for (uint32_t s = 0; s < Sweeps; s++) // Red-Black Gauss-Seidel sweep counter (0..Sweeps-1)
    {
        for (uint32_t Color = 0; Color < 2U; Color++) // Checkerboard parity pass (0 = Red cells, 1 = Black cells)
        {
            ApplyNeumannSlab(Lv, RowStart, RowEnd);

            g_StepBarrier.Wait(LocalSense);

            for (uint32_t j = RowStart; j < RowEnd; j++) // Grid row or secondary loop iteration index
            {
                uint32_t jRel  = j - g;                     // Zero-based interior row index used for Red-Black parity check
                uint32_t Start = g + ((jRel + Color) & 1U); // Inclusive starting offset or boundary for

                for (uint32_t i = Start; i < g + Lv.Nx; i += 2U) // Grid column or primary loop iteration index
                {
                    uint32_t c = MgIdx(Lv, i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

                    double sumNbrs = Lv.Phi[MgIdx(Lv, i - 1U, j)] + Lv.Phi[MgIdx(Lv, i + 1U, j)] + Lv.Phi[MgIdx(Lv, i, j - 1U)] +
                                     Lv.Phi[MgIdx(Lv, i, j + 1U)]; // Sum of 4-point cardinal neighbor pressure values

                    Lv.Phi[c] = 0.25 * (sumNbrs - (h2 * Lv.Rhs[c]));
                }
            }

            g_StepBarrier.Wait(LocalSense);
        }
    }
}

//---------------------------------
// Computes fine-grid Poisson residual and restricts it to the coarse grid via full weighting
void RestrictResidualSlab
(
    const MgLevelView& Fine,   // Fine Geometric Multigrid level view
    const MgLevelView& Coarse, // Coarse Geometric Multigrid level view
    uint32_t FineRowStart,     // Starting fine-grid Y row index (inclusive)
    uint32_t FineRowEnd,       // Ending fine-grid Y row index (exclusive)
    uint32_t CoarseRowStart,   // Starting coarse-grid Y row index (inclusive)
    uint32_t CoarseRowEnd,     // Ending coarse-grid Y row index (exclusive)
    uint32_t* LocalSense       // Per-worker sense-reversing barrier phase pointer
)
{
    uint32_t fg     = Fine.Ghost;              // Ghost apron width of the fine Multigrid level
    uint32_t cg     = Coarse.Ghost;            // Ghost apron width of the coarse Multigrid level
    double   invFh2 = 1.0 / (Fine.H * Fine.H); // Reciprocal squared fine-grid cell spacing (1 / Fine.H^2)

    ApplyNeumannSlab(Fine, FineRowStart, FineRowEnd);

    g_StepBarrier.Wait(LocalSense);

    for (uint32_t j = FineRowStart; j < FineRowEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = fg; i < fg + Fine.Nx; i++) // Grid column or primary loop iteration index
        {
            uint32_t fc = MgIdx(Fine, i, j); // Flattened 1D fine-grid cell index (j * Fine.StrideX + i)

            double lapPhi = (Fine.Phi[MgIdx(Fine, i - 1U, j)] + Fine.Phi[MgIdx(Fine, i + 1U, j)] + Fine.Phi[MgIdx(Fine, i, j - 1U)] +
                             Fine.Phi[MgIdx(Fine, i, j + 1U)] - 4.0 * Fine.Phi[fc]) *
                            invFh2; // 5-point discrete Laplacian of Fine.Phi at cell (i, j)

            g_MgResFine[fc] = Fine.Rhs[fc] - lapPhi;
        }
    }

    g_StepBarrier.Wait(LocalSense);

    for (uint32_t cj = CoarseRowStart; cj < CoarseRowEnd; cj++) // Coarse-grid Y row index being restricted from fine children
    {
        uint32_t fj0 = fg + ((cj - cg) * 2U); // Lower fine-grid Y row index (fg + 2 * (cj - cg)) in 2x2 restriction
        uint32_t fj1 = fj0 + 1U;              // Upper fine-grid Y row index (fj0 + 1) in 2x2 full-weighting stencil

        for (uint32_t ci = cg; ci < cg + Coarse.Nx; ci++) // Coarse-grid X column index being restricted from fine children
        {
            uint32_t fi0 = fg + ((ci - cg) * 2U); // Left fine-grid X column index (fg + 2 * (ci - cg)) in 2x2 restriction
            uint32_t fi1 = fi0 + 1U;              // Right fine-grid X column index (fi0 + 1) in 2x2 full-weighting stencil

            uint32_t cc = MgIdx(Coarse, ci, cj); // Flattened 1D coarse-grid cell index (cj * Coarse.StrideX + ci)

            Coarse.Rhs[cc] = 0.25 * (g_MgResFine[MgIdx(Fine, fi0, fj0)] + g_MgResFine[MgIdx(Fine, fi1, fj0)] +
                                     g_MgResFine[MgIdx(Fine, fi0, fj1)] + g_MgResFine[MgIdx(Fine, fi1, fj1)]);
            Coarse.Phi[cc] = 0.0;
        }
    }

    g_StepBarrier.Wait(LocalSense);
}

//---------------------------------
// Interpolates coarse-grid pressure error via bilinear prolongation and corrects the fine grid
void ProlongateAndCorrectSlab
(
    const MgLevelView& Coarse, // Coarse Geometric Multigrid level view
    const MgLevelView& Fine,   // Fine Geometric Multigrid level view
    uint32_t FineRowStart,     // Starting fine-grid Y row index (inclusive)
    uint32_t FineRowEnd,       // Ending fine-grid Y row index (exclusive)
    uint32_t* LocalSense       // Per-worker sense-reversing barrier phase pointer
)
{
    uint32_t fg = Fine.Ghost;   // Ghost apron width of the fine Multigrid level
    uint32_t cg = Coarse.Ghost; // Ghost apron width of the coarse Multigrid level

    ApplyNeumannSlab(Coarse, cg, cg + Coarse.Ny);

    g_StepBarrier.Wait(LocalSense);

    for (uint32_t fj = FineRowStart; fj < FineRowEnd; fj++) // Fine-grid Y row index receiving bilinearly prolonged correction
    {
        uint32_t jRel = fj - fg;                      // Zero-based fine-grid Y index selecting nearest coarse neighbor
        uint32_t cj   = cg + (jRel >> 1U);            // Coarse-grid Y row index corresponding to fine row fj
        int32_t  dj   = ((jRel & 1U) == 0U) ? -1 : 1; // Coarse Y interpolation offset (-1 for even fine row, +1 for odd)

        for (uint32_t fi = fg; fi < fg + Fine.Nx; fi++) // Fine-grid X column index receiving bilinearly prolonged correction
        {
            uint32_t iRel = fi - fg;                      // Zero-based fine-grid X index selecting nearest coarse neighbor
            uint32_t ci   = cg + (iRel >> 1U);            // Coarse-grid X column index corresponding to fine column fi
            int32_t  di   = ((iRel & 1U) == 0U) ? -1 : 1; // Coarse X interpolation offset (-1 for even fine col, +1 for odd)

            uint32_t ciNbr = static_cast<uint32_t>(static_cast<int32_t>(ci) +
                                                   di); // Adjacent coarse-grid X neighbor index (ci + di) for bilinear interpolation

            uint32_t cjNbr = static_cast<uint32_t>(static_cast<int32_t>(cj) +
                                                   dj); // Adjacent coarse-grid Y neighbor index (cj + dj) for bilinear interpolation

            double e00 = Coarse.Phi[MgIdx(Coarse, ci, cj)];       // Flattened 2D array offset within the active Multigrid level
            double e10 = Coarse.Phi[MgIdx(Coarse, ciNbr, cj)];    // Flattened 2D array offset within the active Multigrid level
            double e01 = Coarse.Phi[MgIdx(Coarse, ci, cjNbr)];    // Flattened 2D array offset within the active Multigrid level
            double e11 = Coarse.Phi[MgIdx(Coarse, ciNbr, cjNbr)]; // Flattened 2D array offset within the active Multigrid level

            Fine.Phi[MgIdx(Fine, fi, fj)] += (0.5625 * e00) + (0.1875 * e10) + (0.1875 * e01) + (0.0625 * e11);
        }
    }

    g_StepBarrier.Wait(LocalSense);
}
} // namespace NavierStokes

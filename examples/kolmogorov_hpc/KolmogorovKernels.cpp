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
// Architectural Layer: Vectorized 2D Tile WENO5-Z Advection & Two-Level Pressure-Poisson Kernels
// Purpose: Executes 5th-order upwind convection, viscous diffusion, Kolmogorov forcing, and L2-cache-local Poisson sweeps on 2D tiles.

#include "KolmogorovInternal.hpp"

namespace
{
//---------------------------------
// Reconstructs 5th-order WENO5-Z upwind flux values using Borges smoothness indicators
inline double Weno5Z(double vm2, double vm1, double v0, double vp1, double vp2)
{
    constexpr double eps = 1e-12;                                  // Regularization epsilon (1e-12) preventing division by zero in WENO5-Z
    double q0 = (2.0 * vm2 - 7.0 * vm1 + 11.0 * v0) * (1.0 / 6.0); // 3rd-order left-biased WENO5 candidate polynomial reconstruction 0
    double q1 = (-vm1 + 5.0 * v0 + 2.0 * vp1) * (1.0 / 6.0);       // 3rd-order centered WENO5 candidate polynomial reconstruction 1
    double q2 = (2.0 * v0 + 5.0 * vp1 - vp2) * (1.0 / 6.0);        // 3rd-order right-biased WENO5 candidate polynomial reconstruction 2

    double b0 =
        (13.0 / 12.0) * (vm2 - 2.0 * vm1 + v0) * (vm2 - 2.0 * vm1 + v0) +
        0.25 * (vm2 - 4.0 * vm1 + 3.0 * v0) * (vm2 - 4.0 * vm1 + 3.0 * v0); // Jiang-Shu smoothness indicator beta_0 for WENO5 stencil 0

    double b1 = (13.0 / 12.0) * (vm1 - 2.0 * v0 + vp1) * (vm1 - 2.0 * v0 + vp1) +
                0.25 * (vm1 - vp1) * (vm1 - vp1); // Jiang-Shu smoothness indicator beta_1 for WENO5 stencil 1

    double b2 =
        (13.0 / 12.0) * (v0 - 2.0 * vp1 + vp2) * (v0 - 2.0 * vp1 + vp2) +
        0.25 * (3.0 * v0 - 4.0 * vp1 + vp2) * (3.0 * v0 - 4.0 * vp1 + vp2); // Jiang-Shu smoothness indicator beta_2 for WENO5 stencil 2

    double tau = Kolmogorov::AbsD(b0 - b2);                             // Global 5th-order WENO5-Z smoothness parameter |beta_0 - beta_2|
    double a0  = 0.1 * (1.0 + (tau / (b0 + eps)) * (tau / (b0 + eps))); // Nonlinear WENO5-Z unnormalized weight alpha_0 for stencil 0
    double a1  = 0.6 * (1.0 + (tau / (b1 + eps)) * (tau / (b1 + eps))); // Nonlinear WENO5-Z unnormalized weight alpha_1 for stencil 1
    double a2  = 0.3 * (1.0 + (tau / (b2 + eps)) * (tau / (b2 + eps))); // Nonlinear WENO5-Z unnormalized weight alpha_2 for stencil 2

    return (a0 * q0 + a1 * q1 + a2 * q2) / (a0 + a1 + a2);
}
} // namespace

namespace Kolmogorov
{
//---------------------------------
// Computes WENO5-Z convective derivatives, viscous Laplacian, and Kolmogorov forcing on a 2D block
void ComputeAdvectionDiffusionBlock(const TileTopology& Tile, uint32_t IStart, uint32_t IEnd, uint32_t JStart, uint32_t JEnd)
{
    const double* __restrict__ U = g_U;  // Horizontal velocity component at cell c
    const double* __restrict__ V = g_V;  // Vertical velocity component at cell c
    double* __restrict__ U1      = g_U1; // Restricted pointer to predictor horizontal velocity U*
    double* __restrict__ V1      = g_V1; // Restricted pointer to predictor vertical velocity V*

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        double y     = static_cast<double>(Tile.GlobalY0 + (j - kGhost)) * kDx; // Physical Y coordinate
        double force = kForcingAmplitude * SinApprox(kForcingWavenum * y);      // Sinusoidal Kolmogorov body forcing term along X

        for (uint32_t i = IStart; i < IEnd; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            double u = U[c]; // Horizontal velocity component at cell c
            double v = V[c]; // Vertical velocity component at cell c

            double ux = (u >= 0.0) // Upwind 5th-order WENO5-Z X-derivative du/dx at cell (i, j)
                            ? (Weno5Z(U[CellIdx(i - 2, j)], U[CellIdx(i - 1, j)], u, U[CellIdx(i + 1, j)], U[CellIdx(i + 2, j)]) -
                               Weno5Z(U[CellIdx(i - 3, j)], U[CellIdx(i - 2, j)], U[CellIdx(i - 1, j)], u, U[CellIdx(i + 1, j)])) *
                                  kInvDx
                            : (Weno5Z(U[CellIdx(i + 3, j)], U[CellIdx(i + 2, j)], U[CellIdx(i + 1, j)], u, U[CellIdx(i - 1, j)]) -
                               Weno5Z(U[CellIdx(i + 2, j)], U[CellIdx(i + 1, j)], u, U[CellIdx(i - 1, j)], U[CellIdx(i - 2, j)])) *
                                  kInvDx; // Negative-wind WENO5-Z stencil scaled by reciprocal grid spacing kInvDx

            double uy = (v >= 0.0) // Upwind 5th-order WENO5-Z Y-derivative du/dy at cell (i, j)
                            ? (Weno5Z(U[CellIdx(i, j - 2)], U[CellIdx(i, j - 1)], u, U[CellIdx(i, j + 1)], U[CellIdx(i, j + 2)]) -
                               Weno5Z(U[CellIdx(i, j - 3)], U[CellIdx(i, j - 2)], U[CellIdx(i, j - 1)], u, U[CellIdx(i, j + 1)])) *
                                  kInvDx
                            : (Weno5Z(U[CellIdx(i, j + 3)], U[CellIdx(i, j + 2)], U[CellIdx(i, j + 1)], u, U[CellIdx(i, j - 1)]) -
                               Weno5Z(U[CellIdx(i, j + 2)], U[CellIdx(i, j + 1)], u, U[CellIdx(i, j - 1)], U[CellIdx(i, j - 2)])) *
                                  kInvDx; // Negative-wind WENO5-Z Y-stencil scaled by reciprocal grid spacing kInvDx

            double vx = (u >= 0.0) // Upwind 5th-order WENO5-Z X-derivative dv/dx at cell (i, j)
                            ? (Weno5Z(V[CellIdx(i - 2, j)], V[CellIdx(i - 1, j)], v, V[CellIdx(i + 1, j)], V[CellIdx(i + 2, j)]) -
                               Weno5Z(V[CellIdx(i - 3, j)], V[CellIdx(i - 2, j)], V[CellIdx(i - 1, j)], v, V[CellIdx(i + 1, j)])) *
                                  kInvDx
                            : (Weno5Z(V[CellIdx(i + 3, j)], V[CellIdx(i + 2, j)], V[CellIdx(i + 1, j)], v, V[CellIdx(i - 1, j)]) -
                               Weno5Z(V[CellIdx(i + 2, j)], V[CellIdx(i + 1, j)], v, V[CellIdx(i - 1, j)], V[CellIdx(i - 2, j)])) *
                                  kInvDx; // Negative-wind WENO5-Z X-stencil for V scaled by kInvDx

            double vy = (v >= 0.0) // Upwind 5th-order WENO5-Z Y-derivative dv/dy at cell (i, j)
                            ? (Weno5Z(V[CellIdx(i, j - 2)], V[CellIdx(i, j - 1)], v, V[CellIdx(i, j + 1)], V[CellIdx(i, j + 2)]) -
                               Weno5Z(V[CellIdx(i, j - 3)], V[CellIdx(i, j - 2)], V[CellIdx(i, j - 1)], v, V[CellIdx(i, j + 1)])) *
                                  kInvDx
                            : (Weno5Z(V[CellIdx(i, j + 3)], V[CellIdx(i, j + 2)], V[CellIdx(i, j + 1)], v, V[CellIdx(i, j - 1)]) -
                               Weno5Z(V[CellIdx(i, j + 2)], V[CellIdx(i, j + 1)], v, V[CellIdx(i, j - 1)], V[CellIdx(i, j - 2)])) *
                                  kInvDx; // Negative-wind WENO5-Z Y-stencil for V scaled by kInvDx

            double lapU = (U[CellIdx(i - 1, j)] + U[CellIdx(i + 1, j)] + U[CellIdx(i, j - 1)] + U[CellIdx(i, j + 1)] - 4.0 * u) *
                          kInvDx2; // 4th-order finite-difference Laplacian of horizontal velocity U

            double lapV = (V[CellIdx(i - 1, j)] + V[CellIdx(i + 1, j)] + V[CellIdx(i, j - 1)] + V[CellIdx(i, j + 1)] - 4.0 * v) *
                          kInvDx2; // 4th-order finite-difference Laplacian of vertical velocity V

            U1[c] = u + kDt * (-(u * ux + v * uy) + kViscosity * lapU + force);
            V1[c] = v + kDt * (-(u * vx + v * vy) + kViscosity * lapV);
        }
    }
}

//---------------------------------
// Commits intermediate predictor velocities (U1, V1) into active velocity fields (U, V)
void CommitVelocityBlock(uint32_t IStart, uint32_t IEnd, uint32_t JStart, uint32_t JEnd)
{
    double* __restrict__ U        = g_U;  // Horizontal velocity component at cell c
    double* __restrict__ V        = g_V;  // Vertical velocity component at cell c
    const double* __restrict__ U1 = g_U1; // Read-only restricted pointer to predictor horizontal velocity U*
    const double* __restrict__ V1 = g_V1; // Read-only restricted pointer to predictor vertical velocity V*

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = IStart; i < IEnd; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            U[c] = U1[c];
            V[c] = V1[c];
        }
    }
}

//---------------------------------
// Solves the 2D Pressure-Poisson equation via two-level sweeps and projects divergence-free velocity
void SolvePressureAndProject(const TileTopology& Tile, uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense)
{
    double* __restrict__ U     = g_U;     // Horizontal velocity component at cell c
    double* __restrict__ V     = g_V;     // Vertical velocity component at cell c
    double* __restrict__ P     = g_P;     // Restricted pointer to current Pressure-Poisson iterate field P
    double* __restrict__ PNext = g_PNext; // Restricted pointer to next Pressure-Poisson sweep buffer PNext
    double* __restrict__ Div   = g_Div;   // Cell-centered discrete velocity divergence (du/dx + dv/dy)

    uint32_t LocalNx = Tile.LocalNx; // Interior X width of the local rank tile

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            Div[c] = ((U[CellIdx(i + 1, j)] - U[CellIdx(i - 1, j)]) + (V[CellIdx(i, j + 1)] - V[CellIdx(i, j - 1)])) * (0.5 * kInvDx / kDt);
        }
    }

    RankBarrierWait(LocalSense);

    for (uint32_t Outer = 0; Outer < kOuterPressureSyncs; Outer++) // Outer Pressure-Poisson halo synchronization iteration index
    {
        ExchangePressureHalos(Tile, WorkerId, JStart, JEnd, LocalSense);

        for (uint32_t Inner = 0; Inner < kInnerLocalSweeps; Inner++) // Inner local Jacobi/Gauss-Seidel relaxation sweep index
        {
            if (Tile.Px == 1U)
            {
                for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
                {
                    P[CellIdx(kGhost - 1U, j)]      = P[CellIdx(kGhost + LocalNx - 1U, j)];
                    P[CellIdx(kGhost + LocalNx, j)] = P[CellIdx(kGhost, j)];
                }

                RankBarrierWait(LocalSense);
            }

            for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
            {
                for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
                {
                    uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

                    PNext[c] = 0.25 * (P[CellIdx(i - 1, j)] + P[CellIdx(i + 1, j)] + P[CellIdx(i, j - 1)] + P[CellIdx(i, j + 1)] -
                                       (kDx * kDx * Div[c]));
                }
            }

            RankBarrierWait(LocalSense);

            for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
            {
                for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
                {
                    uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

                    P[c] = PNext[c];
                }
            }

            RankBarrierWait(LocalSense);
        }
    }

    ExchangePressureHalos(Tile, WorkerId, JStart, JEnd, LocalSense);

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + LocalNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            U[c] -= kDt * (P[CellIdx(i + 1, j)] - P[CellIdx(i - 1, j)]) * (0.5 * kInvDx);
            V[c] -= kDt * (P[CellIdx(i, j + 1)] - P[CellIdx(i, j - 1)]) * (0.5 * kInvDx);
        }
    }
}
} // namespace Kolmogorov

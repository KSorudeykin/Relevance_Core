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
// Architectural Layer: 5th-Order WENO-Z Convection & 4th-Order Viscous Laplacian Kernels
// Purpose: Evaluates SSP-RK3 convective-diffusive stages and no-slip lid-driven cavity boundary conditions.

#include "NavierStokes.hpp"

namespace
{
//---------------------------------
// 5th-Order WENO-Z Flux Reconstruction (Borges et al.) for upwind scalar derivative
inline double Weno5ZPlus(double vm2, double vm1, double v0, double vp1, double vp2)
{
    constexpr double eps = 1e-12;                                      // Regularization epsilon (1e-12) avoiding zero division in WENO5-Z
    double q0     = (2.0 * vm2 - 7.0 * vm1 + 11.0 * v0) * (1.0 / 6.0); // 3rd-order left-biased WENO5 candidate polynomial reconstruction 0
    double q1     = (-vm1 + 5.0 * v0 + 2.0 * vp1) * (1.0 / 6.0);       // 3rd-order centered WENO5 candidate polynomial reconstruction 1
    double q2     = (2.0 * v0 + 5.0 * vp1 - vp2) * (1.0 / 6.0);        // 3rd-order right-biased WENO5 candidate polynomial reconstruction 2
    double d0     = vm2 - 2.0 * vm1 + v0;                              // Second-difference curvature term for left-biased WENO5 stencil 0
    double d1     = vm2 - 4.0 * vm1 + 3.0 * v0;                        // First-difference slope term for left-biased WENO5 stencil 0
    double b0     = (13.0 / 12.0) * (d0 * d0) + 0.25 * (d1 * d1);      // Jiang-Shu smoothness indicator beta_0 for WENO5 stencil 0
    double e0     = vm1 - 2.0 * v0 + vp1;                              // Second-difference curvature term for centered WENO5 stencil 1
    double e1     = vm1 - vp1;                                         // First-difference slope term for centered WENO5 stencil 1
    double b1     = (13.0 / 12.0) * (e0 * e0) + 0.25 * (e1 * e1);      // Jiang-Shu smoothness indicator beta_1 for WENO5 stencil 1
    double f0     = v0 - 2.0 * vp1 + vp2;                              // Second-difference curvature term for right-biased WENO5 stencil 2
    double f1     = 3.0 * v0 - 4.0 * vp1 + vp2;                        // First-difference slope term for right-biased WENO5 stencil 2
    double b2     = (13.0 / 12.0) * (f0 * f0) + 0.25 * (f1 * f1);      // Jiang-Shu smoothness indicator beta_2 for WENO5 stencil 2
    double tau5   = NavierStokes::AbsD(b0 - b2);                       // Global 5th-order WENO5-Z smoothness parameter |beta_0 - beta_2|
    double a0     = 0.1 * (1.0 + (tau5 / (b0 + eps)) * (tau5 / (b0 + eps))); // Nonlinear WENO5-Z unnormalized weight alpha_0 for stencil 0
    double a1     = 0.6 * (1.0 + (tau5 / (b1 + eps)) * (tau5 / (b1 + eps))); // Nonlinear WENO5-Z unnormalized weight alpha_1 for stencil 1
    double a2     = 0.3 * (1.0 + (tau5 / (b2 + eps)) * (tau5 / (b2 + eps))); // Nonlinear WENO5-Z unnormalized weight alpha_2 for stencil 2
    double invSum = 1.0 / (a0 + a1 + a2); // Reciprocal sum of nonlinear WENO5-Z weights 1 / (a0 + a1 + a2)

    return (a0 * q0 + a1 * q1 + a2 * q2) * invSum;
}

//---------------------------------
// Evaluates negative-wind 5th-order WENO-Z reconstruction by mirroring the stencil
inline double Weno5ZMinus(double vm2, double vm1, double v0, double vp1, double vp2)
{
    return Weno5ZPlus(vp2, vp1, v0, vm1, vm2);
}
} // namespace

namespace NavierStokes
{
//---------------------------------
// Applies no-slip cavity wall ghost cells + top moving lid (u = kLidVelocity)
void ApplyVelocityBoundaryConditions(double* U, double* V, uint32_t JStart, uint32_t JEnd)
{
    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t g = 1; g <= kGhost; g++) // Ghost cell offset index
        {
            U[CellIdx(kGhost - g, j)] = -U[CellIdx(kGhost + g - 1U, j)];
            V[CellIdx(kGhost - g, j)] = -V[CellIdx(kGhost + g - 1U, j)];

            uint32_t iRight = kGhost + kNx - 1U; // Last interior X column index (kGhost + kNx - 1) on East cavity wall

            U[CellIdx(iRight + g, j)] = -U[CellIdx(iRight - g + 1U, j)];
            V[CellIdx(iRight + g, j)] = -V[CellIdx(iRight - g + 1U, j)];
        }
    }

    if (JStart == kGhost)
    {
        for (uint32_t i = 0; i < kStrideX; i++) // Grid column or primary loop iteration index
        {
            for (uint32_t g = 1; g <= kGhost; g++) // Ghost cell offset index
            {
                U[CellIdx(i, kGhost - g)] = -U[CellIdx(i, kGhost + g - 1U)];
                V[CellIdx(i, kGhost - g)] = -V[CellIdx(i, kGhost + g - 1U)];
            }
        }
    }

    if (JEnd == kGhost + kNy)
    {
        uint32_t jTop = kGhost + kNy - 1U; // Last interior Y row index (kGhost + kNy - 1) on top moving lid

        for (uint32_t i = 0; i < kStrideX; i++) // Grid column or primary loop iteration index
        {
            for (uint32_t g = 1; g <= kGhost; g++) // Ghost cell offset index
            {
                U[CellIdx(i, jTop + g)] = (2.0 * kLidVelocity) - U[CellIdx(i, jTop - g + 1U)];
                V[CellIdx(i, jTop + g)] = -V[CellIdx(i, jTop - g + 1U)];
            }
        }
    }
}

//---------------------------------
// Evaluates WENO5-Z convective operator + 4th-order viscous Laplacian for one RK stage
void ComputeConvectionDiffusionRHS
(
    const double* U,  // Input horizontal velocity field buffer
    const double* V,  // Input vertical velocity field buffer
    double* OutU,     // Output horizontal velocity stage buffer
    double* OutV,     // Output vertical velocity stage buffer
    double Alpha,     // SSP-RK3 convex combination weight for base velocity
    double Beta,      // SSP-RK3 convex combination weight for Euler step
    const double* U0, // Initial SSP-RK3 stage-0 horizontal velocity field
    const double* V0, // Initial SSP-RK3 stage-0 vertical velocity field
    uint32_t JStart,  // Starting interior Y row index (inclusive)
    uint32_t JEnd     // Ending interior Y row index (exclusive)
)
{
    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t i = kGhost; i < kGhost + kNx; i++) // Grid column or primary loop iteration index
        {
            uint32_t c = CellIdx(i, j); // Flattened 2D grid cell offset (j * kStrideX + i)

            double u     = U[c]; // Horizontal velocity component at cell c
            double v     = V[c]; // Vertical velocity component at cell c
            double du_dx = 0.0;  // 5th-order WENO5-Z upwind convective X-derivative du/dx
            double dv_dx = 0.0;  // 5th-order WENO5-Z upwind convective X-derivative dv/dx

            if (u >= 0.0)
            {
                double uHalfR = Weno5ZPlus(U[CellIdx(i - 2, j)], U[CellIdx(i - 1, j)], u, U[CellIdx(i + 1, j)],
                                           U[CellIdx(i + 2, j)]); // Reconstructed WENO5-Z horizontal velocity flux at right cell face i+1/2

                double uHalfL = Weno5ZPlus(U[CellIdx(i - 3, j)], U[CellIdx(i - 2, j)], U[CellIdx(i - 1, j)], u,
                                           U[CellIdx(i + 1, j)]); // Reconstructed WENO5-Z horizontal velocity flux at left cell face i-1/2

                du_dx = (uHalfR - uHalfL) * kInvDx;

                double vHalfR = Weno5ZPlus(V[CellIdx(i - 2, j)], V[CellIdx(i - 1, j)], v, V[CellIdx(i + 1, j)],
                                           V[CellIdx(i + 2, j)]); // Reconstructed WENO5-Z vertical velocity flux at right cell face i+1/2

                double vHalfL = Weno5ZPlus(V[CellIdx(i - 3, j)], V[CellIdx(i - 2, j)], V[CellIdx(i - 1, j)], v,
                                           V[CellIdx(i + 1, j)]); // Reconstructed WENO5-Z vertical velocity flux at left cell face i-1/2

                dv_dx = (vHalfR - vHalfL) * kInvDx;
            }
            else
            {
                double uHalfR = Weno5ZMinus(U[CellIdx(i - 1, j)], u, U[CellIdx(i + 1, j)], U[CellIdx(i + 2, j)], U[CellIdx(i + 3, j)]); // Reconstructed WENO5-Z horizontal velocity flux at right cell face i+1/2

                    double uHalfL = Weno5ZMinus(U[CellIdx(i - 2, j)], U[CellIdx(i - 1, j)], u, U[CellIdx(i + 1, j)], U[CellIdx(i + 2, j)]); // Reconstructed WENO5-Z horizontal velocity flux at left cell face i-1/2

                        du_dx = (uHalfR - uHalfL) * kInvDx;

                double vHalfR = Weno5ZMinus(V[CellIdx(i - 1, j)], v, V[CellIdx(i + 1, j)], V[CellIdx(i + 2, j)],
                                            V[CellIdx(i + 3, j)]); // Reconstructed WENO5-Z vertical velocity flux at right cell face i+1/2

                double vHalfL = Weno5ZMinus(V[CellIdx(i - 2, j)], V[CellIdx(i - 1, j)], v, V[CellIdx(i + 1, j)],
                                            V[CellIdx(i + 2, j)]); // Reconstructed WENO5-Z vertical velocity flux at left cell face i-1/2

                dv_dx = (vHalfR - vHalfL) * kInvDx;
            }

            double du_dy = 0.0; // 5th-order WENO5-Z upwind convective Y-derivative du/dy
            double dv_dy = 0.0; // 5th-order WENO5-Z upwind convective Y-derivative dv/dy

            if (v >= 0.0)
            {
                double uHalfT = Weno5ZPlus(U[CellIdx(i, j - 2)], U[CellIdx(i, j - 1)], u, U[CellIdx(i, j + 1)],
                                           U[CellIdx(i, j + 2)]); // Reconstructed WENO5-Z horizontal velocity flux at top cell face j+1/2

                double uHalfB = Weno5ZPlus(U[CellIdx(i, j - 3)], U[CellIdx(i, j - 2)], U[CellIdx(i, j - 1)], u, U[CellIdx(i, j + 1)]); // Reconstructed WENO5-Z horizontal velocity flux at bottom cell face j-1/2

                    du_dy = (uHalfT - uHalfB) * kInvDx;

                double vHalfT = Weno5ZPlus(V[CellIdx(i, j - 2)], V[CellIdx(i, j - 1)], v, V[CellIdx(i, j + 1)],
                                           V[CellIdx(i, j + 2)]); // Reconstructed WENO5-Z vertical velocity flux at top cell face j+1/2

                double vHalfB = Weno5ZPlus(V[CellIdx(i, j - 3)], V[CellIdx(i, j - 2)], V[CellIdx(i, j - 1)], v,
                                           V[CellIdx(i, j + 1)]); // Reconstructed WENO5-Z vertical velocity flux at bottom cell face j-1/2

                dv_dy = (vHalfT - vHalfB) * kInvDx;
            }
            else
            {
                double uHalfT = Weno5ZMinus(U[CellIdx(i, j - 1)], u, U[CellIdx(i, j + 1)], U[CellIdx(i, j + 2)],
                                            U[CellIdx(i, j + 3)]); // Reconstructed WENO5-Z horizontal velocity flux at top cell face j+1/2

                double uHalfB = Weno5ZMinus(U[CellIdx(i, j - 2)], U[CellIdx(i, j - 1)], u, U[CellIdx(i, j + 1)], U[CellIdx(i, j + 2)]); // Reconstructed WENO5-Z horizontal velocity flux at bottom cell face j-1/2

                    du_dy = (uHalfT - uHalfB) * kInvDx;

                double vHalfT = Weno5ZMinus(V[CellIdx(i, j - 1)], v, V[CellIdx(i, j + 1)], V[CellIdx(i, j + 2)],
                                            V[CellIdx(i, j + 3)]); // Reconstructed WENO5-Z vertical velocity flux at top cell face j+1/2

                double vHalfB = Weno5ZMinus(V[CellIdx(i, j - 2)], V[CellIdx(i, j - 1)], v, V[CellIdx(i, j + 1)],
                                            V[CellIdx(i, j + 2)]); // Reconstructed WENO5-Z vertical velocity flux at bottom cell face j-1/2

                dv_dy = (vHalfT - vHalfB) * kInvDx;
            }

            // 4th-order central Laplacian for viscous diffusion
            double lapU =
                (-U[CellIdx(i - 2, j)] + 16.0 * U[CellIdx(i - 1, j)] - 30.0 * u + 16.0 * U[CellIdx(i + 1, j)] - U[CellIdx(i + 2, j)] -
                 U[CellIdx(i, j - 2)] + 16.0 * U[CellIdx(i, j - 1)] - 30.0 * u + 16.0 * U[CellIdx(i, j + 1)] - U[CellIdx(i, j + 2)]) *
                (kInvDx2 / 12.0); // 4th-order finite-difference Laplacian of horizontal velocity U

            double lapV =
                (-V[CellIdx(i - 2, j)] + 16.0 * V[CellIdx(i - 1, j)] - 30.0 * v + 16.0 * V[CellIdx(i + 1, j)] - V[CellIdx(i + 2, j)] -
                 V[CellIdx(i, j - 2)] + 16.0 * V[CellIdx(i, j - 1)] - 30.0 * v + 16.0 * V[CellIdx(i, j + 1)] - V[CellIdx(i, j + 2)]) *
                (kInvDx2 / 12.0); // 4th-order finite-difference Laplacian of vertical velocity V

            double rhsU =
                -(u * du_dx + v * du_dy) + (kViscosity * lapU); // Total SSP-RK3 convective-viscous tendency for horizontal velocity U

            double rhsV =
                -(u * dv_dx + v * dv_dy) + (kViscosity * lapV); // Total SSP-RK3 convective-viscous tendency for vertical velocity V

            OutU[c] = (Alpha * U0[c]) + (Beta * (u + kDt * rhsU));
            OutV[c] = (Alpha * V0[c]) + (Beta * (v + kDt * rhsV));
        }
    }
}
} // namespace NavierStokes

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
// Architectural Layer: Distributed 2D Cartesian Kolmogorov Turbulence Constants
// Purpose: Defines 64-byte cache-line-padded 2D tile strides, WENO5-Z stencil constants, and two-level Poisson sweep counts.

#ifndef KOLMOGOROV_CONFIG_HPP
#define KOLMOGOROV_CONFIG_HPP

#include <stdint.h>

namespace Kolmogorov
{
//---------------------------------
// 2D Cartesian Torus Topology & Global Domain Dimensions
constexpr uint32_t kDefaultRanks    = 2;    // Default rank count (2) when launched standalone without --ranks
constexpr uint32_t kMaxClusterRanks = 1024; // Maximum supported distributed cluster rank count (1024)
constexpr uint32_t kGlobalNx        = 256;  // Global Kolmogorov turbulence grid width in cells (256)
constexpr uint32_t kGlobalNy        = 256;  // Global Kolmogorov turbulence grid height in cells (256)
constexpr uint32_t kMaxTileDim      = 256;  // Maximum local tile width/height (1..1024 ranks)
constexpr uint32_t kGhost           = 3;    // 3-cell halo apron required by 5th-order WENO5-Z

// Pad kMaxStrideX to a multiple of 8 doubles (64 bytes) for aligned SIMD loads/stores
constexpr uint32_t kRawMaxStrideX = kMaxTileDim + (2U * kGhost); // Unaligned local tile stride (kMaxTileDim + 2 * kGhost)
constexpr uint32_t kMaxStrideX    = (kRawMaxStrideX + 7U) & ~7U; // 264 doubles = 2112 bytes
constexpr uint32_t kMaxStrideY    = kMaxTileDim + (2U * kGhost); // Padded local tile Y stride (kMaxTileDim + 2 * kGhost)
constexpr uint32_t kMaxLocalCells = kMaxStrideX * kMaxStrideY;   // Maximum padded local tile cell capacity including 3-cell ghost apron

//---------------------------------
// Intra-Rank Parallelism, Time Integration, & Multi-Port Torus Mesh
constexpr uint32_t kWorkersPerRank     = 2;     // Number of intra-rank slab worker tasks spawned per rank (2)
constexpr uint32_t kTimeSteps          = 12;    // Number of explicit Navier-Stokes time steps simulated per run (12)
constexpr uint32_t kOuterPressureSyncs = 2;     // Outer Pressure-Poisson halo synchronization rounds per time step (2)
constexpr uint32_t kInnerLocalSweeps   = 8;     // Inner Red-Black Gauss-Seidel relaxation sweeps per halo sync (8)
constexpr uint16_t kBaseNorthSouthPort = 39000; // South listen = 39000 + RankId
constexpr uint16_t kBaseEastWestPort   = 41000; // West listen  = 41000 + RankId
constexpr uint16_t kBaseReductionPort  = 43000; // Tree listen  = 43000 + RankId

//---------------------------------
// Physical Constants for 2D Periodic Kolmogorov Flow (Re = 500, wavenumber kf = 4)
constexpr double kTwoPi            = 6.28318530717958647692;                  // 2*pi periodic domain length constant in double precision
constexpr double kDx               = kTwoPi / static_cast<double>(kGlobalNx); // Uniform physical spatial grid cell spacing
constexpr double kInvDx            = 1.0 / kDx;         // Reciprocal spatial grid spacing (1 / kDx) for finite differences
constexpr double kInvDx2           = 1.0 / (kDx * kDx); // Reciprocal squared spatial grid cell spacing (1 / Dx^2)
constexpr double kForcingWavenum   = 4.0;               // Kolmogorov sinusoidal forcing wavenumber (n = 4)
constexpr double kForcingAmplitude = 0.5;               // Kolmogorov sinusoidal body forcing amplitude (0.5)
constexpr double kViscosity        = 0.002;             // Kinematic fluid viscosity coefficient nu (0.002)
constexpr double kDt               = 0.001;             // Explicit CFL-stable time step size dt (0.001)

//---------------------------------
// Computes double-precision absolute value using compiler built-ins without libm
inline double AbsD(double X)
{
    return __builtin_fabs(X);
}

//---------------------------------
// Computes the 64-byte cache-line-padded 2D grid index (j * kMaxStrideX + i)
inline uint32_t CellIdx(uint32_t i, uint32_t j)
{
    return (j * kMaxStrideX) + i;
}

// Freestanding 9th-order Taylor-Horner sin(x) approximation for Zero-CRT builds

//---------------------------------
// Evaluates a 9th-order Taylor-Horner sine approximation for freestanding Zero-CRT builds
inline double SinApprox(double X)
{
    while (X > 3.14159265358979323846)
    {
        X -= kTwoPi;
    }

    while (X < -3.14159265358979323846)
    {
        X += kTwoPi;
    }

    double x2 = X * X; // Squared reduced angle X^2 used in 9th-order Taylor-Horner sin(X)

    return X * (1.0 - (x2 / 6.0) * (1.0 - (x2 / 20.0) * (1.0 - (x2 / 42.0) * (1.0 - (x2 / 72.0)))));
}
} // namespace Kolmogorov

#endif

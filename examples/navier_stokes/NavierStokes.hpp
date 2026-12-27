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
// Architectural Layer: 2D Incompressible Navier-Stokes Cavity Grid & Multigrid Interface
// Purpose: Declares 512x512 fluid fields, 8-level Geometric Multigrid views, and sense-reversing cooperative barriers.

#ifndef NAVIER_STOKES_HPP
#define NAVIER_STOKES_HPP

#include "ConsoleLogger.hpp"

namespace NavierStokes
{
//---------------------------------
// Grid & Simulation Parameters (2D Lid-Driven Cavity, Re = 1000, 512x512)
constexpr uint32_t kNx         = 512;                 // Interior lid-driven cavity grid width in cells (512)
constexpr uint32_t kNy         = 512;                 // Interior lid-driven cavity grid height in cells (512)
constexpr uint32_t kGhost      = 3;                   // 3 ghost cells for 5th-order WENO-Z stencil
constexpr uint32_t kStrideX    = kNx + (2U * kGhost); // Padded cavity X stride (kNx + 2 * kGhost)
constexpr uint32_t kStrideY    = kNy + (2U * kGhost); // Padded cavity Y stride (kNy + 2 * kGhost)
constexpr uint32_t kTotalCells = kStrideX * kStrideY; // Total padded grid cells including 3-cell WENO5-Z ghost aprons

// Geometric Multigrid Hierarchy: 512 -> 256 -> 128 -> 64 -> 32 -> 16 -> 8 -> 4
constexpr uint32_t kMgLevels     = 8;                                     // Number of Geometric Multigrid V-cycle hierarchy levels (8)
constexpr uint32_t kMgVCycles    = 6;                                     // Number of Geometric Multigrid V-cycles per projection step (6)
constexpr uint32_t kMgPreSmooth  = 2;                                     // Pre-smoothing Red-Black Gauss-Seidel sweeps per level (2)
constexpr uint32_t kMgPostSmooth = 2;                                     // Post-smoothing Red-Black Gauss-Seidel sweeps per level (2)
constexpr uint32_t kMgCoarseIter = 20;                                    // Coarsest-grid Red-Black Gauss-Seidel relaxation iterations (20)
constexpr uint32_t kWorkerTasks  = 4;                                     // Number of horizontal domain slab worker tasks (4)
constexpr uint32_t kTimeSteps    = 60;                                    // Total SSP-RK3 + Geometric Multigrid time steps simulated (60)
constexpr double   kDomainLen    = 1.0;                                   // Unit square cavity side length L = 1.0
constexpr double   kDx           = kDomainLen / static_cast<double>(kNx); // Uniform physical spatial grid cell spacing
constexpr double   kInvDx        = 1.0 / kDx;                             // Reciprocal uniform grid spacing (1 / kDx)
constexpr double   kInvDx2       = 1.0 / (kDx * kDx);                     // Reciprocal squared spatial grid cell spacing (1 / Dx^2)
constexpr double   kLidVelocity  = 1.0;                                   // Top moving-lid tangential velocity U_lid = 1.0
constexpr double   kReynolds     = 1000.0;                                // Cavity flow Reynolds number Re = 1000
constexpr double   kViscosity    = (kLidVelocity * kDomainLen) / kReynolds; // Kinematic viscosity nu = (U_lid * L) / Re
constexpr double   kDt           = 0.0005;                                  // CFL < 0.26 on 512x512

//---------------------------------
// Computes double-precision absolute value using compiler built-ins without libm
inline double AbsD(double X)
{
    return __builtin_fabs(X);
}

//---------------------------------
// Computes hardware IEEE-754 double square root via inline x86-64 sqrtsd instruction
inline double SqrtD(double X)
{
    double Res = 0.0; // Cell-centered Pressure-Poisson residual before restriction

    __asm__("sqrtsd %1, %0" : "=x"(Res) : "x"(X));

    return Res;
}

//---------------------------------
// Computes the 64-byte cache-line-padded 2D grid index (j * kMaxStrideX + i)
inline uint32_t CellIdx(uint32_t i, uint32_t j)
{
    return (j * kStrideX) + i;
}

// Sense-reversing cooperative barrier synchronizing domain slabs while polling Safepoints
struct alignas(64) CooperativeBarrier
{
    volatile uint32_t ArrivedCount;      // Atomic count of slab workers arrived at the current barrier phase
    volatile uint32_t Sense;             // Atomic sense-reversing phase flag releasing waiting slab workers
    uint32_t          TotalParticipants; // Total number of slab worker tasks participating in the barrier

    void Initialize(uint32_t Count)
    {
        this->ArrivedCount      = 0;
        this->Sense             = 0;
        this->TotalParticipants = Count;
    }

    void Wait(uint32_t* LocalSense)
    {
        uint32_t NextSense = (*LocalSense == 0U) ? 1U : 0U; // Toggled barrier sense value for the current phase

        *LocalSense = NextSense; // Per-worker sense-reversing barrier phase variable

        if (__atomic_add_fetch(&this->ArrivedCount, 1U, __ATOMIC_ACQ_REL) == this->TotalParticipants)
        {
            __atomic_store_n(&this->ArrivedCount, 0U, __ATOMIC_RELEASE);
            __atomic_store_n(&this->Sense, NextSense, __ATOMIC_RELEASE);
        }
        else
        {
            while (__atomic_load_n(&this->Sense, __ATOMIC_ACQUIRE) != NextSense)
            {
                SchedulerEngine::Safepoint();

                __asm__ __volatile__("pause" ::: "memory");
            }
        }
    }
};

// Horizontal domain slab bounds and local kinetic energy/divergence diagnostics
struct alignas(64) SlabWorkerArgs
{
    uint32_t WorkerId;           // Zero-based horizontal slab worker task ID (0..3)
    uint32_t JStart;             // Starting interior Y row index (inclusive) for this domain slab
    uint32_t JEnd;               // Ending interior Y row index (exclusive) for this domain slab
    double   LocalKineticEnergy; // Integrated kinetic energy computed over this horizontal slab
    double   LocalMaxDiv;        // Maximum discrete velocity divergence observed on this slab
};

// Grid dimensions, cell spacing, and Phi/Rhs buffer pointers for one Multigrid level
struct MgLevelView
{
    double*  Phi;     // Pointer to pressure/error field buffer for Multigrid level L
    double*  Rhs;     // Pointer to right-hand-side residual buffer for Multigrid level L
    uint32_t Nx;      // Interior cell width at Geometric Multigrid level L
    uint32_t Ny;      // Interior cell height at Geometric Multigrid level L
    uint32_t StrideX; // Row stride including ghost cells at Geometric Multigrid level L
    uint32_t Ghost;   // Ghost apron cell width at Geometric Multigrid level L
    double   H;       // Uniform spatial grid cell spacing
};

//---------------------------------
// Shared Fluid Field Buffers & Barrier
extern double g_U[kTotalCells];       // Primary horizontal velocity field U (512x512 + 3-cell ghost apron)
extern double g_V[kTotalCells];       // Primary vertical velocity field V (512x512 + 3-cell ghost apron)
extern double g_UStage1[kTotalCells]; // SSP-RK3 stage-1 intermediate horizontal velocity field
extern double g_VStage1[kTotalCells]; // SSP-RK3 stage-1 intermediate vertical velocity field
extern double g_UStage2[kTotalCells]; // SSP-RK3 stage-2 intermediate horizontal velocity field
extern double g_VStage2[kTotalCells]; // SSP-RK3 stage-2 intermediate vertical velocity field
extern double g_P[kTotalCells];       // Cavity pressure field solved by 8-level Geometric Multigrid
extern double g_DivU[kTotalCells];    // Intermediate velocity divergence driving the Pressure-Poisson RHS

extern CooperativeBarrier g_StepBarrier; // Sense-reversing cooperative barrier synchronizing all 4 domain slab workers

//---------------------------------
// Kernel, Multigrid Level Operator, & Worker Entry Functions
void ApplyVelocityBoundaryConditions(double* U, double* V, uint32_t JStart, uint32_t JEnd);

// Evaluates 5th-order WENO5-Z convective fluxes and 4th-order viscous Laplacian for one SSP-RK3 stage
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
);

    // Returns grid dimensions, spacing, and Phi/Rhs buffer pointers for Geometric Multigrid level L
    MgLevelView GetMgLevelView(uint32_t Level);

// Enforces homogeneous Neumann pressure boundary conditions along cavity walls on a row slab
void ApplyNeumannSlab(const MgLevelView& Lv, uint32_t RowStart, uint32_t RowEnd);

// Performs parallel Red-Black Gauss-Seidel relaxation sweeps on a horizontal Multigrid slab
void SmoothRedBlackSlab(const MgLevelView& Lv, uint32_t RowStart, uint32_t RowEnd, uint32_t Sweeps, uint32_t* LocalSense);

// Computes fine-grid Poisson residual and restricts it onto the coarse grid via full weighting
void RestrictResidualSlab
(
    const MgLevelView& Fine,   // Fine Geometric Multigrid level view
    const MgLevelView& Coarse, // Coarse Geometric Multigrid level view
    uint32_t FineRowStart,     // Starting fine-grid Y row index (inclusive)
    uint32_t FineRowEnd,       // Ending fine-grid Y row index (exclusive)
    uint32_t CoarseRowStart,   // Starting coarse-grid Y row index (inclusive)
    uint32_t CoarseRowEnd,     // Ending coarse-grid Y row index (exclusive)
    uint32_t* LocalSense       // Per-worker sense-reversing barrier phase pointer
);

    // Interpolates coarse-grid pressure correction via bilinear prolongation and updates the fine grid
    void ProlongateAndCorrectSlab
(
    const MgLevelView& Coarse, // Coarse Geometric Multigrid level view
    const MgLevelView& Fine,   // Fine Geometric Multigrid level view
    uint32_t FineRowStart,     // Starting fine-grid Y row index (inclusive)
    uint32_t FineRowEnd,       // Ending fine-grid Y row index (exclusive)
    uint32_t* LocalSense       // Per-worker sense-reversing barrier phase pointer
);

    // Solves Pressure-Poisson via 8-level Geometric Multigrid V-cycles and projects divergence-free velocity
    void SolveMultigridProjectionSlab(uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense);

// Executes 60 SSP-RK3 + Geometric Multigrid time steps across a horizontal domain slab
void NavierStokesSlabWorker(void* Arg);
} // namespace NavierStokes

#endif

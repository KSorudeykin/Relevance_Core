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
// Architectural Layer: Distributed 2D Cartesian Halo & Reduction Packet Definitions
// Purpose: Defines trivially copyable N/S/E/W velocity strips, pressure boundary vectors, and binomial reduction packets.

#ifndef KOLMOGOROV_PACKETS_HPP
#define KOLMOGOROV_PACKETS_HPP

#include "KolmogorovConfig.hpp"

namespace Kolmogorov
{
// 3-cell WENO5-Z velocity ghost strip exchanged across N/S/E/W torus neighbors
struct VelocityStripPacket
{
    uint32_t SourceRank;                   // Originating rank ID that packed this velocity halo strip
    uint32_t DirectionTag;                 // 1 = South, 2 = North, 3 = West, 4 = East
    uint32_t ElementCount;                 // Number of valid double elements packed in UStrip and VStrip
    uint32_t ReservedPad;                  // Explicit structure padding preserving 64-byte cache-line alignment
    double   UStrip[kGhost * kMaxTileDim]; // Packed 3-cell horizontal velocity ghost strip
    double   VStrip[kGhost * kMaxTileDim]; // Packed 3-cell vertical velocity ghost strip
};

// 1-cell pressure boundary vector exchanged across N/S/E/W torus neighbors
struct PressureRowPacket
{
    uint32_t SourceRank;        // Originating rank ID that packed this pressure boundary row/column
    uint32_t DirectionTag;      // 1 = South, 2 = North, 3 = West, 4 = East
    uint32_t ElementCount;      // Number of valid pressure values packed in PRow
    uint32_t ReservedPad;       // Explicit structure padding preserving 64-byte cache-line alignment
    double   PRow[kMaxTileDim]; // Packed 1-cell pressure ghost row or column vector
};

// Per-rank kinetic energy and enstrophy diagnostics merged via BinomialTreeReduce
struct RankMetricsPacket
{
    uint32_t RankId;        // Zero-based distributed cluster rank identifier
    uint32_t StepMaskPad;   // Explicit 32-bit alignment padding before 64-bit turbulence metrics
    double   KineticEnergy; // Integrated kinetic energy contributed by this rank
    double   Enstrophy;     // Integrated enstrophy contributed by this rank
};

//---------------------------------
// Returns exact wire byte size of a VelocityStripPacket carrying StripDoubles per component
inline uint32_t VelocityPacketWireBytes(uint32_t StripDoubles)
{
    return 16U + (2U * StripDoubles * static_cast<uint32_t>(sizeof(double)));
}

//---------------------------------
// Returns exact wire byte size of a PressureRowPacket carrying RowDoubles elements
inline uint32_t PressurePacketWireBytes(uint32_t RowDoubles)
{
    return 16U + (RowDoubles * static_cast<uint32_t>(sizeof(double)));
}
} // namespace Kolmogorov

#endif

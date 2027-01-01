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
// Architectural Layer: Asynchronous 4-Way Velocity Halo Posting & Periodic X Wrap
// Purpose: Wraps local X ghost columns when Px == 1 and posts non-blocking N/S/E/W velocity transfers before interior compute.

#include "KolmogorovInternal.hpp"

namespace
{
alignas(64) Kolmogorov::VelocityStripPacket g_OutSouthVel; // Outgoing South boundary 3-cell velocity strip packet
alignas(64) Kolmogorov::VelocityStripPacket g_OutNorthVel; // Outgoing North boundary 3-cell velocity strip packet
alignas(64) Kolmogorov::VelocityStripPacket g_OutWestVel;  // Outgoing West boundary 3-cell velocity strip packet
alignas(64) Kolmogorov::VelocityStripPacket g_OutEastVel;  // Outgoing East boundary 3-cell velocity strip packet

} // namespace

namespace Kolmogorov
{
//---------------------------------
// Wraps periodic X-axis velocity ghost columns locally when Px == 1
void WrapLocalPeriodicXRows(uint32_t LocalNx, uint32_t JStart, uint32_t JEnd)
{
    double* __restrict__ U = g_U; // Horizontal velocity component at cell c
    double* __restrict__ V = g_V; // Vertical velocity component at cell c

    for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
    {
        for (uint32_t g = 0; g < kGhost; g++) // Ghost cell offset index
        {
            U[CellIdx(g, j)]                    = U[CellIdx(LocalNx + g, j)];
            V[CellIdx(g, j)]                    = V[CellIdx(LocalNx + g, j)];
            U[CellIdx(kGhost + LocalNx + g, j)] = U[CellIdx(kGhost + g, j)];
            V[CellIdx(kGhost + LocalNx + g, j)] = V[CellIdx(kGhost + g, j)];
        }
    }
}

//---------------------------------
// Packs and posts asynchronous 4-way North/South/East/West velocity halo strips
void PostVelocityBoundaryHalos(const TileTopology& Tile)
{
    const double* __restrict__ U = g_U; // Horizontal velocity component at cell c
    const double* __restrict__ V = g_V; // Vertical velocity component at cell c

    uint32_t LocalNx  = Tile.LocalNx;                                                                      // Interior X width of the local rank tile
    uint32_t LocalNy  = Tile.LocalNy;                                                                      // Interior Y height of the local rank tile
    uint32_t StopBits = (__atomic_load_n(&g_ClusterStopRequested, __ATOMIC_ACQUIRE) != 0U) ? kStopSignalFlag : 0U; // High bit propagating cluster stop signal
    uint32_t StopStep = __atomic_load_n(&g_LocalStopStep, __ATOMIC_ACQUIRE);                               // Target stop step broadcast to neighbors

    if (Tile.Py > 1U)
    {
        uint32_t NsDoubles = kGhost * LocalNx;                   // Number of double elements per N/S velocity component strip
        uint32_t NsBytes   = VelocityPacketWireBytes(NsDoubles); // Active wire byte length of N/S velocity halo packet

        g_OutSouthVel.SourceRank   = Tile.RankId;
        g_OutSouthVel.DirectionTag = 1U | StopBits;
        g_OutSouthVel.ElementCount = NsDoubles;
        g_OutSouthVel.ReservedPad  = StopStep;
        g_OutNorthVel.SourceRank   = Tile.RankId;
        g_OutNorthVel.DirectionTag = 2U | StopBits;
        g_OutNorthVel.ElementCount = NsDoubles;
        g_OutNorthVel.ReservedPad  = StopStep;

        for (uint32_t g = 0; g < kGhost; g++) // Ghost cell offset index
        {
            for (uint32_t i = 0; i < LocalNx; i++) // Grid column or primary loop iteration index
            {
                uint32_t idx = (g * LocalNx) + i; // Flat strip buffer index (g * LocalNx + i) for North/South velocity packing

                g_OutSouthVel.UStrip[idx] = U[CellIdx(kGhost + i, kGhost + g)];
                g_OutSouthVel.VStrip[idx] = V[CellIdx(kGhost + i, kGhost + g)];

                uint32_t topSrcRow = kGhost + LocalNy - kGhost + g; // Source interior Y row index packed into the North outgoing halo strip

                g_OutNorthVel.UStrip[idx] = U[CellIdx(kGhost + i, topSrcRow)];
                g_OutNorthVel.VStrip[idx] = V[CellIdx(kGhost + i, topSrcRow)];
            }
        }

        g_SouthVelChan.PostSendBytesAsync(g_OutSouthVel, NsBytes);
        g_NorthVelChan.PostSendBytesAsync(g_OutNorthVel, NsBytes);
        g_SouthVelChan.PostRecvBytesAsync(NsBytes);
        g_NorthVelChan.PostRecvBytesAsync(NsBytes);
    }

    if (Tile.Px > 1U)
    {
        uint32_t EwDoubles = kGhost * LocalNy;                   // Number of double elements per E/W velocity component strip
        uint32_t EwBytes   = VelocityPacketWireBytes(EwDoubles); // Active wire byte length of E/W velocity halo packet

        g_OutWestVel.SourceRank   = Tile.RankId;
        g_OutWestVel.DirectionTag = 3U | StopBits;
        g_OutWestVel.ElementCount = EwDoubles;
        g_OutWestVel.ReservedPad  = StopStep;
        g_OutEastVel.SourceRank   = Tile.RankId;
        g_OutEastVel.DirectionTag = 4U | StopBits;
        g_OutEastVel.ElementCount = EwDoubles;
        g_OutEastVel.ReservedPad  = StopStep;

        for (uint32_t g = 0; g < kGhost; g++) // Ghost cell offset index
        {
            for (uint32_t j = 0; j < LocalNy; j++) // Grid row or secondary loop iteration index
            {
                uint32_t idx = (g * LocalNy) + j; // Flat strip buffer index (g * LocalNy + j) for East/West velocity packing

                g_OutWestVel.UStrip[idx] = U[CellIdx(kGhost + g, kGhost + j)];
                g_OutWestVel.VStrip[idx] = V[CellIdx(kGhost + g, kGhost + j)];

                uint32_t eastSrcCol =
                    kGhost + LocalNx - kGhost + g; // Source interior X column index packed into the East outgoing halo strip

                g_OutEastVel.UStrip[idx] = U[CellIdx(eastSrcCol, kGhost + j)];
                g_OutEastVel.VStrip[idx] = V[CellIdx(eastSrcCol, kGhost + j)];
            }
        }

        g_WestVelChan.PostSendBytesAsync(g_OutWestVel, EwBytes);
        g_EastVelChan.PostSendBytesAsync(g_OutEastVel, EwBytes);
        g_WestVelChan.PostRecvBytesAsync(EwBytes);
        g_EastVelChan.PostRecvBytesAsync(EwBytes);
    }
}
} // namespace Kolmogorov

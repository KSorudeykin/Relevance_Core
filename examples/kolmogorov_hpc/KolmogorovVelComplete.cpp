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
// Architectural Layer: 4-Way Velocity Halo Completion & Ghost Unpacking
// Purpose: Reaps North, South, East, and West RIO/io_uring completions and populates the 3-cell WENO5-Z ghost apron.

#include "KolmogorovInternal.hpp"

namespace
{
alignas(64) Kolmogorov::VelocityStripPacket g_InSouthVel; // Incoming South neighbor 3-cell velocity ghost strip
alignas(64) Kolmogorov::VelocityStripPacket g_InNorthVel; // Incoming North neighbor 3-cell velocity ghost strip
alignas(64) Kolmogorov::VelocityStripPacket g_InWestVel;  // Incoming West neighbor 3-cell velocity ghost strip
alignas(64) Kolmogorov::VelocityStripPacket g_InEastVel;  // Incoming East neighbor 3-cell velocity ghost strip

//---------------------------------
// Propagates cluster-wide --max-sec cutoff signal received from a neighbor velocity halo packet
inline void LatchIncomingStopSignal(const Kolmogorov::VelocityStripPacket& Pkt)
{
    if ((Pkt.DirectionTag & Kolmogorov::kStopSignalFlag) != 0U)
    {
        __atomic_store_n(&Kolmogorov::g_LocalStopStep, Pkt.ReservedPad, __ATOMIC_RELEASE);
        __atomic_store_n(&Kolmogorov::g_ClusterStopRequested, 1U, __ATOMIC_RELEASE);
    }
}
} // namespace

namespace Kolmogorov
{
//---------------------------------
// Reaps asynchronous 4-way velocity halo completions and unpacks ghost strips into the grid
void CompleteVelocityBoundaryHalos(const TileTopology& Tile)
{
    double* __restrict__ U = g_U; // Horizontal velocity component at cell c
    double* __restrict__ V = g_V; // Vertical velocity component at cell c

    uint32_t LocalNx = Tile.LocalNx; // Interior X width of the local rank tile
    uint32_t LocalNy = Tile.LocalNy; // Interior Y height of the local rank tile

    if (Tile.Py > 1U)
    {
        uint32_t NsBytes = VelocityPacketWireBytes(kGhost * LocalNx); // Active wire byte length of N/S velocity halo packet

        if ((Tile.TileY & 1U) == 0U)
        {
            g_SouthVelChan.WaitSendComplete();
            g_NorthVelChan.WaitSendComplete();
            g_SouthVelChan.WaitRecvBytesComplete(&g_InSouthVel, NsBytes);
            g_NorthVelChan.WaitRecvBytesComplete(&g_InNorthVel, NsBytes);
        }
        else
        {
            g_SouthVelChan.WaitRecvBytesComplete(&g_InSouthVel, NsBytes);
            g_NorthVelChan.WaitRecvBytesComplete(&g_InNorthVel, NsBytes);
            g_SouthVelChan.WaitSendComplete();
            g_NorthVelChan.WaitSendComplete();
        }

        LatchIncomingStopSignal(g_InSouthVel);
        LatchIncomingStopSignal(g_InNorthVel);

        for (uint32_t g = 0; g < kGhost; g++) // Ghost cell offset index
        {
            for (uint32_t i = 0; i < LocalNx; i++) // Grid column or primary loop iteration index
            {
                uint32_t idx = (g * LocalNx) + i; // Flat strip index (g * LocalNx + i) unpacked into South/North ghost rows

                U[CellIdx(kGhost + i, g)] = g_InSouthVel.UStrip[idx];
                V[CellIdx(kGhost + i, g)] = g_InSouthVel.VStrip[idx];

                uint32_t topDstRow = kGhost + LocalNy + g; // Destination North ghost row index in the local padded grid

                U[CellIdx(kGhost + i, topDstRow)] = g_InNorthVel.UStrip[idx];
                V[CellIdx(kGhost + i, topDstRow)] = g_InNorthVel.VStrip[idx];
            }
        }
    }
    else
    {
        for (uint32_t g = 0; g < kGhost; g++) // Ghost cell offset index
        {
            for (uint32_t i = 0; i < LocalNx; i++) // Grid column or primary loop iteration index
            {
                U[CellIdx(kGhost + i, g)]                    = U[CellIdx(kGhost + i, LocalNy + g)];
                V[CellIdx(kGhost + i, g)]                    = V[CellIdx(kGhost + i, LocalNy + g)];
                U[CellIdx(kGhost + i, kGhost + LocalNy + g)] = U[CellIdx(kGhost + i, kGhost + g)];
                V[CellIdx(kGhost + i, kGhost + LocalNy + g)] = V[CellIdx(kGhost + i, kGhost + g)];
            }
        }
    }

    if (Tile.Px > 1U)
    {
        uint32_t EwBytes = VelocityPacketWireBytes(kGhost * LocalNy); // Active wire byte length of E/W velocity halo packet

        if ((Tile.TileX & 1U) == 0U)
        {
            g_WestVelChan.WaitSendComplete();
            g_EastVelChan.WaitSendComplete();
            g_WestVelChan.WaitRecvBytesComplete(&g_InWestVel, EwBytes);
            g_EastVelChan.WaitRecvBytesComplete(&g_InEastVel, EwBytes);
        }
        else
        {
            g_WestVelChan.WaitRecvBytesComplete(&g_InWestVel, EwBytes);
            g_EastVelChan.WaitRecvBytesComplete(&g_InEastVel, EwBytes);
            g_WestVelChan.WaitSendComplete();
            g_EastVelChan.WaitSendComplete();
        }

        LatchIncomingStopSignal(g_InWestVel);
        LatchIncomingStopSignal(g_InEastVel);

        for (uint32_t g = 0; g < kGhost; g++) // Ghost cell offset index
        {
            for (uint32_t j = 0; j < LocalNy; j++) // Grid row or secondary loop iteration index
            {
                uint32_t idx = (g * LocalNy) + j; // Flat strip index (g * LocalNy + j) unpacked into West/East ghost columns

                U[CellIdx(g, kGhost + j)] = g_InWestVel.UStrip[idx];
                V[CellIdx(g, kGhost + j)] = g_InWestVel.VStrip[idx];

                uint32_t eastDstCol = kGhost + LocalNx + g; // Destination East ghost column index in the local padded grid

                U[CellIdx(eastDstCol, kGhost + j)] = g_InEastVel.UStrip[idx];
                V[CellIdx(eastDstCol, kGhost + j)] = g_InEastVel.VStrip[idx];
            }
        }
    }
    else
    {
        WrapLocalPeriodicXRows(LocalNx, 0U, LocalNy + (2U * kGhost));
    }
}
} // namespace Kolmogorov

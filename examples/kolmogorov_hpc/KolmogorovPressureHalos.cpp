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
// Architectural Layer: 4-Way Pressure-Poisson Halo Exchange
// Purpose: Exchanges 1-cell pressure boundary vectors across North, South, East, and West Cartesian neighbors.

#include "KolmogorovInternal.hpp"

namespace
{
alignas(64) Kolmogorov::PressureRowPacket g_OutSouthPrs; // Outgoing South boundary 1-cell pressure vector
alignas(64) Kolmogorov::PressureRowPacket g_OutNorthPrs; // Outgoing North boundary 1-cell pressure vector
alignas(64) Kolmogorov::PressureRowPacket g_InSouthPrs;  // Incoming South neighbor pressure ghost vector
alignas(64) Kolmogorov::PressureRowPacket g_InNorthPrs;  // Incoming North neighbor pressure ghost vector
alignas(64) Kolmogorov::PressureRowPacket g_OutWestPrs;  // Outgoing West boundary 1-cell pressure vector
alignas(64) Kolmogorov::PressureRowPacket g_OutEastPrs;  // Outgoing East boundary 1-cell pressure vector
alignas(64) Kolmogorov::PressureRowPacket g_InWestPrs;   // Incoming West neighbor pressure ghost vector
alignas(64) Kolmogorov::PressureRowPacket g_InEastPrs;   // Incoming East neighbor pressure ghost vector

} // namespace

namespace Kolmogorov
{
//---------------------------------
// Exchanges 1-cell pressure ghost strips across North, South, East, and West neighbors
void ExchangePressureHalos(const TileTopology& Tile, uint32_t WorkerId, uint32_t JStart, uint32_t JEnd, uint32_t* LocalSense)
{
    double* __restrict__ P = g_P; // Restricted pointer to local pressure field P

    uint32_t LocalNx = Tile.LocalNx; // Interior X width of the local rank tile
    uint32_t LocalNy = Tile.LocalNy; // Interior Y height of the local rank tile

    if (Tile.Px == 1U)
    {
        for (uint32_t j = JStart; j < JEnd; j++) // Grid row or secondary loop iteration index
        {
            P[CellIdx(kGhost - 1U, j)]      = P[CellIdx(kGhost + LocalNx - 1U, j)];
            P[CellIdx(kGhost + LocalNx, j)] = P[CellIdx(kGhost, j)];
        }
    }

    if (WorkerId == 0U)
    {
        if (Tile.Py > 1U)
        {
            uint32_t NsBytes = PressurePacketWireBytes(LocalNx); // Active wire byte length of N/S pressure halo packet

            g_OutSouthPrs.SourceRank   = Tile.RankId;
            g_OutSouthPrs.DirectionTag = 1U;
            g_OutSouthPrs.ElementCount = LocalNx;
            g_OutNorthPrs.SourceRank   = Tile.RankId;
            g_OutNorthPrs.DirectionTag = 2U;
            g_OutNorthPrs.ElementCount = LocalNx;

            for (uint32_t i = 0; i < LocalNx; i++) // Grid column or primary loop iteration index
            {
                g_OutSouthPrs.PRow[i] = P[CellIdx(kGhost + i, kGhost)];
                g_OutNorthPrs.PRow[i] = P[CellIdx(kGhost + i, kGhost + LocalNy - 1U)];
            }

            g_SouthPrsChan.PostSendBytesAsync(g_OutSouthPrs, NsBytes);
            g_NorthPrsChan.PostSendBytesAsync(g_OutNorthPrs, NsBytes);
            g_SouthPrsChan.PostRecvBytesAsync(NsBytes);
            g_NorthPrsChan.PostRecvBytesAsync(NsBytes);

            if ((Tile.TileY & 1U) == 0U)
            {
                g_SouthPrsChan.WaitSendComplete();
                g_NorthPrsChan.WaitSendComplete();
                g_SouthPrsChan.WaitRecvBytesComplete(&g_InSouthPrs, NsBytes);
                g_NorthPrsChan.WaitRecvBytesComplete(&g_InNorthPrs, NsBytes);
            }
            else
            {
                g_SouthPrsChan.WaitRecvBytesComplete(&g_InSouthPrs, NsBytes);
                g_NorthPrsChan.WaitRecvBytesComplete(&g_InNorthPrs, NsBytes);
                g_SouthPrsChan.WaitSendComplete();
                g_NorthPrsChan.WaitSendComplete();
            }

            for (uint32_t i = 0; i < LocalNx; i++) // Grid column or primary loop iteration index
            {
                P[CellIdx(kGhost + i, kGhost - 1U)]      = g_InSouthPrs.PRow[i];
                P[CellIdx(kGhost + i, kGhost + LocalNy)] = g_InNorthPrs.PRow[i];
            }
        }
        else
        {
            for (uint32_t i = 0; i < LocalNx; i++) // Grid column or primary loop iteration index
            {
                P[CellIdx(kGhost + i, kGhost - 1U)]      = P[CellIdx(kGhost + i, kGhost + LocalNy - 1U)];
                P[CellIdx(kGhost + i, kGhost + LocalNy)] = P[CellIdx(kGhost + i, kGhost)];
            }
        }

        if (Tile.Px > 1U)
        {
            uint32_t EwBytes = PressurePacketWireBytes(LocalNy); // Active wire byte length of E/W pressure halo packet

            g_OutWestPrs.SourceRank   = Tile.RankId;
            g_OutWestPrs.DirectionTag = 3U;
            g_OutWestPrs.ElementCount = LocalNy;
            g_OutEastPrs.SourceRank   = Tile.RankId;
            g_OutEastPrs.DirectionTag = 4U;
            g_OutEastPrs.ElementCount = LocalNy;

            for (uint32_t j = 0; j < LocalNy; j++) // Grid row or secondary loop iteration index
            {
                g_OutWestPrs.PRow[j] = P[CellIdx(kGhost, kGhost + j)];
                g_OutEastPrs.PRow[j] = P[CellIdx(kGhost + LocalNx - 1U, kGhost + j)];
            }

            g_WestPrsChan.PostSendBytesAsync(g_OutWestPrs, EwBytes);
            g_EastPrsChan.PostSendBytesAsync(g_OutEastPrs, EwBytes);
            g_WestPrsChan.PostRecvBytesAsync(EwBytes);
            g_EastPrsChan.PostRecvBytesAsync(EwBytes);

            if ((Tile.TileX & 1U) == 0U)
            {
                g_WestPrsChan.WaitSendComplete();
                g_EastPrsChan.WaitSendComplete();
                g_WestPrsChan.WaitRecvBytesComplete(&g_InWestPrs, EwBytes);
                g_EastPrsChan.WaitRecvBytesComplete(&g_InEastPrs, EwBytes);
            }
            else
            {
                g_WestPrsChan.WaitRecvBytesComplete(&g_InWestPrs, EwBytes);
                g_EastPrsChan.WaitRecvBytesComplete(&g_InEastPrs, EwBytes);
                g_WestPrsChan.WaitSendComplete();
                g_EastPrsChan.WaitSendComplete();
            }

            for (uint32_t j = 0; j < LocalNy; j++) // Grid row or secondary loop iteration index
            {
                P[CellIdx(kGhost - 1U, kGhost + j)]      = g_InWestPrs.PRow[j];
                P[CellIdx(kGhost + LocalNx, kGhost + j)] = g_InEastPrs.PRow[j];
            }
        }
    }

    RankBarrierWait(LocalSense, Tile.WorkersPerRank);
}
} // namespace Kolmogorov

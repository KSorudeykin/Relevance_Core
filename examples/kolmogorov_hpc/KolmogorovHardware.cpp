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
// Architectural Layer: Node Hardware Thread Detection & Tile Topology Validator
// Purpose: Auto-detects online physical cores + HT siblings and builds validated 2D Cartesian TileTopology descriptors.

#include "KolmogorovInternal.hpp"

#ifdef _WIN32
#include "Win32ABI.hpp"
#endif

namespace
{
//---------------------------------
// Checks whether an IPv4 string points to local loopback (127.0.0.1)
bool IsLoopbackIp(const char* IpStr)
{
    const char Local[] = "127.0.0.1"; // Loopback IPv4 string literal

    if (IpStr == nullptr)
    {
        return true;
    }

    for (uint32_t i = 0; Local[i] != '\0'; i++) // Character index compared against 127.0.0.1
    {
        if (IpStr[i] != Local[i])
        {
            return false;
        }
    }

    return (IpStr[9] == '\0');
}
} // namespace

namespace Kolmogorov
{
//---------------------------------
// Detects total online hardware threads (physical cores + HT siblings) on the current node
uint32_t DetectHardwareThreadsPerNode()
{
#ifdef __linux__
    long OnlineCpus = sysconf(_SC_NPROCESSORS_ONLN); // Total online logical CPU count (cores + HT) reported by Linux sysconf

    if (OnlineCpus > 0)
    {
        return static_cast<uint32_t>(OnlineCpus);
    }

    return kDefaultWorkersPerRank;
#else
    uint8_t  NodeIds[OsAPI::MaxNumaNodes] = {};                                                      // Populated physical NUMA node IDs queried via OsAPI
    uint32_t NodeCount                    = OsAPI::GetPopulatedNumaNodes(NodeIds, OsAPI::MaxNumaNodes); // Active NUMA node count
    uint32_t TotalLogicalCpus             = 0;                                                       // Cumulative logical processor count (cores + HT) across NUMA nodes

    for (uint32_t n = 0; n < NodeCount; n++) // NUMA node index scanned for online logical processors
    {
        Win32Abi::GroupAffinity Mask = {}; // Logical processor bitmask queried for physical NUMA node

        if (Win32Abi::GetNumaNodeProcessorMaskEx(static_cast<uint16_t>(NodeIds[n]), &Mask) != 0)
        {
            uint64_t Bits = Mask.Mask; // Working bitmask shifted to count set logical CPU bits

            while (Bits != 0ULL)
            {
                Bits &= (Bits - 1ULL);
                TotalLogicalCpus++;
            }
        }
    }

    return (TotalLogicalCpus > 0U) ? TotalLogicalCpus : kDefaultWorkersPerRank;
#endif
}

//---------------------------------
// Validates CLI scale bounds and constructs the rank's 2D Cartesian TileTopology descriptor
bool BuildValidatedTileTopology(const ClusterCliOptions& Opts, TileTopology* OutTile)
{
    if (OutTile == nullptr || Opts.Px == 0U || Opts.Py == 0U)
    {
        return false;
    }

    if ((Opts.GlobalNx % Opts.Px) != 0U || (Opts.GlobalNy % Opts.Py) != 0U)
    {
        return false;
    }

    uint32_t ActiveWorkers = Opts.WorkersPerRank; // Resolved intra-rank worker thread count (cores + HT)

    if (ActiveWorkers == 0U)
    {
        uint32_t NodeThreads = DetectHardwareThreadsPerNode(); // Total online logical CPUs (cores + HT) on this host

        bool CoLocatedLoopback = (Opts.RankCount > 1U && IsLoopbackIp(Opts.NorthPeerIp) && IsLoopbackIp(Opts.EastPeerIp)); // True when multiple ranks share one local loopback host

        if (CoLocatedLoopback)
        {
            uint32_t Share = NodeThreads / Opts.RankCount; // Non-oversubscribed hardware thread share per co-located rank

            ActiveWorkers = (Share >= 1U) ? Share : 1U;
        }
        else
        {
            ActiveWorkers = NodeThreads;
        }
    }

    if (ActiveWorkers > kMaxWorkersPerRank)
    {
        ActiveWorkers = kMaxWorkersPerRank;
    }

    uint32_t MaxGridDim = (Opts.GlobalNx >= Opts.GlobalNy) ? Opts.GlobalNx : Opts.GlobalNy; // Dominant global axis governing CFL stability
    double   CflScale   = static_cast<double>(kGlobalNx) / static_cast<double>(MaxGridDim); // Grid-refinement CFL scaling factor relative to 256^2

    OutTile->RankId         = Opts.RankId;
    OutTile->RankCount      = Opts.RankCount;
    OutTile->Px             = Opts.Px;
    OutTile->Py             = Opts.Py;
    OutTile->TileX          = Opts.RankId % Opts.Px;
    OutTile->TileY          = Opts.RankId / Opts.Px;
    OutTile->GlobalNx       = Opts.GlobalNx;
    OutTile->GlobalNy       = Opts.GlobalNy;
    OutTile->LocalNx        = Opts.GlobalNx / Opts.Px;
    OutTile->LocalNy        = Opts.GlobalNy / Opts.Py;
    OutTile->GlobalX0       = OutTile->TileX * OutTile->LocalNx;
    OutTile->GlobalY0       = OutTile->TileY * OutTile->LocalNy;
    OutTile->WorkersPerRank = ActiveWorkers;
    OutTile->TimeSteps      = Opts.TimeSteps;
    OutTile->MaxSeconds     = Opts.MaxSeconds;
    OutTile->VizStride      = Opts.VizStride;
    OutTile->VizDir         = Opts.VizDir;
    OutTile->Dx             = kTwoPi / static_cast<double>(Opts.GlobalNx);
    OutTile->InvDx          = 1.0 / OutTile->Dx;
    OutTile->InvDx2         = 1.0 / (OutTile->Dx * OutTile->Dx);
    OutTile->Dt             = (CflScale < 1.0) ? (kDt * CflScale) : kDt;

    if (OutTile->LocalNx > kMaxTileDim || OutTile->LocalNy > kMaxTileDim || OutTile->LocalNy < ActiveWorkers)
    {
        return false;
    }

    return true;
}
} // namespace Kolmogorov
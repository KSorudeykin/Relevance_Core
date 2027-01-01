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
// Architectural Layer: Distributed Rank Telemetry & Global Summary Formatter
// Purpose: Formats per-rank torus connection banners, worker timings, and Rank 0 global turbulence invariants.

#include "KolmogorovInternal.hpp"

namespace Kolmogorov
{
//---------------------------------
// Logs per-rank 2D torus tile dimensions, active workers, and connected neighbor rank IDs
void LogRankConnected(ConsoleLogger* Logger, const TileTopology& Tile, uint32_t NorthRank, uint32_t EastRank)
{
    if (Logger == nullptr)
    {
        return;
    }

    Logger->WriteText("  [Rank ");
    Logger->WriteUInt64(Tile.RankId);
    Logger->WriteText("/");
    Logger->WriteUInt64(Tile.RankCount);
    Logger->WriteText("] 2D Torus Tile (");
    Logger->WriteUInt64(Tile.TileX);
    Logger->WriteText(",");
    Logger->WriteUInt64(Tile.TileY);
    Logger->WriteText(") ");
    Logger->WriteUInt64(Tile.LocalNx);
    Logger->WriteText("x");
    Logger->WriteUInt64(Tile.LocalNy);
    Logger->WriteText(" | Workers (Cores+HT)=");
    Logger->WriteUInt64(Tile.WorkersPerRank);
    Logger->WriteText(" | Connected (North=");
    Logger->WriteUInt64(NorthRank);
    Logger->WriteText(", East=");
    Logger->WriteUInt64(EastRank);
    Logger->WriteText(")\r\n");
}


//---------------------------------
// Logs per-rank completion duration and individual worker elapsed millisecond timings
void LogRankCompletion
(
    ConsoleLogger* Logger,            // Line-buffered console logger instance
    const TileTopology& Tile,         // 2D Cartesian tile topology descriptor
    const WorkerSlabArgs* WorkerArgs, // Array of per-worker diagnostic and timing outputs
    uint32_t ActualStepsDone,         // Actual explicit time steps completed on this rank
    bool HitMaxSecCutoff,             // True if solver exited early due to --max-sec cutoff
    uint64_t SolveElapsedUs           // Total rank solver wall-clock duration in microseconds
)
{
    if (Logger == nullptr || Tile.TimeSteps < 25U)
    {
        return;
    }

    Logger->WriteText("  [Rank ");
    Logger->WriteUInt64(Tile.RankId);
    Logger->WriteText(" Done] Steps=");
    Logger->WriteUInt64(ActualStepsDone);

    if (HitMaxSecCutoff)
    {
        Logger->WriteText(" (MaxSecCutoff)");
    }

    Logger->WriteText(" | RankSolveMs=");
    Logger->WriteUInt64(SolveElapsedUs / 1000ULL);

    for (uint32_t w = 0; w < Tile.WorkersPerRank; w++) // Worker task index
    {
        Logger->WriteText(" | W");
        Logger->WriteUInt64(w);
        Logger->WriteText("=");
        Logger->WriteUInt64(WorkerArgs[w].OutElapsedUs / 1000ULL);
        Logger->WriteText("ms");
    }

    Logger->WriteText("\r\n");
}


//---------------------------------
// Logs Rank 0 global reduced kinetic energy, enstrophy, and cluster scale summary
void LogGlobalSummary
(
    ConsoleLogger* Logger,    // Line-buffered console logger instance
    const TileTopology& Tile, // 2D Cartesian tile topology descriptor
    uint32_t ActualStepsDone, // Actual explicit time steps completed across cluster
    uint64_t SolveElapsedUs,  // Total solver wall-clock duration in microseconds
    double GlobalKe,          // Globally reduced kinetic energy across all ranks
    double GlobalEnstrophy    // Globally reduced enstrophy across all ranks
)
{
    if (Logger == nullptr || Tile.RankId != 0U)
    {
        return;
    }

    uint64_t SolveWallSec = SolveElapsedUs / 1000000ULL; // Elapsed wall-clock solver duration in whole seconds

    Logger->WriteText("Distributed Kolmogorov Turbulence (");
    Logger->WriteUInt64(Tile.RankCount);
    Logger->WriteText(" Ranks x ");
    Logger->WriteUInt64(Tile.LocalNx);
    Logger->WriteText("x");
    Logger->WriteUInt64(Tile.LocalNy);
    Logger->WriteText(" -> ");
    Logger->WriteUInt64(Tile.GlobalNx);
    Logger->WriteText("x");
    Logger->WriteUInt64(Tile.GlobalNy);
    Logger->WriteText(", Steps=");
    Logger->WriteUInt64(ActualStepsDone);
    Logger->WriteText(", Workers/Rank=");
    Logger->WriteUInt64(Tile.WorkersPerRank);
    Logger->WriteText(", WallSec=");
    Logger->WriteUInt64(SolveWallSec);
    Logger->WriteText(", kf=4):\r\n");
    Logger->WriteText("Global Kinetic Energy (x10^6): ");
    Logger->WriteUInt64(static_cast<uint64_t>(GlobalKe * 1000000.0));
    Logger->WriteText(" | Global Enstrophy Omega (x10^6): ");
    Logger->WriteUInt64(static_cast<uint64_t>(GlobalEnstrophy * 1000000.0));
    Logger->WriteText("\r\n");
}
} // namespace Kolmogorov

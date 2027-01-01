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
// Architectural Layer: Per-Rank Distributed Simulation Lifecycle Orchestrator
// Purpose: Uses framework CartesianTorusMesh & BinomialTreeReduce to run 2D Kolmogorov turbulence across N ranks.

#include "KolmogorovInternal.hpp"
#include "CartesianTorusMesh.hpp"
#include "BinomialTreeReduce.hpp"

namespace
{
alignas(64) NumaCluster g_RankCluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

TaskContext g_RankTasks[Kolmogorov::kMaxWorkersPerRank]; // TaskContext blocks for intra-rank Kolmogorov 2D tile workers

Kolmogorov::WorkerSlabArgs
    g_WorkerArgs[Kolmogorov::kMaxWorkersPerRank]; // Per-worker tile row bounds and local kinetic energy/enstrophy outputs

CartesianTorusMesh g_TorusMesh; // 2D CartesianTorusMesh managing N/S/E/W zero-syscall ring channels for the rank

// Accumulated kinetic energy and enstrophy pair reduced across cluster ranks
struct TurbulenceMetrics
{
    double KineticEnergy; // Accumulated kinetic energy field merged across binomial reduction steps
    double Enstrophy;     // Accumulated enstrophy field merged across binomial reduction steps
};
} // namespace

namespace Kolmogorov
{
//---------------------------------
// Connects 2D Cartesian torus links, runs tile workers across cores+HT, and reduces global metrics
int RunClusterRank(const ClusterCliOptions& Opts, ConsoleLogger* Logger)
{
    TileTopology Tile = {}; // 2D Cartesian tile topology and scale descriptor

    if (!BuildValidatedTileTopology(Opts, &Tile))
    {
        return 6;
    }

    uint32_t ActiveWorkers = Tile.WorkersPerRank; // Active intra-rank worker threads (cores + HT) on this rank

    uint32_t NorthRank =
        (((Tile.TileY + 1U) % Tile.Py) * Tile.Px) + Tile.TileX; // Rank ID of the North (+Y) neighbor on the 2D periodic torus

    uint32_t EastRank =
        (Tile.TileY * Tile.Px) + ((Tile.TileX + 1U) % Tile.Px); // Rank ID of the East (+X) neighbor on the 2D periodic torus

    uint32_t ConnectTimeoutMs = Opts.DistributedMode ? 30000U : 4000U; // Handshake timeout in milliseconds

    CartesianTorusConfig MeshCfg = {}; // 2D Cartesian torus topology and port configuration for this rank

    MeshCfg.RankId             = Tile.RankId;
    MeshCfg.RankCount          = Tile.RankCount;
    MeshCfg.Px                 = Tile.Px;
    MeshCfg.Py                 = Tile.Py;
    MeshCfg.MaxPacketBytes     = sizeof(VelocityStripPacket);
    MeshCfg.TimeoutMs          = ConnectTimeoutMs;
    MeshCfg.BaseNorthSouthPort = kBaseNorthSouthPort;
    MeshCfg.BaseEastWestPort   = kBaseEastWestPort;
    MeshCfg.NorthPeerIp        = Opts.NorthPeerIp;
    MeshCfg.EastPeerIp         = Opts.EastPeerIp;

    int MeshErr = g_TorusMesh.Connect(MeshCfg); // Status code returned by CartesianTorusMesh::Connect (0 = success)

    if (MeshErr != 0)
    {
        return MeshErr;
    }

    if (Tile.Py > 1U)
    {
        g_NorthVelChan.AttachEndpoint(g_TorusMesh.GetNorthEndpoint());
        g_SouthVelChan.AttachEndpoint(g_TorusMesh.GetSouthEndpoint());
        g_NorthPrsChan.AttachEndpoint(g_TorusMesh.GetNorthEndpoint());
        g_SouthPrsChan.AttachEndpoint(g_TorusMesh.GetSouthEndpoint());
    }

    if (Tile.Px > 1U)
    {
        g_EastVelChan.AttachEndpoint(g_TorusMesh.GetEastEndpoint());
        g_WestVelChan.AttachEndpoint(g_TorusMesh.GetWestEndpoint());
        g_EastPrsChan.AttachEndpoint(g_TorusMesh.GetEastEndpoint());
        g_WestPrsChan.AttachEndpoint(g_TorusMesh.GetWestEndpoint());
    }

    if (!AllocateFluidArena(0))
    {
        g_TorusMesh.Destroy();

        return 5;
    }

    if (Logger != nullptr)
    {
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
        Logger->WriteUInt64(ActiveWorkers);
        Logger->WriteText(" | Connected (North=");
        Logger->WriteUInt64(NorthRank);
        Logger->WriteText(", East=");
        Logger->WriteUInt64(EastRank);
        Logger->WriteText(")\r\n");
    }

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_RankCluster.Initialize(4, &Policy);
    g_RankCluster.StartAllNodes(ActiveWorkers, 1000, 200);

    uint64_t SolveStartUs  = OsAPI::GetMonotonicMicroseconds(); // Monotonic start timestamp of coupled solver execution
    uint32_t RowsPerWorker = Tile.LocalNy / ActiveWorkers;      // Number of interior Y rows assigned to each intra-rank worker task

    for (uint32_t w = 0; w < ActiveWorkers; w++) // Worker task index
    {
        g_WorkerArgs[w].Tile         = Tile;
        g_WorkerArgs[w].WorkerId     = w;
        g_WorkerArgs[w].JStart       = kGhost + (w * RowsPerWorker);
        g_WorkerArgs[w].JEnd         = (w + 1U == ActiveWorkers) ? (kGhost + Tile.LocalNy) : (kGhost + ((w + 1U) * RowsPerWorker));
        g_WorkerArgs[w].OutKe        = 0.0;
        g_WorkerArgs[w].OutEnstrophy = 0.0;
        g_WorkerArgs[w].OutElapsedUs = 0ULL;

        g_RankTasks[w].Initialize(200U + w, 0, 0, &KolmogorovSlabWorker, &g_WorkerArgs[w], 64 * 1024);

        g_RankCluster.SubmitTaskToNode(&g_RankTasks[w]);
    }

    for (uint32_t w = 0; w < ActiveWorkers; w++) // Worker task index
    {
        while (__atomic_load_n(&g_RankTasks[w].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }
    }

    uint64_t SolveEndUs = OsAPI::GetMonotonicMicroseconds(); // Monotonic completion timestamp of coupled solver execution

    g_RankCluster.StopAllNodes();

    for (uint32_t w = 0; w < ActiveWorkers; w++) // Worker task index
    {
        g_RankTasks[w].Destroy();
    }

    if (Logger != nullptr && Tile.TimeSteps >= 25U)
    {
        Logger->WriteText("  [Rank ");
        Logger->WriteUInt64(Tile.RankId);
        Logger->WriteText(" Done] RankSolveMs=");
        Logger->WriteUInt64((SolveEndUs > SolveStartUs) ? ((SolveEndUs - SolveStartUs) / 1000ULL) : 0ULL);

        for (uint32_t w = 0; w < ActiveWorkers; w++) // Worker task index
        {
            Logger->WriteText(" | W");
            Logger->WriteUInt64(w);
            Logger->WriteText("=");
            Logger->WriteUInt64(g_WorkerArgs[w].OutElapsedUs / 1000ULL);
            Logger->WriteText("ms");
        }

        Logger->WriteText("\r\n");
    }

    TurbulenceMetrics GlobalMetrics = {0.0, 0.0}; // Local rank kinetic energy and enstrophy reduced up to Rank 0

    for (uint32_t w = 0; w < ActiveWorkers; w++) // Worker task index
    {
        GlobalMetrics.KineticEnergy += g_WorkerArgs[w].OutKe;
        GlobalMetrics.Enstrophy     += g_WorkerArgs[w].OutEnstrophy;
    }

    // Scale reduction timeout proportionally to simulation step count so straggler ranks never time out
    uint32_t ReduceTimeoutMs = Opts.DistributedMode ? (60000U + (Tile.TimeSteps * 2000U)) : 10000U;

    bool ReducedOk = BinomialTreeReduce::ReduceToRoot( // True if BinomialTreeReduce::ReduceToRoot succeeded across all ranks
        Tile.RankId, Tile.RankCount, kBaseReductionPort, Opts.ParentPeerIp, ReduceTimeoutMs, &GlobalMetrics,
        [](const TurbulenceMetrics& A, const TurbulenceMetrics& B) -> TurbulenceMetrics
        { return {A.KineticEnergy + B.KineticEnergy, A.Enstrophy + B.Enstrophy}; });

    if (ReducedOk && Tile.RankId == 0U && Logger != nullptr)
    {
        uint64_t SolveWallSec = (SolveEndUs > SolveStartUs) ? ((SolveEndUs - SolveStartUs) / 1000000ULL)
                                                            : 0ULL; // Elapsed wall-clock solver duration in whole seconds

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
        Logger->WriteUInt64(Tile.TimeSteps);
        Logger->WriteText(", Workers/Rank=");
        Logger->WriteUInt64(ActiveWorkers);
        Logger->WriteText(", WallSec=");
        Logger->WriteUInt64(SolveWallSec);
        Logger->WriteText(", kf=4):\r\n");
        Logger->WriteText("Global Kinetic Energy (x10^6): ");
        Logger->WriteUInt64(static_cast<uint64_t>(GlobalMetrics.KineticEnergy * 1000000.0));
        Logger->WriteText(" | Global Enstrophy Omega (x10^6): ");
        Logger->WriteUInt64(static_cast<uint64_t>(GlobalMetrics.Enstrophy * 1000000.0));
        Logger->WriteText("\r\n");
    }

    ReleaseFluidArena();

    g_TorusMesh.Destroy();

    return (ReducedOk && GlobalMetrics.KineticEnergy > 0.0 && GlobalMetrics.Enstrophy > 0.0) ? 0 : 1;
}
} // namespace Kolmogorov

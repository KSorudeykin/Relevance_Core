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
// Architectural Layer: Zero-MPI Cluster Coordinator & Multi-Node Entry Point
// Purpose: Dispatches multi-node 2D Cartesian CLI ranks directly or spawns a local 2-rank process-group cluster self-test.

#include "EntryPoint.hpp"
#include "KolmogorovFlow.hpp"

extern "C" void __main();


//---------------------------------
// Zero-CRT process entry point bootstrapping globals, logger, and cluster execution
extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    Kolmogorov::ClusterCliOptions CliOpts = Kolmogorov::ParseClusterCliOptions(); // Parsed distributed 2D Cartesian torus CLI options

    // Multi-Node 2D Cartesian Torus Mode (--rank=<R> --ranks=<N> --px=<Px> --py=<Py> ...)
    if (CliOpts.DistributedMode)
    {
        int ExitCode = Kolmogorov::RunClusterRank(CliOpts, &Logger); // Process exit status code returned by child or rank execution

        OsAPI::TerminateProcessImmediate(static_cast<uint32_t>(ExitCode));
    }

    // Local Single-Machine Self-Test Mode (Group 0 spawns Rank 0 and Rank 1 as 1x2 tiles)
    uint32_t GroupId = ProcessGroupManager::ParseCurrentGroupId(); // Parsed child process group identifier (0 = parent supervisor)

    if (GroupId == 0U)
    {
        Logger.WriteText("=== KolmogorovHPC: Zero-MPI Distributed 2D Turbulence Cluster (NetRingChannel) ===\r\n");

        ProcessGroupManager ClusterRanks; // Supervisor managing hardware-isolated child process lifetimes

        if (!ClusterRanks.Initialize() || !ClusterRanks.SpawnGroup(1, "KolmogorovRank0") || !ClusterRanks.SpawnGroup(2, "KolmogorovRank1"))
        {
            ClusterRanks.Destroy();

            OsAPI::TerminateProcessImmediate(1);
        }

        uint32_t FirstErr = 0;                                     // First non-zero exit status returned by a spawned cluster rank process
        uint32_t Failed   = ClusterRanks.WaitAllGroups(&FirstErr); // Count of child processes or ranks that exited with non-zero status

        ClusterRanks.Destroy();

        Logger.WriteText("Cluster Coordinator -> Active Ranks: 2 | Failed Ranks: ");
        Logger.WriteUInt64(Failed);
        Logger.WriteText("\r\n");

        OsAPI::TerminateProcessImmediate((Failed == 0U) ? 0U : FirstErr);
    }

    CliOpts.RankId    = GroupId - 1U;
    CliOpts.RankCount = Kolmogorov::kDefaultRanks;
    CliOpts.Px        = 1U;
    CliOpts.Py        = Kolmogorov::kDefaultRanks;

    int ExitCode = Kolmogorov::RunClusterRank(CliOpts, &Logger); // Process exit status code returned by child or rank execution

    OsAPI::TerminateProcessImmediate(static_cast<uint32_t>(ExitCode));
}

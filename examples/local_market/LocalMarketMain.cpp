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
// Architectural Layer: Local Market Multi-Group Process Dispatcher
// Purpose: Routes Group 0, Group 1, and Group 2 processes into their respective isolated service entry points.

#include "EntryPoint.hpp"
#include "LocalMarketWorkflow.hpp"

extern "C" void __main();


//---------------------------------
// Zero-CRT process entry point bootstrapping globals, logger, and cluster execution
extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    uint32_t GroupId  = ProcessGroupManager::ParseCurrentGroupId(); // Parsed child process group identifier (0 = parent supervisor)
    int      ExitCode = 4; // Process exit code returned by the active group (0 on full reconciliation)

    if (GroupId == 0U)
    {
        ExitCode = LocalMarket::RunShopFloorGroup0(&Logger);
    }

    else if (GroupId == 1U)
    {
        ExitCode = LocalMarket::RunPaymentGroup1(&Logger);
    }

    else if (GroupId == 2U)
    {
        ExitCode = LocalMarket::RunWarehouseGroup2(&Logger);
    }

    OsAPI::TerminateProcessImmediate(static_cast<uint32_t>(ExitCode));
}

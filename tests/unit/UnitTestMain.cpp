// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

//---------------------------------
// Architectural Layer: Zero-CRT Unit Test Suite Entry Point
// Purpose: Executes all 32 unit tests across 6 subsystems and exits with 0 on full pass or 1 on failure.

#include "EntryPoint.hpp"
#include "UnitTestHarness.hpp"
#include "ProcessGroup.hpp"

extern "C" void __main();


//---------------------------------
// Zero-CRT process entry point bootstrapping globals, logger, and cluster execution
extern "C" void __stdcall mainCRTStartup()
{
    __main();

    uint32_t GroupId = ProcessGroupManager::ParseCurrentGroupId(); // Parsed child process group identifier (0 = parent supervisor)

    if (GroupId != 0U)
    {
        OsAPI::TerminateProcessImmediate((GroupId == 99U) ? 0U : 2U);
    }

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();
    Logger.WriteText("=== Zero-CRT Cross-Platform Unit Test Suite (32 Tests) ===\r\n\r\n");

    UnitTestStats Stats = {}; // Unit test pass/fail counter state

    RegisterAndRunMemoryAndCrtTests(&Stats, &Logger);

    RegisterAndRunQueueAndPolicyTests(&Stats, &Logger);

    RegisterAndRunSchedulerCoreTests(&Stats, &Logger);

    RegisterAndRunSyncAndChannelTests(&Stats, &Logger);

    RegisterAndRunIpcAndMeshTests(&Stats, &Logger);

    RegisterAndRunOsApiAndTelemetryTests(&Stats, &Logger);

    Logger.WriteText("\r\n=== Unit Test Summary ===\r\n");
    Logger.WriteText("Total: ");
    Logger.WriteUInt64(Stats.TotalTests);
    Logger.WriteText(" | Passed: ");
    Logger.WriteUInt64(Stats.PassedTests);
    Logger.WriteText(" | Failed: ");
    Logger.WriteUInt64(Stats.FailedTests);
    Logger.WriteText("\r\n");

    bool AllOk = (Stats.TotalTests == 32U && Stats.PassedTests == 32U &&
                  Stats.FailedTests == 0U); // True when all 32 unit test cases pass with zero failures

    OsAPI::TerminateProcessImmediate(AllOk ? 0U : 1U);
}

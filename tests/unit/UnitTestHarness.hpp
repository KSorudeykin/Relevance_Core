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

#ifndef UNIT_TEST_HARNESS_HPP
#define UNIT_TEST_HARNESS_HPP

#include "../../src/runtime/telemetry/ConsoleLogger.hpp"

#include <stdint.h>

// Tracks total, passed, and failed unit test case counts across a suite run
struct UnitTestStats
{
    uint32_t TotalTests;        // Total number of unit test cases executed
    uint32_t PassedTests;       // Number of unit test cases that passed all assertions
    uint32_t FailedTests;       // Number of unit test cases with at least one failed assertion
    bool     CurrentTestFailed; // Flag set to true if any assertion fails during the active test case
};

// Function pointer signature for individual unit test cases
typedef void (*UnitTestFn)(UnitTestStats* Stats, ConsoleLogger* Logger);

//---------------------------------
// Asserts that a boolean condition holds, logging file and line on failure
#define UT_CHECK(StatsPtr, LoggerPtr, Cond)                                                                                                \
    do                                                                                                                                     \
    {                                                                                                                                      \
        if (!(Cond))                                                                                                                       \
        {                                                                                                                                  \
            (StatsPtr)->CurrentTestFailed = true;                                                                                          \
            (LoggerPtr)->WriteText("    [FAIL] " __FILE__ ":");                                                                            \
            (LoggerPtr)->WriteUInt64(__LINE__);                                                                                            \
            (LoggerPtr)->WriteText(" -> Condition false: " #Cond "\n");                                                                    \
        }                                                                                                                                  \
    } while (false)

//---------------------------------
// Asserts 64-bit integer equality (ActVal = cast Actual, ExpVal = cast Expected)
#define UT_EQ(StatsPtr, LoggerPtr, Actual, Expected)                                                                                       \
    do                                                                                                                                     \
    {                                                                                                                                      \
        uint64_t ActVal = static_cast<uint64_t>(Actual);                                                                                   \
        uint64_t ExpVal = static_cast<uint64_t>(Expected);                                                                                 \
        if (ActVal != ExpVal)                                                                                                              \
        {                                                                                                                                  \
            (StatsPtr)->CurrentTestFailed = true;                                                                                          \
            (LoggerPtr)->WriteText("    [FAIL] " __FILE__ ":");                                                                            \
            (LoggerPtr)->WriteUInt64(__LINE__);                                                                                            \
            (LoggerPtr)->WriteText(" -> " #Actual " == ");                                                                                 \
            (LoggerPtr)->WriteUInt64(ActVal);                                                                                              \
            (LoggerPtr)->WriteText(" (expected ");                                                                                         \
            (LoggerPtr)->WriteUInt64(ExpVal);                                                                                              \
            (LoggerPtr)->WriteText(")\n");                                                                                                 \
        }                                                                                                                                  \
    } while (false)

//---------------------------------
// Executes one named unit test case and updates cumulative pass/fail counters
inline void RunUnitTestCase(UnitTestStats* Stats, ConsoleLogger* Logger, const char* Name, UnitTestFn Fn)
{
    Stats->TotalTests++;
    Stats->CurrentTestFailed = false;

    Logger->WriteText("  [TEST] ");
    Logger->WriteText(Name);
    Logger->WriteText(" ... ");

    Fn(Stats, Logger);

    if (Stats->CurrentTestFailed)
    {
        Stats->FailedTests++;
        Logger->WriteText("FAILED\n");
    }
    else
    {
        Stats->PassedTests++;
        Logger->WriteText("PASS\n");
    }
}


//---------------------------------
// Registers and runs Suite 1: guarded slab allocator, global new/delete, CRT primitives, and pthread stubs
void RegisterAndRunMemoryAndCrtTests(UnitTestStats* Stats, ConsoleLogger* Logger);

//---------------------------------
// Registers and runs Suite 2: O(1) priority bitmap storage, disciplines, run queues, and telemetry
void RegisterAndRunQueueAndPolicyTests(UnitTestStats* Stats, ConsoleLogger* Logger);

//---------------------------------
// Registers and runs Suite 3: preemption guards, cooperative sleep, work-stealing, and exception migration
void RegisterAndRunSchedulerCoreTests(UnitTestStats* Stats, ConsoleLogger* Logger);

//---------------------------------
// Registers and runs Suite 4: TaskChannel backpressure, Close() broadcast, ChannelSelect, and TaskMutex
void RegisterAndRunSyncAndChannelTests(UnitTestStats* Stats, ConsoleLogger* Logger);

//---------------------------------
// Registers and runs Suite 5: SharedRingChannel, ProcessGroupManager, CartesianTorusMesh, and BinomialTreeReduce
void RegisterAndRunIpcAndMeshTests(UnitTestStats* Stats, ConsoleLogger* Logger);

//---------------------------------
// Registers and runs Suite 6: NUMA/huge page allocation, futex wait/wake, and Watchdog RDTSC calibration
void RegisterAndRunOsApiAndTelemetryTests(UnitTestStats* Stats, ConsoleLogger* Logger);

#endif // UNIT_TEST_HARNESS_HPP

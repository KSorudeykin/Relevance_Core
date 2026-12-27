// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_Task; // User-space task control block and 16 KB guard-protected stack

static volatile uint32_t g_Result = 0; // Atomic completion flag set by the worker task to signal mainCRTStartup

void DoubleValueTask(void* Arg)
{
    uint32_t Value = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Arg)); // Typed scalar argument unpacked from void* task parameter

    __atomic_store_n(&g_Result, Value * 2U, __ATOMIC_RELEASE);
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 1000, 200);

    g_Task.Initialize(1, 0, 0, &DoubleValueTask, reinterpret_cast<void*>(42ULL), 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_Task);

    while (__atomic_load_n(&g_Task.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_Task.Destroy();

    Logger.WriteText("Step 02 OK: Task computed = ");
    Logger.WriteUInt64(g_Result);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_Result == 84U) ? 0U : 1U);
}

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
// Architectural Layer: Hardware Fault-Guard Verification Implementations
// Purpose: Triggers 12 KB guard page traps (0x57AC0F10) and double-free magic traps (0xBADC0DE) to verify memory safety.

#include "FaultTests.hpp"

extern "C" void* malloc(size_t Size);

extern "C" void free(void* Ptr);

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winfinite-recursion"
#pragma GCC diagnostic ignored "-Wuse-after-free"

namespace
{
TaskContext g_OverflowTask;     // TaskContext used to verify stack overflow PAGE_GUARD trap (0x57AC0F10)
TaskContext g_HeapOverflowTask; // TaskContext used to verify heap overflow PAGE_GUARD trap (0x57AC0F10)

//---------------------------------
// Deliberately recurses past the 16 KB stack to trigger the 12 KB Guard trap
__attribute__((noinline, optimize("O0"))) void RecursiveStackOverflowRoutine(void* Argument)
{
    uintptr_t        Depth = reinterpret_cast<uintptr_t>(Argument); // Current recursion depth counter in stack overflow guard test
    volatile uint8_t StackFramePad[1024]; // 1 KB stack frame buffer forcing rapid stack exhaustion into PAGE_GUARD

    StackFramePad[Depth & 1023U] = static_cast<uint8_t>(Depth);
    (void)StackFramePad[0];

    RecursiveStackOverflowRoutine(reinterpret_cast<void*>(Depth + 1ULL));
}

//---------------------------------
// Deliberately writes 1 byte past a malloc() buffer to trigger the 12 KB Guard trap
__attribute__((noinline, optimize("O0"))) void HeapBufferOverflowRoutine(void*)
{
    volatile uint8_t* Buffer = static_cast<volatile uint8_t*>(malloc(64)); // Guarded heap buffer pointer allocated via malloc()

    for (uint32_t Index = 0; Index <= 64U; Index++) // Zero-based loop iteration index
    {
        Buffer[Index] = static_cast<uint8_t>(Index);
    }

    free(const_cast<uint8_t*>(Buffer));
}
} // namespace

//---------------------------------
// Frees a 128-byte heap block twice to verify immediate 0xBADC0DE magic trap
void FaultTests::RunDoubleFreeTest(ConsoleLogger* Logger)
{
    if (Logger != nullptr)
    {
        Logger->WriteText("=== Fault Verification: Guarded Heap Double-Free Trap (Expected Exit 0xBADC0DE) ===\r\n");
    }

    void* TestBlock = malloc(128); // Test heap allocation freed twice to trigger 0xBADC0DE trap

    free(TestBlock);
    free(TestBlock);

    OsAPI::TerminateProcessImmediate(1);
}

#pragma GCC diagnostic pop

//---------------------------------
// Submits a task that overflows its 16 KB stack to verify 0x57AC0F10 guard trap
void FaultTests::RunStackOverflowTest(ConsoleLogger* Logger, NumaCluster* Cluster)
{
    if (Logger != nullptr)
    {
        Logger->WriteText("=== Fault Verification: Task Stack Guard Trap (Expected Exit 0x57AC0F10) ===\r\n");
    }

    if (Cluster == nullptr)
    {
        OsAPI::TerminateProcessImmediate(1);
    }

    g_OverflowTask.Initialize(999, 0, 0, &RecursiveStackOverflowRoutine, nullptr, 16 * 1024);

    Cluster->SubmitTaskToNode(&g_OverflowTask);

    while (true)
    {
        OsAPI::SleepMilliseconds(10);
    }
}


//---------------------------------
// Submits a task that overflows a malloc() buffer to verify 0x57AC0F10 guard trap
void FaultTests::RunHeapOverflowTest(ConsoleLogger* Logger, NumaCluster* Cluster)
{
    if (Logger != nullptr)
    {
        Logger->WriteText("=== Fault Verification: Task Heap Guard Trap (Expected Exit 0x57AC0F10) ===\r\n");
    }

    if (Cluster == nullptr)
    {
        OsAPI::TerminateProcessImmediate(1);
    }

    g_HeapOverflowTask.Initialize(998, 0, 0, &HeapBufferOverflowRoutine, nullptr, 32 * 1024);

    Cluster->SubmitTaskToNode(&g_HeapOverflowTask);

    while (true)
    {
        OsAPI::SleepMilliseconds(10);
    }
}

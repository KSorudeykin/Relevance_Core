// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

//---------------------------------
// Architectural Layer: Cross-Platform OsAPI & RDTSC Telemetry Unit Tests
// Purpose: Verifies NUMA/huge page allocation, page protection, futex wakeups, and RDTSC cycle-to-nanosecond calibration.

#include "UnitTestHarness.hpp"

namespace
{
alignas(64) NumaCluster g_TelemetryTestCluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

volatile uint32_t g_FutexWord = 0; // 32-bit atomic futex word used to verify FutexWait32 and FutexWakeOne32

//---------------------------------
// Helper OS thread that sleeps 5 ms and wakes the main thread via FutexWakeOne32
uint32_t FutexWakerThread(void*)
{
    OsAPI::SleepMilliseconds(5);

    __atomic_store_n(&g_FutexWord, 1U, __ATOMIC_SEQ_CST);

    OsAPI::FutexWakeOne32(&g_FutexWord);

    return 0;
}
} // namespace

//---------------------------------
// Verifies OsAPI NUMA page allocation, page protection transitions, and 2 MB huge page lifecycle
void TestOsApiNumaAndHugePages(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    void* Pages = OsAPI::AllocNumaPages(8192, 0); // Page-aligned virtual memory region allocated via AllocNumaPages

    UT_CHECK(Stats, Logger, Pages != nullptr);

    uint8_t* BytePtr = static_cast<uint8_t*>(Pages); // Byte-granular pointer into allocated test virtual memory pages

    BytePtr[0]    = 0x77U;
    BytePtr[8191] = 0x88U;
    UT_EQ(Stats, Logger, BytePtr[0], 0x77ULL);
    UT_EQ(Stats, Logger, BytePtr[8191], 0x88ULL);

    UT_CHECK(Stats, Logger, OsAPI::ProtectPages(BytePtr + 4096, 4096, OsAPI::PageProtect::NoAccess));
    UT_CHECK(Stats, Logger, OsAPI::ProtectPages(BytePtr + 4096, 4096, OsAPI::PageProtect::ReadWrite));

    OsAPI::FreePages(Pages, 8192);

    void* Huge = OsAPI::AllocHugePages(1024 * 1024, 0); // 2 MB huge-page virtual memory region allocated via AllocHugePages

    UT_CHECK(Stats, Logger, Huge != nullptr);
    static_cast<uint64_t*>(Huge)[0] = 0xDEADBEEFULL;
    UT_EQ(Stats, Logger, static_cast<uint64_t*>(Huge)[0], 0xDEADBEEFULL);

    OsAPI::FreeHugePages(Huge, 1024 * 1024);
}


//---------------------------------
// Verifies OsAPI::FutexWait32 value-mismatch fast return and cross-thread FutexWakeOne32
void TestOsApiFutexWaitAndWake(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    __atomic_store_n(&g_FutexWord, 0U, __ATOMIC_SEQ_CST);

    OsAPI::FutexWait32(&g_FutexWord, 99U, 100U);

    OsAPI::OsHandle Waker =
        OsAPI::SpawnPinnedWorkerThread(&FutexWakerThread, nullptr, 0, 0); // Helper OS thread handle signaling FutexWakeOne32

    UT_CHECK(Stats, Logger, Waker != nullptr);

    while (__atomic_load_n(&g_FutexWord, __ATOMIC_ACQUIRE) == 0U)
    {
        OsAPI::FutexWait32(&g_FutexWord, 0U, 50U);
    }

    OsAPI::JoinAndCloseThread(Waker);

    UT_EQ(Stats, Logger, g_FutexWord, 1ULL);
}


//---------------------------------
// Verifies hardware RDTSC monotonicity and Watchdog cycle-to-nanosecond telemetry metrics
void TestWatchdogTscCalibrationAndTelemetry(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    uint64_t TscBefore = Watchdog::ReadHardwareTsc();       // Hardware RDTSC cycle counter sampled before sleep interval
    uint64_t UsBefore  = OsAPI::GetMonotonicMicroseconds(); // Monotonic timestamp sampled before sleep interval

    OsAPI::SleepMilliseconds(2);

    uint64_t TscAfter = Watchdog::ReadHardwareTsc();       // Hardware RDTSC cycle counter sampled after sleep interval
    uint64_t UsAfter  = OsAPI::GetMonotonicMicroseconds(); // Monotonic timestamp sampled after sleep interval

    UT_CHECK(Stats, Logger, TscAfter > TscBefore);
    UT_CHECK(Stats, Logger, UsAfter >= UsBefore);

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_TelemetryTestCluster.Initialize(4, &Policy);
    g_TelemetryTestCluster.StartAllNodes(1, 1000, 200);
    g_TelemetryTestCluster.StopAllNodes();

    SchedulerEngine* Eng = g_TelemetryTestCluster.GetNodeEngine(0); // Per-node SchedulerEngine instance queried for telemetry

    uint64_t AvgSwitchNs = 0; // Calibrated average context-switch latency in nanoseconds
    uint64_t MinSwitchNs = 0; // Calibrated minimum context-switch latency in nanoseconds
    uint64_t MaxSwitchNs = 0; // Calibrated maximum context-switch latency in nanoseconds
    uint64_t AvgStealNs  = 0; // Calibrated average work-stealing latency in nanoseconds

    Eng->GetWorkerNanosecondMetrics(0, &AvgSwitchNs, &MinSwitchNs, &MaxSwitchNs, &AvgStealNs);

    UT_CHECK(Stats, Logger, MaxSwitchNs >= MinSwitchNs);
}


//---------------------------------
// Registers and executes all 3 OsAPI primitive and hardware RDTSC telemetry unit tests
void RegisterAndRunOsApiAndTelemetryTests(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    Logger->WriteText("[Suite 6: OsAPI Primitives & Hardware Telemetry]\r\n");

    RunUnitTestCase(Stats, Logger, "30. OsApiNumaAndHugePages", &TestOsApiNumaAndHugePages);
    RunUnitTestCase(Stats, Logger, "31. OsApiFutexWaitAndWake", &TestOsApiFutexWaitAndWake);
    RunUnitTestCase(Stats, Logger, "32. WatchdogTscCalibrationAndTelemetry", &TestWatchdogTscCalibrationAndTelemetry);
}

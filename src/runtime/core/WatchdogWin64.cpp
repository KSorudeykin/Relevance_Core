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
// Architectural Layer: Watchdog Lifecycle & RDTSC Frequency Calibration
// Purpose: Calibrates invariant x86-64 RDTSC cycles against monotonic wall time and manages the watchdog OS thread.

#include "WatchdogWin64.hpp"
#include "SchedulerEngine.hpp"

//---------------------------------
// Reads the 64-bit x86 invariant Time Stamp Counter via RDTSC
uint64_t Watchdog::ReadHardwareTsc()
{
    uint32_t Low  = 0; // Lower 32 bits of RDTSC cycle counter returned in EAX
    uint32_t High = 0; // Upper 32 bits of RDTSC cycle counter returned in EDX

    __asm__ __volatile__("rdtsc" : "=a"(Low), "=d"(High));

    return (static_cast<uint64_t>(High) << 32) | static_cast<uint64_t>(Low);
}


//---------------------------------
// Calibrates RDTSC ticks per microsecond against monotonic OS clock over 5 ms
void Watchdog::CalibrateTscFrequency()
{
    uint64_t StartUs  = this->NowUs();               // Monotonic start timestamp in microseconds
    uint64_t StartTsc = Watchdog::ReadHardwareTsc(); // Baseline hardware RDTSC cycle counter for calibration

    OsAPI::SleepMilliseconds(5);

    uint64_t EndUs     = this->NowUs();                                // Monotonic completion timestamp in microseconds
    uint64_t EndTsc    = Watchdog::ReadHardwareTsc();                  // Ending hardware RDTSC cycle counter for calibration
    uint64_t ElapsedUs = (EndUs > StartUs) ? (EndUs - StartUs) : 1ULL; // Elapsed wall-clock duration in microseconds

    uint64_t ElapsedTsc =
        (EndTsc > StartTsc) ? (EndTsc - StartTsc) : 1000ULL; // Elapsed RDTSC cycles measured across the 20 ms calibration window

    this->TscTicksPerUs = ElapsedTsc / ElapsedUs;

    if (this->TscTicksPerUs == 0)
    {
        this->TscTicksPerUs = 1;
    }
}


//---------------------------------
// Converts raw RDTSC CPU cycles into nanoseconds using calibrated TSC frequency
uint64_t Watchdog::CyclesToNanoseconds(uint64_t Cycles) const
{
    if (this->TscTicksPerUs == 0)
    {
        return 0;
    }

    return (Cycles * 1000ULL) / this->TscTicksPerUs;
}


//---------------------------------
// Returns monotonic elapsed time in microseconds via OsAPI::GetMonotonicMicroseconds()
uint64_t Watchdog::NowUs() const
{
    return OsAPI::GetMonotonicMicroseconds();
}


//---------------------------------
// Dynamically updates the quantum duration at runtime
void Watchdog::SetQuantumUs(uint32_t NewQuantumUs)
{
    uint32_t Clamped = (NewQuantumUs < 50) ? 50 : NewQuantumUs; // Preemption quantum clamped to >= 50 us to prevent thrashing

    __atomic_store_n(&this->QuantumUs, Clamped, __ATOMIC_RELEASE);
}


//---------------------------------
// Static thread entry trampoline forwarding execution to Watchdog::RunLoop
uint32_t Watchdog::ThreadEntryProc(void* Parameter)
{
    Watchdog* Self = static_cast<Watchdog*>(Parameter); // Owning Watchdog instance unpacked from thread parameter

    if (Self != nullptr)
    {
        Self->RunLoop();
    }

    return 0;
}


//---------------------------------
// Calibrates TSC, creates a high-resolution timer, and launches the watchdog thread
bool Watchdog::Start(SchedulerEngine* Engine, WorkerControl* WorkerArray, uint32_t Count, uint32_t InitialQuantumUs, uint32_t PollUs)
{
    if (Engine == nullptr || WorkerArray == nullptr || Count == 0)
    {
        return false;
    }

    this->CalibrateTscFrequency();

    this->OwnerEngine    = Engine;
    this->Workers        = WorkerArray;
    this->WorkerCount    = Count;
    this->QuantumUs      = (InitialQuantumUs > 0) ? InitialQuantumUs : 1000;
    this->PollIntervalUs = (PollUs > 0) ? PollUs : (this->QuantumUs / 4);

    if (this->PollIntervalUs < 100)
    {
        this->PollIntervalUs = 100;
    }

    this->TimerHandle = OsAPI::CreateHighResTimer();

    if (this->TimerHandle == nullptr)
    {
        return false;
    }

    __atomic_store_n(&this->Running, 1, __ATOMIC_RELEASE);

    this->ThreadHandle = OsAPI::SpawnPinnedWorkerThread(&Watchdog::ThreadEntryProc, this, Engine->GetNodeId(), 0);

    if (this->ThreadHandle == nullptr)
    {
        OsAPI::CloseOsHandle(this->TimerHandle);
        this->TimerHandle = nullptr;

        return false;
    }

    return true;
}


//---------------------------------
// Signals the watchdog thread to stop and closes OS timer and thread handles
void Watchdog::Stop()
{
    if (this->ThreadHandle == nullptr)
    {
        return;
    }

    __atomic_store_n(&this->Running, 0, __ATOMIC_RELEASE);

    OsAPI::JoinAndCloseThread(this->ThreadHandle);
    OsAPI::CloseOsHandle(this->TimerHandle);

    this->ThreadHandle = nullptr;
    this->TimerHandle  = nullptr;
}

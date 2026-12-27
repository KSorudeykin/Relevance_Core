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
// Architectural Layer: High-Resolution Watchdog & RDTSC Calibration Interface
// Purpose: Declares the per-NUMA-node timer watchdog responsible for waking sleeping tasks, flagging expired quanta, and calibrating TSC ticks.

#ifndef WATCHDOG_WIN64_HPP
#define WATCHDOG_WIN64_HPP

#include "TaskAndWorker.hpp"

// High-resolution per-node timer watchdog waking sleepers and flagging expired quanta
class Watchdog
{
private:
    SchedulerEngine*  OwnerEngine;    // Back-pointer to the SchedulerEngine owning this worker
    WorkerControl*    Workers;        // Per-worker control blocks on this NUMA node
    uint32_t          WorkerCount;    // Number of pinned OS worker threads active on this NUMA node
    volatile uint32_t QuantumUs;      // Active preemption time-slice threshold in microseconds
    uint32_t          PollIntervalUs; // High-resolution watchdog timer wake interval in microseconds
    volatile uint32_t Running;        // Atomic flag keeping the watchdog loop active until node stop
    uint64_t          TscTicksPerUs;  // Calibrated hardware RDTSC ticks per microsecond
    OsAPI::OsHandle   ThreadHandle;   // OS thread handle or pthread_t identifier for join on shutdown
    OsAPI::OsHandle   TimerHandle;    // Native kernel waitable timer or timerfd handle

    static uint32_t ThreadEntryProc(void* Parameter);

    void CalibrateTscFrequency();

    void RunLoop();

public:
    static uint64_t ReadHardwareTsc();

    bool Start(SchedulerEngine* Engine, WorkerControl* WorkerArray, uint32_t Count, uint32_t InitialQuantumUs, uint32_t PollUs);

    void Stop();

    void SetQuantumUs(uint32_t NewQuantumUs);

    uint64_t NowUs() const;

    uint64_t CyclesToNanoseconds(uint64_t Cycles) const;
};

#endif

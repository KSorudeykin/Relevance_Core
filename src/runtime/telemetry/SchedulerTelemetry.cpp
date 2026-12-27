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
// Architectural Layer: Worker Telemetry Query & Cycle-to-Nanosecond Converter
// Purpose: Aggregates per-worker switch counts, preempts, and calibrated RDTSC nanosecond latencies.

#include "SchedulerEngine.hpp"

//---------------------------------
// Returns active OS worker thread count on this NUMA node
uint32_t SchedulerEngine::GetWorkerCount() const
{
    return this->WorkerCount;
}


//---------------------------------
// Returns this engine's assigned NUMA node identifier
uint8_t SchedulerEngine::GetNodeId() const
{
    return this->NodeId;
}


//---------------------------------
// Returns monotonic quantum counter for a given worker index on this node
uint64_t SchedulerEngine::GetWorkerQuantumId(uint32_t WorkerIdx) const
{
    if (WorkerIdx >= this->WorkerCount)
    {
        return 0;
    }

    return __atomic_load_n(&this->Workers[WorkerIdx].QuantumId, __ATOMIC_ACQUIRE);
}


//---------------------------------
// Returns total cooperative safepoint preemptions recorded on this worker
uint64_t SchedulerEngine::GetWorkerCooperativePreempts(uint32_t WorkerIdx) const
{
    if (WorkerIdx >= this->WorkerCount)
    {
        return 0;
    }

    return __atomic_load_n(&this->Workers[WorkerIdx].Telemetry.CooperativePreemptCount, __ATOMIC_RELAXED);
}


//---------------------------------
// Returns total safepoints deferred due to PreemptDisabled or exception unwinding
uint64_t SchedulerEngine::GetWorkerDeferredPreempts(uint32_t WorkerIdx) const
{
    if (WorkerIdx >= this->WorkerCount)
    {
        return 0;
    }

    return __atomic_load_n(&this->Workers[WorkerIdx].Telemetry.DeferredPreemptCount, __ATOMIC_RELAXED);
}


//---------------------------------
// Converts a worker's recorded RDTSC switch and steal cycle samples into nanoseconds
void SchedulerEngine::GetWorkerNanosecondMetrics
(
    uint32_t WorkerIdx,       // Zero-based worker thread index on this NUMA node
    uint64_t* OutAvgSwitchNs, // Output average context-switch latency in nanoseconds
    uint64_t* OutMinSwitchNs, // Output minimum context-switch latency in nanoseconds
    uint64_t* OutMaxSwitchNs, // Output maximum context-switch latency in nanoseconds
    uint64_t* OutAvgStealNs   // Output average work-stealing latency in nanoseconds
) const
{
    if (WorkerIdx >= this->WorkerCount)
    {
        return;
    }

    const WorkerTelemetry& Stats = this->Workers[WorkerIdx].Telemetry; // Unit test pass/fail counter state

    if (OutAvgSwitchNs != nullptr)
    {
        uint64_t AvgCycles = (Stats.SwitchCount > 0) ? (Stats.TotalSwitchCycles / Stats.SwitchCount)
                                                     : 0; // Mean RDTSC cycles per context switch on this worker

        *OutAvgSwitchNs = this->TimerWatchdog.CyclesToNanoseconds(AvgCycles); // Mean context-switch latency in nanoseconds
    }

    if (OutMinSwitchNs != nullptr)
    {
        uint64_t MinCycles =
            (Stats.SwitchCount > 0) ? Stats.MinSwitchCycles : 0; // Minimum observed RDTSC cycles per context switch (0 if none)

        *OutMinSwitchNs = this->TimerWatchdog.CyclesToNanoseconds(MinCycles); // Minimum context-switch latency in nanoseconds
    }

    if (OutMaxSwitchNs != nullptr)
    {
        *OutMaxSwitchNs = this->TimerWatchdog.CyclesToNanoseconds(Stats.MaxSwitchCycles); // Maximum context-switch latency in nanoseconds
    }

    if (OutAvgStealNs != nullptr)
    {
        uint64_t AvgStealCycles = (Stats.StealCount > 0) ? (Stats.TotalStealCycles / Stats.StealCount)
                                                         : 0; // Mean RDTSC cycles per successful work-steal on this worker

        *OutAvgStealNs = this->TimerWatchdog.CyclesToNanoseconds(AvgStealCycles); // Mean work-stealing latency in nanoseconds
    }
}

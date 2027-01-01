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
// Architectural Layer: Zero-CRT Line-Buffered Console & RDTSC Telemetry Formatter
// Purpose: Buffers each line into a single atomic WriteStdOut syscall so multi-thread/multi-process logs never interleave.

#ifndef CONSOLE_LOGGER_HPP
#define CONSOLE_LOGGER_HPP

#include "NumaCluster.hpp"

// Freestanding line-buffered console formatter writing atomic lines and RDTSC telemetry to stdout
class ConsoleLogger
{
private:
    char     LineBuffer[512]; // Per-logger line buffer flushed in one atomic WriteStdOut call at newline
    uint32_t LineCursor;      // Current write offset inside LineBuffer

    //---------------------------------
    // Flushes buffered bytes in LineBuffer to stdout in a single OS write syscall
    void FlushLine()
    {
        if (this->LineCursor > 0U)
        {
            OsAPI::WriteStdOut(this->LineBuffer, this->LineCursor);
            this->LineCursor = 0U;
        }
    }

public:
    //---------------------------------
    // Initializes line buffer cursor prior to console output
    void Initialize()
    {
        this->LineCursor = 0U;
    }

    //---------------------------------
    // Appends text to LineBuffer and flushes atomically whenever '\n' is written
    void WriteText(const char* Text)
    {
        if (Text == nullptr)
        {
            return;
        }

        for (uint32_t i = 0; Text[i] != '\0'; i++) // Character scan index inside Text
        {
            if (this->LineCursor + 1U >= sizeof(this->LineBuffer))
            {
                this->FlushLine();
            }

            char Ch = Text[i]; // Current character appended to LineBuffer

            this->LineBuffer[this->LineCursor++] = Ch;

            if (Ch == '\n')
            {
                this->FlushLine();
            }
        }
    }

    //---------------------------------
    // Formats an unsigned 64-bit integer in decimal and appends it to LineBuffer
    void WriteUInt64(uint64_t Value)
    {
        char     Buffer[24]; // Stack buffer holding formatted decimal digits for WriteUInt64
        uint32_t Index = 0;  // Zero-based loop iteration index

        if (Value == 0)
        {
            Buffer[Index++] = '0';
        }
        else
        {
            char     Temp[24];      // Temporary reverse-order digit buffer during base-10 conversion
            uint32_t TempCount = 0; // Number of decimal digits written into Temp[]

            while (Value > 0)
            {
                Temp[TempCount++]  = static_cast<char>('0' + (Value % 10ULL));
                Value             /= 10ULL;
            }

            while (TempCount > 0)
            {
                Buffer[Index++] = Temp[--TempCount];
            }
        }

        Buffer[Index] = '\0';
        this->WriteText(Buffer);
    }

    //---------------------------------
    // Prints per-node, per-worker switch counts, preempts, and calibrated RDTSC nanosecond metrics
    void WriteClusterTelemetry(NumaCluster* Cluster)
    {
        if (Cluster == nullptr)
        {
            return;
        }

        this->WriteText("\r\n[Hardware RDTSC & Cooperative Safepoint Preemption Telemetry]\r\n");

        uint32_t ActiveNodes = Cluster->GetActiveNodeCount(); // Number of active populated NUMA nodes in the cluster

        for (uint32_t NodeIdx = 0; NodeIdx < ActiveNodes; NodeIdx++) // Zero-based NUMA node index iterated during telemetry printout
        {
            SchedulerEngine* NodeEngine = Cluster->GetNodeEngine(NodeIdx); // SchedulerEngine instance managing target NUMA node

            if (NodeEngine != nullptr)
            {
                for (uint32_t WIdx = 0; WIdx < NodeEngine->GetWorkerCount();
                     WIdx++) // Zero-based worker thread index iterated on NodeEngine
                {
                    uint64_t AvgSwitchNs = 0; // Calibrated average context-switch latency in nanoseconds
                    uint64_t MinSwitchNs = 0; // Calibrated minimum context-switch latency in nanoseconds
                    uint64_t MaxSwitchNs = 0; // Calibrated maximum context-switch latency in nanoseconds
                    uint64_t AvgStealNs  = 0; // Calibrated average work-stealing latency in nanoseconds

                    NodeEngine->GetWorkerNanosecondMetrics(WIdx, &AvgSwitchNs, &MinSwitchNs, &MaxSwitchNs, &AvgStealNs);

                    this->WriteText("  Node ");
                    this->WriteUInt64(NodeIdx);
                    this->WriteText(" | Worker ");
                    this->WriteUInt64(WIdx);
                    this->WriteText(" -> Switches: ");
                    this->WriteUInt64(NodeEngine->GetWorkerQuantumId(WIdx));
                    this->WriteText(" | Safepoint Preempts: ");
                    this->WriteUInt64(NodeEngine->GetWorkerCooperativePreempts(WIdx));
                    this->WriteText(" (Deferred: ");
                    this->WriteUInt64(NodeEngine->GetWorkerDeferredPreempts(WIdx));
                    this->WriteText(") | Switch (Min/Avg/Max ns): ");
                    this->WriteUInt64(MinSwitchNs);
                    this->WriteText("/");
                    this->WriteUInt64(AvgSwitchNs);
                    this->WriteText("/");
                    this->WriteUInt64(MaxSwitchNs);
                    this->WriteText(" | Steal (ns): ");
                    this->WriteUInt64(AvgStealNs);
                    this->WriteText("\r\n");
                }
            }
        }
    }
};

#endif

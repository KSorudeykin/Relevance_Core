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
// Architectural Layer: Benchmark Producer, Supervisor, Multiplexer, & Exception Tasks
// Purpose: Implements the core worker task routines used across Phase 1 and Phase 2 stress benchmarks.

#include "ChannelBenchmark.hpp"

//---------------------------------
// Producer task routine sending MessageCount packets into DataChannel
void DataProducerRoutine(void* Argument)
{
    DataProducerPayload* Payload = static_cast<DataProducerPayload*>(Argument); // Typed benchmark worker configuration payload pointer

    if (Payload == nullptr || Payload->DataChan == nullptr)
    {
        return;
    }

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    for (uint64_t Seq = 1; Seq <= Payload->MessageCount; Seq++) // Observed slot sequence counter
    {
        DataPacket Packet = {Payload->ProducerId, Seq}; // Network or channel data packet

        Payload->DataChan->Send(Packet);

        if (Payload->SleepInterval > 0 && (Seq % Payload->SleepInterval) == 0 && Worker != nullptr && Worker->OwnerEngine != nullptr)
        {
            Worker->OwnerEngine->TaskSleepUs(500);
        }
    }
}


//---------------------------------
// Supervisor routine injecting urgent heartbeats and shutdown commands on ControlChannel
void ControlSupervisorRoutine(void* Argument)
{
    ControlSupervisorPayload* Payload =
        static_cast<ControlSupervisorPayload*>(Argument); // Typed benchmark worker configuration payload pointer

    if (Payload == nullptr || Payload->ControlChan == nullptr)
    {
        return;
    }

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    for (uint32_t Beat = 1; Beat <= Payload->HeartbeatCount; Beat++) // Heartbeat sequence index (1..HeartbeatCount) sent by supervisor
    {
        if (Worker != nullptr && Worker->OwnerEngine != nullptr)
        {
            Worker->OwnerEngine->TaskSleepUs(1000);
        }

        ControlCommand Heartbeat = {100, Beat}; // Control heartbeat message (opcode 100) injected into ControlChannel

        Payload->ControlChan->Send(Heartbeat);
    }

    while (true)
    {
        uint32_t FinishedProducers = 0; // Count of DataChannel producer tasks observed in Finished state

        for (uint32_t Index = 0; Index < Payload->ProducerCount; Index++) // Zero-based loop iteration index
        {
            if (__atomic_load_n(&Payload->ProducerTasks[Index].State, __ATOMIC_ACQUIRE) == TaskState::Finished)
            {
                FinishedProducers++;
            }
        }

        if (FinishedProducers == Payload->ProducerCount)
        {
            break;
        }

        if (Worker != nullptr && Worker->OwnerEngine != nullptr)
        {
            Worker->OwnerEngine->TaskSleepUs(200);
        }
    }

    for (uint32_t Index = 0; Index < Payload->MultiplexerCount; Index++) // Zero-based loop iteration index
    {
        ControlCommand StopCmd = {999, Index}; // Shutdown command (opcode 999) broadcast to each multiplexer consumer

        Payload->ControlChan->Send(StopCmd);
    }
}


//---------------------------------
// Multiplexer task routine using ChannelSelect::WaitAny on ControlChannel + DataChannel
void MultiplexerConsumerRoutine(void* Argument)
{
    MultiplexerPayload* Payload = static_cast<MultiplexerPayload*>(Argument); // Typed benchmark worker configuration payload pointer

    if (Payload == nullptr || Payload->ControlChan == nullptr || Payload->DataChan == nullptr)
    {
        return;
    }

    IChannelSelectable* WatchedChannels[2] = {Payload->ControlChan,
                                              Payload->DataChan}; // Array of selectable channel pointers passed to WaitAny

    uint64_t LocalControlCount = 0;     // Per-consumer counter of received control-plane commands
    uint64_t LocalDataCount    = 0;     // Per-consumer counter of received data-plane packets
    uint64_t LocalDataSum      = 0;     // Per-consumer running sum of received packet sequence numbers
    bool     ShutdownReceived  = false; // True once this consumer receives shutdown opcode 999

    while (!ShutdownReceived)
    {
        int32_t ReadyChannel =
            ChannelSelect::WaitAny(WatchedChannels, 2); // 0-based index of the ready channel returned by ChannelSelect::WaitAny

        if (ReadyChannel == 0)
        {
            ControlCommand Cmd = {}; // Dequeued control-plane command inspected for shutdown opcode 999

            while (Payload->ControlChan->TryReceive(&Cmd))
            {
                LocalControlCount++;

                if (Cmd.CommandCode == 999)
                {
                    ShutdownReceived = true;
                    break;
                }
            }
        }

        else if (ReadyChannel == 1)
        {
            DataPacket Packet = {}; // Network or channel data packet

            while (Payload->DataChan->TryReceive(&Packet))
            {
                LocalDataCount++;
                LocalDataSum += Packet.SequenceValue;
            }
        }
        else
        {
            break;
        }
    }

    DataPacket ResidualPacket = {}; // Buffered data packet drained after shutdown command

    while (Payload->DataChan->TryReceive(&ResidualPacket))
    {
        LocalDataCount++;
        LocalDataSum += ResidualPacket.SequenceValue;
    }

    if (Payload->StatsMutex != nullptr)
    {
        Payload->StatsMutex->Lock();
        *Payload->TotalControlCommands += LocalControlCount;
        *Payload->TotalDataMessages    += LocalDataCount;
        *Payload->TotalDataSum         += LocalDataSum;
        Payload->StatsMutex->Unlock();
    }
}

//---------------------------------
// Throws custom exception, sleeps mid-catch across cores, and rethrows cleanly
void ExceptionMigrationRoutine(void* Argument)
{
    ExceptionTestPayload* Payload = static_cast<ExceptionTestPayload*>(Argument); // Typed benchmark worker configuration payload pointer

    if (Payload == nullptr)
    {
        return;
    }

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    try
    {
        try
        {
            throw TaskDomainException{777, Payload->TaskId};
        }
        catch (const TaskDomainException& CaughtErr)
        {
            if (Worker != nullptr && Worker->OwnerEngine != nullptr)
            {
                Worker->OwnerEngine->TaskSleepUs(1500);
            }

            if (CaughtErr.ErrorCode == 777 && CaughtErr.OriginTaskId == Payload->TaskId)
            {
                throw;
            }
        }
    }
    catch (const TaskDomainException& RethrownErr)
    {
        if (RethrownErr.ErrorCode == 777 && RethrownErr.OriginTaskId == Payload->TaskId && Payload->VerifiedCounter != nullptr)
        {
            __atomic_add_fetch(Payload->VerifiedCounter, 1, __ATOMIC_RELAXED);
        }
    }
}

//---------------------------------
// Tight loop using zero-overhead inline SchedulerEngine::Safepoint() (CET-safe, no SuspendThread)
__attribute__((no_instrument_function)) void UninstrumentedTightLoopRoutine(void* Argument)
{
    TightLoopPayload* Payload = static_cast<TightLoopPayload*>(Argument); // Typed benchmark worker configuration payload pointer

    if (Payload == nullptr)
    {
        return;
    }

    volatile uint64_t Accumulator = 0; // Loop accumulator preventing dead-code elimination

    for (uint64_t Step = 0; Step < Payload->SpinIterations; Step++) // Current simulation or iteration step index
    {
        Accumulator = Accumulator + 1ULL;

        if ((Step & 1023ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }

    (void)Accumulator;

    if (Payload->CompletedCounter != nullptr)
    {
        __atomic_add_fetch(Payload->CompletedCounter, 1, __ATOMIC_RELAXED);
    }
}

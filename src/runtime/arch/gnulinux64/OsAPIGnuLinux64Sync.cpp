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
// Architectural Layer: GNU/Linux x86_64 SYS_futex & timerfd Backend
// Purpose: Implements private futex worker parking, CLOCK_MONOTONIC timestamps, and timerfd_create high-resolution watchdog timers.

#ifdef __linux__

#include "OsAPI.hpp"

#include <linux/futex.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

namespace OsAPI
{
//---------------------------------
// 4. Sub-Microsecond Worker Parking (SYS_futex)
void FutexWait32(volatile uint32_t* Address, uint32_t ExpectedValue, uint32_t TimeoutMs)
{
    if (Address == nullptr)
    {
        return;
    }

    if (TimeoutMs == InfiniteTimeoutMs)
    {
        syscall(SYS_futex, const_cast<uint32_t*>(Address), FUTEX_WAIT_PRIVATE, ExpectedValue, nullptr, nullptr, 0);

        return;
    }

    struct timespec Timeout = {}; // POSIX timespec relative timeout for SYS_futex

    Timeout.tv_sec  = static_cast<time_t>(TimeoutMs / 1000U);
    Timeout.tv_nsec = static_cast<long>((TimeoutMs % 1000U) * 1000000UL);

    syscall(SYS_futex, const_cast<uint32_t*>(Address), FUTEX_WAIT_PRIVATE, ExpectedValue, &Timeout, nullptr, 0);
}

//---------------------------------
// Wakes a single OS worker thread parked on FutexWait32 in sub-microsecond time
void FutexWakeOne32(volatile uint32_t* Address)
{
    if (Address != nullptr)
    {
        syscall(SYS_futex, const_cast<uint32_t*>(Address), FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0);
    }
}

//---------------------------------
// Wakes all OS worker threads parked on FutexWait32 during cluster shutdown
void FutexWakeAll32(volatile uint32_t* Address)
{
    if (Address != nullptr)
    {
        syscall(SYS_futex, const_cast<uint32_t*>(Address), FUTEX_WAKE_PRIVATE, 0x7FFFFFFF, nullptr, nullptr, 0);
    }
}

//---------------------------------
// 5. Monotonic Clock & High-Resolution Watchdog Timer (timerfd)
uint64_t GetMonotonicMicroseconds()
{
    struct timespec Ts = {}; // POSIX timespec sampled from CLOCK_MONOTONIC

    clock_gettime(CLOCK_MONOTONIC, &Ts);

    return (static_cast<uint64_t>(Ts.tv_sec) * 1000000ULL) + (static_cast<uint64_t>(Ts.tv_nsec) / 1000ULL);
}

//---------------------------------
// Creates a high-resolution kernel waitable timer or timerfd for the node watchdog
OsHandle CreateHighResTimer()
{
    int Fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC); // POSIX file or socket descriptor

    if (Fd < 0)
    {
        return nullptr;
    }

    return reinterpret_cast<OsHandle>(static_cast<intptr_t>(Fd + 1));
}

//---------------------------------
// Arms and waits on the high-resolution watchdog timer for IntervalUs microseconds
bool WaitHighResTimer(OsHandle TimerHandle, uint32_t IntervalUs)
{
    if (TimerHandle == nullptr)
    {
        return false;
    }

    int Fd = static_cast<int>(reinterpret_cast<intptr_t>(TimerHandle)) - 1; // POSIX file descriptor

    struct itimerspec Spec = {}; // POSIX itimerspec interval structure passed to timerfd_settime

    Spec.it_value.tv_sec  = static_cast<time_t>(IntervalUs / 1000000U);
    Spec.it_value.tv_nsec = static_cast<long>((IntervalUs % 1000000U) * 1000UL);

    if (timerfd_settime(Fd, 0, &Spec, nullptr) != 0)
    {
        return false;
    }

    uint64_t Expirations = 0;                                           // 64-bit expiration counter read from Linux timerfd
    ssize_t  ReadBytes   = read(Fd, &Expirations, sizeof(Expirations)); // Byte size of Read buffer or structure

    return (ReadBytes == sizeof(Expirations));
}

//---------------------------------
// Closes an OS handle or file descriptor safely
void CloseOsHandle(OsHandle Handle)
{
    if (Handle != nullptr)
    {
        int Fd = static_cast<int>(reinterpret_cast<intptr_t>(Handle)) - 1; // POSIX file descriptor

        close(Fd);
    }
}
} // namespace OsAPI

#endif

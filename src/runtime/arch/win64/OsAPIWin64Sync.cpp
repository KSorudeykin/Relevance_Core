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
// Architectural Layer: Windows x64 Sub-Microsecond Futex & High-Resolution Timer Backend
// Purpose: Implements WaitOnAddress/WakeByAddress worker parking, QPC monotonic clocks, and CreateWaitableTimerExW watchdog timers.

#ifdef _WIN32

#include "OsAPI.hpp"
#include "Win32ABI.hpp"

namespace
{
int64_t g_CachedQpcFreq = 0; // Cached QueryPerformanceFrequency ticks-per-second value for monotonic time
}


namespace OsAPI
{
//---------------------------------
// 4. Sub-Microsecond Worker Parking (WaitOnAddress / WakeByAddress)
void FutexWait32(volatile uint32_t* Address, uint32_t ExpectedValue, uint32_t TimeoutMs)
{
    if (Address != nullptr)
    {
        uint32_t CompareVal = ExpectedValue; // Mutable copy of ExpectedValue passed to WaitOnAddress

        Win32Abi::WaitOnAddress(Address, &CompareVal, sizeof(uint32_t), TimeoutMs);
    }
}

//---------------------------------
// Wakes a single OS worker thread parked on FutexWait32 in sub-microsecond time
void FutexWakeOne32(volatile uint32_t* Address)
{
    if (Address != nullptr)
    {
        Win32Abi::WakeByAddressSingle(const_cast<uint32_t*>(Address));
    }
}

//---------------------------------
// Wakes all OS worker threads parked on FutexWait32 during cluster shutdown
void FutexWakeAll32(volatile uint32_t* Address)
{
    if (Address != nullptr)
    {
        Win32Abi::WakeByAddressAll(const_cast<uint32_t*>(Address));
    }
}

//---------------------------------
// 5. Monotonic Clock & High-Resolution Watchdog Timer
uint64_t GetMonotonicMicroseconds()
{
    int64_t Freq = __atomic_load_n(&g_CachedQpcFreq, __ATOMIC_ACQUIRE); // QueryPerformanceFrequency ticks-per-second calibration value

    if (Freq == 0)
    {
        Win32Abi::QueryPerformanceFrequency(&Freq);

        if (Freq > 0)
        {
            __atomic_store_n(&g_CachedQpcFreq, Freq, __ATOMIC_RELEASE);
        }
        else
        {
            return 0ULL;
        }
    }

    int64_t Counter = 0; // High-resolution QPC tick count sampled via QueryPerformanceCounter

    Win32Abi::QueryPerformanceCounter(&Counter);

    uint64_t Seconds   = static_cast<uint64_t>(Counter / Freq); // Whole elapsed seconds computed from QPC ticks
    uint64_t Remainder = static_cast<uint64_t>(Counter % Freq); // Sub-second QPC remainder ticks converted to microseconds

    return (Seconds * 1000000ULL) + ((Remainder * 1000000ULL) / static_cast<uint64_t>(Freq));
}

//---------------------------------
// Creates a high-resolution kernel waitable timer or timerfd for the node watchdog
OsHandle CreateHighResTimer()
{
    return Win32Abi::CreateWaitableTimerExW(
        nullptr, nullptr, Win32Abi::CreateWaitableTimerManualReset | Win32Abi::CreateWaitableTimerHighResolution, Win32Abi::TimerAllAccess);
}

//---------------------------------
// Arms and waits on the high-resolution watchdog timer for IntervalUs microseconds
bool WaitHighResTimer(OsHandle TimerHandle, uint32_t IntervalUs)
{
    if (TimerHandle == nullptr)
    {
        return false;
    }

    int64_t DueTime100Ns = -(static_cast<int64_t>(IntervalUs) * 10LL); // Relative waitable timer due time in 100-nanosecond intervals

    if (Win32Abi::SetWaitableTimer(TimerHandle, &DueTime100Ns, 0, nullptr, nullptr, 0) == 0)
    {
        return false;
    }

    return (Win32Abi::WaitForSingleObject(TimerHandle, Win32Abi::InfiniteTimeout) == Win32Abi::WaitObject0);
}

//---------------------------------
// Closes an OS handle or file descriptor safely
void CloseOsHandle(OsHandle Handle)
{
    if (Handle != nullptr)
    {
        Win32Abi::CloseHandle(Handle);
    }
}
} // namespace OsAPI

#endif

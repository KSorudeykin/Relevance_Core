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
// Architectural Layer: Itanium C++ ABI Exception State Manager
// Purpose: Saves and restores thread-local __cxa_get_globals() exception stacks across user-space context switches so C++ try/throw/catch blocks survive cross-core work-stealing.

#ifndef EXCEPTION_ABI_HPP
#define EXCEPTION_ABI_HPP

#include <stdint.h>

//---------------------------------
// Itanium C++ ABI thread-local exception state shared by GCC on Windows and GNU/Linux
namespace ExceptionAbi
{
// Itanium C++ ABI per-thread caught/uncaught exception tracking state
struct CxaExceptionGlobals
{
    void*    CaughtExceptions;   // Head pointer to per-thread Itanium C++ ABI caught exception stack
    uint32_t UncaughtExceptions; // Count of active uncaught exceptions currently unwinding on this thread
};

extern "C" CxaExceptionGlobals* __cxa_get_globals() noexcept;

//---------------------------------
// Forces GCC to re-read current OS thread TLS after cross-core work-stealing
inline CxaExceptionGlobals* GetThreadGlobalsNoCache() noexcept
{
    CxaExceptionGlobals* GlobalsPtr = __cxa_get_globals(); // Thread-local Itanium C++ ABI __cxa_get_globals() pointer

    __asm__ __volatile__("" : "+r"(GlobalsPtr) : : "memory");

    return GlobalsPtr;
}

//---------------------------------
// Saves outgoing task exception stack and installs incoming task exception stack
inline void SwapTaskExceptionState(CxaExceptionGlobals* OutgoingState, const CxaExceptionGlobals* IncomingState) noexcept
{
    CxaExceptionGlobals* ThreadTls = GetThreadGlobalsNoCache(); // Current OS worker thread CxaExceptionGlobals pointer

    if (ThreadTls == nullptr)
    {
        return;
    }

    if (OutgoingState != nullptr)
    {
        *OutgoingState = *ThreadTls; // Outgoing task Itanium C++ ABI exception state snapshot
    }

    if (IncomingState != nullptr)
    {
        *ThreadTls = *IncomingState; // Current OS worker thread CxaExceptionGlobals pointer
    }
    else
    {
        ThreadTls->CaughtExceptions   = nullptr;
        ThreadTls->UncaughtExceptions = 0;
    }
}

//---------------------------------
// Returns true if the current thread is actively unwinding stack frames (do not preempt)
inline bool IsCurrentlyUnwinding() noexcept
{
    CxaExceptionGlobals* ThreadTls = GetThreadGlobalsNoCache(); // Current OS worker thread CxaExceptionGlobals pointer

    if (ThreadTls == nullptr)
    {
        return false;
    }

    return (ThreadTls->UncaughtExceptions != 0);
}
} // namespace ExceptionAbi

#endif

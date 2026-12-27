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
// Architectural Layer: Freestanding Zero-CRT Runtime & Libsupc++ Support Stubs
// Purpose: Supplies standalone memset, memcpy, string helpers, and atomic spinlock pthread_mutex_* replacements required under -nostdlib.

#include "Win32ABI.hpp"

extern "C"
{
    //---------------------------------
    // Zero-CRT memory block fill (asm barrier prevents GCC -O2 self-recursive memset loop)
    void* memset(void* Dest, int Value, size_t Count)
    {
        uint8_t* Ptr = static_cast<uint8_t*>(Dest); // Virtual memory pointer returned by OS page or heap allocator

        uint8_t Byte = static_cast<uint8_t>(Value); // Fill byte value cast to uint8_t for freestanding memset

        for (size_t Index = 0; Index < Count; Index++) // Zero-based loop iteration index
        {
            Ptr[Index] = Byte;

            __asm__ __volatile__("" ::: "memory");
        }

        return Dest;
    }

    //---------------------------------
    // Zero-CRT memory block copy (asm barrier prevents GCC -O2 self-recursive memcpy loop)
    void* memcpy(void* Dest, const void* Src, size_t Count)
    {
        uint8_t*       DstPtr = static_cast<uint8_t*>(Dest);      // Destination byte pointer for freestanding memcpy
        const uint8_t* SrcPtr = static_cast<const uint8_t*>(Src); // Source byte pointer for freestanding memcpy

        for (size_t Index = 0; Index < Count; Index++) // Zero-based loop iteration index
        {
            DstPtr[Index] = SrcPtr[Index];

            __asm__ __volatile__("" ::: "memory");
        }

        return Dest;
    }

    //---------------------------------
    // Zero-CRT memory comparison helper required by libsupc++
    int memcmp(const void* Left, const void* Right, size_t Count)
    {
        const uint8_t* LeftPtr  = static_cast<const uint8_t*>(Left);  // Left byte pointer for freestanding memcmp
        const uint8_t* RightPtr = static_cast<const uint8_t*>(Right); // Right byte pointer for freestanding memcmp

        for (size_t Index = 0; Index < Count; Index++) // Zero-based loop iteration index
        {
            if (LeftPtr[Index] != RightPtr[Index])
            {
                return static_cast<int>(LeftPtr[Index]) - static_cast<int>(RightPtr[Index]);
            }
        }

        return 0;
    }

    //---------------------------------
    // Zero-CRT string length helper for std::type_info comparison
    size_t strlen(const char* Str)
    {
        size_t Len = 0; // Character count accumulated until null terminator

        while (Str[Len] != '\0')
        {
            Len++;
        }

        return Len;
    }

    //---------------------------------
    // Zero-CRT string comparison helper for std::type_info::operator==
    int strcmp(const char* Left, const char* Right)
    {
        while (*Left != '\0' && (*Left == *Right))
        {
            Left++;
            Right++;
        }

        return static_cast<int>(static_cast<uint8_t>(*Left)) - static_cast<int>(static_cast<uint8_t>(*Right));
    }

    //---------------------------------
    // Zero-CRT bounded string comparison helper for libsupc++ demangler
    int strncmp(const char* Left, const char* Right, size_t MaxCount)
    {
        for (size_t Index = 0; Index < MaxCount; Index++) // Zero-based loop iteration index
        {
            if (Left[Index] != Right[Index] || Left[Index] == '\0')
            {
                return static_cast<int>(static_cast<uint8_t>(Left[Index])) - static_cast<int>(static_cast<uint8_t>(Right[Index]));
            }
        }

        return 0;
    }

    //---------------------------------
    // Zero-CRT character search helper for libsupc++
    const char* strchr(const char* Str, int Character)
    {
        char Target = static_cast<char>(Character); // Target character cast to char for freestanding strchr

        while (*Str != '\0')
        {
            if (*Str == Target)
            {
                return Str;
            }

            Str++;
        }

        return (Target == '\0') ? Str : nullptr;
    }

    //---------------------------------
    // Zero-CRT unsigned long parser for libsupc++ emergency pool sizing
    unsigned long strtoul(const char* Str, char** EndPtr, int Base)
    {
        (void)Base;

        unsigned long Result = 0; // Computed operation result value

        while (*Str >= '0' && *Str <= '9')
        {
            Result = (Result * 10UL) + static_cast<unsigned long>(*Str - '0');
            Str++;
        }

        if (EndPtr != nullptr)
        {
            *EndPtr = const_cast<char*>(Str); // Output pointer receiving first unparsed character in strtoul
        }

        return Result;
    }

    //---------------------------------
    // Zero-CRT environment lookup stub returning nullptr (uses default emergency pool)
    char* getenv(const char* Name)
    {
        (void)Name;

        return nullptr;
    }

    //---------------------------------
    // Zero-CRT atexit registration stub (process cleanup handled via ExitProcess)
    int atexit(void (*Func)(void))
    {
        (void)Func;

        return 0;
    }

    //---------------------------------
    // Minimal sprintf stub suppressing verbose demangler linkage
    int sprintf(char* Buffer, const char* Format, ...)
    {
        (void)Format;
        Buffer[0] = '\0';

        return 0;
    }

    //---------------------------------
    // Zero-CRT atomic spinlock replacements for WinLibs pthread_mutex_* in libsupc++
    int pthread_mutex_init(void* Mutex, const void* Attr)
    {
        (void)Attr;

        if (Mutex != nullptr)
        {
            *static_cast<volatile uint32_t*>(Mutex) = 0;
        }

        return 0;
    }

    //---------------------------------
    // Executes pthread_mutex_destroy routine
    int pthread_mutex_destroy(void* Mutex)
    {
        (void)Mutex;

        return 0;
    }

    //---------------------------------
    // Executes pthread_mutex_lock routine
    int pthread_mutex_lock(void* Mutex)
    {
        if (Mutex != nullptr)
        {
            volatile uint32_t* LockWord =
                static_cast<volatile uint32_t*>(Mutex); // Volatile 32-bit spinlock word used by freestanding pthread_mutex

            while (__atomic_load_n(LockWord, __ATOMIC_RELAXED) != 0 || __atomic_test_and_set(LockWord, __ATOMIC_ACQUIRE))
            {
                __asm__ __volatile__("pause" ::: "memory");
            }
        }

        return 0;
    }

    //---------------------------------
    // Executes pthread_mutex_unlock routine
    int pthread_mutex_unlock(void* Mutex)
    {
        if (Mutex != nullptr)
        {
            __atomic_clear(static_cast<volatile uint32_t*>(Mutex), __ATOMIC_RELEASE);
        }

        return 0;
    }

    //---------------------------------
    // Zero-CRT abort handler terminating immediately via Win32 ExitProcess
    [[noreturn]] void abort()
    {
        Win32Abi::ExitProcess(0xDEAD);

        __builtin_unreachable();
    }
}


//---------------------------------
// Replaces verbose std::terminate handler to avoid stdio/iob dependencies
namespace __gnu_cxx
{
//---------------------------------
// Executes __verbose_terminate_handler routine
void __verbose_terminate_handler()
{
    Win32Abi::ExitProcess(0xDEAD);
}
} // namespace __gnu_cxx

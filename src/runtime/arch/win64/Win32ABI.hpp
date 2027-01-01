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
// Architectural Layer: Windows x64 Direct Kernel/NTDLL/Synchronization IAT Bindings
// Purpose: Declares __declspec(dllimport) prototypes for kernel32, ntdll, and synchronization DLLs.

#ifndef WIN32_ABI_HPP
#define WIN32_ABI_HPP

#include "Win32Types.hpp"

namespace Win32Abi
{
extern "C"
{
    __declspec(dllimport) Handle __stdcall GetCurrentProcess(void);
    __declspec(dllimport) Handle __stdcall GetCurrentThread(void);
    __declspec(dllimport) void* __stdcall  VirtualAlloc(void* Address, size_t Size, uint32_t AllocationType, uint32_t Protect);
    __declspec(dllimport) void* __stdcall

    VirtualAllocExNuma(Handle Process, void* Address, size_t Size, uint32_t AllocationType, uint32_t Protect, uint32_t PreferredNode);

    __declspec(dllimport) int32_t __stdcall  VirtualProtect(void* Address, size_t Size, uint32_t NewProtect, uint32_t* OldProtect);
    __declspec(dllimport) int32_t __stdcall  VirtualFree(void* Address, size_t Size, uint32_t FreeType);
    __declspec(dllimport) uint32_t __stdcall TlsAlloc(void);
    __declspec(dllimport) int32_t __stdcall  TlsSetValue(uint32_t TlsIndex, void* TlsValue);
    __declspec(dllimport) int32_t __stdcall  QueryPerformanceCounter(int64_t* PerformanceCount);
    __declspec(dllimport) int32_t __stdcall  QueryPerformanceFrequency(int64_t* Frequency);
    __declspec(dllimport) Handle __stdcall

    CreateWaitableTimerExW(void* Attributes, const uint16_t* Name, uint32_t Flags, uint32_t DesiredAccess);

    __declspec(dllimport) int32_t __stdcall SetWaitableTimer
    (
        Handle Timer,            // Native Win32 waitable timer handle
        const int64_t* DueTime,  // Relative or absolute due time in 100-ns intervals
        int32_t Period,          // Periodic timer interval in milliseconds (0 = one-shot)
        void* CompletionRoutine, // Optional APC completion callback (nullptr)
        void* ArgToCompletion,   // Optional APC callback context argument (nullptr)
        int32_t Resume           // Non-zero to wake system from suspended power state
    );

        __declspec(dllimport) uint32_t __stdcall WaitForSingleObject(Handle Object, uint32_t Milliseconds);
    __declspec(dllimport)                        Handle __stdcall CreateThread
    (
        void* ThreadAttributes,     // Optional security descriptor pointer (nullptr)
        size_t StackSize,           // Initial commit size of thread stack in bytes (0 = default)
        ThreadStartFn StartAddress, // Thread entry point routine pointer
        void* Parameter,            // Opaque user context pointer passed to StartAddress
        uint32_t CreationFlags,     // Thread creation flags bitmask (0 = run immediately)
        uint32_t* ThreadId          // Output variable receiving numeric Win32 thread ID
    );

        __declspec(dllimport) int32_t __stdcall SetThreadPriority(Handle Thread, int32_t Priority);
    __declspec(dllimport) int32_t __stdcall

    SetThreadGroupAffinity(Handle Thread, const GroupAffinity* NewAffinity, GroupAffinity* PreviousAffinity);

    __declspec(dllimport) int32_t __stdcall GetNumaHighestNodeNumber(uint32_t* HighestNodeNumber);
    __declspec(dllimport) int32_t __stdcall GetNumaNodeProcessorMaskEx(uint16_t Node, GroupAffinity* ProcessorMask);
    __declspec(dllimport) int32_t __stdcall CloseHandle(Handle Object);
    __declspec(dllimport) void __stdcall    Sleep(uint32_t Milliseconds);
    __declspec(dllimport) int32_t __stdcall SwitchToThread(void);
    __declspec(dllimport) int32_t __stdcall

    WaitOnAddress(volatile void* Address, void* CompareAddress, size_t AddressSize, uint32_t dwMilliseconds);

    __declspec(dllimport) void __stdcall   WakeByAddressSingle(void* Address);
    __declspec(dllimport) void __stdcall   WakeByAddressAll(void* Address);
    __declspec(dllimport) void* __stdcall  AddVectoredExceptionHandler(uint32_t First, VectoredExceptionHandlerFn Handler);
    __declspec(dllimport) Handle __stdcall GetStdHandle(uint32_t StdHandle);
    __declspec(dllimport) int32_t __stdcall CreateDirectoryW(const uint16_t* PathName, void* SecurityAttributes);
    __declspec(dllimport)                  Handle __stdcall CreateFileW
    (
        const uint16_t* FileName,     // UTF-16LE file path passed to CreateFileW
        uint32_t DesiredAccess,       // Desired access bitmask (GenericWrite)
        uint32_t ShareMode,           // File sharing mode bitmask (0 = exclusive)
        void* SecurityAttributes,     // Optional SECURITY_ATTRIBUTES pointer (nullptr)
        uint32_t CreationDisposition, // File creation action (CreateAlways)
        uint32_t FlagsAndAttributes,  // File attributes (FileAttributeNormal)
        Handle TemplateFile           // Optional template file handle (nullptr)
    );
    __declspec(dllimport) int32_t __stdcall WriteFile
    (
        Handle File,            // Target file or stdout console handle
        const void* Buffer,     // Pointer to source byte buffer to write
        uint32_t NumberOfBytes, // Number of bytes to write from Buffer
        uint32_t* BytesWritten, // Output variable receiving actual bytes written
        void* Overlapped        // Optional OVERLAPPED structure pointer (nullptr)
    );
    __declspec(dllimport) uint16_t* __stdcall GetCommandLineW(void);
    __declspec(dllimport) uint32_t __stdcall      GetModuleFileNameW(Handle Module, uint16_t* Filename, uint32_t Size);
    __declspec(dllimport)                         int32_t __stdcall CreateProcessW
    (
        const uint16_t* AppName,     // Application executable path string
        uint16_t* CmdLine,           // Mutable UTF-16LE child process command line
        void* ProcAttr,              // Optional process security attributes pointer
        void* ThreadAttr,            // Optional primary thread security attributes pointer
        int32_t InheritHandles,      // Non-zero to inherit parent standard handles
        uint32_t CreationFlags,      // Win32 process creation flags bitmask
        void* Env,                   // Optional environment block pointer
        const uint16_t* CurrentDir,  // Optional working directory path pointer
        StartupInfoW* StartupInfo,   // Win32 STARTUPINFOW configuration structure
        ProcessInformation* ProcInfo // Win32 PROCESS_INFORMATION output handles and IDs
    );

        __declspec(dllimport) Handle __stdcall CreateJobObjectW(void* JobAttributes, const uint16_t* Name);
    __declspec(dllimport) int32_t __stdcall    SetInformationJobObject(Handle Job, uint32_t InfoClass, void* Info, uint32_t InfoLen);
    __declspec(dllimport) int32_t __stdcall    AssignProcessToJobObject(Handle Job, Handle Process);
    __declspec(dllimport) Handle __stdcall

    CreateFileMappingW(Handle File, void* Attr, uint32_t Protect, uint32_t MaxHigh, uint32_t MaxLow, const uint16_t* Name);

    __declspec(dllimport) void* __stdcall

    MapViewOfFile(Handle Mapping, uint32_t DesiredAccess, uint32_t OffsetHigh, uint32_t OffsetLow, size_t BytesToMap);

    __declspec(dllimport) int32_t __stdcall UnmapViewOfFile(const void* BaseAddress);
    __declspec(dllimport) int32_t __stdcall GetExitCodeProcess(Handle Process, uint32_t* ExitCode);
    __declspec(dllimport) void __stdcall    ExitProcess(uint32_t ExitCode);
    __declspec(dllimport) int32_t __stdcall NtTerminateProcess(Handle ProcessHandle, uint32_t ExitStatus);

    void switch_context(void* FromContext, void* ToContext);
}
} // namespace Win32Abi

#endif

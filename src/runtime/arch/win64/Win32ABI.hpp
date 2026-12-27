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
// Purpose: Declares raw Win32 structures and __declspec(dllimport) prototypes without pulling in <windows.h> or CRT headers.

#ifndef WIN32_ABI_HPP
#define WIN32_ABI_HPP

#include <stdint.h>

//---------------------------------
// Win32 kernel constants, NUMA/Processor-Group structures, VEH, IPC, & DLL imports
namespace Win32Abi
{
constexpr uint32_t MemCommit                         = 0x00001000;  // Win32 MEM_COMMIT (0x1000) virtual memory allocation flag
constexpr uint32_t MemReserve                        = 0x00002000;  // Win32 MEM_RESERVE (0x2000) virtual memory reservation flag
constexpr uint32_t MemRelease                        = 0x00008000;  // Win32 MEM_RELEASE (0x8000) virtual memory release flag
constexpr uint32_t MemLargePages                     = 0x20000000;  // Win32 MEM_LARGE_PAGES (0x20000000) 2 MB huge page flag
constexpr uint32_t PageNoAccess                      = 0x01;        // Win32 PAGE_NOACCESS (0x01) MMU protection constant
constexpr uint32_t PageReadWrite                     = 0x04;        // Win32 PAGE_READWRITE (0x04) MMU protection constant
constexpr uint32_t PageGuard                         = 0x100;       // Win32 PAGE_GUARD (0x100) one-shot guard tripwire constant
constexpr uint32_t CreateWaitableTimerManualReset    = 0x00000001;  // CREATE_WAITABLE_TIMER_MANUAL_RESET flag (0x01)
constexpr uint32_t CreateWaitableTimerHighResolution = 0x00000002;  // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION flag (0x02)
constexpr uint32_t TimerAllAccess                    = 0x001F0003;  // TIMER_ALL_ACCESS security access mask (0x001F0003)
constexpr uint32_t InfiniteTimeout                   = 0xFFFFFFFF;  // Win32 INFINITE wait timeout sentinel (0xFFFFFFFF)
constexpr int32_t  ThreadPriorityHighest             = 2;           // THREAD_PRIORITY_HIGHEST (2) priority constant for watchdog thread
constexpr uint32_t StdOutputHandle   = static_cast<uint32_t>(-11);  // Win32 STD_OUTPUT_HANDLE (-11) standard output device selector
constexpr uint32_t MaxPriorities     = 16;                          // Maximum scheduling priority levels (16) mirroring OsAPI
constexpr uint32_t MaxWorkersPerNode = 64;                          // Maximum worker threads per NUMA node (64) mirroring OsAPI
constexpr uint32_t MaxNumaNodes      = 64;                          // Maximum physical NUMA nodes (64) mirroring OsAPI
constexpr uint32_t ExceptionGuardPageViolation       = 0x80000001U; // STATUS_GUARD_PAGE_VIOLATION (0x80000001) SEH exception code
constexpr uint32_t ExceptionStackOverflow            = 0xC00000FDU; // STATUS_STACK_OVERFLOW (0xC00000FD) SEH exception code
constexpr int32_t  ExceptionContinueSearch           = 0;           // EXCEPTION_CONTINUE_SEARCH (0) VEH return value
constexpr uint32_t JobObjectExtendedLimitInformation = 9;           // JobObjectExtendedLimitInformation class ID (9)
constexpr uint32_t JobObjectLimitKillOnJobClose      = 0x00002000;  // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE flag (0x2000)
constexpr uint32_t FileMapAllAccess                  = 0x000F001F;  // FILE_MAP_ALL_ACCESS section mapping permission mask (0x000F001F)
constexpr uint32_t WaitObject0                       = 0x00000000;  // WAIT_OBJECT_0 (0) return status indicating signaled handle
constexpr uint32_t WaitTimeout                       = 0x00000102;  // WAIT_TIMEOUT (0x102) return status indicating elapsed timeout

typedef void* Handle;
typedef uint32_t(__stdcall* ThreadStartFn)(void*);

//---------------------------------
// Returns Win32 INVALID_HANDLE_VALUE (-1) as a typed handle
inline Handle InvalidHandleValue()
{
    return reinterpret_cast<Handle>(static_cast<uintptr_t>(-1));
}

// Win32 processor group number and 64-bit logical core affinity bitmask
struct GroupAffinity
{
    uint64_t Mask;        // 64-bit logical processor affinity mask within processor Group
    uint16_t Group;       // 16-bit Windows processor group index
    uint16_t Reserved[3]; // Reserved 6-byte alignment padding matching Win32 GROUP_AFFINITY
};

// Win32 hardware/software exception record passed to Vectored Exception Handlers
struct ExceptionRecord
{
    uint32_t         ExceptionCode;            // NTSTATUS / Win32 exception code (e.g. STATUS_GUARD_PAGE_VIOLATION)
    uint32_t         ExceptionFlags;           // Exception flags (e.g. EXCEPTION_NONCONTINUABLE)
    ExceptionRecord* NextRecord;               // Pointer to chained EXCEPTION_RECORD for nested exceptions
    void*            ExceptionAddress;         // Instruction pointer address where the hardware exception occurred
    uint32_t         NumberParameters;         // Number of valid entries in ExceptionInformation
    uint64_t         ExceptionInformation[15]; // Exception parameters (access type and faulting virtual address)
};

// Win32 exception record and CPU context pointer pair passed to VEH handlers
struct ExceptionPointers
{
    ExceptionRecord* Record;        // Pointer to Win32 EXCEPTION_RECORD structure
    void*            ContextRecord; // Pointer to architecture-specific CONTEXT register frame
};

// Win32 process creation window and standard handle configuration structure
struct StartupInfoW
{
    uint32_t  cb;              // Size in bytes of StartupInfoW structure (104 on x64)
    uint16_t* lpReserved;      // Reserved pointer (must be nullptr)
    uint16_t* lpDesktop;       // Optional desktop/window station name pointer
    uint16_t* lpTitle;         // Optional console window title string pointer
    uint32_t  dwX;             // Initial window X pixel offset
    uint32_t  dwY;             // Initial window Y pixel offset
    uint32_t  dwXSize;         // Initial window width in pixels
    uint32_t  dwYSize;         // Initial window height in pixels
    uint32_t  dwXCountChars;   // Initial console screen buffer width in character columns
    uint32_t  dwYCountChars;   // Initial console screen buffer height in character rows
    uint32_t  dwFillAttribute; // Initial console text and background color attributes
    uint32_t  dwFlags;         // Bitmask specifying which StartupInfoW fields are active
    uint16_t  wShowWindow;     // Window show state passed to ShowWindow
    uint16_t  cbReserved2;     // Reserved byte count for C runtime file descriptor inheritance
    uint8_t*  lpReserved2;     // Reserved buffer pointer for C runtime inheritance
    Handle    hStdInput;       // Standard input handle inherited by child process
    Handle    hStdOutput;      // Standard output handle inherited by child process
    Handle    hStdError;       // Standard error handle inherited by child process
};

// Win32 newly created process/thread handles and numeric identifiers
struct ProcessInformation
{
    Handle   hProcess;    // Handle to newly spawned child process
    Handle   hThread;     // Handle to primary thread of newly spawned child process
    uint32_t dwProcessId; // Numeric OS process identifier (PID) of child process
    uint32_t dwThreadId;  // Numeric OS thread identifier (TID) of child primary thread
};

typedef int32_t(__stdcall* VectoredExceptionHandlerFn)(ExceptionPointers*);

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
    __declspec(dllimport)                  int32_t __stdcall WriteFile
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

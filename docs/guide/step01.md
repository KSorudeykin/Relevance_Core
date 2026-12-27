# Step 01: Zero-CRT Boot & Console Output

## How Zero-CRT Startup Works
In a normal C++ program, the C runtime library (CRT) sets up memory allocators, initializes global variables, and calls `int main()`. Because this framework compiles with `-nostdlib` to eliminate runtime overhead, **there is no C runtime**:

1. **You own the entry point:** Windows calls `mainCRTStartup()` directly when the process starts.
2. **You initialize C++ globals manually:** Calling `extern "C" void __main()` runs GCC's global C++ constructor table so static objects initialize properly.
3. **You print directly via Win32:** Since `<iostream>` and `<cstdio>` do not exist here, `ConsoleLogger` wraps `GetStdHandle` and `WriteFile` to write directly to the Windows console.
4. **You exit explicitly:** Because there is no CRT wrapper waiting to catch a `return` statement, returning from `mainCRTStartup()` will crash. Always finish with `OsAPI::TerminateProcessImmediate(0)`.

## Schematic
```mermaid
flowchart LR
    A[Windows Kernel] --> B["mainCRTStartup()"]
    B --> C["__main() (C++ globals)"]
    C --> D["ConsoleLogger::WriteText()"]
    D --> E["OsAPI::TerminateProcessImmediate(0)"]
```

## Code (`step01.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

extern "C" void __stdcall mainCRTStartup()
{
    // 1. Run global C++ constructors (required under -nostdlib).
    __main();

    // 2. Initialize the zero-CRT console logger and print a message.
    ConsoleLogger Logger;
    Logger.Initialize();
    Logger.WriteText("Step 01 OK: Zero-CRT booted!\r\n");

    // 3. Terminate the process cleanly via Win32 ExitProcess.
    OsAPI::TerminateProcessImmediate(0);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step01.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step01.exe; .\step01.exe
```

## Expected Output
```text
Step 01 OK: Zero-CRT booted!
```

Next: **[Step 02: Booting `NumaCluster` & Running Your First Task](step02.md)**

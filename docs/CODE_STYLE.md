# Kirill Sorudeykin's C++20 Code Style Guide

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

* **Style Specification Version:** `2.1.0`
* **Effective Date:** December 2026

This document defines the unified formatting, naming, spacing, and documentation rules enforced across all C++20 translation units (`src/`, `examples/`, `tests/`, and `docs/guide/`).

---

## 1. File Structure & Modularity

* **Architectural Header Block:** Every source and header file begins with a two-line **Architectural Layer & Purpose** banner separated by a 33-dash rule (`//---------------------------------`):
  ```cpp
  //---------------------------------
  // Architectural Layer: <Subsystem / Layer>
  // Purpose: <Single-sentence summary of module responsibility>
  ```
* **Include Guards:** Use uppercase `SNAKE_CASE_HPP` / `SNAKE_CASE_INL` macro guards (`#ifndef TASK_CHANNEL_HPP` / `#define TASK_CHANNEL_HPP`) instead of `#pragma once`.
* **File Granularity:** Keep translation units focused and single-responsibility (**80–250 lines**). Split larger modules into cohesive `.hpp` + `.inl` or multi-file `.cpp` units.
* **Automated Formatting:** Format all C++ files via `scripts/win64/format_all_code.ps1` (Windows) or `scripts/gnulinux64/format_all_code.sh` (GNU/Linux), which apply `.clang-format` and the spacing rules below.

---

## 2. Naming & Types

| Construct | Convention | Examples |
| :--- | :--- | :--- |
| **Classes, Structs, Enums, Unions, Typedefs** | `PascalCase` | `NumaCluster`, `TaskContext`, `PageProtect`, `ThreadEntryFn` |
| **Functions & Methods** | `PascalCase` | `SubmitTaskToNode()`, `PollPreemption()`, `AllocateFluidArena()` |
| **Local Variables, Parameters & Member Fields** | `PascalCase` | `Worker`, `CurrentTask`, `ActiveNodeCount`, `PreemptRequested` |
| **Compile-Time Constants** | `kPascalCase` or `PascalCase` | `kMaxClusterRanks`, `kGlobalNx`, `kGuardPageBytes`, `MaxPriorities` |
| **File-Scope (`namespace {}`) Globals** | `g_PascalCase` | `g_Cluster`, `g_Arena`, `g_NorthVelChan`, `g_GlobalWorkerTlsSlot` |
| **Thread-Local (`thread_local`) Variables** | `t_PascalCase` | `t_LinuxWorkerControl` |
| **Short Math / Loop Coordinates** | Lowercase `i`, `j`, `g`, `w`, `u`, `v`, `c`, `x`, `y`, `n` | Allowed strictly inside numerical/stencil loops |

* **Explicit Fixed-Width Types:** Prefer fixed-width integer types (`uint8_t`, `uint16_t`, `uint32_t`, `uint64_t`, `int32_t`, `int64_t`, `size_t`, `uintptr_t`) over `int`, `long`, or `unsigned`.
* **Pointer & Reference Placement:** Attach `*` and `&` to the type (`WorkerControl* Worker`, `const TileTopology& Tile`).
* **Explicit Member Qualification (`this->`):** Inside class and struct methods, always qualify member fields and member calls with `this->` (`this->WorkerCount`, `this->DrainInbox()`).

---

## 3. Braces, Parentheses & Vertical Spacing

* **4-Space Indentation & 140-Column Limit:** Use 4 spaces per level (never hard tabs) and wrap lines at 140 columns.
* **Mandatory Allman Braces & Wrapped Function Parentheses:** Place opening `{` and closing `}` on dedicated lines for all scopes, including every single-statement `if`, `else`, `for`, and `while` body. When a function's parameters wrap across multiple lines, place `(` and `)` on dedicated lines aligned with `{` and `}`, indenting each parameter by 4 spaces:
  ```cpp
  int ComputeSum
  (
      int FirstValue,
      int SecondValue
  )
  {
      if (FirstValue == 0)
      {
          return SecondValue;
      }

      return FirstValue + SecondValue;
  }
  ```
* **Two Empty Lines Between Functions:** Separate every function definition from the preceding function's closing `}` by **2 empty lines**.
* **One Empty Line Around Variable Definitions & Semantic Groups:** Separate variable definitions (arrays, structs, objects, scalars—with or without initialization) from surrounding executable statements and block operations by **1 empty line**. Group consecutive declarations of the same semantic role together, and separate semantically distinct variable groups with **1 empty line**:
  ```cpp
  uint32_t c   = CellIdx(i, j); // Flattened 2D grid cell offset

  double   dpx = (g_P[CellIdx(i + 1, j)] - g_P[CellIdx(i - 1, j)]) * (0.5 * kInvDx); // Pressure gradient along X
  double   dpy = (g_P[CellIdx(i, j + 1)] - g_P[CellIdx(i, j - 1)]) * (0.5 * kInvDx); // Pressure gradient along Y

  g_U[c] -= kDt * dpx;
  g_V[c] -= kDt * dpy;
  ```
* **One Empty Line Around Block Operations & Before `return`:** Place **1 empty line** before and after block operations (`if`, `else if`, `else`, `while`, `for`, `switch`, `do`, `try`, `catch`) and **1 empty line** before `return` whenever preceded by executable code (anything other than `{` or a `case:` label). Never insert blank lines inside open parentheses `(...)`.
* **One Empty Line Between Distinct Call Groups:** Keep consecutive calls belonging to the same subsystem/object grouped together, and separate consecutive calls of different kinds/subsystems with **1 empty line**:
  ```cpp
  Win32Abi::NtTerminateProcess(Win32Abi::GetCurrentProcess(), ExitCode);
  Win32Abi::ExitProcess(ExitCode);

  __builtin_unreachable();
  ```
* **Vertical Alignment:** Vertically align consecutive declarations, assignments, and trailing `//` comments within each contiguous group.

---

## 4. Comments & Documentation

* **Functions (`//---------------------------------` + Summary):** Place a 33-dash divider (`//---------------------------------`) followed immediately on the next line by a concise single-line `//` description of the function's concrete behavior, side effects, or invariants.
* **Composite Types (`struct`, `class`, `enum`, `union`):** Place a single-line `//` description directly above the type declaration **without** the 33-dash divider, and place a meaningful same-line trailing `//` comment on every field, variant, and enumerator:
  ```cpp
  // Execution lifecycle states for user-space scheduled tasks
  enum class TaskState : uint8_t
  {
      Ready     = 0, // Queued and eligible to be selected by a worker
      Running   = 1, // Actively executing or runnable on a worker queue
      Blocked   = 2, // Parked on a channel, mutex, or sleep list
      Finished  = 3, // Completed execution and safe to destroy
      Finishing = 4  // Transitioning off-CPU during final yield
  };
  ```
* **Variables (Same-Line Semantic Trailing Comments):** Every variable definition at any scope (file-scope, namespace-scope, member field, local, `for`-loop) must end with a same-line trailing `//` comment explaining its **specific semantic role, units, or invariant**—never restating its identifier name. *(For `#define` macro variables, place the `//` comment on the line immediately above so trailing `\` line continuations remain intact.)*

---

## 5. Revision History

| Version | Date | Summary |
| :--- | :--- | :--- |
| **`1.0.0`** | December 2026 | Initial C++20 specification covering Allman braces, 4-space indentation, `PascalCase` + `this->`, aligned declarations, fixed-width types, and file headers. |
| **`1.5.0`** | December 2026 | Standardized 33-dash function banners, dashless composite type headers, component comments, and specific semantic trailing comments on all variables. |
| **`2.0.0`** | December 2026 | Consolidated specification; added 2-empty-line function separation, 1-empty-line separation around semantic variable groups, block operations, and distinct call groups, plus Allman parentheses for wrapped function signatures. |
| **`2.1.0`** | December 2026 | Mandated Allman braces on all nested control blocks and 1 empty line before `return` when preceded by executable statements. |

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

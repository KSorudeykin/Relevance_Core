# Setting Up VSCodium for Relevance_Core

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue)](../LICENSE)

This guide explains what **VSCodium** is and how to configure it to develop, format, lint, build, and debug the **Zero-CRT NUMA Cooperative-Preemptive User-Space Scheduler** (`Relevance_Core`) on **Windows x64** and **GNU/Linux x86_64**.

---

## 1. What Is VSCodium?

**VSCodium** is a free, open-source, telemetry-free binary distribution of Microsoft's Visual Studio Code editor (`vscode` repository).

* **Zero Telemetry & Pure MIT Build:** Microsoft's official VS Code binaries inject proprietary branding, crash-reporting endpoints, and closed-source marketplace restrictions on top of the open-source MIT codebase. VSCodium compiles the exact same upstream source code with all telemetry and tracking disabled.
* **Open VSX Registry:** Because VSCodium cannot legally connect to Microsoft's proprietary Visual Studio Marketplace, it uses the open-source **Open VSX Registry** (`open-vsx.org`) for extensions.
* **100% Workspace Compatibility:** VSCodium reads the exact same `.vscode/settings.json`, `.vscode/tasks.json`, `.vscode/launch.json`, `.clang-format`, `.clang-tidy`, and `.clangd` files already checked into this repository.

---

## 2. Installing VSCodium

### Windows x64 (`winget`)
Open PowerShell and run:
```powershell
winget install -e --id VSCodium.VSCodium
```

### GNU/Linux x86_64 (Debian / Ubuntu)
Run the following commands in a terminal:
```bash
wget -qO - https://gitlab.com \
    | gpg --dearmor \
    | sudo dd of=/usr/share/keyrings/vscodium-archive-keyring.gpg

echo -e 'Types: deb\nURIs: https://vscodium.com: vscodium\nComponents: main\nArchitectures: amd64 arm64\nSigned-By: /usr/share/keyrings/vscodium-archive-keyring.gpg' \
    | sudo tee /etc/apt/sources.list.d/vscodium.sources

sudo apt-get update && sudo apt-get install -y codium
```

---

## 3. Installing Required Extensions (Open VSX)

This repository uses **`clangd`** (rather than Microsoft's proprietary C/C++ extension, which is licensed exclusively for official VS Code builds) together with **Native Debug** for GDB debugging.

Install both extensions directly from the terminal using the `codium` CLI:

```bash
codium --install-extension llvm-vs-code-extensions.vscode-clangd
codium --install-extension webfreak.debug
```

| Extension ID | Purpose in `Relevance_Core` |
| :--- | :--- |
| **`llvm-vs-code-extensions.vscode-clangd`** | C++20 IntelliSense, cross-reference navigation, `.clang-tidy` diagnostics, and `.clang-format` auto-formatting. |
| **`webfreak.debug`** | Provides the `"type": "gdb"` debugger backend used by `.vscode/launch.json` for stepping through `scheduler.exe` and x64 assembly. |

---

## 4. Opening & Trusting the Repository

1. Open the repository root folder in VSCodium:
   ```bash
   codium .
   ```
   *(Or open `Relevance_Core.code-workspace` via **File → Open Workspace from File...**.)*
2. **Trust the Workspace:** When VSCodium displays the Workspace Trust banner, click **Yes, I trust the authors** (or click **Restricted Mode** in the bottom-left status bar → **Trust**). Trusting the workspace allows `.vscode/settings.json` to configure your local MinGW-w64 `PATH` and `clangd` flags.
3. **Install `clangd` Server (if prompted):** If `clangd` is not already in your system `PATH`, VSCodium will prompt *"The 'clangd' language server was not found on your PATH. Would you like to download and install clangd?"* — click **Install**.

---

## 5. Generating `compile_commands.json`

`clangd` relies on `compile_commands.json` at the repository root to understand this project's `-nostdlib`, `-mcx16`, `-std=c++20`, and custom include paths (`src/runtime/arch/`, `core/`, `ipc/`, `sync/`, `telemetry/`).

* **Windows x64:** Run any build task (such as `.\scripts\win64\build.ps1 -Config debug`)—`build.ps1` automatically regenerates `compile_commands.json` on every invocation.
* **GNU/Linux x86_64:** `.clangd` in the repository root supplies the fallback include flags automatically, or you can generate a compilation database with `bear -- bash ./scripts/gnulinux64/build.sh debug`.
* After generating `compile_commands.json`, press `Ctrl+Shift+P` and run **`clangd: Restart language server`**.

---

## 6. Using Built-In Tasks, Formatting & GDB Debugging

Once configured, all project workflows work directly inside VSCodium:

* **Auto-Formatting (`CODE_STYLE.md` v2.1.0):** Saving any `.cpp`, `.hpp`, or `.inl` file (`Ctrl+S`) automatically applies `.clang-format` (Allman braces, 4-space indentation, left-attached pointers, aligned declarations). To apply the full spacing and comment-alignment pass across every file in the repo, run the **`Format All Code (clang-format)`** task (`Ctrl+Shift+P` → **Tasks: Run Task**).
* **Building & Running Verification Suites:** Press `Ctrl+Shift+B` to run the default build (**Build Scheduler: Debug**), or press `Ctrl+Shift+P` → **Tasks: Run Test Task** to run **`Run Tests: Unit`**, **`Run Benchmark: Release`**, or **`Verify All (32 Targets)`**.
* **GDB Debugging:** Press `F5` (or open the **Run and Debug** sidebar `Ctrl+Shift+D`) and select **`Debug Scheduler (GDB)`**, **`Release (GDB)`**, or **`Release Pure Safepoint (GDB)`** to set breakpoints across C++ tasks and `switch_win64.S` / `switch_gnulinux64.S`.

---

## License

Copyright © 2026 **Kirill Sorudeykin**.  
Licensed under the [Apache License, Version 2.0](../LICENSE).

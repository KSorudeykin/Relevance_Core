# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

$ErrorActionPreference = "Stop"

. (Join-Path $PSScriptRoot "format_spacing_rules.ps1")

$utf8NoBom       = New-Object System.Text.UTF8Encoding($false)
$repoRoot        = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$clangFormatPath = $null
$cmd             = Get-Command clang-format -ErrorAction SilentlyContinue

if ($null -ne $cmd) {
    $clangFormatPath = $cmd.Source
}
else {
    $candidates = @(
        "C:\Users\KS\AppData\Local\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin\clang-format.exe",
        "C:\Program Files\LLVM\bin\clang-format.exe",
        "C:\Program Files (x86)\LLVM\bin\clang-format.exe"
    )
    $vscodeExt = Get-ChildItem -Path "$env:USERPROFILE\.vscode\extensions" -Filter "llvm-vs-code-extensions.vscode-clangd-*" -ErrorAction SilentlyContinue |
                 Sort-Object Name -Descending | Select-Object -First 1
    if ($null -ne $vscodeExt) {
        $foundInExt = Get-ChildItem -Path $vscodeExt.FullName -Recurse -Filter "clang-format.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($null -ne $foundInExt) { $candidates = @($foundInExt.FullName) + $candidates }
    }
    foreach ($c in $candidates) {
        if (Test-Path $c) { $clangFormatPath = $c; break }
    }
}

if ($null -eq $clangFormatPath) {
    throw "clang-format.exe was not found."
}

function Invoke-ClangFormatPreservingAllman([string]$TargetFile, [string]$ClangExe) {
    $rawPre   = $utf8NoBom.GetString([System.IO.File]::ReadAllBytes($TargetFile))
    $eolPre   = if ($rawPre.Contains("`r`n")) { "`r`n" } else { "`n" }
    $preLines = $rawPre -split "\r?\n"
    $stashed  = @{}
    $cleanPre = New-Object System.Collections.Generic.List[string]
    $blkId    = 0

    for ($i = 0; $i -lt $preLines.Length; $i++) {
        if ($preLines[$i].Trim() -eq "(" -and $cleanPre.Count -gt 0 -and $cleanPre[$cleanPre.Count - 1].Trim() -notmatch '^(if|for|while|switch|catch)\b') {
            $blockLines = New-Object System.Collections.Generic.List[string]
            $blockLines.Add($preLines[$i])
            $j = $i + 1
            while ($j -lt $preLines.Length -and $preLines[$j].Trim() -notmatch '^\)') {
                $blockLines.Add($preLines[$j])
                $j++
            }
            if ($j -lt $preLines.Length) {
                $blockLines.Add($preLines[$j])
                $token           = "__ALLMAN_PARAM_BLOCK_${blkId}__"
                $stashed[$token] = $blockLines.ToArray()
                $blkId++
                $cleanPre.Add("// $token")
                $i = $j
                continue
            }
        }
        $cleanPre.Add($preLines[$i])
    }

    [System.IO.File]::WriteAllText($TargetFile, ($cleanPre -join $eolPre), $utf8NoBom)
    & $ClangExe -i --style=file $TargetFile

    if ($stashed.Count -gt 0) {
        $rawPost   = $utf8NoBom.GetString([System.IO.File]::ReadAllBytes($TargetFile))
        $eolPost   = if ($rawPost.Contains("`r`n")) { "`r`n" } else { "`n" }
        $postLines = $rawPost -split "\r?\n"
        $restored  = New-Object System.Collections.Generic.List[string]
        foreach ($pl in $postLines) {
            if ($pl -match '^(.*?)//\s*(__ALLMAN_PARAM_BLOCK_\d+__)\s*$' -and $stashed.ContainsKey($Matches[2])) {
                $prefix = $Matches[1].TrimEnd()
                if ($prefix -ne "") { $restored.Add($prefix) }
                foreach ($sl in $stashed[$Matches[2]]) { $restored.Add($sl) }
            }
            else {
                $restored.Add($pl)
            }
        }
        [System.IO.File]::WriteAllText($TargetFile, ($restored -join $eolPost), $utf8NoBom)
    }
}

$scanDirs = @(
    (Join-Path $repoRoot "src"),
    (Join-Path $repoRoot "examples"),
    (Join-Path $repoRoot "tests"),
    (Join-Path $repoRoot "docs\guide")
)

$allFiles = Get-ChildItem -Path $scanDirs -Recurse -Include "*.cpp", "*.hpp", "*.inl" | Sort-Object FullName

foreach ($file in $allFiles) {
    for ($pass = 0; $pass -lt 2; $pass++) {
        $raw     = $utf8NoBom.GetString([System.IO.File]::ReadAllBytes($file.FullName))
        $eol     = if ($raw.Contains("`r`n")) { "`r`n" } else { "`n" }
        $wrapped = Wrap-BracelessControlBlocks ($raw -split "\r?\n")
        [System.IO.File]::WriteAllText($file.FullName, ($wrapped -join $eol), $utf8NoBom)
    }

    Invoke-ClangFormatPreservingAllman $file.FullName $clangFormatPath
    Invoke-CodeSpacingRules $file.FullName
    Invoke-ClangFormatPreservingAllman $file.FullName $clangFormatPath
}

Write-Host "Formatted $($allFiles.Count) C++ files cleanly."
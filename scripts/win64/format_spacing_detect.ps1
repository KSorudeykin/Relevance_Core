# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

. (Join-Path $PSScriptRoot "format_block_wrappers.ps1")

$script:Keywords   = @("if","else","for","while","do","switch","case","default","return","break","continue","goto","try","catch","throw","typedef","using","namespace","class","struct","union","enum","template","public","private","protected","friend","static_assert","extern","delete","new","sizeof","alignof","__asm__","asm","co_await","co_return","co_yield")
$script:TypeTokens = @("void","bool","char","wchar_t","char8_t","char16_t","char32_t","short","int","long","float","double","signed","unsigned","uint8_t","uint16_t","uint32_t","uint64_t","int8_t","int16_t","int32_t","int64_t","size_t","ssize_t","uintptr_t","intptr_t","ptrdiff_t","off_t","pid_t","socklen_t","time_t","pthread_t","const","volatile","static","inline","constexpr","consteval","constinit","mutable","thread_local","virtual","explicit","register","auto","decltype","typename","struct","class","enum","union","__restrict__")
$script:FuncSigRx  = [regex]'^\s*(?:template\s*<[^>]+>\s*)?(?:inline\s+|static\s+|constexpr\s+|virtual\s+|\[\[noreturn\]\]\s+|__attribute__\s*\(\([^)]*\)\)\s*|extern\s+"C"\s+)*[A-Za-z_][A-Za-z0-9_:<>,\s\*&]+\s+([~A-Za-z_][A-Za-z0-9_:~]*)\s*(?:\(|$)'
$script:BlockOpRx  = [regex]'^(?:if|else\s+if|else|for|while|switch|do|try|catch)\b'
$script:Divider    = "//---------------------------------"

function Find-TopLevelEq([string]$Text) {
    $paren = 0
    for ($c = 0; $c -lt $Text.Length; $c++) {
        $ch = $Text[$c]
        if ($ch -eq '(' -or $ch -eq '[') { $paren++ }
        elseif (($ch -eq ')' -or $ch -eq ']') -and $paren -gt 0) { $paren-- }
        elseif ($ch -eq '=' -and $paren -eq 0) {
            $prev = if ($c -gt 0) { $Text[$c - 1] } else { ' ' }
            $next = if ($c + 1 -lt $Text.Length) { $Text[$c + 1] } else { ' ' }
            if ($prev -ne '=' -and $prev -ne '!' -and $prev -ne '<' -and $prev -ne '>' -and
                $prev -ne '+' -and $prev -ne '-' -and $prev -ne '*' -and $prev -ne '/' -and
                $prev -ne '|' -and $prev -ne '&' -and $prev -ne '^' -and $next -ne '=') {
                return $c
            }
        }
    }
    return -1
}

function Get-CallGroupKind([string]$CodeNoCmt) {
    if ($CodeNoCmt -eq "" -or (Find-TopLevelEq $CodeNoCmt) -ge 0) { return "" }
    if ($script:BlockOpRx.IsMatch($CodeNoCmt) -or $CodeNoCmt -match '^(return|delete|throw|co_return|co_yield|goto|break|continue|__asm__|asm)\b') { return "" }
    if ($CodeNoCmt -notmatch '^([A-Za-z_][A-Za-z0-9_:\.\->\[\]]*)\s*\(') { return "" }

    $callee = $Matches[1]
    if ($callee.StartsWith("__builtin_")) { return "builtin" }
    if ($callee -match '^([A-Za-z_][A-Za-z0-9_]*)::') { return "ns:$($Matches[1])" }
    if ($callee -match '^([A-Za-z_][A-Za-z0-9_]*)(?:\[[^\]]*\])?(?:\.|->)') { return "obj:$($Matches[1])" }
    return "fn:$callee"
}

function Test-BlockStartsFunction([string[]]$Lines, [int]$StartIdx) {
    for ($k = $StartIdx; $k -lt [Math]::Min($StartIdx + 8, $Lines.Length); $k++) {
        $t = $Lines[$k].Trim()
        if ($t -eq "" -or $t.StartsWith("//") -or $t.StartsWith("#") -or $t.StartsWith("template") -or $t.StartsWith("__attribute__") -or $t -eq 'extern "C"') {
            continue
        }
        if ($script:FuncSigRx.IsMatch($Lines[$k])) {
            for ($j = $k; $j -lt [Math]::Min($k + 16, $Lines.Length); $j++) {
                $sj = ($Lines[$j] -replace '//.*$', '').Trim()
                if ($sj.EndsWith("{")) { return $true }
                if ($sj.EndsWith(";")) { return $false }
            }
        }
        return $false
    }
    return $false
}

function Test-NeedsBlankBoundary([string]$TrimmedLine) {
    if ($TrimmedLine -eq "" -or $TrimmedLine -eq "{" -or $TrimmedLine -eq "}" -or $TrimmedLine -eq "};") { return $false }
    if ($TrimmedLine -eq "(" -or $TrimmedLine.StartsWith(")")) { return $false }
    if ($TrimmedLine.StartsWith("#") -or $TrimmedLine.EndsWith(":") -or $TrimmedLine -eq $script:Divider) { return $false }
    return $true
}

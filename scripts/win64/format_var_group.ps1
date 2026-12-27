# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

. (Join-Path $PSScriptRoot "format_func_spacing.ps1")

function Resolve-VarGroup([string]$Line) {
    $cmtIdx = $Line.IndexOf("//")
    $code   = if ($cmtIdx -ge 0) { $Line.Substring(0, $cmtIdx).Trim() } else { $Line.Trim() }
    if ($code -eq "" -or $code.StartsWith("#") -or $code.StartsWith("//")) { return "" }
    if ($code -match '^(?:if|else|for|while|switch|do|try|catch|return|delete|throw|co_return|co_yield|case|goto|typedef|using|friend|static_assert)\b') { return "" }

    $eqIdx = -1
    $depth = 0
    for ($c = 0; $c -lt $code.Length; $c++) {
        $ch = $code[$c]
        if ($ch -eq '(' -or $ch -eq '[') { $depth++ }
        elseif (($ch -eq ')' -or $ch -eq ']') -and $depth -gt 0) { $depth-- }
        elseif ($ch -eq '=' -and $depth -eq 0) {
            $prev = if ($c -gt 0) { $code[$c - 1] } else { ' ' }
            $next = if ($c + 1 -lt $code.Length) { $code[$c + 1] } else { ' ' }
            if ($prev -ne '=' -and $prev -ne '!' -and $prev -ne '<' -and $prev -ne '>' -and
                $prev -ne '+' -and $prev -ne '-' -and $prev -ne '*' -and $prev -ne '/' -and
                $prev -ne '|' -and $prev -ne '&' -and $prev -ne '^' -and $next -ne '=') {
                $eqIdx = $c
                break
            }
        }
    }

    if ($eqIdx -lt 0 -and $code -match '\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?(?:=\s*0\s*)?;') { return "" }
    if (-not $code.EndsWith(";") -and $eqIdx -lt 0) { return "" }

    $scanStr = if ($code.EndsWith(";")) { $code.Substring(0, $code.Length - 1) } else { $code }
    $lhs     = if ($eqIdx -ge 0) { $scanStr.Substring(0, $eqIdx).Trim() } else { $scanStr.Trim() }
    $rhs     = if ($eqIdx -ge 0) { $scanStr.Substring($eqIdx + 1).Trim() } else { "" }
    $lhsCln  = ($lhs -replace '\s*\{[^{}]*\}\s*$', '') -replace '(\s*\[[^\]]*\])+\s*$', ''

    $lastSep = -1
    for ($k = $lhsCln.Length - 1; $k -ge 0; $k--) {
        $ch = $lhsCln[$k]
        if ($ch -eq ' ' -or $ch -eq '*' -or $ch -eq '&' -or $ch -eq '>') {
            $lastSep = $k
            break
        }
    }
    if ($lastSep -lt 0 -or ($lastSep + 1) -ge $lhsCln.Length) { return "" }

    $tPart = $lhsCln.Substring(0, $lastSep + 1).Trim()
    $vName = $lhsCln.Substring($lastSep + 1).Trim()
    if ($vName -notmatch '^[A-Za-z_][A-Za-z0-9_]*$') { return "" }
    if ($tPart -match '(?:\.|->|\+\+|--|\+=|-=|\*=|/=|<<|>>)') { return "" }

    $normType = ($tPart -replace '\b(?:const|volatile|static|constexpr|inline|mutable|thread_local|__restrict__)\b', '' -replace '\s+', ' ').Trim()
    if ($normType -eq "") { return "" }

    # Multi-line variable definitions (e.g. multi-line stencil equations) stand as separate blocks
    if (-not $code.EndsWith(";")) {
        return "var:multiline:$vName"
    }

    if ($vName -ceq 'c' -or $vName -ceq 'fc' -or $vName -ceq 'cc' -or $rhs -match '^(?:CellIdx|MgIdx)\s*\(') {
        return "var:cell-offset"
    }
    if ($vName -match 'Nbr$') {
        return "var:neighbor-coord"
    }
    if ($vName -match '^rhs[A-Za-z0-9_]*$') {
        return "var:rhs"
    }

    if ($normType -in @("bool","char","short","int","long","float","double","uint8_t","uint16_t","uint32_t","uint64_t","int8_t","int16_t","int32_t","int64_t","size_t","ssize_t","uintptr_t","intptr_t","ptrdiff_t")) {
        return "var:primitive"
    }

    return "var:$normType"
}

function Remove-SameGroupBlankLines([System.Collections.Generic.List[string]]$Lines) {
    $deduped = New-Object System.Collections.Generic.List[string]
    for ($k = 0; $k -lt $Lines.Count; $k++) {
        if ($Lines[$k].Trim() -eq "" -and $deduped.Count -gt 0 -and ($k + 1) -lt $Lines.Count) {
            $prevDeclIdx = $deduped.Count - 1
            while ($prevDeclIdx -gt 0 -and (Resolve-VarGroup $deduped[$prevDeclIdx]) -eq "") {
                $t = ($deduped[$prevDeclIdx] -replace '//.*$', '').Trim()
                if ($t -eq "" -or $t -eq "{" -or $t -eq "}") { break }
                $prevDeclIdx--
            }
            $prevKind = Resolve-VarGroup $deduped[$prevDeclIdx]
            $nextKind = Resolve-VarGroup $Lines[$k + 1]
            if ($prevKind -ne "" -and -not $prevKind.StartsWith("var:multiline:") -and $prevKind -eq $nextKind) {
                continue
            }
        }
        $deduped.Add($Lines[$k])
    }
    return $deduped
}

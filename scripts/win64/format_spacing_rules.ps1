# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

. (Join-Path $PSScriptRoot "format_var_group.ps1")

function Invoke-CodeSpacingRules([string]$FilePath) {
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $raw       = $utf8NoBom.GetString([System.IO.File]::ReadAllBytes($FilePath))
    $eol       = if ($raw.Contains("`r`n")) { "`r`n" } else { "`n" }
    $passA     = Invoke-FunctionSpacingPass ($raw -split "\r?\n")

    $passB           = New-Object System.Collections.Generic.List[string]
    $inMacro         = $false
    $inBlkCmt        = $false
    $inMultiVar      = $false
    $pendingVarKind  = ""
    $openParenDepth  = 0
    $prevVarKind     = ""
    $prevWasBlockOp  = $false
    $prevCallKind    = ""
    $blockOpStack    = New-Object System.Collections.Generic.Stack[int]
    $typeBraceStack  = New-Object System.Collections.Generic.Stack[int]
    $braceDepth      = 0
    $pendingBlockOp  = $false
    $pendingTypeDecl = $false

    for ($i = 0; $i -lt $passA.Count; $i++) {
        $line = $passA[$i]; $trim = $line.Trim()
        if ($inBlkCmt) { $passB.Add($line); if ($trim -match '\*/') { $inBlkCmt = $false }; continue }
        if ($trim -match '^/\*' -and $trim -notmatch '\*/') { $inBlkCmt = $true; $passB.Add($line); continue }
        if ($inMacro) { $passB.Add($line); if (-not $line.TrimEnd().EndsWith("\")) { $inMacro = $false }; continue }
        if ($trim.StartsWith("#define") -and $line.TrimEnd().EndsWith("\")) { $inMacro = $true; $passB.Add($line); continue }

        $codeNoCmt = ($line -replace '//.*$', '').Trim()
        if ($codeNoCmt -match '^(?:template\s*<[^>]+>\s*)?(?:struct|class|union|enum)\b' -and -not $codeNoCmt.EndsWith(";")) {
            $pendingTypeDecl = $true
        }

        $insideTypeBody = ($typeBraceStack.Count -gt 0 -and $typeBraceStack.Peek() -eq $braceDepth)

        if ($openParenDepth -gt 0) {
            foreach ($ch in $codeNoCmt.ToCharArray()) {
                if ($ch -eq '(') { $openParenDepth++ }
                elseif ($ch -eq ')' -and $openParenDepth -gt 0) { $openParenDepth-- }
                elseif ($ch -eq '{') {
                    $braceDepth++
                    if ($pendingBlockOp) { $blockOpStack.Push($braceDepth); $pendingBlockOp = $false }
                    if ($pendingTypeDecl) { $typeBraceStack.Push($braceDepth); $pendingTypeDecl = $false }
                }
                elseif ($ch -eq '}') {
                    if ($blockOpStack.Count -gt 0 -and $blockOpStack.Peek() -eq $braceDepth) { [void]$blockOpStack.Pop() }
                    if ($typeBraceStack.Count -gt 0 -and $typeBraceStack.Peek() -eq $braceDepth) { [void]$typeBraceStack.Pop() }
                    if ($braceDepth -gt 0) { $braceDepth-- }
                }
            }
            $passB.Add($line)
            if ($openParenDepth -eq 0 -and $pendingBlockOp -and $codeNoCmt.EndsWith(";")) {
                $pendingBlockOp = $false
                $prevWasBlockOp = $true
            }
            continue
        }

        if ($inMultiVar) {
            $passB.Add($line)
            if ($codeNoCmt.EndsWith(";")) {
                $inMultiVar     = $false
                $prevVarKind    = $pendingVarKind
                $pendingVarKind = ""
            }
            continue
        }

        if ($insideTypeBody) {
            if ($trim -eq "") {
                $nextNonBlank = $i + 1
                while ($nextNonBlank -lt $passA.Count -and $passA[$nextNonBlank].Trim() -eq "") { $nextNonBlank++ }
                if ($nextNonBlank -lt $passA.Count) {
                    $nextLine = $passA[$nextNonBlank]; $nextTrim = $nextLine.Trim()
                    if ($prevVarKind -ne "" -and ((Resolve-VarGroup $nextLine) -ne "") -and -not $nextTrim.StartsWith("//") -and -not $nextTrim.EndsWith(":")) {
                        continue
                    }
                }
                if ($passB.Count -gt 0 -and $passB[$passB.Count - 1].Trim() -eq "") { continue }
                $passB.Add($line); $prevVarKind = ""; continue
            }

            foreach ($ch in $codeNoCmt.ToCharArray()) {
                if ($ch -eq '{') { $braceDepth++ }
                elseif ($ch -eq '}') {
                    if ($typeBraceStack.Count -gt 0 -and $typeBraceStack.Peek() -eq $braceDepth) { [void]$typeBraceStack.Pop() }
                    if ($braceDepth -gt 0) { $braceDepth-- }
                }
            }
            $passB.Add($line)
            $prevVarKind = if ((Resolve-VarGroup $line) -ne "") { "member" } else { "" }
            $prevWasBlockOp = $false; $prevCallKind = ""
            continue
        }

        if ($trim -eq "") {
            if ($prevVarKind -ne "") {
                $nextNonBlank = $i + 1
                while ($nextNonBlank -lt $passA.Count -and $passA[$nextNonBlank].Trim() -eq "") { $nextNonBlank++ }
                if ($nextNonBlank -lt $passA.Count) {
                    $nextLine = $passA[$nextNonBlank]
                    $nextTrim = $nextLine.Trim()
                    if (-not $nextTrim.StartsWith("//") -and -not $nextTrim.StartsWith("#")) {
                        $nextVarKind = Resolve-VarGroup $nextLine
                        if ($nextVarKind -eq $prevVarKind) {
                            continue
                        }
                    }
                }
            }

            if ($braceDepth -gt 0 -and $passB.Count -gt 0 -and $passB[$passB.Count - 1].Trim() -eq "") {
                continue
            }

            $passB.Add($line)
            $prevVarKind    = ""
            $prevWasBlockOp = $false
            $prevCallKind   = ""
            continue
        }

        if ($trim.StartsWith("//") -or $trim.StartsWith("#")) {
            if ($prevVarKind -ne "" -or $prevWasBlockOp) {
                if ($passB.Count -eq 0 -or $passB[$passB.Count - 1].Trim() -ne "") { $passB.Add("") }
                $prevVarKind = ""; $prevWasBlockOp = $false
            }
            $prevCallKind = ""; $passB.Add($line); continue
        }

        $varKind   = Resolve-VarGroup $line
        $isVar     = ($varKind -ne "")
        $isBlockOp = $script:BlockOpRx.IsMatch($codeNoCmt)
        $isReturn  = ($codeNoCmt -match '^return\b')
        $callKind  = if (-not $isVar -and -not $isBlockOp -and -not $isReturn) { Get-CallGroupKind $codeNoCmt } else { "" }

        if ($isVar -and $varKind -ne $prevVarKind -and $passB.Count -gt 0) {
            $insertBefore = $passB.Count
            while ($insertBefore -gt 0 -and $passB[$insertBefore - 1].Trim().StartsWith("//") -and $passB[$insertBefore - 1].Trim() -ne $script:Divider) { $insertBefore-- }
            if ($insertBefore -gt 0 -and (Test-NeedsBlankBoundary $passB[$insertBefore - 1].Trim())) { $passB.Insert($insertBefore, "") }
        }
        elseif (($isBlockOp -or $isReturn) -and $passB.Count -gt 0) {
            $insertBefore = $passB.Count
            while ($insertBefore -gt 0 -and $passB[$insertBefore - 1].Trim().StartsWith("//") -and $passB[$insertBefore - 1].Trim() -ne $script:Divider) { $insertBefore-- }
            if ($insertBefore -gt 0 -and (Test-NeedsBlankBoundary $passB[$insertBefore - 1].Trim())) { $passB.Insert($insertBefore, "") }
        }
        elseif (($prevVarKind -ne "" -or $prevWasBlockOp) -and (Test-NeedsBlankBoundary $trim)) {
            if ($passB.Count -eq 0 -or $passB[$passB.Count - 1].Trim() -ne "") { $passB.Add("") }
        }
        elseif ($callKind -ne "" -and $prevCallKind -ne "" -and $callKind -ne $prevCallKind -and (Test-NeedsBlankBoundary $trim)) {
            if ($passB.Count -eq 0 -or $passB[$passB.Count - 1].Trim() -ne "") { $passB.Add("") }
        }

        $passB.Add($line)
        if ($isBlockOp) { $pendingBlockOp = $true }

        $closedBlockOpHere = $false
        foreach ($ch in $codeNoCmt.ToCharArray()) {
            if ($ch -eq '(') { $openParenDepth++ }
            elseif ($ch -eq ')' -and $openParenDepth -gt 0) { $openParenDepth-- }
            elseif ($ch -eq '{') {
                $braceDepth++
                if ($pendingBlockOp) { $blockOpStack.Push($braceDepth); $pendingBlockOp = $false }
                if ($pendingTypeDecl) { $typeBraceStack.Push($braceDepth); $pendingTypeDecl = $false }
            }
            elseif ($ch -eq '}') {
                if ($blockOpStack.Count -gt 0 -and $blockOpStack.Peek() -eq $braceDepth) { [void]$blockOpStack.Pop(); $closedBlockOpHere = $true }
                if ($typeBraceStack.Count -gt 0 -and $typeBraceStack.Peek() -eq $braceDepth) { [void]$typeBraceStack.Pop() }
                if ($braceDepth -gt 0) { $braceDepth-- }
            }
        }

        if ($pendingBlockOp -and $openParenDepth -eq 0 -and $codeNoCmt.EndsWith(";")) { $pendingBlockOp = $false; $closedBlockOpHere = $true }

        if ($isVar) {
            if (-not $codeNoCmt.EndsWith(";")) {
                $inMultiVar     = $true
                $pendingVarKind = $varKind
                $openParenDepth = 0
                $prevVarKind    = ""
            }
            else {
                $prevVarKind = $varKind
            }
            $prevWasBlockOp = $false; $prevCallKind = ""
        }
        else { $prevVarKind = ""; $prevWasBlockOp = $closedBlockOpHere; $prevCallKind = $callKind }
    }

    $deduped    = @(Remove-SameGroupBlankLines $passB)
    $finalLines = Format-AllmanFunctionParens $deduped
    $finalText  = ($finalLines -join $eol)
    if (-not $finalText.EndsWith($eol)) { $finalText += $eol }
    [System.IO.File]::WriteAllText($FilePath, $finalText, $utf8NoBom)
}

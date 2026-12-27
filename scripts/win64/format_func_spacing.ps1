# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

. (Join-Path $PSScriptRoot "format_spacing_detect.ps1")

function Get-FunctionDeclKind([string[]]$Lines, [int]$Idx) {
    $line = $Lines[$Idx]
    $code = ($line -replace '//.*$', '').Trim()
    if ($code -eq "" -or $code.StartsWith("#") -or $code.StartsWith("//")) { return "" }
    if ($code -match '^(?:if|else|for|while|switch|catch|return|typedef|using|friend|static_assert|__attribute__)\b') { return "" }
    if ($code -match '=') { return "" }
    if (-not $script:FuncSigRx.IsMatch($line)) { return "" }

    for ($j = $Idx; $j -lt [Math]::Min($Idx + 24, $Lines.Length); $j++) {
        $sj = ($Lines[$j] -replace '//.*$', '').Trim()
        if ($sj.EndsWith("{")) { return "def" }
        if ($sj.EndsWith(";")) { return "decl" }
    }
    return ""
}

function Invoke-FunctionSpacingPass([string[]]$Lines) {
    $passA   = New-Object System.Collections.Generic.List[string]
    $inMacro = $false

    for ($i = 0; $i -lt $Lines.Length; $i++) {
        $line = $Lines[$i]
        $trim = $line.Trim()

        if ($inMacro) {
            $passA.Add($line)
            if (-not $line.TrimEnd().EndsWith("\")) { $inMacro = $false }
            continue
        }
        if ($trim.StartsWith("#define") -and $line.TrimEnd().EndsWith("\")) {
            $inMacro = $true
            $passA.Add($line)
            continue
        }

        if ($trim -eq $script:Divider -and ($i + 2) -lt $Lines.Length) {
            $nextTrim = $Lines[$i + 1].Trim()
            if ($nextTrim.StartsWith("//") -and (Get-FunctionDeclKind $Lines ($i + 2)) -eq "def") {
                $prevIdx = $passA.Count - 1
                while ($prevIdx -ge 0 -and $passA[$prevIdx].Trim() -eq "") { $prevIdx-- }
                if ($prevIdx -ge 0 -and ($passA[$prevIdx].Trim() -eq "}" -or $passA[$prevIdx].Trim().EndsWith(";"))) {
                    while ($passA.Count -gt ($prevIdx + 1)) { $passA.RemoveAt($passA.Count - 1) }
                    $passA.Add("")
                    $passA.Add("")
                }
                $passA.Add($line)
                continue
            }
        }

        $kind = Get-FunctionDeclKind $Lines $i
        if ($kind -eq "def") {
            $prevIdx = $passA.Count - 1
            while ($prevIdx -ge 0 -and $passA[$prevIdx].Trim() -eq "") { $prevIdx-- }
            if ($prevIdx -ge 0 -and -not $passA[$prevIdx].Trim().StartsWith("//") -and -not $passA[$prevIdx].Trim().StartsWith("template") -and -not $passA[$prevIdx].Trim().StartsWith("__attribute__")) {
                if ($passA[$prevIdx].Trim() -eq "}") {
                    while ($passA.Count -gt ($prevIdx + 1)) { $passA.RemoveAt($passA.Count - 1) }
                    $passA.Add("")
                    $passA.Add("")
                }
            }
            $passA.Add($line)
            continue
        }
        elseif ($kind -eq "decl") {
            $indent   = if ($line -match '^(\s*)') { $Matches[1] } else { "" }
            $cmtPart  = if ($line.IndexOf("//") -ge 0) { " " + $line.Substring($line.IndexOf("//")).Trim() } else { "" }
            $codePart = ($line -replace '//.*$', '').Trim() -replace '\s+', ' '
            $normLine = "$indent$codePart$cmtPart"

            $prevIdx = $passA.Count - 1
            while ($prevIdx -ge 0 -and $passA[$prevIdx].Trim() -eq "") { $prevIdx-- }

            $hasCommentAbove = ($prevIdx -ge 0 -and $passA[$prevIdx].Trim().StartsWith("//") -and $passA[$prevIdx].Trim() -ne $script:Divider)
            if ($hasCommentAbove) {
                $beforeCmt = $prevIdx - 1
                while ($beforeCmt -ge 0 -and $passA[$beforeCmt].Trim() -eq "") { $beforeCmt-- }
                if ($beforeCmt -ge 0 -and ($passA[$beforeCmt].Trim().EndsWith(";") -or $passA[$beforeCmt].Trim().EndsWith(")"))) {
                    $cmtLine = $passA[$prevIdx]
                    while ($passA.Count -gt ($beforeCmt + 1)) { $passA.RemoveAt($passA.Count - 1) }
                    $passA.Add("")
                    $passA.Add($cmtLine)
                }
            }
            elseif ($prevIdx -ge 0 -and ($passA[$prevIdx].Trim().EndsWith(";") -or $passA[$prevIdx].Trim().EndsWith(")"))) {
                while ($passA.Count -gt ($prevIdx + 1)) { $passA.RemoveAt($passA.Count - 1) }
                $passA.Add("")
            }

            $passA.Add($normLine)
            continue
        }

        $passA.Add($line)
    }

    return $passA
}

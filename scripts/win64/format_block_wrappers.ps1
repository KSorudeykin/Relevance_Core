# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

. (Join-Path $PSScriptRoot "format_allman_parens.ps1")

function Wrap-BracelessControlBlocks([string[]]$Lines) {
    $out     = New-Object System.Collections.Generic.List[string]
    $inMacro = $false
    $i       = 0

    while ($i -lt $Lines.Length) {
        $line = $Lines[$i]
        $trim = $line.Trim()

        if ($inMacro) {
            $out.Add($line)
            if (-not $line.TrimEnd().EndsWith("\")) { $inMacro = $false }
            $i++
            continue
        }
        if ($trim.StartsWith("#define") -and $line.TrimEnd().EndsWith("\")) {
            $inMacro = $true
            $out.Add($line)
            $i++
            continue
        }

        $codeNoCmt = ($line -replace '//.*$', '').TrimEnd()
        $codeTrim  = $codeNoCmt.Trim()

        if (-not $codeTrim.StartsWith("//") -and -not $codeTrim.StartsWith("#") -and
            $codeTrim -match '^(?:else\s+if|if|for|while)\s*\(') {

            $indent = if ($line -match '^(\s*)') { $Matches[1] } else { "" }
            $depth  = 0
            $endIdx = -1
            $j      = $i

            while ($j -lt $Lines.Length) {
                $scanLine = ($Lines[$j] -replace '//.*$', '')
                for ($c = 0; $c -lt $scanLine.Length; $c++) {
                    $ch = $scanLine[$c]
                    if ($ch -eq '(') { $depth++ }
                    elseif ($ch -eq ')') {
                        $depth--
                        if ($depth -eq 0) {
                            $endIdx = $c
                            break
                        }
                    }
                }
                if ($depth -eq 0) { break }
                $j++
            }

            if ($depth -eq 0 -and $endIdx -ge 0) {
                $endLineCode = ($Lines[$j] -replace '//.*$', '')
                $trailing    = $endLineCode.Substring($endIdx + 1).Trim()

                if ($trailing -ne "" -and $trailing -ne "{" -and $trailing -ne ";") {
                    $headerPart = $endLineCode.Substring(0, $endIdx + 1).TrimEnd()
                    for ($k = $i; $k -lt $j; $k++) { $out.Add($Lines[$k]) }
                    $out.Add($headerPart)
                    $out.Add("$indent{")
                    $out.Add("$indent    $trailing")
                    $out.Add("$indent}")
                    $i = $j + 1
                    continue
                }

                if ($trailing -eq "" -and ($j + 1) -lt $Lines.Length) {
                    $nextTrim = ($Lines[$j + 1] -replace '//.*$', '').Trim()
                    if ($nextTrim -ne "" -and $nextTrim -ne "{" -and -not $nextTrim.StartsWith("#")) {
                        for ($k = $i; $k -le $j; $k++) { $out.Add($Lines[$k]) }
                        $out.Add("$indent{")
                        $out.Add($Lines[$j + 1])
                        $out.Add("$indent}")
                        $i = $j + 2
                        continue
                    }
                }
            }
        }
        elseif ($codeTrim -match '^else\b(.*)$') {
            $indent   = if ($line -match '^(\s*)') { $Matches[1] } else { "" }
            $trailing = $Matches[1].Trim()
            if ($trailing -ne "" -and $trailing -ne "{" -and -not $trailing.StartsWith("if")) {
                $out.Add("$indent" + "else")
                $out.Add("$indent{")
                $out.Add("$indent    $trailing")
                $out.Add("$indent}")
                $i++
                continue
            }
            elseif ($trailing -eq "" -and ($i + 1) -lt $Lines.Length) {
                $nextTrim = ($Lines[$i + 1] -replace '//.*$', '').Trim()
                if ($nextTrim -ne "" -and $nextTrim -ne "{" -and -not $nextTrim.StartsWith("if") -and -not $nextTrim.StartsWith("#")) {
                    $out.Add($line)
                    $out.Add("$indent{")
                    $out.Add($Lines[$i + 1])
                    $out.Add("$indent}")
                    $i += 2
                    continue
                }
            }
        }

        $out.Add($line)
        $i++
    }

    return $out.ToArray()
}

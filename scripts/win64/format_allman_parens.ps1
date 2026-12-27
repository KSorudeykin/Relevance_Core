# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

function Format-AllmanFunctionParens([string[]]$Lines) {
    $out = New-Object System.Collections.Generic.List[string]
    $i   = 0
    while ($i -lt $Lines.Length) {
        $line = $Lines[$i]
        $code = ($line -replace '//.*$', '').TrimEnd()
        $trim = $code.Trim()

        if (-not $trim.StartsWith("//") -and -not $trim.StartsWith("#") -and
            $trim -notmatch '^(if|else|for|while|switch|catch|return|static_assert|__attribute__|typedef)\b' -and
            $code -match '^(\s*)([A-Za-z_][A-Za-z0-9_:<>,\s\*&~]+?)\s*\((.*)$') {

            $indent     = $Matches[1]
            $sigHeader  = ($Matches[2].TrimEnd() -replace '\s+', ' ')
            $afterOpen  = $Matches[3]
            $parenDepth = 1
            foreach ($ch in $afterOpen.ToCharArray()) {
                if ($ch -eq '(') { $parenDepth++ }
                elseif ($ch -eq ')') { $parenDepth-- }
            }

            if ($parenDepth -gt 0 -and $sigHeader -notmatch '=') {
                $rawParams = New-Object System.Collections.Generic.List[string]
                if ($afterOpen.Trim() -ne "") { $rawParams.Add($afterOpen.Trim()) }

                $j         = $i + 1
                $tailAfter = ""
                $validSig  = $false

                while ($j -lt $Lines.Length) {
                    $cLine = ($Lines[$j] -replace '//.*$', '').Trim()
                    $part  = ""
                    for ($c = 0; $c -lt $cLine.Length; $c++) {
                        $ch = $cLine[$c]
                        if ($ch -eq '(') { $parenDepth++; $part += $ch }
                        elseif ($ch -eq ')') {
                            $parenDepth--
                            if ($parenDepth -eq 0) {
                                if ($part.Trim() -ne "") { $rawParams.Add($part.Trim()) }
                                $tailAfter = $cLine.Substring($c + 1).Trim()
                                $validSig  = $true
                                break
                            }
                            $part += $ch
                        }
                        else { $part += $ch }
                    }
                    if ($validSig) { break }
                    if ($part.Trim() -ne "") { $rawParams.Add($part.Trim()) }
                    $j++
                }

                $nextIsBrace = ($j + 1 -lt $Lines.Length -and $Lines[$j + 1].Trim() -eq '{')
                $isProto     = ($tailAfter -match '^(const\s*)?(noexcept\s*)?(override\s*)?(=\s*0\s*)?;$')

                if ($validSig -and ($nextIsBrace -or $isProto)) {
                    $out.Add("$indent$sigHeader")
                    $out.Add("$indent(")
                    $paramIndent = "$indent    "
                    $joined      = ($rawParams -join " ") -replace '\s+', ' '
                    $paramItems  = $joined -split '\s*,\s*'

                    for ($p = 0; $p -lt $paramItems.Length; $p++) {
                        $pText = $paramItems[$p].Trim()
                        if ($pText -eq "") { continue }
                        $comma = if ($p + 1 -lt $paramItems.Length) { "," } else { "" }
                        $out.Add("$paramIndent$pText$comma")
                    }

                    if ($tailAfter -eq ";") { $out.Add("$indent);") }
                    elseif ($tailAfter -ne "") { $out.Add("$indent) $tailAfter") }
                    else { $out.Add("$indent)") }

                    $i = $j + 1
                    continue
                }
            }
        }

        # Preserve and align existing trailing // comments inside already-formatted Allman '(' ... ')' parameter lists
        if ($trim -eq "(" -and $out.Count -gt 0 -and $out[$out.Count - 1].Trim() -notmatch '^(if|for|while|switch|catch)\b') {
            $out.Add($line)
            $pCodes = New-Object System.Collections.Generic.List[string]
            $pCmts  = New-Object System.Collections.Generic.List[string]
            $maxLen = 0
            $j      = $i + 1

            while ($j -lt $Lines.Length -and $Lines[$j].Trim() -notmatch '^\)') {
                $pRaw = $Lines[$j]
                $idx  = $pRaw.IndexOf("//")
                if ($idx -ge 0) {
                    $cPart = $pRaw.Substring(0, $idx).TrimEnd()
                    $mPart = $pRaw.Substring($idx).Trim()
                    if ($cPart.Length -gt $maxLen) { $maxLen = $cPart.Length }
                    $pCodes.Add($cPart)
                    $pCmts.Add($mPart)
                }
                else {
                    $cPart = $pRaw.TrimEnd()
                    if ($cPart.Length -gt $maxLen) { $maxLen = $cPart.Length }
                    $pCodes.Add($cPart)
                    $pCmts.Add("")
                }
                $j++
            }

            for ($p = 0; $p -lt $pCodes.Count; $p++) {
                if ($pCmts[$p] -ne "") {
                    $pad = " " * ($maxLen - $pCodes[$p].Length + 1)
                    $out.Add("$($pCodes[$p])$pad$($pCmts[$p])")
                }
                else {
                    $out.Add($pCodes[$p])
                }
            }

            if ($j -lt $Lines.Length) { $out.Add($Lines[$j]) }
            $i = $j + 1
            continue
        }

        $out.Add($line)
        $i++
    }
    return $out.ToArray()
}

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)

# 1. Strip UTF-8 BOM and enforce LF (\n) on all .sh, .py, and .yml files
$scriptFiles = Get-ChildItem -Path "scripts\gnulinux64", ".github\workflows" -Recurse -Include "*.sh", "*.py", "*.yml"
foreach ($sf in $scriptFiles) {
    $raw = [System.IO.File]::ReadAllText($sf.FullName)
    $raw = $raw.TrimStart([char]0xFEFF) -replace "`r`n", "`n"
    [System.IO.File]::WriteAllText($sf.FullName, $raw, $utf8NoBom)
}

# 2. Reset $global:LASTEXITCODE = 0 after expected fault-trap exits in .github/workflows/ci-win64.yml
$winCiPath = ".github\workflows\ci-win64.yml"
$winCiText = [System.IO.File]::ReadAllText($winCiPath)
$winCiText = $winCiText -replace 'throw \("Expected exit code 0x57AC0F10, got 0x\{0:X\}" -f \$code\)\n          \}', "throw (`"Expected exit code 0x57AC0F10, got 0x{0:X}`" -f `$code)`n          }`n          `$global:LASTEXITCODE = 0"
$winCiText = $winCiText -replace 'throw \("Expected exit code 0xBADC0DE, got 0x\{0:X\}" -f \$code\)\n          \}', "throw (`"Expected exit code 0xBADC0DE, got 0x{0:X}`" -f `$code)`n          }`n          `$global:LASTEXITCODE = 0"
$winCiText = $winCiText -replace 'actions/checkout@v4', 'actions/checkout@v5'
[System.IO.File]::WriteAllText($winCiPath, $winCiText, $utf8NoBom)

# 3. Update actions/checkout@v4 -> v5 in Linux & Guide workflows too
foreach ($wf in @(".github\workflows\ci-gnulinux.yml", ".github\workflows\ci-tutorial-guide.yml")) {
    if (Test-Path $wf) {
        $t = [System.IO.File]::ReadAllText($wf) -replace 'actions/checkout@v4', 'actions/checkout@v5'
        [System.IO.File]::WriteAllText($wf, $t, $utf8NoBom)
    }
}

# 4. Stage, ensure executable bits, commit, and push
git add -A
git update-index --chmod=+x scripts/gnulinux64/*.sh scripts/gnulinux64/*.py
git commit -m "Fix UTF-8 BOM/LF in Linux scripts and reset LASTEXITCODE in Windows fault-trap CI"
git push origin main

# 5. Watch the new GitHub Actions CI runs
Start-Sleep -Seconds 3
gh run list --repo KSorudeykin/Prj4.4 --limit 3

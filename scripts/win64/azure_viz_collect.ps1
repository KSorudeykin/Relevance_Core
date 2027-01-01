# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Helper functions for downloading multi-node tile snapshots via binary-safe SCP
# and optionally installing/invoking ffmpeg to encode MP4 animations.

function Find-FfmpegExecutable {
    $cmd = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if ($null -ne $cmd) {
        return $cmd.Source
    }

    $wingetLinks = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Links\ffmpeg.exe"
    if (Test-Path $wingetLinks) {
        return $wingetLinks
    }

    $pkgRoot = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages"
    if (Test-Path $pkgRoot) {
        $found = Get-ChildItem -Path $pkgRoot -Filter "ffmpeg.exe" -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($null -ne $found) {
            return $found.FullName
        }
    }

    return $null
}

function Receive-AzureClusterVizTiles {
    param(
        [object[]]$Nodes,
        [string]$AdminUser,
        [string[]]$SshOpts,
        [string]$TilesDir
    )

    $rankCount = $Nodes.Count
    Write-LogLine "`n[Stage 4/5] Collecting binary tile snapshots from all $rankCount Azure nodes..." Cyan

    for ($r = 0; $r -lt $rankCount; $r++) {
        $pct = 75 + [math]::Round((($r + 1) / $rankCount) * 15)
        Write-BottomStatusBar -Percent $pct -Message "[Stage 4/5] Downloading tile snapshots from Rank $($r + 1) / $rankCount..."

        $nodeTempDir = Join-Path $TilesDir "node_$r"
        New-Item -ItemType Directory -Force -Path $nodeTempDir | Out-Null

        $remoteDir = "${AdminUser}@$($Nodes[$r].PublicIp):/home/${AdminUser}/viz_tiles"
        $scpOut    = & scp -r @SshOpts $remoteDir $nodeTempDir 2>&1
        if ($LASTEXITCODE -ne 0) {
            throw "Tile download failed from Rank $r ($remoteDir): $scpOut"
        }

        $binFiles = Get-ChildItem -Path $nodeTempDir -Recurse -Filter "tile_r*_s*.bin"
        foreach ($bf in $binFiles) {
            Move-Item -Path $bf.FullName -Destination (Join-Path $TilesDir $bf.Name) -Force
        }
        Remove-Item -Path $nodeTempDir -Recurse -Force -ErrorAction SilentlyContinue
        Write-LogLine "  Downloaded Rank $($r + 1) / $rankCount ($($binFiles.Count) snapshot(s))"
    }

    $downloaded = (Get-ChildItem -Path $TilesDir -Filter "tile_r*_s*.bin").Count
    if ($downloaded -eq 0) {
        throw "No tile_r*_s*.bin snapshots were downloaded from the cluster."
    }
    Write-LogLine "  Total collected: $downloaded binary tile snapshot(s) across all $rankCount nodes." Green
}

function Invoke-OptionalFfmpegMp4Encode {
    param(
        [string]$VizOutDir,
        [switch]$AutoInstallFfmpeg
    )

    $ffmpegExe = Find-FfmpegExecutable
    if ($null -eq $ffmpegExe) {
        $installConfirmed = $AutoInstallFfmpeg.IsPresent
        if (-not $installConfirmed) {
            $reply = Read-Host "Optional: 'ffmpeg' is not installed (needed to convert GIF animations to MP4). Install via winget now? [y/N]"
            $installConfirmed = ($reply -match '^[Yy]')
        }

        if ($installConfirmed -and $null -ne (Get-Command winget -ErrorAction SilentlyContinue)) {
            Write-Host "Installing Gyan.FFmpeg via winget..." -ForegroundColor Yellow
            winget install --exact --id Gyan.FFmpeg --accept-source-agreements --accept-package-agreements
            $env:PATH  = [System.Environment]::GetEnvironmentVariable("PATH", "Machine") + ";" + [System.Environment]::GetEnvironmentVariable("PATH", "User")
            $ffmpegExe = Find-FfmpegExecutable
        }
    }

    if ($null -ne $ffmpegExe) {
        foreach ($gif in Get-ChildItem -Path $VizOutDir -Filter "*.gif") {
            $mp4 = [System.IO.Path]::ChangeExtension($gif.FullName, ".mp4")
            & $ffmpegExe -y -loglevel error -i $gif.FullName -movflags faststart -pix_fmt yuv420p -vf "scale=trunc(iw/2)*2:trunc(ih/2)*2" $mp4
        }
        Write-Host "  Encoded MP4 videos alongside GIF89a & BMP visualizations in: $VizOutDir" -ForegroundColor Green
    }
}

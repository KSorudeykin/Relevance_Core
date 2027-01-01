# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Helper functions for downloading multi-node tile snapshots via parallel SCP
# and optionally installing/invoking ffmpeg to encode MP4 animations.

function Receive-AzureClusterVizTiles {
    param(
        [object[]]$Nodes,
        [string]$AdminUser,
        [string[]]$SshOpts,
        [string]$TilesDir
    )

    $rankCount = $Nodes.Count
    Write-Host "`n[Stage 4/5] Collecting binary tile snapshots from all $rankCount Azure nodes via parallel SCP..." -ForegroundColor Cyan

    $scpJobs = @()
    for ($r = 0; $r -lt $rankCount; $r++) {
        $src = "${AdminUser}@$($Nodes[$r].PublicIp):~/viz_tiles/tile_r${r}_s*.bin"
        $scpJobs += Start-Job -ScriptBlock {
            param($Opts, $RemoteSrc, $LocalDst)
            & scp @Opts $RemoteSrc $LocalDst 2>&1 | Out-Null
            exit $LASTEXITCODE
        } -ArgumentList $SshOpts, $src, $TilesDir
    }

    Wait-Job -Job $scpJobs | Out-Null
    foreach ($job in $scpJobs) {
        if ($job.ChildJobs[0].ExitCode -ne 0) {
            Remove-Job -Job $job
            throw "SCP tile download failed from one or more Azure nodes."
        }
        Remove-Job -Job $job
    }
}

function Invoke-OptionalFfmpegMp4Encode {
    param(
        [string]$VizOutDir,
        [switch]$AutoInstallFfmpeg
    )

    $ffmpegCmd = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if ($null -eq $ffmpegCmd) {
        $installConfirmed = $AutoInstallFfmpeg.IsPresent
        if (-not $installConfirmed) {
            $reply = Read-Host "Optional: 'ffmpeg' is not installed (needed to convert GIF animations to MP4). Install via winget now? [y/N]"
            $installConfirmed = ($reply -match '^[Yy]')
        }

        if ($installConfirmed -and $null -ne (Get-Command winget -ErrorAction SilentlyContinue)) {
            Write-Host "Installing Gyan.FFmpeg via winget..." -ForegroundColor Yellow
            winget install --exact --id Gyan.FFmpeg --accept-source-agreements --accept-package-agreements
            $ffmpegCmd = Get-Command ffmpeg -ErrorAction SilentlyContinue
        }
    }

    if ($null -ne $ffmpegCmd) {
        foreach ($gif in Get-ChildItem -Path $VizOutDir -Filter "*.gif") {
            $mp4 = [System.IO.Path]::ChangeExtension($gif.FullName, ".mp4")
            & $ffmpegCmd.Source -y -loglevel error -i $gif.FullName -movflags faststart -pix_fmt yuv420p -vf "scale=trunc(iw/2)*2:trunc(ih/2)*2" $mp4
        }
        Write-Host "  Encoded MP4 videos alongside GIF89a & BMP visualizations in: $VizOutDir" -ForegroundColor Green
    }
}

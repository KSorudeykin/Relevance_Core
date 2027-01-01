// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://apache.org
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

//---------------------------------
// Architectural Layer: Freestanding 2D Cartesian Torus CLI Argument Parser
// Purpose: Parses topology, scale (--nx, --ny, --steps, --max-sec, --workers), visualization export, and peer IP flags without CRT dependencies.

#ifndef KOLMOGOROV_CLI_HPP
#define KOLMOGOROV_CLI_HPP

#include "KolmogorovConfig.hpp"

#ifdef _WIN32
#include "Win32ABI.hpp"
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace Kolmogorov
{
// Parsed command-line topology, physical scale, visualization export, and peer IP configuration
struct ClusterCliOptions
{
    bool     DistributedMode;  // True when launched explicitly with --rank=<R> for distributed cluster runs
    uint32_t RankId;           // Zero-based distributed cluster rank identifier
    uint32_t RankCount;        // Total number of ranks participating in the 2D Cartesian cluster
    uint32_t Px;               // Number of 2D Cartesian grid partitions along the X axis
    uint32_t Py;               // Number of 2D Cartesian grid partitions along the Y axis
    uint32_t GlobalNx;         // Global domain width in grid cells (--nx=<W>, default 256)
    uint32_t GlobalNy;         // Global domain height in grid cells (--ny=<H>, default 256)
    uint32_t TimeSteps;        // Total explicit time integration steps (--steps=<S>, default 12)
    uint32_t MaxSeconds;       // Optional wall-clock cutoff in seconds (--max-sec=<N>, 0 = infinite)
    uint32_t WorkersPerRank;   // Intra-rank worker threads (--workers=<W>, 0 = auto-detect all cores + HT)
    uint32_t VizStride;        // Step interval for binary tile snapshot exports (--viz-stride=<K>, 0 = disabled)
    char     VizDir[256];      // Directory path where per-rank binary tile snapshots are written (--viz-dir=<path>)
    char     NorthPeerIp[64];  // IPv4 address of the North neighbor rank ((TileY + 1) mod Py)
    char     EastPeerIp[64];   // IPv4 address of the East neighbor rank ((TileX + 1) mod Px)
    char     ParentPeerIp[64]; // IPv4 address of the binomial reduction tree parent rank
};

//---------------------------------
// Copies a bounded token string from the command-line buffer without CRT dependencies
inline void CopyCliToken(char* Dst, const char* Src, uint32_t MaxLen)
{
    uint32_t i = 0; // Character copy cursor

    for (; Src[i] != '\0' && Src[i] != ' ' && i + 1U < MaxLen; i++)
    {
        Dst[i] = Src[i];
    }

    Dst[i] = '\0';
}

//---------------------------------
// Checks whether a command-line buffer matches a given CLI flag prefix at offset Pos
inline bool MatchPrefix(const char* Haystack, uint32_t Pos, const char* Prefix)
{
    for (uint32_t k = 0; Prefix[k] != '\0'; k++) // Character offset inside Prefix
    {
        if (Haystack[Pos + k] != Prefix[k])
        {
            return false;
        }
    }

    return true;
}

//---------------------------------
// Parses an unsigned decimal integer starting at offset Pos in a command-line string
inline uint32_t ParseDecimalAt(const char* Str, uint32_t Pos)
{
    uint32_t Val = 0; // Parsed unsigned decimal integer accumulator

    while (Str[Pos] >= '0' && Str[Pos] <= '9')
    {
        Val = (Val * 10U) + static_cast<uint32_t>(Str[Pos] - '0');
        Pos++;
    }

    return Val;
}

//---------------------------------
// Parses --rank, --ranks, --px, --py, --nx, --ny, --steps, --max-sec, --viz-dir, --viz-stride, and peer IP flags
inline ClusterCliOptions ParseClusterCliOptions()
{
    ClusterCliOptions Opts = {}; // Parsed cluster topology, scale, and neighbor IP configuration struct

    Opts.DistributedMode = false;
    Opts.RankId          = 0;
    Opts.RankCount       = kDefaultRanks;
    Opts.Px              = 0;
    Opts.Py              = 0;
    Opts.GlobalNx        = kGlobalNx;
    Opts.GlobalNy        = kGlobalNy;
    Opts.TimeSteps       = kTimeSteps;
    Opts.MaxSeconds      = 0U;
    Opts.WorkersPerRank  = 0;
    Opts.VizStride       = 0U;
    Opts.VizDir[0]       = '\0';
    CopyCliToken(Opts.NorthPeerIp, "127.0.0.1", sizeof(Opts.NorthPeerIp));
    CopyCliToken(Opts.EastPeerIp, "127.0.0.1", sizeof(Opts.EastPeerIp));
    CopyCliToken(Opts.ParentPeerIp, "127.0.0.1", sizeof(Opts.ParentPeerIp));

    char Buf[2048] = {}; // Command-line buffer read from GetCommandLineW or /proc/self/cmdline

#ifdef _WIN32
    const uint16_t* WideCmd = Win32Abi::GetCommandLineW(); // UTF-16LE process command-line buffer from GetCommandLineW()

    if (WideCmd == nullptr)
    {
        return Opts;
    }

    uint32_t Len = 0; // Total character length of the captured process command line

    for (; WideCmd[Len] != 0 && Len + 1U < sizeof(Buf); Len++)
    {
        Buf[Len] = static_cast<char>(WideCmd[Len] & 0xFFU);
    }

    Buf[Len] = '\0';
#else
    int Fd = open("/proc/self/cmdline", O_RDONLY); // POSIX file descriptor for /proc/self/cmdline

    if (Fd < 0)
    {
        return Opts;
    }

    ssize_t Bytes = read(Fd, Buf, sizeof(Buf) - 1); // Byte count read from /proc/self/cmdline

    close(Fd);

    if (Bytes <= 0)
    {
        return Opts;
    }

    for (uint32_t i = 0; i < static_cast<uint32_t>(Bytes); i++) // Character index scanning command line
    {
        if (Buf[i] == '\0')
        {
            Buf[i] = ' ';
        }
    }

    Buf[Bytes] = '\0';
#endif

    for (uint32_t i = 0; Buf[i] != '\0'; i++) // Character index scanning CLI flags
    {
        if (MatchPrefix(Buf, i, "--rank="))
        {
            Opts.DistributedMode = true;
            Opts.RankId          = ParseDecimalAt(Buf, i + 7U);
        }

        else if (MatchPrefix(Buf, i, "--ranks="))
        {
            uint32_t N = ParseDecimalAt(Buf, i + 8U); // Parsed cluster rank count from --ranks=<N>

            if (N >= 1U && N <= kMaxClusterRanks)
            {
                Opts.RankCount = N;
            }
        }

        else if (MatchPrefix(Buf, i, "--px="))
        {
            Opts.Px = ParseDecimalAt(Buf, i + 5U);
        }

        else if (MatchPrefix(Buf, i, "--py="))
        {
            Opts.Py = ParseDecimalAt(Buf, i + 5U);
        }

        else if (MatchPrefix(Buf, i, "--nx="))
        {
            uint32_t ParsedNx = ParseDecimalAt(Buf, i + 5U); // Parsed global X grid cell count from --nx=<W>

            if (ParsedNx >= 8U)
            {
                Opts.GlobalNx = ParsedNx;
            }
        }

        else if (MatchPrefix(Buf, i, "--ny="))
        {
            uint32_t ParsedNy = ParseDecimalAt(Buf, i + 5U); // Parsed global Y grid cell count from --ny=<H>

            if (ParsedNy >= 8U)
            {
                Opts.GlobalNy = ParsedNy;
            }
        }

        else if (MatchPrefix(Buf, i, "--steps="))
        {
            uint32_t ParsedSteps = ParseDecimalAt(Buf, i + 8U); // Parsed explicit simulation step count from --steps=<S>

            if (ParsedSteps >= 1U)
            {
                Opts.TimeSteps = ParsedSteps;
            }
        }

        else if (MatchPrefix(Buf, i, "--max-sec="))
        {
            Opts.MaxSeconds = ParseDecimalAt(Buf, i + 10U);
        }

        else if (MatchPrefix(Buf, i, "--workers="))
        {
            Opts.WorkersPerRank = ParseDecimalAt(Buf, i + 10U);
        }

        else if (MatchPrefix(Buf, i, "--viz-stride="))
        {
            Opts.VizStride = ParseDecimalAt(Buf, i + 13U);
        }

        else if (MatchPrefix(Buf, i, "--viz-dir="))
        {
            CopyCliToken(Opts.VizDir, &Buf[i + 10U], sizeof(Opts.VizDir));
        }

        else if (MatchPrefix(Buf, i, "--north-ip="))
        {
            CopyCliToken(Opts.NorthPeerIp, &Buf[i + 11U], sizeof(Opts.NorthPeerIp));
        }

        else if (MatchPrefix(Buf, i, "--east-ip="))
        {
            CopyCliToken(Opts.EastPeerIp, &Buf[i + 10U], sizeof(Opts.EastPeerIp));
        }

        else if (MatchPrefix(Buf, i, "--parent-ip="))
        {
            CopyCliToken(Opts.ParentPeerIp, &Buf[i + 12U], sizeof(Opts.ParentPeerIp));
        }

        else if (MatchPrefix(Buf, i, "--coord-ip="))
        {
            CopyCliToken(Opts.ParentPeerIp, &Buf[i + 11U], sizeof(Opts.ParentPeerIp));
        }
    }

    if (Opts.Px == 0U || Opts.Py == 0U || (Opts.Px * Opts.Py) != Opts.RankCount)
    {
        Opts.Px = 1U;
        Opts.Py = Opts.RankCount;
    }

    return Opts;
}
} // namespace Kolmogorov

#endif

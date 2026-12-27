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
// Purpose: Parses --rank, --ranks, --px, --py, --north-ip, --east-ip, and --parent-ip without CRT dependencies.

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
// Parsed command-line topology and peer IP configuration for distributed HPC ranks
struct ClusterCliOptions
{
    bool     DistributedMode;  // True when launched explicitly with --rank=<R> for distributed cluster runs
    uint32_t RankId;           // Zero-based distributed cluster rank identifier
    uint32_t RankCount;        // Total number of ranks participating in the 2D Cartesian cluster
    uint32_t Px;               // Number of 2D Cartesian grid partitions along the X axis
    uint32_t Py;               // Number of 2D Cartesian grid partitions along the Y axis
    char     NorthPeerIp[64];  // IPv4 address of the North neighbor rank ((TileY + 1) mod Py)
    char     EastPeerIp[64];   // IPv4 address of the East neighbor rank ((TileX + 1) mod Px)
    char     ParentPeerIp[64]; // IPv4 address of the binomial reduction tree parent rank
};

//---------------------------------
// Copies a bounded IPv4 address token from the command-line buffer without CRT dependencies
inline void CopyIpString(char* Dst, const char* Src, uint32_t MaxLen)
{
    uint32_t i = 0; // Grid column or primary loop iteration index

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
    for (uint32_t k = 0; Prefix[k] != '\0'; k++) // Compile-time constant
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
    uint32_t Val = 0; // Dequeued scalar value

    while (Str[Pos] >= '0' && Str[Pos] <= '9')
    {
        Val = (Val * 10U) + static_cast<uint32_t>(Str[Pos] - '0');
        Pos++;
    }

    return Val;
}

//---------------------------------
// Parses --rank=<R> --ranks=<N> --px=<Px> --py=<Py> --north-ip=<IP> --east-ip=<IP> --parent-ip=<IP>
inline ClusterCliOptions ParseClusterCliOptions()
{
    ClusterCliOptions Opts = {}; // Parsed cluster topology and neighbor IP configuration struct

    Opts.DistributedMode = false;
    Opts.RankId          = 0;
    Opts.RankCount       = kDefaultRanks;
    Opts.Px              = 0;
    Opts.Py              = 0;
    CopyIpString(Opts.NorthPeerIp, "127.0.0.1", sizeof(Opts.NorthPeerIp));
    CopyIpString(Opts.EastPeerIp, "127.0.0.1", sizeof(Opts.EastPeerIp));
    CopyIpString(Opts.ParentPeerIp, "127.0.0.1", sizeof(Opts.ParentPeerIp));

    char Buf[1024] = {}; // Command-line buffer read from GetCommandLineA or /proc/self/cmdline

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

    ssize_t Bytes = read(Fd, Buf, sizeof(Buf) - 1); // Byte size of  buffer or structure

    close(Fd);

    if (Bytes <= 0)
    {
        return Opts;
    }

    for (uint32_t i = 0; i < static_cast<uint32_t>(Bytes); i++) // Grid column or primary loop iteration index
    {
        if (Buf[i] == '\0')
        {
            Buf[i] = ' ';
        }
    }

    Buf[Bytes] = '\0';
#endif

    for (uint32_t i = 0; Buf[i] != '\0'; i++) // Grid column or primary loop iteration index
    {
        if (MatchPrefix(Buf, i, "--rank="))
        {
            Opts.DistributedMode = true;
            Opts.RankId          = ParseDecimalAt(Buf, i + 7U);
        }

        else if (MatchPrefix(Buf, i, "--ranks="))
        {
            uint32_t N = ParseDecimalAt(Buf, i + 8U); // Parsed cluster rank count from --ranks=<N>

            if (N >= 2U && N <= kMaxClusterRanks)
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

        else if (MatchPrefix(Buf, i, "--north-ip="))
        {
            CopyIpString(Opts.NorthPeerIp, &Buf[i + 11U], sizeof(Opts.NorthPeerIp));
        }

        else if (MatchPrefix(Buf, i, "--east-ip="))
        {
            CopyIpString(Opts.EastPeerIp, &Buf[i + 10U], sizeof(Opts.EastPeerIp));
        }

        else if (MatchPrefix(Buf, i, "--parent-ip="))
        {
            CopyIpString(Opts.ParentPeerIp, &Buf[i + 12U], sizeof(Opts.ParentPeerIp));
        }

        else if (MatchPrefix(Buf, i, "--coord-ip="))
        {
            CopyIpString(Opts.ParentPeerIp, &Buf[i + 11U], sizeof(Opts.ParentPeerIp));
        }
    }

    // Default to 1xN vertical strip topology if --px / --py were not specified
    if (Opts.Px == 0U || Opts.Py == 0U || (Opts.Px * Opts.Py) != Opts.RankCount)
    {
        Opts.Px = 1U;
        Opts.Py = Opts.RankCount;
    }

    return Opts;
}
} // namespace Kolmogorov

#endif

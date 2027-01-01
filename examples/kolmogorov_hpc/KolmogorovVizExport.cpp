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
// Architectural Layer: Zero-CRT Per-Rank Binary Tile Snapshot Exporter
// Purpose: Creates target directories, packs interior U, V, P, Div, and Omega fields, and writes binary files atomically.

#include "KolmogorovInternal.hpp"
#include "KolmogorovVizExport.hpp"

namespace
{
volatile uint32_t g_VizLock = 0U; // Atomic spinlock serializing scratch buffer allocation across co-located ranks

uint8_t* g_VizScratchBuf      = nullptr; // Page-aligned scratch buffer serializing VizTileHeader + 5 float field planes
size_t   g_VizScratchCapacity = 0ULL;    // Allocated byte capacity of g_VizScratchBuf

//---------------------------------
// Appends an ASCII string literal into Dst at *InOutPos
void AppendLit(char* Dst, uint32_t* InOutPos, uint32_t Cap, const char* Lit)
{
    for (uint32_t i = 0; Lit[i] != '\0' && (*InOutPos + 1U) < Cap; i++) // Character copy index
    {
        Dst[(*InOutPos)++] = Lit[i];
    }

    Dst[*InOutPos] = '\0';
}


//---------------------------------
// Appends an unsigned 32-bit decimal integer into Dst at *InOutPos
void AppendDec(char* Dst, uint32_t* InOutPos, uint32_t Cap, uint32_t Val)
{
    char     Tmp[16] = {}; // Reversed decimal digit buffer
    uint32_t Cnt     = 0;  // Digit count in Tmp

    if (Val == 0U)
    {
        Tmp[Cnt++] = '0';
    }
    else
    {
        while (Val > 0U && Cnt < 16U)
        {
            Tmp[Cnt++]  = static_cast<char>('0' + (Val % 10U));
            Val        /= 10U;
        }
    }

    while (Cnt > 0U && (*InOutPos + 1U) < Cap)
    {
        Dst[(*InOutPos)++] = Tmp[--Cnt];
    }

    Dst[*InOutPos] = '\0';
}
} // namespace

namespace Kolmogorov
{
//---------------------------------
// Exports this rank's interior 2D tile fields and metrics to <VizDir>/tile_r<RankId>_s<Step>.bin
bool ExportRankTileSnapshot(const TileTopology& Tile, const char* VizDir, uint32_t Step, uint64_t ElapsedUs)
{
    if (VizDir == nullptr || VizDir[0] == '\0')
    {
        return false;
    }

    if (!OsAPI::CreateDirectoryRecursive(VizDir))
    {
        return false;
    }

    while (__atomic_test_and_set(&g_VizLock, __ATOMIC_ACQUIRE))
    {
        __asm__ __volatile__("pause" ::: "memory");
    }

    size_t CellCount  = static_cast<size_t>(Tile.LocalNx) * static_cast<size_t>(Tile.LocalNy); // Interior cell count in this tile
    size_t TotalBytes = sizeof(VizTileHeader) + (5ULL * CellCount * sizeof(float));             // Total binary snapshot byte size

    if (g_VizScratchBuf == nullptr || g_VizScratchCapacity < TotalBytes)
    {
        if (g_VizScratchBuf != nullptr)
        {
            OsAPI::FreePages(g_VizScratchBuf, g_VizScratchCapacity);
        }

        size_t AlignedBytes  = (TotalBytes + 4095ULL) & ~4095ULL; // Page-rounded scratch allocation size
        g_VizScratchBuf      = static_cast<uint8_t*>(OsAPI::AllocNumaPages(AlignedBytes, 0));
        g_VizScratchCapacity = (g_VizScratchBuf != nullptr) ? AlignedBytes : 0ULL;

        if (g_VizScratchBuf == nullptr)
        {
            __atomic_clear(&g_VizLock, __ATOMIC_RELEASE);

            return false;
        }
    }

    float* OutU     = reinterpret_cast<float*>(g_VizScratchBuf + sizeof(VizTileHeader)); // Output float plane for U velocity
    float* OutV     = OutU + CellCount;                                                  // Output float plane for V velocity
    float* OutP     = OutV + CellCount;                                                  // Output float plane for Pressure P
    float* OutDiv   = OutP + CellCount;                                                  // Output float plane for Divergence Div
    float* OutOmega = OutDiv + CellCount;                                                // Output float plane for Vorticity Omega

    double InvDx   = Tile.InvDx;        // Reciprocal spatial grid spacing
    double CellVol = Tile.Dx * Tile.Dx; // Physical cell area (Dx * Dx)
    double KeSum   = 0.0;               // Tile-integrated kinetic energy
    double EnsSum  = 0.0;               // Tile-integrated enstrophy

    for (uint32_t j = 0; j < Tile.LocalNy; j++) // Interior row index (0..LocalNy-1)
    {
        uint32_t gj = kGhost + j; // Padded grid row index

        for (uint32_t i = 0; i < Tile.LocalNx; i++) // Interior column index (0..LocalNx-1)
        {
            uint32_t gi  = kGhost + i;            // Padded grid column index
            uint32_t c   = CellIdx(gi, gj);       // Padded grid cell offset
            size_t   dst = (j * Tile.LocalNx) + i; // Packed row-major output cell index

            double u = g_U[c]; // Horizontal velocity at cell c
            double v = g_V[c]; // Vertical velocity at cell c

            double dv_dx = (g_V[CellIdx(gi + 1U, gj)] - g_V[CellIdx(gi - 1U, gj)]) * (0.5 * InvDx); // Central derivative dv/dx
            double du_dy = (g_U[CellIdx(gi, gj + 1U)] - g_U[CellIdx(gi, gj - 1U)]) * (0.5 * InvDx); // Central derivative du/dy
            double omega = dv_dx - du_dy;                                                           // Scalar vorticity curl

            OutU[dst]     = static_cast<float>(u);
            OutV[dst]     = static_cast<float>(v);
            OutP[dst]     = static_cast<float>(g_P[c]);
            OutDiv[dst]   = static_cast<float>(g_Div[c]);
            OutOmega[dst] = static_cast<float>(omega);

            KeSum  += 0.5 * (u * u + v * v) * CellVol;
            EnsSum += 0.5 * (omega * omega) * CellVol;
        }
    }

    VizTileHeader* Hdr = reinterpret_cast<VizTileHeader*>(g_VizScratchBuf); // Binary header written at start of snapshot

    Hdr->Magic          = kVizTileMagic;
    Hdr->Version        = kVizTileVersion;
    Hdr->RankId         = Tile.RankId;
    Hdr->RankCount      = Tile.RankCount;
    Hdr->Px             = Tile.Px;
    Hdr->Py             = Tile.Py;
    Hdr->TileX          = Tile.TileX;
    Hdr->TileY          = Tile.TileY;
    Hdr->GlobalNx       = Tile.GlobalNx;
    Hdr->GlobalNy       = Tile.GlobalNy;
    Hdr->LocalNx        = Tile.LocalNx;
    Hdr->LocalNy        = Tile.LocalNy;
    Hdr->GlobalX0       = Tile.GlobalX0;
    Hdr->GlobalY0       = Tile.GlobalY0;
    Hdr->Step           = Step;
    Hdr->WorkersPerRank = Tile.WorkersPerRank;
    Hdr->ElapsedUs      = ElapsedUs;
    Hdr->TileKe         = KeSum;
    Hdr->TileEnstrophy  = EnsSum;

    char     FilePath[384] = {}; // Formatted output file path <VizDir>/tile_r<Rank>_s<Step>.bin
    uint32_t Pos           = 0U; // Path write cursor

    AppendLit(FilePath, &Pos, sizeof(FilePath), VizDir);

    if (Pos > 0U && FilePath[Pos - 1U] != '/' && FilePath[Pos - 1U] != '\\')
    {
        AppendLit(FilePath, &Pos, sizeof(FilePath), "/");
    }

    AppendLit(FilePath, &Pos, sizeof(FilePath), "tile_r");
    AppendDec(FilePath, &Pos, sizeof(FilePath), Tile.RankId);
    AppendLit(FilePath, &Pos, sizeof(FilePath), "_s");
    AppendDec(FilePath, &Pos, sizeof(FilePath), Step);
    AppendLit(FilePath, &Pos, sizeof(FilePath), ".bin");

    bool Ok = OsAPI::WriteBinaryFile(FilePath, g_VizScratchBuf, TotalBytes); // True if binary snapshot wrote cleanly

    __atomic_clear(&g_VizLock, __ATOMIC_RELEASE);

    return Ok;
}
} // namespace Kolmogorov

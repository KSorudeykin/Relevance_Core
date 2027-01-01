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
// Architectural Layer: Zero-CRT Binary Tile Snapshot Header & Exporter
// Purpose: Defines the binary tile snapshot layout written by every cluster rank for global C++ stitching and rendering.

#ifndef KOLMOGOROV_VIZ_EXPORT_HPP
#define KOLMOGOROV_VIZ_EXPORT_HPP

#include <stdint.h>

namespace Kolmogorov
{
constexpr uint32_t kVizTileMagic   = 0x4B56495AU; // Magic header ("KVIZ") validating binary tile snapshot files
constexpr uint32_t kVizTileVersion = 1U;          // Binary tile snapshot schema version (1)

// Binary file header written at offset 0 of every per-rank tile snapshot (tile_r<R>_s<S>.bin)
struct VizTileHeader
{
    uint32_t Magic;          // Magic cookie (kVizTileMagic = 0x4B56495A)
    uint32_t Version;        // Schema version (kVizTileVersion = 1)
    uint32_t RankId;         // Zero-based distributed cluster rank identifier
    uint32_t RankCount;      // Total rank count across the distributed cluster
    uint32_t Px;             // 2D Cartesian grid width in ranks (Px)
    uint32_t Py;             // 2D Cartesian grid height in ranks (Py)
    uint32_t TileX;          // Zero-based X tile coordinate of this rank
    uint32_t TileY;          // Zero-based Y tile coordinate of this rank
    uint32_t GlobalNx;       // Global domain width in grid cells
    uint32_t GlobalNy;       // Global domain height in grid cells
    uint32_t LocalNx;        // Interior cell width of this rank 2D tile
    uint32_t LocalNy;        // Interior cell height of this rank 2D tile
    uint32_t GlobalX0;       // Global X grid cell offset of this tile bottom-left corner
    uint32_t GlobalY0;       // Global Y grid cell offset of this tile bottom-left corner
    uint32_t Step;           // Simulation time step index at which this snapshot was captured
    uint32_t WorkersPerRank; // Active intra-rank worker threads on this node
    uint64_t ElapsedUs;      // Monotonic elapsed microseconds since solver start
    double   TileKe;         // Tile-integrated kinetic energy at this snapshot
    double   TileEnstrophy;  // Tile-integrated enstrophy at this snapshot
    // Followed immediately by 5 contiguous float arrays of length (LocalNx * LocalNy) each:
    //   float U[LocalNx * LocalNy]
    //   float V[LocalNx * LocalNy]
    //   float P[LocalNx * LocalNy]
    //   float Div[LocalNx * LocalNy]
    //   float Omega[LocalNx * LocalNy]
};
} // namespace Kolmogorov

#endif

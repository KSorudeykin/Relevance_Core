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
// Architectural Layer: Multi-Node Binary Tile Collector & Global Domain Stitcher
// Purpose: Reads tile_r<Rank>_s<Step>.bin from every Azure node, verifies completeness, and stitches global grids.

#include "VizRender.hpp"
#include "KolmogorovVizExport.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>

namespace fs = std::filesystem;

namespace KolmogorovViz
{
//---------------------------------
// Loads all per-rank binary tile files from TilesDir and stitches them into global frames
bool LoadAndStitchAllFrames(const std::string& TilesDir, std::vector<GlobalFrame>* OutFrames)
{
    if (OutFrames == nullptr || !fs::exists(TilesDir))
    {
        return false;
    }

    std::map<uint32_t, std::vector<fs::path>> FilesByStep; // Tile file paths grouped by simulation step index

    for (const auto& Entry : fs::directory_iterator(TilesDir))
    {
        if (!Entry.is_regular_file())
        {
            continue;
        }

        std::string Name = Entry.path().filename().string(); // Filename matching tile_r<R>_s<S>.bin

        uint32_t RankId = 0; // Parsed rank ID from filename
        uint32_t Step   = 0; // Parsed step index from filename

        if (std::sscanf(Name.c_str(), "tile_r%u_s%u.bin", &RankId, &Step) == 2)
        {
            FilesByStep[Step].push_back(Entry.path());
        }
    }

    if (FilesByStep.empty())
    {
        std::cerr << "[VizStitcher] Error: No tile_r*_s*.bin files found in '" << TilesDir << "'.\n";

        return false;
    }

    OutFrames->clear();

    for (const auto& Pair : FilesByStep)
    {
        uint32_t Step = Pair.first; // Current snapshot step index

        const std::vector<fs::path>& Paths = Pair.second; // Tile files belonging to Step

        GlobalFrame Frame = {}; // Stitched global frame assembled from all ranks

        Frame.Step = Step;

        uint32_t ExpectedRanks = 0; // Total cluster rank count read from first tile header
        uint32_t LoadedRanks   = 0; // Number of valid rank tiles stitched for this step

        for (const fs::path& FilePath : Paths)
        {
            std::ifstream In(FilePath, std::ios::binary); // Binary input stream reading per-rank snapshot

            if (!In)
            {
                std::cerr << "[VizStitcher] Failed to open " << FilePath << "\n";

                return false;
            }

            Kolmogorov::VizTileHeader Hdr = {}; // Binary snapshot header

            In.read(reinterpret_cast<char*>(&Hdr), sizeof(Hdr));

            if (!In || Hdr.Magic != Kolmogorov::kVizTileMagic || Hdr.Version != Kolmogorov::kVizTileVersion)
            {
                std::cerr << "[VizStitcher] Invalid tile header in " << FilePath << "\n";

                return false;
            }

            size_t CellCount = static_cast<size_t>(Hdr.LocalNx) * static_cast<size_t>(Hdr.LocalNy); // Tile cell count

            if (ExpectedRanks == 0)
            {
                ExpectedRanks     = Hdr.RankCount;
                Frame.GlobalNx    = Hdr.GlobalNx;
                Frame.GlobalNy    = Hdr.GlobalNy;
                Frame.Px          = Hdr.Px;
                Frame.Py          = Hdr.Py;
                size_t GlobalSize = static_cast<size_t>(Hdr.GlobalNx) * static_cast<size_t>(Hdr.GlobalNy); // Global cells

                Frame.U.assign(GlobalSize, 0.0f);
                Frame.V.assign(GlobalSize, 0.0f);
                Frame.P.assign(GlobalSize, 0.0f);
                Frame.Div.assign(GlobalSize, 0.0f);
                Frame.Omega.assign(GlobalSize, 0.0f);
                Frame.RankElapsedUs.assign(ExpectedRanks, 0ULL);
            }

            std::vector<float> PlaneBuf(5ULL * CellCount); // Contiguous 5-plane float payload buffer

            In.read(reinterpret_cast<char*>(PlaneBuf.data()), static_cast<std::streamsize>(PlaneBuf.size() * sizeof(float)));

            if (!In)
            {
                std::cerr << "[VizStitcher] Truncated tile payload in " << FilePath << "\n";

                return false;
            }

            const float* SrcU     = PlaneBuf.data();                   // Source tile U velocity plane
            const float* SrcV     = SrcU + CellCount;                  // Source tile V velocity plane
            const float* SrcP     = SrcV + CellCount;                  // Source tile Pressure P plane
            const float* SrcDiv   = SrcP + CellCount;                  // Source tile Divergence plane
            const float* SrcOmega = SrcDiv + CellCount;                // Source tile Vorticity Omega plane

            for (uint32_t j = 0; j < Hdr.LocalNy; j++)
            {
                uint32_t gy = Hdr.GlobalY0 + j; // Global Y cell coordinate

                for (uint32_t i = 0; i < Hdr.LocalNx; i++)
                {
                    uint32_t gx   = Hdr.GlobalX0 + i;                                     // Global X cell coordinate
                    size_t   srcI = (static_cast<size_t>(j) * Hdr.LocalNx) + i;           // Tile-local index
                    size_t   dstI = (static_cast<size_t>(gy) * Frame.GlobalNx) + gx;      // Global stitched index

                    Frame.U[dstI]     = SrcU[srcI];
                    Frame.V[dstI]     = SrcV[srcI];
                    Frame.P[dstI]     = SrcP[srcI];
                    Frame.Div[dstI]   = SrcDiv[srcI];
                    Frame.Omega[dstI] = SrcOmega[srcI];
                }
            }

            Frame.GlobalKe        += Hdr.TileKe;
            Frame.GlobalEnstrophy += Hdr.TileEnstrophy;

            if (Hdr.RankId < ExpectedRanks)
            {
                Frame.RankElapsedUs[Hdr.RankId] = Hdr.ElapsedUs;
            }

            LoadedRanks++;
        }

        if (LoadedRanks != ExpectedRanks)
        {
            std::cerr << "[VizStitcher] Incomplete frame at Step " << Step << ": got " << LoadedRanks << " / " << ExpectedRanks
                      << " ranks.\n";

            return false;
        }

        OutFrames->push_back(std::move(Frame));
    }

    std::cout << "[VizStitcher] Stitched " << OutFrames->size() << " global frame(s) (" << (*OutFrames)[0].GlobalNx << "x"
              << (*OutFrames)[0].GlobalNy << ") from " << (*OutFrames)[0].Px << "x" << (*OutFrames)[0].Py << " nodes.\n";

    return true;
}
} // namespace KolmogorovViz

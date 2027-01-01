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
// Architectural Layer: C++20 Multi-Node Tile Stitcher & Native BMP/GIF89a Renderer
// Purpose: Declares global frame buffers, colormaps, BMP/GIF89a writers, and all 4 visualization renderers.

#ifndef VIZ_RENDER_HPP
#define VIZ_RENDER_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace KolmogorovViz
{
// 24-bit RGB pixel triplet
struct RgbColor
{
    uint8_t R; // Red channel intensity (0..255)
    uint8_t G; // Green channel intensity (0..255)
    uint8_t B; // Blue channel intensity (0..255)
};

// Stitched global 2D domain fields and per-rank metrics for a single simulation step
struct GlobalFrame
{
    uint32_t              Step;            // Simulation time step index for this stitched frame
    uint32_t              GlobalNx;        // Global domain width in grid cells
    uint32_t              GlobalNy;        // Global domain height in grid cells
    uint32_t              Px;              // 2D Cartesian rank grid width
    uint32_t              Py;              // 2D Cartesian rank grid height
    double                GlobalKe;        // Total kinetic energy summed across all ranks
    double                GlobalEnstrophy; // Total enstrophy summed across all ranks
    std::vector<float>    U;               // Stitched global horizontal velocity field (GlobalNx * GlobalNy)
    std::vector<float>    V;               // Stitched global vertical velocity field (GlobalNx * GlobalNy)
    std::vector<float>    P;               // Stitched global pressure field (GlobalNx * GlobalNy)
    std::vector<float>    Div;             // Stitched global divergence residual field (GlobalNx * GlobalNy)
    std::vector<float>    Omega;           // Stitched global scalar vorticity field (GlobalNx * GlobalNy)
    std::vector<uint64_t> RankElapsedUs;   // Per-rank elapsed microseconds at this snapshot
};

// Parsed CLI configuration for kolmogorov_viz
struct VizCliConfig
{
    std::string TilesDir; // Directory containing tile_r<Rank>_s<Step>.bin files from all nodes
    std::string OutDir;   // Output directory where .bmp and .gif visualizations are written
    std::string Mode;     // Visualization mode: all | vorticity | velocity | pressure | charts
    uint32_t    MaxDim;   // Maximum rendered image width/height in pixels (default 768)
    uint32_t    DelayCs;  // Animated GIF frame delay in centiseconds (default 12 = 120 ms)
};

bool LoadAndStitchAllFrames(const std::string& TilesDir, std::vector<GlobalFrame>* OutFrames);

bool WriteBmp24(const std::string& Path, uint32_t Width, uint32_t Height, const std::vector<RgbColor>& Pixels);

bool WriteAnimatedGif89a
(
    const std::string& Path,
    uint32_t Width,
    uint32_t Height,
    const std::vector<std::vector<RgbColor>>& Frames,
    uint16_t DelayCentiseconds
);

RgbColor MapDivergingBlueWhiteRed(double T);

RgbColor MapInfernoHeat(double T);

void RenderVorticitySuite(const std::vector<GlobalFrame>& Frames, const VizCliConfig& Cfg);

void RenderVelocitySuite(const std::vector<GlobalFrame>& Frames, const VizCliConfig& Cfg);

void RenderPressureDivSuite(const std::vector<GlobalFrame>& Frames, const VizCliConfig& Cfg);

void RenderScalingCharts(const std::vector<GlobalFrame>& Frames, const VizCliConfig& Cfg);
} // namespace KolmogorovViz

#endif

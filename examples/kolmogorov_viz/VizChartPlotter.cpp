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
// Architectural Layer: Time-Series & Multi-Node Scaling Chart Renderer
// Purpose: Renders animated GIF89a & final BMP charts of Kinetic Energy, Enstrophy, and per-rank wall-clock balance.

#include "VizRender.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>

namespace
{
//---------------------------------
// Draws a crisp line segment using Bresenham's algorithm onto a 2D RGB canvas
void DrawLine(std::vector<KolmogorovViz::RgbColor>* Canvas, uint32_t W, uint32_t H, int32_t X0, int32_t Y0, int32_t X1, int32_t Y1,
              KolmogorovViz::RgbColor Col)
{
    int32_t dx  = std::abs(X1 - X0);  // Horizontal delta
    int32_t sx  = (X0 < X1) ? 1 : -1; // Horizontal step direction
    int32_t dy  = -std::abs(Y1 - Y0); // Negative vertical delta
    int32_t sy  = (Y0 < Y1) ? 1 : -1; // Vertical step direction
    int32_t err = dx + dy;            // Bresenham error accumulator

    while (true)
    {
        if (X0 >= 0 && X0 < static_cast<int32_t>(W) && Y0 >= 0 && Y0 < static_cast<int32_t>(H))
        {
            (*Canvas)[static_cast<size_t>(Y0) * W + static_cast<size_t>(X0)] = Col;
        }

        if (X0 == X1 && Y0 == Y1)
        {
            break;
        }

        int32_t e2 = 2 * err; // Doubled error term

        if (e2 >= dy)
        {
            err += dy;
            X0  += sx;
        }

        if (e2 <= dx)
        {
            err += dx;
            Y0  += sy;
        }
    }
}

//---------------------------------
// Fills an axis-aligned rectangle onto a 2D RGB canvas
void FillRect(std::vector<KolmogorovViz::RgbColor>* Canvas, uint32_t W, uint32_t H, uint32_t X0, uint32_t Y0, uint32_t Rw, uint32_t Rh,
              KolmogorovViz::RgbColor Col)
{
    for (uint32_t y = Y0; y < std::min(H, Y0 + Rh); y++)
    {
        for (uint32_t x = X0; x < std::min(W, X0 + Rw); x++)
        {
            (*Canvas)[static_cast<size_t>(y) * W + x] = Col;
        }
    }
}
} // namespace

namespace KolmogorovViz
{
//---------------------------------
// 4. Renders Animated & Final Time-Series (KE + Enstrophy) & Per-Node Scaling Balance Charts
void RenderScalingCharts(const std::vector<GlobalFrame>& Frames, const VizCliConfig& Cfg)
{
    constexpr uint32_t W = 960U; // Chart canvas width in pixels
    constexpr uint32_t H = 540U; // Chart canvas height in pixels

    double   MaxKe     = 1e-9; // Peak Global Kinetic Energy across all frames
    double   MaxEns    = 1e-9; // Peak Global Enstrophy across all frames
    uint64_t MaxRankUs = 1ULL; // Peak per-rank elapsed microseconds at final frame

    for (const auto& F : Frames)
    {
        MaxKe  = std::max(MaxKe, F.GlobalKe);
        MaxEns = std::max(MaxEns, F.GlobalEnstrophy);

        for (uint64_t us : F.RankElapsedUs)
        {
            MaxRankUs = std::max(MaxRankUs, us);
        }
    }

    uint32_t Lx0 = 50U;  // Left plot X origin
    uint32_t Ly0 = 40U;  // Left plot Y top
    uint32_t Lw  = 410U; // Left plot width
    uint32_t Lh  = 450U; // Left plot height

    uint32_t Rx0 = 500U; // Right plot X origin
    uint32_t Ry0 = 40U;  // Right plot Y top
    uint32_t Rw  = 410U; // Right plot width
    uint32_t Rh  = 450U; // Right plot height

    std::vector<std::vector<RgbColor>> AnimFrames; // Sequence of progressive chart frames

    for (size_t EndIdx = 0; EndIdx < Frames.size(); EndIdx++)
    {
        std::vector<RgbColor> Canvas(static_cast<size_t>(W) * H, {18, 22, 30}); // Dark slate chart background

        FillRect(&Canvas, W, H, Lx0, Ly0, Lw, Lh, {28, 34, 46});
        FillRect(&Canvas, W, H, Rx0, Ry0, Rw, Rh, {28, 34, 46});

        if (Frames.size() >= 2ULL)
        {
            for (size_t k = 1; k <= EndIdx; k++)
            {
                int32_t x0 = static_cast<int32_t>(Lx0 + ((k - 1ULL) * (Lw - 20U)) / (Frames.size() - 1ULL) + 10U);
                int32_t x1 = static_cast<int32_t>(Lx0 + (k * (Lw - 20U)) / (Frames.size() - 1ULL) + 10U);

                int32_t keY0 = static_cast<int32_t>(Ly0 + Lh - 15U - (Frames[k - 1ULL].GlobalKe / MaxKe) * (Lh - 30U));
                int32_t keY1 = static_cast<int32_t>(Ly0 + Lh - 15U - (Frames[k].GlobalKe / MaxKe) * (Lh - 30U));

                int32_t enY0 = static_cast<int32_t>(Ly0 + Lh - 15U - (Frames[k - 1ULL].GlobalEnstrophy / MaxEns) * (Lh - 30U));
                int32_t enY1 = static_cast<int32_t>(Ly0 + Lh - 15U - (Frames[k].GlobalEnstrophy / MaxEns) * (Lh - 30U));

                DrawLine(&Canvas, W, H, x0, keY0, x1, keY1, {56, 189, 248});
                DrawLine(&Canvas, W, H, x0, enY0, x1, enY1, {250, 204, 21});
            }
        }

        const std::vector<uint64_t>& RankTimes = Frames[EndIdx].RankElapsedUs; // Elapsed time per rank at frame EndIdx

        uint32_t NumRanks = static_cast<uint32_t>(RankTimes.size()); // Total rank bars drawn

        if (NumRanks > 0U)
        {
            uint32_t SlotW = std::max(4U, (Rw - 20U) / NumRanks); // Horizontal width per rank bar

            for (uint32_t r = 0; r < NumRanks; r++)
            {
                uint32_t barH = static_cast<uint32_t>((static_cast<double>(RankTimes[r]) / MaxRankUs) * (Rh - 30U)); // Bar height
                uint32_t bx   = Rx0 + 10U + (r * SlotW);                                                              // Bar X left
                uint32_t by   = Ry0 + Rh - 15U - barH;                                                                // Bar Y top

                FillRect(&Canvas, W, H, bx, by, std::max(2U, SlotW - 2U), barH, {52, 211, 153});
            }
        }

        AnimFrames.push_back(std::move(Canvas));
    }

    WriteBmp24(Cfg.OutDir + "/scaling_charts_final.bmp", W, H, AnimFrames.back());
    WriteAnimatedGif89a(Cfg.OutDir + "/scaling_charts.gif", W, H, AnimFrames, static_cast<uint16_t>(Cfg.DelayCs));

    std::cout << "[VizPlotter] Rendered scaling_charts_final.bmp & scaling_charts.gif (" << W << "x" << H << ")\n";
}
} // namespace KolmogorovViz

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
// Architectural Layer: 2D Spatial Field Plotters (Vorticity, Velocity+Quiver, Pressure+Divergence)
// Purpose: Renders animated GIF89a & final BMP spatial maps across stitched multi-node 2D Cartesian frames.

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
// Computes downsampled output dimensions capped at MaxDim
void ComputeScaledDims(uint32_t SrcW, uint32_t SrcH, uint32_t MaxDim, uint32_t* OutW, uint32_t* OutH)
{
    uint32_t Dom = std::max(SrcW, SrcH); // Dominant grid axis

    if (Dom <= MaxDim)
    {
        *OutW = SrcW;
        *OutH = SrcH;

        return;
    }

    *OutW = std::max(16U, (SrcW * MaxDim) / Dom);
    *OutH = std::max(16U, (SrcH * MaxDim) / Dom);
}
} // namespace

namespace KolmogorovViz
{
//---------------------------------
// 1. Renders animated & final-step 2D Scalar Vorticity (omega = dv/dx - du/dy)
void RenderVorticitySuite(const std::vector<GlobalFrame>& Frames, const VizCliConfig& Cfg)
{
    uint32_t W = 0; // Scaled output image width
    uint32_t H = 0; // Scaled output image height

    ComputeScaledDims(Frames[0].GlobalNx, Frames[0].GlobalNy, Cfg.MaxDim, &W, &H);

    double MaxAbsOmega = 1e-6; // Global peak vorticity magnitude across all frames

    for (const auto& F : Frames)
    {
        for (float val : F.Omega)
        {
            MaxAbsOmega = std::max(MaxAbsOmega, static_cast<double>(std::fabs(val)));
        }
    }

    std::vector<std::vector<RgbColor>> AnimFrames; // Sequence of colormapped vorticity frames

    for (const auto& F : Frames)
    {
        std::vector<RgbColor> Img(static_cast<size_t>(W) * H); // Rendered RGB pixel buffer

        for (uint32_t y = 0; y < H; y++)
        {
            uint32_t sy = ((H - 1U - y) * F.GlobalNy) / H; // Flipped global Y row index

            for (uint32_t x = 0; x < W; x++)
            {
                uint32_t sx  = (x * F.GlobalNx) / W;                                                    // Source global X index
                double   val = static_cast<double>(F.Omega[static_cast<size_t>(sy) * F.GlobalNx + sx]); // Sampled vorticity

                Img[static_cast<size_t>(y) * W + x] = MapDivergingBlueWhiteRed(val / MaxAbsOmega);
            }
        }

        AnimFrames.push_back(std::move(Img));
    }

    WriteBmp24(Cfg.OutDir + "/vorticity_final.bmp", W, H, AnimFrames.back());
    WriteAnimatedGif89a(Cfg.OutDir + "/vorticity.gif", W, H, AnimFrames, static_cast<uint16_t>(Cfg.DelayCs));

    std::cout << "[VizPlotter] Rendered vorticity_final.bmp & vorticity.gif (" << W << "x" << H << ")\n";
}


//---------------------------------
// 2. Renders animated & final-step Velocity Speed Heatmap + Quiver Arrows
void RenderVelocitySuite(const std::vector<GlobalFrame>& Frames, const VizCliConfig& Cfg)
{
    uint32_t W = 0; // Scaled output image width
    uint32_t H = 0; // Scaled output image height

    ComputeScaledDims(Frames[0].GlobalNx, Frames[0].GlobalNy, Cfg.MaxDim, &W, &H);

    double MaxSpeed = 1e-6; // Global peak velocity magnitude across all frames

    for (const auto& F : Frames)
    {
        for (size_t i = 0; i < F.U.size(); i++)
        {
            double spd = std::hypot(static_cast<double>(F.U[i]), static_cast<double>(F.V[i])); // Local velocity magnitude

            MaxSpeed = std::max(MaxSpeed, spd);
        }
    }

    std::vector<std::vector<RgbColor>> AnimFrames; // Sequence of speed + quiver frames

    for (const auto& F : Frames)
    {
        std::vector<RgbColor> Img(static_cast<size_t>(W) * H); // Rendered RGB pixel buffer

        for (uint32_t y = 0; y < H; y++)
        {
            uint32_t sy = ((H - 1U - y) * F.GlobalNy) / H; // Source global Y index

            for (uint32_t x = 0; x < W; x++)
            {
                uint32_t sx  = (x * F.GlobalNx) / W;                                                    // Source global X index
                size_t   idx = static_cast<size_t>(sy) * F.GlobalNx + sx;                               // Source cell index
                double   spd = std::hypot(static_cast<double>(F.U[idx]), static_cast<double>(F.V[idx])); // Speed magnitude

                Img[static_cast<size_t>(y) * W + x] = MapInfernoHeat(spd / MaxSpeed);
            }
        }

        uint32_t Stride = std::max(16U, W / 24U); // Pixel spacing between quiver velocity arrows

        for (uint32_t y = Stride / 2U; y < H; y += Stride)
        {
            uint32_t sy = ((H - 1U - y) * F.GlobalNy) / H; // Source global Y index

            for (uint32_t x = Stride / 2U; x < W; x += Stride)
            {
                uint32_t sx  = (x * F.GlobalNx) / W;                      // Source global X index
                size_t   idx = static_cast<size_t>(sy) * F.GlobalNx + sx; // Source cell index

                int32_t dx = static_cast<int32_t>((static_cast<double>(F.U[idx]) / MaxSpeed) * (Stride * 0.65)); // Arrow X delta
                int32_t dy = static_cast<int32_t>(-(static_cast<double>(F.V[idx]) / MaxSpeed) * (Stride * 0.65)); // Arrow Y delta

                DrawLine(&Img, W, H, static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(x) + dx,
                         static_cast<int32_t>(y) + dy, {255, 255, 255});
            }
        }

        AnimFrames.push_back(std::move(Img));
    }

    WriteBmp24(Cfg.OutDir + "/velocity_final.bmp", W, H, AnimFrames.back());
    WriteAnimatedGif89a(Cfg.OutDir + "/velocity.gif", W, H, AnimFrames, static_cast<uint16_t>(Cfg.DelayCs));

    std::cout << "[VizPlotter] Rendered velocity_final.bmp & velocity.gif (" << W << "x" << H << ")\n";
}


//---------------------------------
// 3. Renders side-by-side Pressure P (left) & Divergence Residual Div (right) with tile grid overlay
void RenderPressureDivSuite(const std::vector<GlobalFrame>& Frames, const VizCliConfig& Cfg)
{
    uint32_t HalfW = 0; // Width of each side-by-side panel
    uint32_t H     = 0; // Height of each panel

    ComputeScaledDims(Frames[0].GlobalNx, Frames[0].GlobalNy, Cfg.MaxDim / 2U, &HalfW, &H);

    uint32_t TotalW = HalfW * 2U; // Combined side-by-side canvas width

    double MaxAbsP   = 1e-6; // Peak pressure magnitude across frames
    double MaxAbsDiv = 1e-6; // Peak divergence residual magnitude across frames

    for (const auto& F : Frames)
    {
        for (float p : F.P)
        {
            MaxAbsP = std::max(MaxAbsP, static_cast<double>(std::fabs(p)));
        }

        for (float d : F.Div)
        {
            MaxAbsDiv = std::max(MaxAbsDiv, static_cast<double>(std::fabs(d)));
        }
    }

    std::vector<std::vector<RgbColor>> AnimFrames; // Side-by-side Pressure + Divergence animation frames

    for (const auto& F : Frames)
    {
        std::vector<RgbColor> Img(static_cast<size_t>(TotalW) * H); // Combined side-by-side pixel buffer

        for (uint32_t y = 0; y < H; y++)
        {
            uint32_t sy = ((H - 1U - y) * F.GlobalNy) / H; // Source global Y index

            for (uint32_t x = 0; x < HalfW; x++)
            {
                uint32_t sx  = (x * F.GlobalNx) / HalfW;                  // Source global X index
                size_t   idx = static_cast<size_t>(sy) * F.GlobalNx + sx; // Source cell index

                Img[static_cast<size_t>(y) * TotalW + x]         = MapDivergingBlueWhiteRed(F.P[idx] / MaxAbsP);
                Img[static_cast<size_t>(y) * TotalW + HalfW + x] = MapInfernoHeat(std::fabs(F.Div[idx]) / MaxAbsDiv);
            }
        }

        for (uint32_t tx = 1; tx < F.Px; tx++)
        {
            uint32_t bx = HalfW + (tx * HalfW) / F.Px; // Tile boundary X coordinate

            DrawLine(&Img, TotalW, H, static_cast<int32_t>(bx), 0, static_cast<int32_t>(bx), static_cast<int32_t>(H - 1U), {40, 220, 220});
        }

        for (uint32_t ty = 1; ty < F.Py; ty++)
        {
            uint32_t by = (ty * H) / F.Py; // Tile boundary Y coordinate

            DrawLine(&Img, TotalW, H, static_cast<int32_t>(HalfW), static_cast<int32_t>(by), static_cast<int32_t>(TotalW - 1U),
                     static_cast<int32_t>(by), {40, 220, 220});
        }

        AnimFrames.push_back(std::move(Img));
    }

    WriteBmp24(Cfg.OutDir + "/pressure_div_final.bmp", TotalW, H, AnimFrames.back());
    WriteAnimatedGif89a(Cfg.OutDir + "/pressure_div.gif", TotalW, H, AnimFrames, static_cast<uint16_t>(Cfg.DelayCs));

    std::cout << "[VizPlotter] Rendered pressure_div_final.bmp & pressure_div.gif (" << TotalW << "x" << H << ")\n";
}
} // namespace KolmogorovViz
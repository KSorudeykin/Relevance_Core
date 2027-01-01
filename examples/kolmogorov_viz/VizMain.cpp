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
// Architectural Layer: Standalone C++20 Multi-Node Visualization CLI Entry Point
// Purpose: Parses --tiles-dir, --out-dir, --mode, --max-dim, --delay-cs and invokes the native C++ renderers.

#include "VizRender.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;

namespace
{
//---------------------------------
// Parses CLI flags into VizCliConfig
bool ParseArgs(int Argc, char** Argv, KolmogorovViz::VizCliConfig* OutCfg)
{
    OutCfg->TilesDir = "build/viz_tiles";
    OutCfg->OutDir   = "build/viz_out";
    OutCfg->Mode     = "all";
    OutCfg->MaxDim   = 768U;
    OutCfg->DelayCs  = 12U;

    for (int i = 1; i < Argc; i++)
    {
        const char* Arg = Argv[i]; // Current CLI argument token

        if (std::strncmp(Arg, "--tiles-dir=", 12) == 0)
        {
            OutCfg->TilesDir = Arg + 12;
        }

        else if (std::strncmp(Arg, "--out-dir=", 10) == 0)
        {
            OutCfg->OutDir = Arg + 10;
        }

        else if (std::strncmp(Arg, "--mode=", 7) == 0)
        {
            OutCfg->Mode = Arg + 7;
        }

        else if (std::strncmp(Arg, "--max-dim=", 10) == 0)
        {
            OutCfg->MaxDim = static_cast<uint32_t>(std::strtoul(Arg + 10, nullptr, 10));
        }

        else if (std::strncmp(Arg, "--delay-cs=", 11) == 0)
        {
            OutCfg->DelayCs = static_cast<uint32_t>(std::strtoul(Arg + 11, nullptr, 10));
        }
        else
        {
            std::cerr << "Unknown option: " << Arg << "\n";

            return false;
        }
    }

    return true;
}
} // namespace

//---------------------------------
// Host C++20 entry point stitching multi-node tiles and generating BMP + GIF89a visualizations
int main(int Argc, char** Argv)
{
    KolmogorovViz::VizCliConfig Cfg = {}; // Parsed visualization renderer configuration

    if (!ParseArgs(Argc, Argv, &Cfg))
    {
        return 1;
    }

    std::vector<KolmogorovViz::GlobalFrame> Frames; // Stitched global frames across all checkpoint steps

    if (!KolmogorovViz::LoadAndStitchAllFrames(Cfg.TilesDir, &Frames))
    {
        return 2;
    }

    fs::create_directories(Cfg.OutDir);

    if (Cfg.Mode == "all" || Cfg.Mode == "vorticity")
    {
        KolmogorovViz::RenderVorticitySuite(Frames, Cfg);
    }

    if (Cfg.Mode == "all" || Cfg.Mode == "velocity")
    {
        KolmogorovViz::RenderVelocitySuite(Frames, Cfg);
    }

    if (Cfg.Mode == "all" || Cfg.Mode == "pressure")
    {
        KolmogorovViz::RenderPressureDivSuite(Frames, Cfg);
    }

    if (Cfg.Mode == "all" || Cfg.Mode == "charts")
    {
        KolmogorovViz::RenderScalingCharts(Frames, Cfg);
    }

    std::cout << "[KolmogorovViz] Completed mode='" << Cfg.Mode << "' -> " << Cfg.OutDir << "\n";

    return 0;
}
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
// Architectural Layer: Scientific Colormaps & Uncompressed 24-Bit BMP Encoder
// Purpose: Maps scalar fields to RGB colormaps and writes top-down 24-bit BMP files without external dependencies.

#include "VizRender.hpp"

#include <fstream>

namespace
{
//---------------------------------
// Clamps floating-point parameter T into [0.0, 1.0]
inline double Clamp01(double T)
{
    return (T < 0.0) ? 0.0 : ((T > 1.0) ? 1.0 : T);
}


//---------------------------------
// Linearly interpolates between two RGB colors
inline KolmogorovViz::RgbColor LerpRgb(KolmogorovViz::RgbColor A, KolmogorovViz::RgbColor B, double T)
{
    double u = Clamp01(T); // Clamped interpolation factor [0, 1]

    return {static_cast<uint8_t>(A.R + u * (B.R - A.R)), static_cast<uint8_t>(A.G + u * (B.G - A.G)),
            static_cast<uint8_t>(A.B + u * (B.B - A.B))};
}


//---------------------------------
// Appends a little-endian 16-bit unsigned integer to byte vector
inline void PutLe16(std::vector<uint8_t>* Out, uint16_t Val)
{
    Out->push_back(static_cast<uint8_t>(Val & 0xFFU));
    Out->push_back(static_cast<uint8_t>((Val >> 8) & 0xFFU));
}


//---------------------------------
// Appends a little-endian 32-bit unsigned integer to byte vector
inline void PutLe32(std::vector<uint8_t>* Out, uint32_t Val)
{
    Out->push_back(static_cast<uint8_t>(Val & 0xFFU));
    Out->push_back(static_cast<uint8_t>((Val >> 8) & 0xFFU));
    Out->push_back(static_cast<uint8_t>((Val >> 16) & 0xFFU));
    Out->push_back(static_cast<uint8_t>((Val >> 24) & 0xFFU));
}
} // namespace

namespace KolmogorovViz
{
//---------------------------------
// Maps normalized [-1, +1] signed scalar onto a diverging Blue-White-Red scientific colormap
RgbColor MapDivergingBlueWhiteRed(double T)
{
    double u = (T < -1.0) ? -1.0 : ((T > 1.0) ? 1.0 : T); // Clamped signed scalar [-1, +1]

    if (u < 0.0)
    {
        return LerpRgb({18, 52, 168}, {248, 250, 255}, u + 1.0);
    }

    return LerpRgb({248, 250, 255}, {196, 24, 32}, u);
}


//---------------------------------
// Maps normalized [0, 1] scalar intensity onto a dark-purple -> orange -> yellow heat colormap
RgbColor MapInfernoHeat(double T)
{
    double u = Clamp01(T); // Clamped normalized intensity [0, 1]

    if (u < 0.33)
    {
        return LerpRgb({15, 10, 45}, {140, 35, 110}, u / 0.33);
    }

    if (u < 0.67)
    {
        return LerpRgb({140, 35, 110}, {245, 135, 25}, (u - 0.33) / 0.34);
    }

    return LerpRgb({245, 135, 25}, {255, 252, 180}, (u - 0.67) / 0.33);
}


//---------------------------------
// Writes a standard 24-bit uncompressed BMP image file (top-down row order)
bool WriteBmp24(const std::string& Path, uint32_t Width, uint32_t Height, const std::vector<RgbColor>& Pixels)
{
    if (Width == 0 || Height == 0 || Pixels.size() < static_cast<size_t>(Width) * Height)
    {
        return false;
    }

    uint32_t RowBytes  = Width * 3U;                  // Unpadded RGB row byte count
    uint32_t PadBytes  = (4U - (RowBytes % 4U)) % 4U; // 4-byte BMP row alignment padding
    uint32_t Stride    = RowBytes + PadBytes;         // Padded BMP row stride in bytes
    uint32_t ImageSize = Stride * Height;             // Total pixel array byte size
    uint32_t FileSize  = 54U + ImageSize;             // Total BMP file size including 54-byte header

    std::vector<uint8_t> Buf; // Output BMP byte buffer

    Buf.reserve(FileSize);

    Buf.push_back('B');
    Buf.push_back('M');
    PutLe32(&Buf, FileSize);
    PutLe32(&Buf, 0U);
    PutLe32(&Buf, 54U);

    PutLe32(&Buf, 40U);
    PutLe32(&Buf, Width);
    PutLe32(&Buf, static_cast<uint32_t>(-static_cast<int32_t>(Height)));
    PutLe16(&Buf, 1U);
    PutLe16(&Buf, 24U);
    PutLe32(&Buf, 0U);
    PutLe32(&Buf, ImageSize);
    PutLe32(&Buf, 2835U);
    PutLe32(&Buf, 2835U);
    PutLe32(&Buf, 0U);
    PutLe32(&Buf, 0U);

    for (uint32_t y = 0; y < Height; y++)
    {
        for (uint32_t x = 0; x < Width; x++)
        {
            const RgbColor& C = Pixels[static_cast<size_t>(y) * Width + x]; // Source RGB pixel

            Buf.push_back(C.B);
            Buf.push_back(C.G);
            Buf.push_back(C.R);
        }

        for (uint32_t p = 0; p < PadBytes; p++)
        {
            Buf.push_back(0U);
        }
    }

    std::ofstream Out(Path, std::ios::binary); // Binary output file stream

    if (!Out)
    {
        return false;
    }

    Out.write(reinterpret_cast<const char*>(Buf.data()), static_cast<std::streamsize>(Buf.size()));

    return static_cast<bool>(Out);
}
} // namespace KolmogorovViz

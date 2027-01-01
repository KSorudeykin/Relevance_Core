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
// Architectural Layer: Native Animated GIF89a Multi-Frame Binary Encoder
// Purpose: Quantizes RGB frames onto a 216-color cube palette and writes looping GIF89a streams natively in C++20.

#include "VizRender.hpp"

#include <algorithm>
#include <fstream>

namespace
{
//---------------------------------
// Appends a little-endian 16-bit unsigned integer to byte vector
inline void PutLe16(std::vector<uint8_t>* Out, uint16_t Val)
{
    Out->push_back(static_cast<uint8_t>(Val & 0xFFU));
    Out->push_back(static_cast<uint8_t>((Val >> 8) & 0xFFU));
}


//---------------------------------
// Quantizes an RGB pixel to a 216-color 6x6x6 web-safe GIF palette index (0..215)
inline uint8_t QuantizeTo216Palette(KolmogorovViz::RgbColor C)
{
    uint32_t r = (static_cast<uint32_t>(C.R) * 5U + 127U) / 255U; // Red 6-level index (0..5)
    uint32_t g = (static_cast<uint32_t>(C.G) * 5U + 127U) / 255U; // Green 6-level index (0..5)
    uint32_t b = (static_cast<uint32_t>(C.B) * 5U + 127U) / 255U; // Blue 6-level index (0..5)

    return static_cast<uint8_t>((r * 36U) + (g * 6U) + b);
}


//---------------------------------
// Encodes indexed pixel bytes into uncompressed-code LZW sub-blocks for valid GIF89a streams
void EncodeGifLzwSubBlocks(const std::vector<uint8_t>& Indices, std::vector<uint8_t>* Out)
{
    constexpr uint8_t  kMinCodeSize = 8U;   // 8-bit minimum LZW code size for 256-entry palette
    constexpr uint16_t kClearCode   = 256U; // LZW clear code resetting dictionary
    constexpr uint16_t kEndCode     = 257U; // LZW end-of-information code

    Out->push_back(kMinCodeSize);

    std::vector<uint8_t> BitStream; // Packed 9-bit LZW code byte stream

    uint32_t BitBuf  = 0U; // Bit accumulator
    uint32_t BitCnt  = 0U; // Valid bits currently in BitBuf
    uint32_t DictCnt = 0U; // Codes emitted since last ClearCode

    auto PushCode9 = [&](uint16_t Code)
    {
        BitBuf |= (static_cast<uint32_t>(Code) << BitCnt);
        BitCnt += 9U;

        while (BitCnt >= 8U)
        {
            BitStream.push_back(static_cast<uint8_t>(BitBuf & 0xFFU));
            BitBuf >>= 8U;
            BitCnt  -= 8U;
        }
    };

    PushCode9(kClearCode);

    for (uint8_t Px : Indices)
    {
        PushCode9(Px);
        DictCnt++;

        if (DictCnt >= 240U)
        {
            PushCode9(kClearCode);
            DictCnt = 0U;
        }
    }

    PushCode9(kEndCode);

    if (BitCnt > 0U)
    {
        BitStream.push_back(static_cast<uint8_t>(BitBuf & 0xFFU));
    }

    size_t Pos = 0; // Cursor splitting BitStream into <= 255-byte GIF sub-blocks

    while (Pos < BitStream.size())
    {
        size_t Chunk = std::min<size_t>(255ULL, BitStream.size() - Pos); // Sub-block byte length (1..255)

        Out->push_back(static_cast<uint8_t>(Chunk));
        Out->insert(Out->end(), BitStream.begin() + static_cast<std::ptrdiff_t>(Pos),
                    BitStream.begin() + static_cast<std::ptrdiff_t>(Pos + Chunk));
        Pos += Chunk;
    }

    Out->push_back(0x00U);
}
} // namespace

namespace KolmogorovViz
{
//---------------------------------
// Writes a looping multi-frame animated GIF89a image natively without external libraries
bool WriteAnimatedGif89a
(
    const std::string& Path,
    uint32_t Width,
    uint32_t Height,
    const std::vector<std::vector<RgbColor>>& Frames,
    uint16_t DelayCentiseconds
)
{
    if (Width == 0 || Height == 0 || Frames.empty())
    {
        return false;
    }

    std::vector<uint8_t> Out; // Output GIF89a binary stream buffer

    const char* Header = "GIF89a"; // GIF89a signature

    Out.insert(Out.end(), Header, Header + 6);
    PutLe16(&Out, static_cast<uint16_t>(Width));
    PutLe16(&Out, static_cast<uint16_t>(Height));
    Out.push_back(0xF7U);
    Out.push_back(0x00U);
    Out.push_back(0x00U);

    for (uint32_t r = 0; r < 6U; r++)
    {
        for (uint32_t g = 0; g < 6U; g++)
        {
            for (uint32_t b = 0; b < 6U; b++)
            {
                Out.push_back(static_cast<uint8_t>(r * 51U));
                Out.push_back(static_cast<uint8_t>(g * 51U));
                Out.push_back(static_cast<uint8_t>(b * 51U));
            }
        }
    }

    for (uint32_t pad = 216U; pad < 256U; pad++)
    {
        uint8_t gray = static_cast<uint8_t>(((pad - 216U) * 255U) / 39U); // Grayscale ramp entry

        Out.push_back(gray);
        Out.push_back(gray);
        Out.push_back(gray);
    }

    const uint8_t LoopExt[] = {0x21, 0xFF, 0x0B, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 0x03, 0x01, 0x00, 0x00, 0x00};

    Out.insert(Out.end(), LoopExt, LoopExt + sizeof(LoopExt));

    std::vector<uint8_t> IndexedFrame(static_cast<size_t>(Width) * Height); // Quantized palette indices for one frame

    for (const auto& FramePixels : Frames)
    {
        Out.push_back(0x21U);
        Out.push_back(0xF9U);
        Out.push_back(0x04U);
        Out.push_back(0x00U);
        PutLe16(&Out, DelayCentiseconds);
        Out.push_back(0x00U);
        Out.push_back(0x00U);

        Out.push_back(0x2CU);
        PutLe16(&Out, 0U);
        PutLe16(&Out, 0U);
        PutLe16(&Out, static_cast<uint16_t>(Width));
        PutLe16(&Out, static_cast<uint16_t>(Height));
        Out.push_back(0x00U);

        for (size_t i = 0; i < IndexedFrame.size(); i++)
        {
            IndexedFrame[i] = QuantizeTo216Palette(FramePixels[i]);
        }

        EncodeGifLzwSubBlocks(IndexedFrame, &Out);
    }

    Out.push_back(0x3BU);

    std::ofstream File(Path, std::ios::binary); // Binary output file stream

    if (!File)
    {
        return false;
    }

    File.write(reinterpret_cast<const char*>(Out.data()), static_cast<std::streamsize>(Out.size()));

    return static_cast<bool>(File);
}
} // namespace KolmogorovViz

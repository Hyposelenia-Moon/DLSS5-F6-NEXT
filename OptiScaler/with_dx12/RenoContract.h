// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "RenoSettings.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <span>

namespace f6hdr::native
{
using Bytes = std::span<const unsigned char>;
enum class Slot : unsigned { DualLut, SingleLut, PlainLut, Bloom, Video, Marker, Unknown };
struct Entry { uint32_t gameCrc, offset, size; };
inline constexpr Entry table[] {
    {0x458BA966u, 0x74D20, 45464},
    {0xA54D6CD1u, 0x7FF70, 44984},
    {0xF609D63Cu, 0x8CF30, 42440},
    {0xF6765135u, 0x97510,   904},
    {0xAE711F61u, 0x8AF40,  8156},
};
inline constexpr unsigned SlotIndex(Slot s) { return static_cast<unsigned>(s); }
inline constexpr size_t ReferenceSize = 812032;
inline constexpr unsigned char ReferenceSha256[] {
    0xed,0x91,0x88,0x03,0x05,0x1e,0xa2,0x46,0xcc,0xa8,0xc6,0x93,0xee,0xb6,0xbf,0x42,
    0x7b,0x72,0xdd,0xa9,0x74,0x47,0x5f,0x54,0x50,0x4e,0x4b,0xee,0x2f,0x9f,0x1c,0x23
};

// RenoDX identifies the complete game DXBC by IEEE CRC-32. The shader in
// the add-on has a different CRC. GIMI's CRC32C is also a different key.
inline uint32_t ShaderCrc(Bytes code)
{
    static constexpr auto lut = [] {
        std::array<uint32_t, 256> values {};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit)
                c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0u);
            values[i] = c;
        }
        return values;
    }();
    uint32_t crc = ~0u;
    for (auto v : code) crc = (crc >> 8) ^ lut[(crc ^ v) & 255u];
    return ~crc;
}
inline Slot Identify(uint32_t hash, bool compute)
{
    if (!compute && (hash == 0x9836ACA7u || hash == 0x6D04DCD8u)) return Slot::Marker;
    for (unsigned i = compute ? 0u : 3u; i < (compute ? 3u : 5u); ++i)
        if (table[i].gameCrc == hash) return static_cast<Slot>(i);
    return Slot::Unknown;
}

// Original setting converter at RVA 0x9580. The two upper segments meet
// at 60 -> 1.03. A linear percentage would overdrive the reference values.
inline float HighlightGain(float value)
{
    if (value > 60.f) value = 51.5f + (value - 60.f) * .2125f;
    else if (value > 50.f) value = 50.f + (value - 50.f) * .15f;
    return value * .02f;
}

// b13 layout of the 0.2026.1012.0135 shader set. The host selects one
// complete bank, including LUT and scaling, before publishing any constants.
using Constants = std::array<float, 28>;
static_assert(sizeof(Constants) == 7 * 16);
inline Constants Encode(const RenoSettings& s, bool videoDetected)
{
    const bool filmic = s.ToneMapType == 2;
#define SELECT(name) (filmic ? s.SDRFilmic##name : s.name)
    const Constants result {
        s.ToneMapPeakNits, SELECT(ToneMapGameNits), s.ToneMapUINits,
        filmic ? 4.f : (s.ToneMapType == 1 ? 3.f : 0.f),
        SELECT(ColorGradeStrength) * .01f, SELECT(ColorGradeHueCorrection) * .01f,
        SELECT(ColorGradeSaturationCorrection) * .01f, SELECT(ColorGradeHueShift) * .01f,
        SELECT(ColorGradeExposure), HighlightGain(SELECT(ColorGradeHighlights)),
        SELECT(ColorGradeShadows) * .02f, SELECT(ColorGradeContrast) * .02f,
        SELECT(ColorGradeSaturation) * .02f, SELECT(ColorGradeHighlightSaturation) * .02f,
        SELECT(ColorGradeBlowout) * .01f, SELECT(ColorGradeContrastHighlights) * .01f,
        SELECT(ColorGradeContrastShadows) * .01f, SELECT(ColorGradeAdaptationContrast) * .01f,
        SELECT(ToneMapScaling), s.GammaCorrection,
        SELECT(LUTStrength) * .01f, s.NativeFilmicStrength * .01f, s.BloomStrengthV2 * .01f, s.SceneGammaCorrection,
        0.f, s.VideoAutoHDR, s.ToneMapVideoNits, videoDetected ? 1.f : 0.f
    };
#undef SELECT
    return result;
}
}

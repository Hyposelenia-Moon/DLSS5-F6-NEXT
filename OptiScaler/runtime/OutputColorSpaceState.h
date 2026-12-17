#pragma once
// Shared output-colour-space bookkeeping for both swapchain wrappers.
// The DX11-on-12 wrapper previously recorded SetColorSpace1 only on the hidden
// DX11 chain, so every reader (menu, FG constants) still saw SDR.
#include "../State.h"
#include <dxgi1_6.h>

namespace OutputColorSpaceState
{
inline void Update(DXGI_COLOR_SPACE_TYPE colorSpace) noexcept
{
    auto& state = State::Instance();
    OutputColorSpace info{};
    info.dxgiColorSpace = colorSpace;

    switch (colorSpace)
    {
    case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
        info.transfer = ColorTransfer::SRGB; info.primaries = ColorPrimaries::Rec709;
        info.range = ColorRange::Full; info.model = ColorModel::RGB; info.valid = true; break;
    case DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709:
        info.transfer = ColorTransfer::SRGB; info.primaries = ColorPrimaries::Rec709;
        info.range = ColorRange::Studio; info.model = ColorModel::RGB; info.valid = true; break;
    case DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709:
        info.transfer = ColorTransfer::Linear; info.primaries = ColorPrimaries::Rec709;
        info.range = ColorRange::Full; info.model = ColorModel::RGB; info.valid = true; break;
    case DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:
        info.transfer = ColorTransfer::PQ; info.primaries = ColorPrimaries::Rec2020;
        info.range = ColorRange::Full; info.model = ColorModel::RGB; info.valid = true; break;
    case DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020:
        info.transfer = ColorTransfer::PQ; info.primaries = ColorPrimaries::Rec2020;
        info.range = ColorRange::Studio; info.model = ColorModel::RGB; info.valid = true; break;
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020:
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020:
        info.transfer = ColorTransfer::PQ; info.primaries = ColorPrimaries::Rec2020;
        info.range = ColorRange::Studio; info.model = ColorModel::YCbCr; info.valid = true; break;
    case DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020:
        info.transfer = ColorTransfer::HLG; info.primaries = ColorPrimaries::Rec2020;
        info.range = ColorRange::Full; info.model = ColorModel::YCbCr; info.valid = true; break;
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020:
        info.transfer = ColorTransfer::HLG; info.primaries = ColorPrimaries::Rec2020;
        info.range = ColorRange::Studio; info.model = ColorModel::YCbCr; info.valid = true; break;
    default:
        info.transfer = ColorTransfer::Unknown; info.primaries = ColorPrimaries::Unknown;
        info.range = ColorRange::Unknown; info.model = ColorModel::Unknown; info.valid = false; break;
    }
    state.outputColorSpace = info;
}

inline bool IsPq() noexcept
{
    const auto& s = State::Instance().outputColorSpace;
    return s.valid && s.transfer == ColorTransfer::PQ;
}
} // namespace OutputColorSpaceState

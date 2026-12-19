// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "F6HdrOutput.h"
#include "F6HdrAddon.h"

namespace f6hdr
{
// The game owns the transfer function. In particular R10 alone is *not*
// evidence of HDR10. The bridge observes two native surfaces and never
// changes either swapchain descriptor to make an SDR source appear HDR.
enum class Signal { Other, Sdr, Pq2020, ScRgb };

inline Signal NativeSignal(DXGI_FORMAT source, DXGI_FORMAT destination,
                           std::optional<DXGI_COLOR_SPACE_TYPE> game,
                           std::optional<DXGI_COLOR_SPACE_TYPE> presenter) noexcept
{
    if (source != destination || source == DXGI_FORMAT_UNKNOWN) return Signal::Other;
    const bool floating = source == DXGI_FORMAT_R16G16B16A16_FLOAT;
    const auto defaultSpace = floating ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 : Sdr;
    const auto transfer = game.value_or(defaultSpace);
    if (transfer != presenter.value_or(defaultSpace)) return Signal::Other;
    if (source == DXGI_FORMAT_R10G10B10A2_UNORM && transfer == Pq) return Signal::Pq2020;
    if (floating && transfer == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709) return Signal::ScRgb;
    return transfer == Sdr ? Signal::Sdr : Signal::Other;
}

// A colour declaration can occur in the middle of a game frame. Switching
// owners then must not allow NR to process an image already drawn with RenoDX.
class SourceFrame
{
    bool renoReserved = false;

  public:
    void Publish(bool nextFrame, bool nativeActive, bool externalAddon) noexcept
    {
        renoReserved = nativeActive || externalAddon || (!nextFrame && renoReserved);
    }
    bool AllowsNr() const noexcept { return !renoReserved; }
};

struct Bridge
{
    bool attached = false;
    Signal signal = Signal::Other;
    DXGI_FORMAT sourceFormat = DXGI_FORMAT_UNKNOWN;
    DXGI_FORMAT presenterFormat = DXGI_FORMAT_UNKNOWN;
    ULONGLONG nextCheck = 0;
    bool desktop = false;
    bool externalAddon = false;
    bool active = false;
    bool nr = false;
    bool manualOff = false;
    std::optional<bool> nrWritten;
    SourceFrame frame;

    bool NativePq() const noexcept { return desktop && signal == Signal::Pq2020; }
    bool NativeScRgb() const noexcept { return desktop && signal == Signal::ScRgb; }
    bool AllowsNr() const noexcept { return !attached || (frame.AllowsNr() && !AddonConflict()); }

    // The loader callback closes both paths immediately. Discovery at bridge
    // creation and occasional resampling also cover preloads and unloads.
    void ObserveAddon() noexcept
    {
        externalAddonLoaded.store(GetModuleHandleW(AddonName) != nullptr, std::memory_order_release);
    }

    // Imported declarations belong to a specific format. Clear stale metadata
    // when switching storage, including on an R10 -> RGBA8 -> R10 round trip.
    void Observe(IDXGISwapChain* source, IDXGISwapChain* presenter) noexcept
    {
        DXGI_SWAP_CHAIN_DESC src {}, dst {};
        if (!source || !presenter || FAILED(source->GetDesc(&src)) || FAILED(presenter->GetDesc(&dst))) {
            signal = Signal::Other;
            return;
        }
        if (sourceFormat != DXGI_FORMAT_UNKNOWN &&
            (sourceFormat != src.BufferDesc.Format || presenterFormat != dst.BufferDesc.Format)) {
            source->SetPrivateData(SwapchainColorSpace::Key, 0, nullptr);
            presenter->SetPrivateData(SwapchainColorSpace::Key, 0, nullptr);
        }
        sourceFormat = src.BufferDesc.Format;
        presenterFormat = dst.BufferDesc.Format;
        signal = NativeSignal(sourceFormat, presenterFormat,
                              SwapchainColorSpace::Read(source), SwapchainColorSpace::Read(presenter));
    }
};
}

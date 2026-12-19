// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <dxgi1_6.h>
#include <wrl/client.h>
#include "../runtime/SwapchainColorSpace.h"

namespace f6hdr
{
inline constexpr auto Sdr = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
inline constexpr auto Pq = DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;

// Compatibility reader for the existing XeFG path. Native DLSSG/sm86
// passthrough never publishes a synthetic composition marker.
inline constexpr GUID BridgeKey = {0xb3942a38, 0x3aa8, 0x4c78,
    {0x89, 0x0f, 0x59, 0x1b, 0x75, 0x30, 0x7f, 0x3c}};

inline std::optional<bool> BridgeTransfer(IDXGIObject* chain)
{
    UINT pq = 0;
    UINT bytes = sizeof(pq);
    if (!chain || FAILED(chain->GetPrivateData(BridgeKey, &bytes, &pq)) || bytes != sizeof(pq))
        return std::nullopt;
    return pq != 0;
}

// DXGI resolves a zero extent on the target HWND. The hidden source HWND
// measures 1x1, so resolve once against the visible client for both chains.
inline bool ResolveExtent(HWND window, UINT& width, UINT& height)
{
    if (width && height) return true;
    RECT rect {};
    if (!GetClientRect(window, &rect)) return false;
    if (!width && rect.right > 0) width = UINT(rect.right);
    if (!height && rect.bottom > 0) height = UINT(rect.bottom);
    return width && height;
}

// DXGI can accept PQ on an SDR desktop. Check the active output as well.
inline bool HdrDesktop(IDXGISwapChain3* chain)
{
    Microsoft::WRL::ComPtr<IDXGIOutput> output;
    Microsoft::WRL::ComPtr<IDXGIOutput6> hdr;
    DXGI_OUTPUT_DESC1 desc {};
    return SUCCEEDED(chain->GetContainingOutput(&output)) && output && SUCCEEDED(output.As(&hdr)) &&
           SUCCEEDED(hdr->GetDesc1(&desc)) && desc.ColorSpace == Pq;
}
}

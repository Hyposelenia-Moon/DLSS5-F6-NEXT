// SPDX-License-Identifier: GPL-3.0-or-later
// Hidden native swapchains only. This does not exercise a game or a frame generator.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <charconv>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include "../F6HdrBridge.h"
#include "../../shaders/dlssnr/DlssNr_ColourEncoding.h"
#include "../../shaders/dlssnr/DlssNr_ZzzFinishedResidual.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "user32.lib")

namespace
{
using Microsoft::WRL::ComPtr;
using f6hdr::Signal;
constexpr auto R10 = DXGI_FORMAT_R10G10B10A2_UNORM;
constexpr auto R8 = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto F16 = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr auto Linear = DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
constexpr UINT Width = 257, Height = 139;

void Check(bool ok, const char* why)
{
    if (!ok) throw std::runtime_error(why);
}

void Hr(HRESULT hr, const char* why)
{
    if (FAILED(hr)) {
        std::fprintf(stderr, "HRESULT 0x%08X ", unsigned(hr));
        throw std::runtime_error(why);
    }
}

struct HiddenWindow
{
    HWND hwnd = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"F6 HDR native bridge", WS_POPUP,
                                0, 0, Width, Height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    HiddenWindow() { Check(hwnd && !IsWindowVisible(hwnd), "create hidden window"); }
    ~HiddenWindow() { DestroyWindow(hwnd); }
};

ComPtr<IDXGIAdapter1> Select(IDXGIFactory4* factory, int argc, char** argv)
{
    ComPtr<IDXGIAdapter1> adapter;
    const bool warp = argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--warp");
    if (warp)
        Hr(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)), "EnumWarpAdapter");
    else {
        constexpr auto usage = "F6HdrNativeBridgeTests [--warp | --adapter index]";
        Check(argc == 3 && std::string_view(argv[1]) == "--adapter", usage);
        UINT index = 0;
        const std::string_view arg(argv[2]);
        const auto parsed = std::from_chars(arg.data(), arg.data() + arg.size(), index);
        Check(parsed.ec == std::errc{} && parsed.ptr == arg.data() + arg.size(), usage);
        Hr(factory->EnumAdapters1(index, &adapter), "EnumAdapters1");
    }
    DXGI_ADAPTER_DESC1 desc {};
    Hr(adapter->GetDesc1(&desc), "adapter description");
    Check(warp || !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE), "software adapter requires --warp");
    std::printf("Adapter %ls vendor=%04X device=%04X\n", desc.Description, desc.VendorId, desc.DeviceId);
    return adapter;
}

ComPtr<IDXGISwapChain3> MakeChain(IDXGIFactory4* factory, IUnknown* deviceOrQueue, HWND window)
{
    DXGI_SWAP_CHAIN_DESC1 desc {};
    Check(f6hdr::ResolveExtent(window, desc.Width, desc.Height) && desc.Width == Width && desc.Height == Height,
          "zero extent resolves to target client size");
    desc.Format = R10;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> created;
    Hr(factory->CreateSwapChainForHwnd(deviceOrQueue, window, &desc, nullptr, nullptr, &created), "flip swapchain");
    ComPtr<IDXGISwapChain3> chain;
    Hr(created.As(&chain), "IDXGISwapChain3");
    return chain;
}

void CheckSignals(IDXGISwapChain3* source, IDXGISwapChain3* presenter)
{
    f6hdr::Bridge bridge;
    bridge.Observe(source, presenter);
    Check(bridge.signal == Signal::Sdr, "R10 without declaration");
    Hr(presenter->SetColorSpace1(f6hdr::Pq), "R10 SetColorSpace1");
    Hr(SwapchainColorSpace::Write(presenter, f6hdr::Pq), "presenter declaration");
    bridge.Observe(source, presenter);
    Check(bridge.signal == Signal::Other, "presenter alone cannot declare game transfer");
    Check(SwapchainColorSpace::ForPicture(presenter, R10, source) == f6hdr::Sdr, "NR reads source first");
    Hr(SwapchainColorSpace::Write(source, f6hdr::Pq), "game declaration");
    bridge.Observe(source, presenter);
    Check(bridge.signal == Signal::Pq2020 && !bridge.NativePq(), "PQ needs desktop HDR");
    bridge.desktop = f6hdr::HdrDesktop(presenter);
    std::printf("Detected desktop HDR=%d, R10/PQ eligibility=%d\n", bridge.desktop, bridge.NativePq());
    Check(bridge.NativePq() == bridge.desktop && !bridge.NativeScRgb(), "desktop HDR gate");
    Check(SwapchainColorSpace::ForPicture(presenter, R10, source) == f6hdr::Pq, "NR PQ source");
    using namespace DlssNrColourEncoding;
    const auto pq = ResolveFinished(kAuto, true, Screen::Pq, false, true);
    Check(pq.supported && pq.choice.LinearHdr() && pq.choice.encoding == Encoding::Pq && pq.shaderConversion == 0,
          "Finished Picture handles PQ at its edges exactly once");
    Check(pq.MatchesNativeHdr(Screen::Pq) && !pq.MatchesNativeHdr(Screen::Scrgb),
          "only the declared native transfer can be reported");
    const auto forcedSdr = ResolveFinished(unsigned(Encoding::Srgb), true, Screen::Pq, false, true);
    Check(!forcedSdr.MatchesNativeHdr(Screen::Pq), "forced SDR on a PQ surface is not an HDR write");
    const auto forcedPq = ResolveFinished(unsigned(Encoding::Pq), true, Screen::Sdr, false, true);
    Check(!forcedPq.MatchesNativeHdr(Screen::Sdr), "forced PQ cannot authenticate an SDR surface");
    using DlssNr::ZzzFinishedResidual::HasFinalWrite;
    Check(!HasFinalWrite(true, true, false) && !HasFinalWrite(false, true, true) &&
          HasFinalWrite(true, true, true), "PQ requires model resolve and final encode/copy");

    auto resize = [&](IDXGISwapChain3* target, DXGI_FORMAT format) {
        Hr(target->ResizeBuffers(2, Width, Height, format, 0), "ResizeBuffers");
        bridge.Observe(source, presenter);
    };
    resize(source, R8);
    Check(bridge.signal == Signal::Other && !bridge.NativePq(), "transient mismatch");
    Check(!SwapchainColorSpace::Read(source) && !SwapchainColorSpace::Read(presenter), "stale PQ discarded");
    resize(presenter, R8);
    Check(bridge.signal == Signal::Sdr, "RGBA8 remains SDR");
    resize(presenter, R10);
    resize(source, R10);
    Check(bridge.signal == Signal::Sdr && !bridge.NativePq(), "R10 round trip requires new declaration");
    resize(source, F16);
    resize(presenter, F16);
    Check(bridge.signal == Signal::ScRgb && !bridge.NativePq() && bridge.NativeScRgb() == bridge.desktop,
          "FP16 native scRGB");
    Check(SwapchainColorSpace::ForPicture(presenter, F16, source) == Linear, "NR FP16 source");
    const auto linear = ResolveFinished(kAuto, true, Screen::Scrgb, true, false);
    Check(linear.supported && linear.choice.encoding == Encoding::LinearHdr && !linear.shaderConversion,
          "NR scRGB linear");
    Check(linear.MatchesNativeHdr(Screen::Scrgb) && !linear.MatchesNativeHdr(Screen::Pq),
          "linear HDR is not an encoded PQ write");
    Check(!f6hdr::BridgeTransfer(source) && !f6hdr::BridgeTransfer(presenter), "no composition marker");
    bridge.Observe(nullptr, presenter);
    Check(bridge.signal == Signal::Other && !bridge.NativeScRgb(), "missing source");
}

void CheckOwnership()
{
    f6hdr::Bridge bridge;
    bridge.ObserveAddon();
    Check(!f6hdr::AddonConflict(), "isolated test requires no executable addon");
    f6hdr::ObserveExecutableName(L"reference.bin");
    Check(!f6hdr::AddonConflict(), "reference data must not count as an addon");
    f6hdr::ObserveExecutableName(L"renodx-genshin.addon64");
    Check(f6hdr::AddonConflict() && bridge.AllowsNr(), "unrelated games retain their own NR route");
    bridge.attached = true;
    Check(!bridge.AllowsNr(), "loader event blocks current NR immediately");
    bridge.frame.Publish(false, false, f6hdr::AddonConflict());
    bridge.ObserveAddon();
    Check(!f6hdr::AddonConflict() && !bridge.AllowsNr(), "mid-frame unload retains the reservation");
    bridge.frame.Publish(true, false, false);
    Check(bridge.AllowsNr(), "next frame recovers after unload");
    for (int i = 0; i < 1000; ++i) {
        bridge.frame.Publish(true, true, false);
        Check(!bridge.AllowsNr(), "RenoDX excludes NR");
        bridge.frame.Publish(false, false, false);
        Check(!bridge.AllowsNr(), "mid-frame NR cannot process RenoDX output");
        bridge.frame.Publish(true, false, false);
        Check(bridge.AllowsNr(), "next source frame can run NR");
        bridge.frame.Publish(false, true, false);
        Check(!bridge.AllowsNr(), "first native declaration reserves frame");
    }
}
}

int main(int argc, char** argv) try
{
    ComPtr<IDXGIFactory4> factory;
    Hr(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    auto adapter = Select(factory.Get(), argc, argv);
    ComPtr<ID3D11Device> dx11;
    Hr(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                         D3D11_SDK_VERSION, &dx11, nullptr, nullptr), "D3D11CreateDevice");
    ComPtr<ID3D12Device> dx12;
    Hr(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dx12)), "D3D12CreateDevice");
    D3D12_COMMAND_QUEUE_DESC desc {};
    ComPtr<ID3D12CommandQueue> queue;
    Hr(dx12->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
    HiddenWindow game, display;
    const auto source = MakeChain(factory.Get(), dx11.Get(), game.hwnd);
    const auto presenter = MakeChain(factory.Get(), queue.Get(), display.hwnd);
    CheckSignals(source.Get(), presenter.Get());
    CheckOwnership();
    std::puts("PASS DX11/DX12 declarations, resize, NR transfer and copy rules, addon conflict, 1000 owner cycles");
    return 0;
}
catch (const std::exception& ex)
{
    std::fprintf(stderr, "FAIL %s\n", ex.what());
    return 1;
}

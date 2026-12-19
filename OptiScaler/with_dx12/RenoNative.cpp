// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef F6_RENO_TEST
#include "pch.h"
#include <Util.h>
#include <runtime/GameIdentity.h>
#endif
#include "RenoNative.h"
#include "RenoContract.h"
#include "RenoTrace.h"
#include "F6HdrRuntime.h"
#include <bcrypt.h>
#include <bit>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <vector>
#pragma comment(lib, "bcrypt.lib")

namespace f6hdr::native
{
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
namespace
{
constexpr GUID TagKey {0x5de2f6be,0x54b3,0x4431,{0xae,0x36,0x82,0x3e,0xea,0xee,0x51,0x30}};
constexpr GUID DumpKey {0x840f7867,0x36ea,0x4a13,{0x93,0x9a,0x41,0x6c,0xfe,0x20,0x48,0x36}};
struct Tag { Slot slot; uint32_t crc; };
constexpr UINT Register = 13;

bool ReadResource(const fs::path& path, std::vector<unsigned char>& data, const char*& error)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) { error = "cannot open F6-HDR/reference.bin"; return false; }
    if (in.tellg() != std::streampos(ReferenceSize)) { error = "unexpected reference size"; return false; }
    error = "incomplete reference read";
    data.resize(ReferenceSize);
    if (!in.seekg(0).read(reinterpret_cast<char*>(data.data()), ReferenceSize)) return false;
    // Read-only data, never LoadLibrary. Validate the entire fixed-format
    // resource before accessing any version-specific DXBC range.
    unsigned char sum[32] {};
    error = "SHA-256 calculation failed";
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, data.data(), ULONG(data.size()), sum, sizeof(sum)) < 0)
        return false;
    if (std::memcmp(sum, ReferenceSha256, sizeof(sum))) { error = "reference SHA-256 mismatch"; return false; }
    error = nullptr;
    return true;
}

bool CandidateLut(Bytes bytes)
{
    // SM5 dcl_thread_group 4,4,4. Do not retain arbitrary game shaders.
    const uint32_t group[] {0x0400009b, 4, 4, 4};
    for (size_t i = 0; i + sizeof(group) <= bytes.size(); i += 4)
        if (!std::memcmp(bytes.data()+i, group, sizeof(group))) return true;
    return false;
}
bool HasLutTarget(ID3D11DeviceContext* context)
{
    ComPtr<ID3D11UnorderedAccessView> target;
    context->CSGetUnorderedAccessViews(0,1,&target);
    if (!target) return false;
    D3D11_UNORDERED_ACCESS_VIEW_DESC view {};
    target->GetDesc(&view);
    if (view.ViewDimension != D3D11_UAV_DIMENSION_TEXTURE3D ||
        view.Format != DXGI_FORMAT_R10G10B10A2_UNORM) return false;
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture3D> texture;
    target->GetResource(&resource);
    if (!resource || FAILED(resource.As(&texture))) return false;
    D3D11_TEXTURE3D_DESC d {};
    texture->GetDesc(&d);
    return d.Width == 32 && d.Height == 32 && d.Depth == 32 &&
        (d.Format == DXGI_FORMAT_R10G10B10A2_TYPELESS || d.Format == DXGI_FORMAT_R10G10B10A2_UNORM);
}
}

struct Pipeline
{
    ID3D11Device* owner = nullptr;
    ComPtr<ID3D11DeviceContext> immediate;
    ComPtr<ID3D11DeviceContext1> ranged;
    ComPtr<ID3D11ComputeShader> lut[3];
    ComPtr<ID3D11PixelShader> bloom, video;
    ComPtr<ID3D11Buffer> bank[2];
    fs::path dumps;
    std::unordered_set<uint32_t> exported;
    std::atomic_uint submitted {};
    bool ready = false, detect = false, seenVideo = false, dump = false;
    uint64_t generation = 0;
    FrameTrace trace;
    const char* failure = nullptr;

    bool Init(ID3D11Device* device, const fs::path& folder)
    {
        owner = device;
        std::vector<unsigned char> file;
        if (!ReadResource(folder/L"F6-HDR"/L"reference.bin", file, failure)) return false;
        failure = "missing D3D11 immediate context";
        dumps = folder/L"renodx"/L"lutbuilder_dumps";
        device->GetImmediateContext(&immediate);
        if (!immediate) return false;
#ifndef F6_RENO_TEST
        ID3D11DeviceContext* real = nullptr;
        if (Util::CheckForRealObject(__FUNCTION__, immediate.Get(), reinterpret_cast<IUnknown**>(&real)) && real)
            immediate = real;
#endif
        immediate.As(&ranged);
        failure = "D3D11 LUT shader creation failed";
        for (unsigned i=0; i<3; ++i) {
            const auto& e=table[i];
            if (FAILED(device->CreateComputeShader(file.data()+e.offset,e.size,nullptr,&lut[i]))) return false;
        }
        const auto pixel = [&](Slot slot, ID3D11PixelShader** out) {
            const auto& e=table[SlotIndex(slot)];
            return device->CreatePixelShader(file.data()+e.offset,e.size,nullptr,out);
        };
        failure = "D3D11 bloom or composition shader creation failed";
        if (FAILED(pixel(Slot::Bloom,&bloom)) || FAILED(pixel(Slot::Video,&video))) return false;
        D3D11_BUFFER_DESC desc {};
        desc.ByteWidth = sizeof(Constants);
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        failure = "D3D11 constant buffer creation failed";
        for (auto& b : bank) if (FAILED(device->CreateBuffer(&desc,nullptr,&b))) return false;
        failure = nullptr;
        return true;
    }

    void Next(const RuntimeSnapshot& snapshot, bool nextFrame)
    {
        if (nextFrame) seenVideo = false;
        if (generation == snapshot.generation && generation) return;
        generation = snapshot.generation;
        submitted.store(0);
        const auto& s = snapshot.settings;
        dump = s.DumpLUTShaders != 0;
        detect = s.VideoAutoHDR != 0 && s.ToneMapType != 0;
        // Prepare the video and ordinary variant only on a profile change.
        for (unsigned i=0; i<2; ++i) {
            const auto constants = Encode(s,i != 0);
            immediate->UpdateSubresource(bank[i].Get(),0,nullptr,constants.data(),0,0);
        }
    }

    void Dump(ID3D11ComputeShader* shader, uint32_t hash)
    {
        if (exported.contains(hash)) return;
        UINT size=0;
        if (FAILED(shader->GetPrivateData(DumpKey,&size,nullptr)) || !size) return;
        std::vector<unsigned char> bytes(size);
        if (FAILED(shader->GetPrivateData(DumpKey,&size,bytes.data()))) return;
        std::error_code ec;
        fs::create_directories(dumps,ec);
        if (ec) return;
        char name[64];
        std::snprintf(name,sizeof(name),"unintegrated_lutbuilder_%08X.cso",hash);
        std::ofstream out(dumps/name,std::ios::binary);
        if (out.write(reinterpret_cast<const char*>(bytes.data()),size).flush()) exported.insert(hash);
    }
};

namespace
{
struct Registry
{
    std::mutex lifecycle;
    std::atomic<std::shared_ptr<Pipeline>> device;
    uint64_t frame = 0;
    unsigned traceBudget = [] {
        char value[8] {};
        const DWORD length = GetEnvironmentVariableA("F6_HDR_TRACE_FRAMES",value,sizeof(value));
        return length < sizeof(value) ? FrameTrace::Limit({value,length}) : 0u;
    }();
};
Registry& StateForDevice()
{
    // COM release belongs to swapchain teardown, never DLL process detach.
    static auto* state = new Registry;
    return *state;
}
}

void TraceSr(ID3D11DeviceContext* context, Event event)
{
    if (!context || Scope::active.load(std::memory_order_acquire) != context) return;
    auto p = StateForDevice().device.load();
    if (p && p->immediate.Get() == context) p->trace.Record(event);
}

bool IsTarget()
{
#ifndef F6_RENO_TEST
    static const bool genshin = GameRouting::IsGenshinExecutable(Util::ExePath().native());
    return genshin;
#else
    return true;
#endif
}

void Remember(ID3D11DeviceChild* shader, const void* data, SIZE_T size, bool compute)
{
    if (!IsTarget()) return;
    if (!shader || !data || size < 32 || size > UINT_MAX || std::memcmp(data,"DXBC",4)) return;
    const Bytes code(static_cast<const unsigned char*>(data),size);
    const auto crc = ShaderCrc(code);
    const Tag tag {Identify(crc,compute),crc};
    if (tag.slot == Slot::Unknown) {
        if (!compute || !CandidateLut(code)) return;
        if (FAILED(shader->SetPrivateData(DumpKey,UINT(size),data))) return;
    }
    if (FAILED(shader->SetPrivateData(TagKey,sizeof(tag),&tag))) return;
#ifndef F6_RENO_TEST
    if (tag.slot != Slot::Unknown)
        LOG_INFO("F6 HDR native game program crc={:08X} slot={} stage={}",crc,SlotIndex(tag.slot),compute ? "CS" : "PS");
#endif
}

bool Publish(ID3D11Device* device, bool nativePq, bool nr, bool nextFrame)
{
    auto& state=StateForDevice();
    std::lock_guard lock(state.lifecycle);
    auto p=state.device.load();
    const auto live=Runtime().Snapshot();
    if (nextFrame) ++state.frame;
    if (p && p->ready && p->trace.remaining) {
        if (nextFrame && Scope::active.load() == p->immediate.Get()) {
            const auto calls = p->trace.Finish();
            state.traceBudget = p->trace.remaining;
#ifndef F6_RENO_TEST
            LOG_INFO("F6 HDR calls pid={} frame={} generation={} events={}",
                     GetCurrentProcessId(), state.frame, p->generation, calls);
#endif
        } else if (p->generation != live.generation || !nativePq || nr || AddonConflict()) {
            p->trace.Reset();
        }
    }
    if (!device || nr || !nativePq || AddonConflict() || live.addonConflict ||
        live.owner != Owner::RenoDx || !live.valid || !live.loaded) {
        Scope::active.store(nullptr,std::memory_order_release);
        if (p) p->submitted.store(0);
        // Retry a failed initialization after an explicit off/on transition,
        // without reopening a missing or invalid file on every Present.
        if (p && !p->ready) state.device.store(nullptr);
        Runtime().SetNativeStatus(false,0);
        return false;
    }
    if (!p || p->owner != device) {
        Scope::active.store(nullptr,std::memory_order_release);
        p=std::make_shared<Pipeline>();
#ifdef F6_RENO_TEST
        const auto folder = fs::current_path();
#else
        const auto folder = Util::DllPath().parent_path();
#endif
        p->ready=p->Init(device,folder);
        p->trace.remaining = state.traceBudget;
        state.device.store(p);
#ifndef F6_RENO_TEST
        if (!p->ready) LOG_ERROR("F6 HDR native: {}; game passthrough. Toggle enhancement off/on after repair.",p->failure);
        else LOG_INFO("F6 HDR native: verified 0.2026.1012.0135, created 3 LUT + bloom + video programs");
#endif
    }
    if (!p->ready) {
        Runtime().SetNativeStatus(false,0);
        return false;
    }
    p->Next(live, nextFrame || Scope::active.load() != p->immediate.Get());
    const auto mask=p->submitted.load();
#ifndef F6_RENO_TEST
    if (mask != live.nativeMask) LOG_INFO("F6 HDR native shader submissions mask={:02X}, preset={}, generation={}",mask,live.preset,live.generation);
#endif
    Runtime().SetNativeStatus(true,mask);
    Scope::active.store(p->immediate.Get(),std::memory_order_release);
    return true;
}

void Detach(ID3D11Device* device)
{
    auto& state=StateForDevice();
    std::lock_guard lock(state.lifecycle);
    auto p=state.device.load();
    if (p && p->owner == device) {
        Scope::active.store(nullptr,std::memory_order_release);
        state.device.store(nullptr);
        Runtime().SetNativeStatus(false,0);
    }
}

void Scope::Begin(ID3D11DeviceContext* c, Stage stage, bool lutDispatch)
{
    const bool compute=stage==Stage::Compute;
    UINT instances = 0;
    ID3D11DeviceChild* original;
    if (compute) {
        c->CSGetShader(&cs,nullptr,&instances);
        original=cs.Get();
    } else {
        c->PSGetShader(&ps,nullptr,&instances);
        original=ps.Get();
    }
    if (!original || instances) return;
    Tag tag {};
    UINT size=sizeof(tag);
    if (FAILED(original->GetPrivateData(TagKey,&size,&tag)) || size!=sizeof(tag)) return;
    auto p=StateForDevice().device.load();
    if (!p || p->immediate.Get()!=c || active.load()!=c) return;
    if (tag.slot==Slot::Marker) {
        p->trace.Record(tag.crc == 0x9836ACA7u ? Event::MarkerA : Event::MarkerB);
        if (p->detect) p->seenVideo=true;
        return;
    }
    if (tag.slot==Slot::Unknown) {
        if (compute && lutDispatch && p->dump && HasLutTarget(c)) p->Dump(cs.Get(),tag.crc);
        return;
    }
    context=c;
    pipeline=std::move(p);
    hit=1u<<SlotIndex(tag.slot);
    ranged=pipeline->ranged;
    auto* constants=pipeline->bank[pipeline->seenVideo ? 1 : 0].Get();
    if (compute) {
        if (ranged) ranged->CSGetConstantBuffers1(Register,1,&oldBuffer,&first,&count);
        else c->CSGetConstantBuffers(Register,1,&oldBuffer);
        c->CSSetConstantBuffers(Register,1,&constants);
        c->CSSetShader(pipeline->lut[SlotIndex(tag.slot)].Get(),nullptr,0);
    } else {
        if (ranged) ranged->PSGetConstantBuffers1(Register,1,&oldBuffer,&first,&count);
        else c->PSGetConstantBuffers(Register,1,&oldBuffer);
        c->PSSetConstantBuffers(Register,1,&constants);
        c->PSSetShader(tag.slot==Slot::Video ? pipeline->video.Get() : pipeline->bloom.Get(),nullptr,0);
    }
}
void Scope::Restore()
{
    auto* old=oldBuffer.Get();
    if (cs) {
        context->CSSetShader(cs.Get(),nullptr,0);
        if (ranged && old) ranged->CSSetConstantBuffers1(Register,1,&old,&first,&count);
        else context->CSSetConstantBuffers(Register,1,&old);
    } else {
        context->PSSetShader(ps.Get(),nullptr,0);
        if (ranged && old) ranged->PSSetConstantBuffers1(Register,1,&old,&first,&count);
        else context->PSSetConstantBuffers(Register,1,&old);
    }
    if (pipeline->trace.remaining) {
        const Event events[] {Event::Lut2,Event::Lut1,Event::Lut0,Event::Bloom,
                              pipeline->seenVideo ? Event::Video : Event::Ui};
        pipeline->trace.Record(events[std::countr_zero(hit)]);
    }
    pipeline->submitted.fetch_or(hit,std::memory_order_relaxed);
}
}

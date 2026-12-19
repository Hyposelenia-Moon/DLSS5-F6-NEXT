// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <charconv>
#include <string>
#include <string_view>

struct ID3D11DeviceContext;

namespace f6hdr::native
{
// Only CPU call order on one D3D11 immediate context. Never infer GPU
// completion from an SR return, or shader execution from Create*Shader.
enum class Event { Lut2, Lut1, Lut0, Bloom, Ui, Video, MarkerA, MarkerB,
                   BeforeSr, Sr, SrOk, SrFailed };
void TraceSr(ID3D11DeviceContext* context, Event event);

struct FrameTrace
{
    static unsigned Limit(std::string_view input)
    {
        if (input.empty()) return 0;
        unsigned value = 0;
        const auto end = input.data() + input.size();
        auto result = std::from_chars(input.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end && value <= 600 ? value : 0;
    }

    void Record(Event event)
    {
        if (!remaining) return;
        if (count < events.size()) events[count++] = event;
        else truncated = true;
    }

    std::string Finish()
    {
        if (!remaining) return {};
        --remaining;
        static constexpr const char* names[] = {
            "LUT2","LUT1","LUT0","Bloom","UI","Video","MarkerA","MarkerB",
            "BeforeSR","SR","SR_OK","SR_FAILED"
        };
        std::string result;
        for (unsigned i=0; i<count; ++i) {
            if (i) result += ',';
            result += names[static_cast<unsigned>(events[i])];
        }
        if (truncated) result += ",TRUNCATED";
        Reset();
        return result.empty() ? "EMPTY" : result;
    }

    void Reset() { count = 0; truncated = false; }
    unsigned remaining = 0;
private:
    std::array<Event,128> events {};
    unsigned count = 0;
    bool truncated = false;
};
}

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <string_view>

namespace f6hdr
{
// Only the original executable addon competes with the built-in route.
// Opening F6-HDR/reference.bin as ordinary data never enters this callback.
inline constexpr wchar_t AddonName[] = L"renodx-genshin.addon64";
inline std::atomic<bool> externalAddonLoaded {false};

inline void ObserveExecutableName(std::wstring_view lowerFilename) noexcept
{
    if (lowerFilename == AddonName)
        externalAddonLoaded.store(true, std::memory_order_release);
}

inline bool AddonConflict() noexcept
{
    return externalAddonLoaded.load(std::memory_order_acquire);
}
}

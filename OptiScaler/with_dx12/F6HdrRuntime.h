// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "RenoSettings.h"
#include <SimpleIni.h>
#include <filesystem>
#include <mutex>
#include <string>

namespace f6hdr
{
inline constexpr char BaseSection[] = "genshin-native-lut-hdr-v4";
inline constexpr const char* PresetSections[] = {
    "genshin-native-lut-hdr-v4-preset1", "genshin-native-lut-hdr-v4-preset2", "genshin-native-lut-hdr-v4-preset3"
};

// Owner is the user's request. The bridge separately reports the real output
// and the native renderer reports actual shader submissions for the menu.
enum class Owner { RenoDx, Nr, Sdr };
struct RuntimeSnapshot
{
    RenoSettings settings;
    Owner owner = Owner::RenoDx;
    int preset = 1;
    bool enabled = true, nr = false, manualOff = false;
    bool valid = true, loaded = false, filePresent = false;
    bool bridgeReady = false, outputPq = false, outputScRgb = false;
    bool nativeReady = false, nrWritten = false, addonConflict = false;
    unsigned nativeMask = 0;
    bool dirty = false, saveFailed = false;
    std::uint64_t generation = 0;

    // A request, a running model and an HDR signal alone do not establish
    // which mapper actually contributed to the presented frame.
    bool NrHdrActive() const
    {
        return nr && nrWritten && bridgeReady && (outputPq || outputScRgb) && !addonConflict;
    }

    bool RenoHdrActive() const
    {
        return enabled && valid && bridgeReady && outputPq && nativeReady && nativeMask && !addonConflict;
    }
};

class RuntimeState final
{
  public:
    RuntimeSnapshot Snapshot() const
    {
        std::lock_guard lock(mutex_);
        return state_;
    }

    bool Loaded() const
    {
        std::lock_guard lock(mutex_);
        return state_.loaded;
    }

    void Load(const std::filesystem::path& directory)
    {
        std::lock_guard lock(mutex_);
        const auto path = directory / L"F6-HDR.ini";
        if (state_.loaded && file_ == path) return;
        file_ = path;
        state_ = {};
        banks_ = {};
        state_.loaded = true;
        state_.generation = 1;
        CSimpleIniA ini;
        ini.SetUnicode();
        if (ini.LoadFile(file_.c_str()) != SI_OK) {
            std::error_code ec;
            state_.valid = !std::filesystem::exists(file_, ec) && !ec;
            return;
        }
        state_.filePresent = true;
        const std::string_view enabled = ini.GetValue("F6HDR", "Enabled", "1");
        const std::string_view slot = ini.GetValue("F6HDR", "Preset", "1");
        if (slot.size() == 1 && slot[0] >= '1' && slot[0] <= '3')
            state_.preset = slot[0] - '0';
        else state_.valid = false;
        if (enabled == "0") {
            state_.manualOff = true;
            state_.enabled = false;
            state_.owner = Owner::Sdr;
        } else if (enabled != "1") state_.valid = false;

        // Read the three exact ReShade section names from our private INI.
        // A missing item retains the reference default. One bad value never
        // invalidates a different field or an entire neighbouring preset.
        for (const auto& field : RenoFields) {
            if (field.Global()) {
                if (const char* raw = ini.GetValue(BaseSection, field.name))
                    if (!field.Parse(raw, banks_[0])) state_.valid = false;
                for (auto& bank : banks_) bank.*field.member = banks_[0].*field.member;
            } else {
                for (size_t i = 0; i < banks_.size(); ++i)
                    if (const char* raw = ini.GetValue(PresetSections[i], field.name))
                        if (!field.Parse(raw, banks_[i])) state_.valid = false;
            }
        }
        state_.settings = banks_[state_.preset - 1];
    }

    // NR takes precedence even on the first observation. Only an actual NR
    // transition releases the explicit manual-off latch. Never persist the
    // temporary NR takeover as a request to stay in passthrough.
    bool SyncNr(bool nr)
    {
        std::lock_guard lock(mutex_);
        if (!state_.loaded || state_.nr == nr) return false;
        state_.nr = nr;
        state_.dirty |= state_.manualOff;
        state_.manualOff = false;
        UpdateOwner();
        return true;
    }

    bool SetEnabled(bool enabled)
    {
        std::lock_guard lock(mutex_);
        if (!state_.loaded || state_.nr || enabled == state_.enabled) return false;
        state_.manualOff = !enabled;
        state_.dirty = true;
        UpdateOwner();
        return true;
    }

    bool SelectPreset(int slot)
    {
        std::lock_guard lock(mutex_);
        if (!state_.loaded || slot < 1 || slot > 3 || slot == state_.preset) return false;
        state_.preset = slot;
        state_.settings = banks_[slot - 1];
        Edited();
        return true;
    }

    void UpdateSettings(const RenoSettings& settings)
    {
        std::lock_guard lock(mutex_);
        if (!state_.loaded || settings == state_.settings) return;
        banks_[state_.preset - 1] = settings;
        for (const auto& field : RenoFields)
            if (field.Global() && state_.settings.*field.member != settings.*field.member)
                for (auto& bank : banks_) bank.*field.member = settings.*field.member;
        state_.settings = settings;
        Edited();
    }

    void ResetPreset()
    {
        std::lock_guard lock(mutex_);
        for (const auto& field : RenoFields)
            if (!field.Global()) state_.settings.*field.member = field.Default();
        banks_[state_.preset - 1] = state_.settings;
        Edited();
    }

    void SetNativeStatus(bool ready, unsigned mask)
    {
        std::lock_guard lock(mutex_);
        state_.nativeReady = ready && !state_.addonConflict;
        state_.nativeMask = state_.nativeReady ? mask : 0;
    }

    void ReportNrWrite(bool written)
    {
        std::lock_guard lock(mutex_);
        state_.nrWritten = written && state_.nr && state_.bridgeReady &&
                           (state_.outputPq || state_.outputScRgb) && !state_.addonConflict;
    }

    void ReportAddonConflict(bool active)
    {
        std::lock_guard lock(mutex_);
        state_.addonConflict = active;
        if (active) {
            state_.nrWritten = state_.nativeReady = false;
            state_.nativeMask = 0;
        }
    }

    void SetOutputPq(bool pq, bool scRgb = false)
    {
        std::lock_guard lock(mutex_);
        state_.outputPq = pq;
        state_.outputScRgb = scRgb;
        if (!pq && !scRgb) state_.nrWritten = false;
    }

    void MarkBridgeReady(bool ready)
    {
        std::lock_guard lock(mutex_);
        state_.bridgeReady = ready;
        if (!ready) {
            state_.outputPq = state_.outputScRgb = false;
            state_.nrWritten = state_.addonConflict = false;
            state_.nativeReady = false;
            state_.nativeMask = 0;
        }
    }

    bool Save() { return Persist(false); }
    bool SaveIfDirty() { return Persist(true); }

  private:
    void UpdateOwner()
    {
        state_.owner = state_.nr ? Owner::Nr : state_.manualOff ? Owner::Sdr : Owner::RenoDx;
        state_.enabled = state_.owner == Owner::RenoDx;
        state_.nrWritten = false;
        state_.nativeMask = 0;
        ++state_.generation;
    }

    void Edited()
    {
        state_.dirty = true;
        ++state_.generation;
    }

    // The renderer reads a short-lived copy. Parsing and replacing the file
    // while holding the snapshot mutex would stall the next render frame.
    using Banks = std::array<RenoSettings, 3>;
    bool Persist(bool onlyDirty)
    {
        std::lock_guard writer(saveMutex_);
        RuntimeSnapshot current;
        Banks banks;
        std::filesystem::path target;
        {
            std::lock_guard lock(mutex_);
            if (onlyDirty && !state_.dirty) return true;
            if (!state_.loaded) return false;
            target = file_;
            banks = banks_;
            current = state_;
        }
        const bool ok = Write(target, current, banks);
        std::lock_guard lock(mutex_);
        if (file_ == target) {
            state_.saveFailed = !ok;
            if (ok) {
                state_.filePresent = state_.valid = true;
                if (current.generation == state_.generation) state_.dirty = false;
            }
        }
        return ok;
    }

    static bool Write(const std::filesystem::path& target, const RuntimeSnapshot& current, const Banks& banks)
    {
        CSimpleIniA ini;
        ini.SetUnicode();
        std::error_code ec;
        if (std::filesystem::exists(target, ec) && ini.LoadFile(target.c_str()) != SI_OK) return false;
        if (ec) return false;
        if (ini.SetValue("F6HDR", "Enabled", current.manualOff ? "0" : "1") < 0 ||
            ini.SetLongValue("F6HDR", "Preset", current.preset) < 0) return false;
        for (const auto& field : RenoFields) {
            for (size_t i = 0; i < (field.Global() ? 1 : banks.size()); ++i) {
                const char* section = field.Global() ? BaseSection : PresetSections[i];
                const char* value = banks[i].Chinese() ? "zh-CN" : "en-US";
                char number[32];
                if (field.key != Key::uiLanguage) {
                    const auto result = std::to_chars(number, number + sizeof(number) - 1, banks[i].*field.member);
                    if (result.ec != std::errc{}) return false;
                    *result.ptr = 0;
                    value = number;
                }
                if (ini.SetValue(section, field.name, value) < 0) return false;
            }
        }
        auto temporary = target;
        temporary += L".tmp";
        if (ini.SaveFile(temporary.c_str(), false) != SI_OK) return false;
        std::filesystem::rename(temporary, target, ec);
        if (!ec) return true;
        std::filesystem::remove(temporary, ec);
        return false;
    }

    mutable std::mutex mutex_;
    std::mutex saveMutex_;
    RuntimeSnapshot state_;
    Banks banks_ {};
    std::filesystem::path file_;
};

inline RuntimeState& Runtime()
{
    static RuntimeState state;
    return state;
}
}

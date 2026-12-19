// SPDX-License-Identifier: GPL-3.0-or-later
// Exercises the menu's actual settings table and file/ownership runtime.
// This is not a GPU or game test.
#define NOMINMAX
#include <windows.h>
#include "../F6HdrRuntime.h"
#include <cstdio>
#include <fstream>
#include <set>
#include <stdexcept>

namespace
{
using namespace f6hdr;
namespace fs = std::filesystem;
using std::string_view;

unsigned checks = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) throw std::runtime_error( \
    std::string("line ") + std::to_string(__LINE__) + ": " #expr); } while (false)

const RenoField& field(Key key)
{
    return RenoFields[static_cast<size_t>(key)];
}

void defaults(const fs::path& config)
{
    CSimpleIniA ini;
    ini.SetUnicode();
    CHECK(ini.LoadFile(config.c_str()) == SI_OK);
    CHECK(ini.GetSectionSize("F6HDR") == 2);
    CHECK(ini.GetSectionSize(BaseSection) == 3);
    CHECK(string_view(ini.GetValue("F6HDR", "Enabled", "")) == "1");
    CHECK(string_view(ini.GetValue("F6HDR", "Preset", "")) == "1");
    for (auto section : PresetSections) CHECK(ini.GetSectionSize(section) == 43);
    std::set<string_view> names;
    RenoSettings s;
    int regular = 0, filmic = 0;
    for (const auto& f : RenoFields) {
        CHECK(names.insert(f.name).second);
        CHECK(f.cn[0] && f.en[0] && f.Default() == s.Get(f.name));
        for (const auto section : PresetSections) {
            const auto token = ini.GetValue(f.Global() ? BaseSection : section, f.name);
            CHECK(token && f.Parse(token, s) && s == RenoSettings{});
        }
        if (f.Global()) continue;
        if (f.Visible(s)) ++regular;
        auto other = s;
        other.ToneMapType = 2;
        if (string_view(f.name).starts_with("SDRFilmic")) {
            CHECK(!f.Visible(s) && f.Visible(other));
            ++filmic;
        } else if (f.bank == Bank::Reno) CHECK(f.Visible(s) && !f.Visible(other));
    }
    CHECK(names.size() == 46 && regular == 26 && filmic == 17);
    CHECK(s.Chinese() && s.SettingsMode == 2 && !s.DumpLUTShaders);
    CHECK(s.ToneMapPeakNits == 1000 && s.ToneMapGameNits == 500 && s.ToneMapUINits == 400);
    CHECK(s.ColorGradeExposure == 1.10f && s.SceneGammaCorrection == 1 && s.GammaCorrection == 1);
    CHECK(string_view(GammaLabels[1]) == "2.2" && string_view(GammaLabels[2]) == "2.4");
    CHECK(s.ToneMapVideoNits == 600 && s.VideoAutoHDR == 1);
}

void gates()
{
    RenoSettings s;
    CHECK(!field(Key::ColorGradeHighlightSaturation).Enabled(s));
    CHECK(!field(Key::ColorGradeHueCorrection).Enabled(s) && !field(Key::ColorGradeHueShift).Enabled(s));
    s.ToneMapScaling = 1;
    CHECK(field(Key::ColorGradeHighlightSaturation).Enabled(s));
    CHECK(field(Key::ColorGradeHueCorrection).Enabled(s) && field(Key::ColorGradeHueShift).Enabled(s));
    s.ColorGradeSaturationCorrection = 0;
    CHECK(!field(Key::ColorGradeHueShift).Enabled(s));
    s.ColorGradeStrength = 0;
    CHECK(!field(Key::ColorGradeSaturationCorrection).Enabled(s));
    s.VideoAutoHDR = 0;
    CHECK(!field(Key::ToneMapVideoNits).Enabled(s));
    s.ToneMapType = 2;
    CHECK(!field(Key::SDRFilmicColorGradeHueCorrection).Enabled(s));
    s.SDRFilmicToneMapScaling = 1;
    CHECK(field(Key::SDRFilmicColorGradeHueCorrection).Enabled(s));
    CHECK(field(Key::SDRFilmicColorGradeHueShift).Enabled(s) && !field(Key::NativeFilmicStrength).Visible(s));
    s.SettingsMode = 1;
    CHECK(field(Key::SDRFilmicColorGradeExposure).Visible(s) && !field(Key::SDRFilmicToneMapScaling).Visible(s));
    s.SettingsMode = 0;
    CHECK(!field(Key::ToneMapType).Visible(s) && field(Key::ToneMapPeakNits).Visible(s));
    s.SettingsMode = 2;
    s.ToneMapType = 0;
    CHECK(field(Key::ToneMapType).Visible(s) && !field(Key::ToneMapPeakNits).Visible(s));
}

void decimals()
{
    RenoSettings s;
    char buf[32];
    for (int i = 0; i <= 200; ++i) {
        std::snprintf(buf, sizeof(buf), "%d.%02d", i/100, i%100);
        CHECK(field(Key::ColorGradeExposure).Parse(buf, s));
    }
    for (int i = 0; i <= 1000; ++i) {
        std::snprintf(buf, sizeof(buf), "%d.%d", i/10, i%10);
        CHECK(field(Key::ColorGradeHighlights).Parse(buf, s));
    }
    for (const auto token : {"-1","nan","NaN","inf","1e99","2.1","1.123","1x",""})
        CHECK(!field(Key::ColorGradeExposure).Parse(token, s) && s.ColorGradeExposure == 2);
    CHECK(!field(Key::uiLanguage).Parse("zh_CN", s));
    CHECK(!field(Key::SceneGammaCorrection).Parse("2.2", s));
}

void roundTrip(const fs::path& dir, const RenoSettings& next)
{
    RuntimeState runtime;
    runtime.Load(dir);
    runtime.UpdateSettings(next);
    CHECK(runtime.Snapshot().settings == next);
    CHECK(runtime.Save() && !runtime.Snapshot().dirty);
    RuntimeState reopened;
    reopened.Load(dir);
    CHECK(reopened.Snapshot().valid && reopened.Snapshot().settings == next);
}

void singles(const fs::path& dir)
{
    for (const auto& f : RenoFields) {
        RenoSettings s;
        if (f.bank == Bank::Filmic) s.ToneMapType = 2;
        CHECK(f.Visible(s));
        std::set<float> values{f.low, f.high, f.Default()};
        if (f.high - f.low > 1 && values.size() == 2)
            values.insert(f.Rounded((f.low + f.high) * 0.5f));
        std::printf("round-trip %s", f.name);
        for (float value : values) {
            s.*f.member = value;
            roundTrip(dir, s);
            std::printf(" %g", value);
        }
        s.*f.member = f.Default();
        roundTrip(dir, s);
        std::puts(" reset OK");
    }
}

void combos(const fs::path& dir)
{
    unsigned n = 0;
    struct Edit { Key key; float value; };
    auto run = [&](std::initializer_list<Edit> changes) {
        RenoSettings s;
        std::printf("combo %02u", ++n);
        for (const auto& [key, value] : changes) {
            CHECK(value != s[key]);
            s.*field(key).member = value;
            std::printf(" %s=%g", field(key).name, value);
        }
        CHECK(changes.size() >= 3);
        roundTrip(dir, s);
        std::puts(" OK");
    };
    using enum Key;
    run({{ToneMapPeakNits,1500}, {ToneMapGameNits,203}, {ToneMapUINits,120}, {ColorGradeExposure,1.99f}});
    run({{ToneMapScaling,1}, {ColorGradeHueCorrection,75}, {ColorGradeHighlightSaturation,10}, {ColorGradeHueShift,80}});
    run({{NativeFilmicStrength,25}, {BloomStrengthV2,85}, {LUTStrength,60}, {ColorGradeStrength,75}});
    run({{ColorGradeContrast,85}, {ColorGradeContrastHighlights,40}, {ColorGradeContrastShadows,133}, {ColorGradeAdaptationContrast,180}});
    run({{ColorGradeSaturation,25}, {ColorGradeHighlights,68.4f}, {ColorGradeShadows,10}, {ColorGradeBlowout,40}});
    run({{GammaCorrection,0}, {SceneGammaCorrection,2}, {ToneMapUINits,200}, {ToneMapVideoNits,920}});
    run({{VideoAutoHDR,0}, {ToneMapVideoNits,4000}, {BloomStrengthV2,0}, {ToneMapScaling,1}});
    run({{ToneMapType,0}, {ToneMapUINits,500}, {ColorGradeSaturationCorrection,0}, {ColorGradeExposure,0.05f}});
    run({{ToneMapType,2}, {SDRFilmicToneMapScaling,1}, {SDRFilmicToneMapGameNits,250}, {SDRFilmicLUTStrength,30}});
    run({{ToneMapType,2}, {SDRFilmicColorGradeExposure,0.91f}, {ColorGradeExposure,1.32f}, {SDRFilmicColorGradeContrast,65}});
    run({{ToneMapType,2}, {SDRFilmicToneMapScaling,1}, {SDRFilmicColorGradeHueCorrection,99}, {SDRFilmicColorGradeHueShift,75}});
    run({{SettingsMode,1}, {uiLanguage,1}, {DumpLUTShaders,1}, {GammaCorrection,2}, {SceneGammaCorrection,0}});
    CHECK(n == 12);
}

void banks(const fs::path& dir)
{
    RuntimeState runtime;
    runtime.Load(dir);
    CHECK(!runtime.SelectPreset(0) && !runtime.SelectPreset(4));
    RenoSettings shared;
    shared.uiLanguage = 1;
    shared.SettingsMode = 1;
    shared.DumpLUTShaders = 1;
    for (int i = 1; i <= 3; ++i) {
        runtime.SelectPreset(i);
        auto edited = shared;
        edited.ToneMapUINits = float(i * 100);
        edited.SDRFilmicColorGradeBlowout = float(i);
        runtime.UpdateSettings(edited);
        CHECK(runtime.SaveIfDirty());
        RuntimeState restart;
        restart.Load(dir);
        CHECK(restart.Snapshot().preset == i && restart.Snapshot().settings == edited);
    }
    CHECK(runtime.SelectPreset(2));
    runtime.ResetPreset();
    CHECK(runtime.Snapshot().settings == shared);
    CHECK(runtime.SaveIfDirty());
    RuntimeState restart;
    restart.Load(dir);
    CHECK(restart.Snapshot().preset == 2 && restart.Snapshot().settings == shared);
    for (int i : {1, 3}) {
        CHECK(restart.SelectPreset(i));
        const auto s = restart.Snapshot().settings;
        CHECK(s.ToneMapUINits == float(i * 100) && s.SDRFilmicColorGradeBlowout == float(i));
        CHECK(!s.Chinese() && s.SettingsMode == 1 && s.DumpLUTShaders == 1);
    }
}

void ownership(const fs::path& dir)
{
    RuntimeState r;
    CHECK(!r.Loaded() && !r.SetEnabled(false) && !r.SyncNr(true));
    r.Load(dir);
    CHECK(r.Snapshot().enabled && r.Snapshot().owner == Owner::RenoDx);
    CHECK(r.SyncNr(true) && r.Snapshot().owner == Owner::Nr && !r.Snapshot().enabled);
    CHECK(!r.SetEnabled(true));
    CHECK(r.SyncNr(false) && r.Snapshot().enabled);
    r.MarkBridgeReady(true);
    r.SetOutputPq(true);
    r.SetNativeStatus(true, 31);
    CHECK(r.Snapshot().nativeMask == 31 && r.Snapshot().nativeReady && r.Snapshot().outputPq);
    CHECK(r.Snapshot().RenoHdrActive() && !r.Snapshot().NrHdrActive());
    r.ReportAddonConflict(true);
    CHECK(r.Snapshot().addonConflict && !r.Snapshot().RenoHdrActive());
    r.ReportAddonConflict(false);
    CHECK(!r.Snapshot().RenoHdrActive() && !r.Snapshot().nativeMask);
    CHECK(r.SyncNr(true) && !r.Snapshot().NrHdrActive());
    r.ReportNrWrite(true);
    CHECK(r.Snapshot().NrHdrActive() && !r.Snapshot().RenoHdrActive());
    r.ReportNrWrite(false);
    CHECK(!r.Snapshot().NrHdrActive());
    r.ReportNrWrite(true);
    r.ReportAddonConflict(true);
    CHECK(!r.Snapshot().NrHdrActive() && !r.Snapshot().nrWritten);
    r.ReportAddonConflict(false);
    r.SetOutputPq(false);
    r.ReportNrWrite(true);
    CHECK(!r.Snapshot().NrHdrActive());
    r.SetOutputPq(false, true);
    r.ReportNrWrite(true);
    CHECK(r.Snapshot().NrHdrActive());
    r.MarkBridgeReady(false);
    CHECK(!r.Snapshot().nrWritten && !r.Snapshot().NrHdrActive());
    r.MarkBridgeReady(true);
    r.SetOutputPq(true);
    for (int i = 0; i < 16; ++i) {
        CHECK(!r.Snapshot().NrHdrActive());
        r.ReportNrWrite(true);
        CHECK(r.Snapshot().NrHdrActive() && !r.SetEnabled(true));
        CHECK(r.SyncNr(false) && !r.Snapshot().nrWritten && r.Snapshot().enabled);
        r.SetNativeStatus(true, 1);
        CHECK(r.Snapshot().RenoHdrActive() && !r.Snapshot().NrHdrActive());
        CHECK(r.SyncNr(true) && !r.Snapshot().nativeMask);
    }
    CHECK(r.SyncNr(false) && r.Snapshot().enabled);
    CHECK(r.SetEnabled(false) && !r.SyncNr(false));
    CHECK(r.Snapshot().owner == Owner::Sdr && r.Snapshot().nativeMask == 0 && r.SaveIfDirty());
    RuntimeState off;
    off.Load(dir);
    CHECK(!off.SyncNr(false) && off.Snapshot().manualOff && !off.Snapshot().enabled);
    CHECK(off.SetEnabled(true) && off.SaveIfDirty());
    RuntimeState on;
    on.Load(dir);
    CHECK(!on.Snapshot().manualOff && on.Snapshot().enabled);
    CHECK(on.SetEnabled(false) && on.SaveIfDirty());
    RuntimeState takeover;
    takeover.Load(dir);
    CHECK(takeover.SyncNr(true) && !takeover.Snapshot().manualOff && takeover.SaveIfDirty());
    CHECK(takeover.SyncNr(false) && takeover.Snapshot().enabled);
    RuntimeState autoMode;
    autoMode.Load(dir);
    CHECK(autoMode.Snapshot().enabled && !autoMode.Snapshot().manualOff);
    r.SetOutputPq(false, true);
    CHECK(!r.Snapshot().outputPq && r.Snapshot().outputScRgb);
    r.MarkBridgeReady(false);
    CHECK(!r.Snapshot().bridgeReady && !r.Snapshot().nativeReady && !r.Snapshot().outputScRgb);
}

void invalid(const fs::path& dir)
{
    const auto path = dir / "F6-HDR.ini";
    std::ofstream(path) << "[F6HDR]\nEnabled=invalid\nPreset=4\n[" << BaseSection
        << "]\nuiLanguage=x\n[" << PresetSections[0] << "]\nToneMapUINits=180\nToneMapGameNits=501\n"
        "SceneGammaCorrection=2.2\n[" << PresetSections[1] << "]\nToneMapUINits=275\n[other]\npreserve=yes\n";
    RuntimeState r;
    r.Load(dir);
    const auto s = r.Snapshot();
    CHECK(!s.valid && s.preset == 1 && s.settings.Chinese() && s.settings.ToneMapUINits == 180);
    CHECK(s.settings.ToneMapGameNits == 500 && s.settings.SceneGammaCorrection == 1);
    CHECK(r.SelectPreset(2) && r.Snapshot().settings.ToneMapUINits == 275);
    CHECK(r.SaveIfDirty() && r.Snapshot().valid);
    CSimpleIniA ini;
    ini.SetUnicode();
    CHECK(ini.LoadFile(path.c_str()) == SI_OK);
    CHECK(string_view(ini.GetValue("other", "preserve", "")) == "yes");
    RuntimeState bad;
    bad.Load(dir / "missing");
    CHECK(!bad.Snapshot().filePresent && bad.Snapshot().valid);
    CHECK(bad.SetEnabled(false) && !bad.SaveIfDirty());
    CHECK(bad.Snapshot().dirty && bad.Snapshot().saveFailed);
    CHECK(fs::create_directory(dir / "missing"));
    CHECK(bad.SaveIfDirty() && !bad.Snapshot().dirty && !bad.Snapshot().saveFailed);
    CHECK(fs::remove(dir / "missing" / "F6-HDR.ini") && fs::remove(dir / "missing"));

    // Exercise a real Windows sharing violation. Keep the last valid INI
    // intact and leave the new selection pending until the user retries.
    auto held = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(r.SelectPreset(3) && !r.SaveIfDirty());
    CHECK(r.Snapshot().saveFailed && r.Snapshot().dirty);
    CHECK(CloseHandle(held));
    RuntimeState previous;
    previous.Load(dir);
    CHECK(previous.Snapshot().preset == 2);
    CHECK(r.SaveIfDirty() && !r.Snapshot().saveFailed && !r.Snapshot().dirty);
    RuntimeState retry;
    retry.Load(dir);
    CHECK(retry.Snapshot().preset == 3);
}
}

int wmain(int argc, wchar_t** argv)
try
{
    if (argc == 3 && std::wstring_view(argv[1]) == L"--generate") {
        const auto dir = fs::absolute(argv[2]);
        const auto output = dir / "F6-HDR.ini";
        fs::create_directories(dir);
        if (fs::exists(output) || fs::exists(dir / "F6-HDR.ini.tmp"))
            throw std::runtime_error("Select a new directory without an existing F6-HDR.ini or staging file");
        RuntimeState fresh;
        fresh.Load(dir);
        CHECK(fresh.Snapshot().valid && !fresh.Snapshot().filePresent);
        CHECK(fresh.Snapshot().settings == RenoSettings{} && fresh.Save());
        defaults(output);
        std::puts("Generated F6-HDR.ini from factory defaults and verified all three presets");
        return 0;
    }
    if (argc > 2 || (argc == 2 && std::wstring_view(argv[1]) == L"--generate"))
        throw std::runtime_error("usage: RenoSettingsTests [F6-HDR.ini | --generate directory]");
    const auto config = argc == 2 ? fs::absolute(argv[1]) : fs::absolute("F6-HDR.ini");
    defaults(config);
    gates();
    decimals();
    const auto dir = fs::current_path() / ("RenoSettings-" + std::to_string(GetCurrentProcessId()));
    CHECK(fs::create_directory(dir));
    singles(dir);
    combos(dir);
    banks(dir);
    ownership(dir);
    invalid(dir);
    CHECK(fs::remove(dir / "F6-HDR.ini") && fs::remove(dir));
    std::printf("PASS %u checks: 46 keys, 12 combinations, 3 presets, gates, NR ownership, INI round-trip\n", checks);
    return 0;
}
catch (const std::exception& e)
{
    std::fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
}

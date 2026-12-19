// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace f6hdr
{
// The addon stores raw controls, not shader constants. In particular gamma
// is an option index and the two filmic banks must never overwrite each other.
// Ranges, precision and gates follow the 0.2026.1012.0135 settings table.
// Defaults are the machine profile from appendix B, including its 400 nit UI.
// key, zh-CN, en-US, group, bank, minimum mode, initial, min, max, control
#define F6_RENO_FIELDS(X) \
 X(SettingsMode,"设置模式","Settings Mode",Base,Shared,0,2,0,2,Mode) \
 X(uiLanguage,"语言","Language",Base,Shared,0,0,0,1,Language) \
 X(ToneMapType,"色调映射器","Tone Mapper",Tone,Shared,1,1,0,2,Mapper) \
 X(ToneMapPeakNits,"峰值亮度","Peak Brightness",Tone,Shared,0,1000,48,10000,Whole) \
 X(ToneMapGameNits,"游戏亮度","Game Brightness",Tone,Reno,1,500,48,500,Whole) \
 X(SDRFilmicToneMapGameNits,"SDR Filmic 游戏亮度","SDR Filmic Game Brightness",Tone,Filmic,1,100,48,500,Whole) \
 X(ToneMapScaling,"显示映射器","Display Mapper",Tone,Reno,2,0,0,1,Scaling) \
 X(SDRFilmicToneMapScaling,"SDR Filmic 显示映射器","SDR Filmic Display Mapper",Tone,Filmic,2,0,0,1,Scaling) \
 X(NativeFilmicStrength,"原生胶片曲线强度","Native Filmic Strength",Tone,Reno,1,100,0,100,Percent) \
 X(BloomStrengthV2,"泛光强度","Bloom Strength",Scene,Shared,0,50,0,100,Percent) \
 X(LUTStrength,"LUT 强度","LUT Strength",Scene,Reno,1,100,0,100,Whole) \
 X(SDRFilmicLUTStrength,"SDR Filmic LUT 强度","SDR Filmic LUT Strength",Scene,Filmic,1,0,0,100,Whole) \
 X(ColorGradeStrength,"色彩调整强度","Color Grading Strength",Grade,Reno,2,100,0,100,Whole) \
 X(SDRFilmicColorGradeStrength,"SDR Filmic 色彩调整强度","SDR Filmic Color Grading Strength",Grade,Filmic,2,100,0,100,Whole) \
 X(ColorGradeExposure,"曝光","Exposure",Grade,Reno,1,1.10f,0,2,Hundredths) \
 X(SDRFilmicColorGradeExposure,"SDR Filmic 曝光","SDR Filmic Exposure",Grade,Filmic,1,1,0,2,Hundredths) \
 X(ColorGradeHighlights,"高光","Highlights",Grade,Reno,1,55,0,100,Tenths) \
 X(SDRFilmicColorGradeHighlights,"SDR Filmic 高光","SDR Filmic Highlights",Grade,Filmic,1,55,0,100,Tenths) \
 X(ColorGradeShadows,"阴影","Shadows",Grade,Reno,1,50,0,100,Whole) \
 X(SDRFilmicColorGradeShadows,"SDR Filmic 阴影","SDR Filmic Shadows",Grade,Filmic,1,50,0,100,Whole) \
 X(ColorGradeContrast,"对比度","Contrast",Grade,Reno,0,50,0,100,Whole) \
 X(SDRFilmicColorGradeContrast,"SDR Filmic 对比度","SDR Filmic Contrast",Grade,Filmic,0,50,0,100,Whole) \
 X(ColorGradeContrastHighlights,"高光对比度","Contrast Highlights",Grade,Reno,2,90,0,200,Whole) \
 X(SDRFilmicColorGradeContrastHighlights,"SDR Filmic 高光对比度","SDR Filmic Contrast Highlights",Grade,Filmic,2,100,0,200,Whole) \
 X(ColorGradeContrastShadows,"阴影对比度","Contrast Shadows",Grade,Reno,2,90,0,200,Whole) \
 X(SDRFilmicColorGradeContrastShadows,"SDR Filmic 阴影对比度","SDR Filmic Contrast Shadows",Grade,Filmic,2,100,0,200,Whole) \
 X(ColorGradeAdaptationContrast,"适应对比度","Adaptation Contrast",Grade,Reno,2,100,0,200,Whole) \
 X(SDRFilmicColorGradeAdaptationContrast,"SDR Filmic 适应对比度","SDR Filmic Adaptation Contrast",Grade,Filmic,2,100,0,200,Whole) \
 X(ColorGradeSaturation,"饱和度","Saturation",Grade,Reno,0,50,0,100,Whole) \
 X(SDRFilmicColorGradeSaturation,"SDR Filmic 饱和度","SDR Filmic Saturation",Grade,Filmic,0,50,0,100,Whole) \
 X(ColorGradeHighlightSaturation,"高光饱和度","Highlight Saturation",Grade,Reno,1,50,0,100,Whole) \
 X(SDRFilmicColorGradeHighlightSaturation,"SDR Filmic 高光饱和度","SDR Filmic Highlight Saturation",Grade,Filmic,1,50,0,100,Whole) \
 X(ColorGradeBlowout,"高光溢出","Blowout",Grade,Reno,1,0,0,100,Whole) \
 X(SDRFilmicColorGradeBlowout,"SDR Filmic 高光溢出","SDR Filmic Blowout",Grade,Filmic,1,0,0,100,Whole) \
 X(ColorGradeHueCorrection,"色相恢复","Hue Restore",Grade,Reno,2,0,0,100,Whole) \
 X(SDRFilmicColorGradeHueCorrection,"SDR Filmic 色相恢复","SDR Filmic Hue Restore",Grade,Filmic,2,0,0,100,Whole) \
 X(ColorGradeSaturationCorrection,"纯度","Purity Scale",Grade,Reno,2,100,0,100,Whole) \
 X(SDRFilmicColorGradeSaturationCorrection,"SDR Filmic 纯度","SDR Filmic Purity Scale",Grade,Filmic,2,100,0,100,Whole) \
 X(ColorGradeHueShift,"高光纯度偏移","Highlight Purity Bias",Grade,Reno,2,50,0,100,Whole) \
 X(SDRFilmicColorGradeHueShift,"SDR Filmic 高光纯度偏移","SDR Filmic Highlight Purity Bias",Grade,Filmic,2,50,0,100,Whole) \
 X(SceneGammaCorrection,"伽马校正","Gamma Correction",Gamma,Shared,1,1,0,2,Gamma) \
 X(ToneMapUINits,"界面亮度","UI Brightness",Ui,Shared,0,400,48,500,Whole) \
 X(GammaCorrection,"界面伽马校正","UI Gamma Correction",Ui,Shared,1,1,0,2,Gamma) \
 X(VideoAutoHDR,"视频自动 HDR","Video Auto HDR",Video,Shared,0,1,0,1,Toggle) \
 X(ToneMapVideoNits,"视频峰值亮度","Video Peak Brightness",Video,Shared,0,600,48,4000,Whole) \
 X(DumpLUTShaders,"导出 LUT 着色器","Dump LUT Shaders",Resources,Shared,2,0,0,1,Toggle)

enum class Key : std::uint8_t
{
#define F6_RENO_ENUM(name, ...) name,
    F6_RENO_FIELDS(F6_RENO_ENUM)
#undef F6_RENO_ENUM
    Count
};
enum class Group { Base, Tone, Scene, Grade, Gamma, Ui, Video, Resources };
enum class Bank { Shared, Reno, Filmic };
enum class Control { Whole, Percent, Tenths, Hundredths, Mode, Language, Mapper, Scaling, Gamma, Toggle };

struct RenoSettings
{
#define F6_RENO_MEMBER(name, cn, en, group, bank, mode, initial, ...) float name = initial;
    F6_RENO_FIELDS(F6_RENO_MEMBER)
#undef F6_RENO_MEMBER
    bool Chinese() const { return uiLanguage == 0; }
    bool operator==(const RenoSettings&) const = default;
    float operator[](Key key) const;
    float Get(std::string_view name) const;
};

struct RenoField
{
    Key key;
    const char* name;
    const char* cn;
    const char* en;
    Group group;
    Bank bank;
    float minimumMode;
    float low;
    float high;
    Control control;
    float RenoSettings::*member;

    bool Global() const { return group == Group::Base || group == Group::Resources; }
    float Default() const { return RenoSettings{}.*member; }
    float Rounded(float value) const
    {
        // A float reciprocal under /fp:fast can round e.g. 0.05 one ULP
        // away from from_chars, making a saved slider value fail on reload.
        const double units = control == Control::Hundredths ? 100.0 : control == Control::Tenths ? 10.0 : 1.0;
        return static_cast<float>(std::round(value * units) / units);
    }

    bool Visible(const RenoSettings& s) const
    {
        if (s.SettingsMode < minimumMode) return false;
        if (group == Group::Base || key == Key::ToneMapType) return true;
        if (bank == Bank::Reno) return s.ToneMapType == 1;
        if (bank == Bank::Filmic) return s.ToneMapType == 2;
        return s.ToneMapType != 0;
    }

    bool Enabled(const RenoSettings& s) const
    {
        if (!Visible(s)) return false;
        const bool filmic = bank == Bank::Filmic;
        const bool psycho = (filmic ? s.SDRFilmicToneMapScaling : s.ToneMapScaling) == 1;
        switch (key)
        {
        case Key::ColorGradeHighlightSaturation: case Key::SDRFilmicColorGradeHighlightSaturation:
        case Key::ColorGradeHueCorrection: case Key::SDRFilmicColorGradeHueCorrection:
            return psycho;
        case Key::ColorGradeSaturationCorrection: case Key::SDRFilmicColorGradeSaturationCorrection:
            return (filmic ? s.SDRFilmicColorGradeStrength : s.ColorGradeStrength) > 0;
        case Key::ColorGradeHueShift: case Key::SDRFilmicColorGradeHueShift:
            return psycho && (filmic ? s.SDRFilmicColorGradeSaturationCorrection : s.ColorGradeSaturationCorrection) > 0;
        case Key::ToneMapVideoNits: return s.VideoAutoHDR == 1;
        default: return true;
        }
    }

    bool Parse(std::string_view text, RenoSettings& out) const
    {
        float value = 0;
        if (control == Control::Language) {
            if (text == "en-US") value = 1;
            else if (text != "zh-CN") return false;
        } else {
            const auto end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, value);
            if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value) ||
                !(value >= low && value <= high) || value != Rounded(value)) return false;
        }
        out.*member = value;
        return true;
    }
};

inline constexpr RenoField RenoFields[] = {
#define F6_RENO_DESCRIPTOR(name, cn, en, group, bank, mode, initial, lo, hi, ctl) \
    {Key::name, #name, cn, en, Group::group, Bank::bank, mode, lo, hi, Control::ctl, &RenoSettings::name},
    F6_RENO_FIELDS(F6_RENO_DESCRIPTOR)
#undef F6_RENO_DESCRIPTOR
};
#undef F6_RENO_FIELDS
static_assert(std::size(RenoFields) == 46 && std::size(RenoFields) == static_cast<size_t>(Key::Count));

inline float RenoSettings::operator[](Key key) const
{
    return this->*RenoFields[static_cast<size_t>(key)].member;
}
inline float RenoSettings::Get(std::string_view name) const
{
    for (const auto& field : RenoFields)
        if (field.name == name) return this->*field.member;
    return 0;
}
inline constexpr std::array<const char*, 3> GammaLabels = {"Off", "2.2", "2.4"};
}

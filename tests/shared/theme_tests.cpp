#include "settings.h"
#include "test.h"

#include <array>
#include <cmath>

using namespace mt;

namespace {

double luminance(uint32_t rgb) {
    const auto channel = [rgb](int shift) {
        const double srgb = static_cast<double>((rgb >> shift) & 255) / 255;
        return srgb <= 0.04045 ? srgb / 12.92 : std::pow((srgb + 0.055) / 1.055, 2.4);
    };
    return channel(16) * 0.2126 + channel(8) * 0.7152 + channel(0) * 0.0722;
}

double contrast(uint32_t first, uint32_t second) {
    const auto ratio = (luminance(first) + 0.05) / (luminance(second) + 0.05);
    return ratio < 1 ? 1 / ratio : ratio;
}

void verifyContrast(const Theme& theme) {
    for (const auto background : {theme.background, theme.surface, theme.surfaceHover, theme.surfaceSelected, theme.field}) {
        for (const auto foreground : {theme.text, theme.textMuted, theme.accentFg, theme.danger, theme.warning}) {
            MT_CHECK(contrast(foreground, background) >= 4.5);
        }
    }
    MT_CHECK(contrast(theme.success, theme.surface) >= 4.5);
    MT_CHECK(contrast(theme.success, theme.background) >= 4.5);
    MT_CHECK(contrast(theme.borderControl, theme.surface) >= 3.0);
    MT_CHECK(contrast(theme.borderControl, theme.field) >= 3.0);
    MT_CHECK(contrast(0xFFFFFF, theme.dangerFill) >= 4.5);
    for (const auto fill : {theme.accentFill, theme.accentFillHover, theme.accentFillPressed}) {
        MT_CHECK(contrast(theme.onAccent, fill) >= 4.5);
    }
    MT_EQ(theme.accent, theme.accentFill);
    MT_EQ(theme.accentText, theme.onAccent);
}

}

MT_TEST(theme_default_dark_and_light_tokens_and_contrast) {
    Settings settings;
    const auto dark = settings.theme();
    MT_EQ(dark.background, 0x15121CU);
    MT_EQ(dark.surface, 0x1F1A2BU);
    MT_EQ(dark.surfaceHover, 0x2E224DU);
    MT_EQ(dark.surfaceSelected, 0x392866U);
    MT_EQ(dark.field, 0x15121CU);
    MT_EQ(dark.border, 0x3C3747U);
    MT_EQ(dark.borderControl, 0x716C7CU);
    MT_EQ(dark.text, 0xECE8F5U);
    MT_EQ(dark.textMuted, 0x9E9AA8U);
    MT_EQ(dark.textDisabled, 0x6D6878U);
    MT_EQ(dark.accentFill, 0x7C4DFFU);
    MT_EQ(dark.accentFillHover, 0x7045E6U);
    MT_EQ(dark.accentFillPressed, 0x633ECCU);
    MT_EQ(dark.onAccent, 0xFFFFFFU);
    MT_EQ(dark.accentFg, 0xA98AFFU);
    MT_EQ(dark.danger, 0xFF7A85U);
    MT_EQ(dark.dangerFill, 0xC93545U);
    MT_EQ(dark.success, 0x5CD49AU);
    MT_EQ(dark.warning, 0xF0B64EU);
    verifyContrast(dark);

    settings.root["theme"]["mode"] = "purple-light";
    const auto light = settings.theme();
    MT_EQ(light.background, 0xF5F3F9U);
    MT_EQ(light.surface, 0xFFFFFFU);
    MT_EQ(light.surfaceHover, 0xF2EDFFU);
    MT_EQ(light.surfaceSelected, 0xE7DFFFU);
    MT_EQ(light.field, 0xFFFFFFU);
    MT_EQ(light.border, 0xDFDFE0U);
    MT_EQ(light.borderControl, 0x949298U);
    MT_EQ(light.text, 0x1C1724U);
    MT_EQ(light.textMuted, 0x67646CU);
    MT_EQ(light.textDisabled, 0xA9A7ACU);
    MT_EQ(light.accentFill, 0x7C4DFFU);
    MT_EQ(light.accentFillHover, 0x7045E6U);
    MT_EQ(light.accentFillPressed, 0x633ECCU);
    MT_EQ(light.onAccent, 0xFFFFFFU);
    MT_EQ(light.accentFg, 0x6F45E0U);
    MT_EQ(light.danger, 0xB42030U);
    MT_EQ(light.dangerFill, 0xC93545U);
    MT_EQ(light.success, 0x1D7A4CU);
    MT_EQ(light.warning, 0x8A5800U);
    verifyContrast(light);
}

MT_TEST(theme_mode_overrides_are_independent_and_metrics_are_shared) {
    Settings settings;
    settings.root["theme"] = *parseJson(R"({
        "dark":{"background":"#202122","surface":"#252627","text":"#252627"},
        "light":{"background":"#15121C","surface":"#F8F9FA","text":"#broken"},
        "accent":"#CCCCCC","radius":0,"fontSize":16,"density":1.15,"animations":false
    })");
    const auto dark = settings.theme();
    settings.root["theme"]["mode"] = "purple-light";
    const auto light = settings.theme();
    MT_EQ(dark.background, 0x202122U);
    MT_EQ(dark.surface, 0x252627U);
    MT_EQ(dark.text, 0x252627U);
    MT_EQ(dark.textMuted, dark.text);
    MT_EQ(dark.borderControl, dark.text);
    MT_EQ(light.background, 0x15121CU);
    MT_EQ(light.surface, 0xF8F9FAU);
    MT_EQ(light.field, light.surface);
    MT_EQ(light.text, 0x1C1724U);
    for (const auto& theme : std::array{dark, light}) {
        MT_EQ(theme.radius, 0.0F);
        MT_EQ(theme.fontSize, 16.0F);
        MT_EQ(theme.density, 1.15F);
        MT_CHECK(!theme.animations);
        MT_EQ(theme.accentFill, 0xCCCCCCU);
        MT_EQ(theme.onAccent, 0x15121CU);
        MT_EQ(theme.accentFillHover, 0xD1D1D1U);
        MT_EQ(theme.accentFillPressed, 0xD6D6D6U);
    }
}

MT_TEST(theme_darkens_accent_when_neither_foreground_is_readable) {
    Settings settings;
    settings.root["theme"]["accent"] = "#777777";
    const auto theme = settings.theme();
    MT_CHECK(contrast(0x777777, 0xFFFFFF) < 4.5);
    MT_CHECK(contrast(0x777777, 0x15121C) < 4.5);
    MT_EQ(theme.accentFill, 0x757575U);
    MT_EQ(theme.onAccent, 0xFFFFFFU);
    verifyContrast(theme);
}

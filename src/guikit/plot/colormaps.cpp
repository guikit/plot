#include "guikit/plot/colormaps.hpp"

#include "keel/algo.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

struct StopRgb {
    keel::f32 t;
    keel::f32 r;
    keel::f32 g;
    keel::f32 b;
};

[[nodiscard]] constexpr keel::u8 ToByte(keel::f32 v) noexcept {
    const keel::f32 clamped = (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
    return keel::as<keel::u8>(clamped * 255.0f + 0.5f);
}

[[nodiscard]] keel::StaticArray<Color, 256> BuildGradientLut(const StopRgb* stops, keel::usize count) noexcept {
    keel::StaticArray<Color, 256> lut{};
    if (stops == nullptr || count == 0u) {
        return lut;
    }
    for (keel::usize i = 0u; i < 256u; ++i) {
        const keel::f32 t = keel::as<keel::f32>(i) / 255.0f;
        keel::usize seg = 0u;
        while (seg + 1u < count && stops[seg + 1u].t < t) {
            ++seg;
        }
        if (seg + 1u >= count) {
            lut[i] = Color(ToByte(stops[count - 1u].r), ToByte(stops[count - 1u].g), ToByte(stops[count - 1u].b), 255u);
            continue;
        }
        const StopRgb& a = stops[seg];
        const StopRgb& b = stops[seg + 1u];
        const keel::f32 span = (b.t > a.t) ? (b.t - a.t) : 1.0f;
        const keel::f32 u = keel::clamp((t - a.t) / span, 0.0f, 1.0f);
        lut[i] = Color(
            ToByte(a.r + (b.r - a.r) * u),
            ToByte(a.g + (b.g - a.g) * u),
            ToByte(a.b + (b.b - a.b) * u),
            255u
        );
    }
    return lut;
}

[[nodiscard]] keel::StaticArray<Color, 256> BuildHsvLut() noexcept {
    keel::StaticArray<Color, 256> lut{};
    for (keel::usize i = 0u; i < 256u; ++i) {
        const keel::f32 h = (keel::as<keel::f32>(i) / 256.0f) * 6.0f;
        const keel::i32 sector = keel::as<keel::i32>(h) % 6;
        const keel::f32 f = h - keel::floor(h);
        keel::f32 r = 0.0f;
        keel::f32 g = 0.0f;
        keel::f32 b = 0.0f;
        switch (sector) {
            case 0: r = 1.0f; g = f; b = 0.0f; break;
            case 1: r = 1.0f - f; g = 1.0f; b = 0.0f; break;
            case 2: r = 0.0f; g = 1.0f; b = f; break;
            case 3: r = 0.0f; g = 1.0f - f; b = 1.0f; break;
            case 4: r = f; g = 0.0f; b = 1.0f; break;
            default: r = 1.0f; g = 0.0f; b = 1.0f - f; break;
        }
        lut[i] = Color(ToByte(r), ToByte(g), ToByte(b), 255u);
    }
    return lut;
}

[[nodiscard]] bool EqualsIgnoreCase(keel::StringRef a, keel::StringRef b) noexcept {
    if (a.size() != b.size()) return false;
    for (keel::usize i = 0u; i < a.size(); ++i) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = keel::as<char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = keel::as<char>(cb + ('a' - 'A'));
        if (ca != cb) return false;
    }
    return true;
}

constexpr StopRgb kParulaStops[] = {
    {0.00f, 0.2422f, 0.1504f, 0.6603f},
    {0.125f, 0.2810f, 0.3228f, 0.9579f},
    {0.25f, 0.1786f, 0.5289f, 0.9682f},
    {0.375f, 0.0689f, 0.6948f, 0.8394f},
    {0.50f, 0.2161f, 0.7843f, 0.5923f},
    {0.625f, 0.5625f, 0.8086f, 0.3359f},
    {0.75f, 0.8794f, 0.7376f, 0.2038f},
    {0.875f, 0.9906f, 0.7905f, 0.1942f},
    {1.00f, 0.9769f, 0.9839f, 0.0805f},
};

constexpr StopRgb kJetStops[] = {
    {0.000f, 0.0f, 0.0f, 0.5156f},
    {0.125f, 0.0f, 0.0f, 1.0f},
    {0.375f, 0.0f, 1.0f, 1.0f},
    {0.625f, 1.0f, 1.0f, 0.0f},
    {0.875f, 1.0f, 0.0f, 0.0f},
    {1.000f, 0.5f, 0.0f, 0.0f},
};

constexpr StopRgb kCoolStops[] = {
    {0.00f, 0.0f, 1.0f, 1.0f},
    {1.00f, 1.0f, 0.0f, 1.0f},
};

constexpr StopRgb kSpringStops[] = {
    {0.00f, 1.0f, 0.0f, 1.0f},
    {1.00f, 1.0f, 1.0f, 0.0f},
};

constexpr StopRgb kSummerStops[] = {
    {0.00f, 0.0f, 0.5f, 0.4f},
    {1.00f, 1.0f, 1.0f, 0.4f},
};

constexpr StopRgb kAutumnStops[] = {
    {0.00f, 1.0f, 0.0f, 0.0f},
    {1.00f, 1.0f, 1.0f, 0.0f},
};

constexpr StopRgb kWinterStops[] = {
    {0.00f, 0.0f, 0.0f, 1.0f},
    {1.00f, 0.0f, 1.0f, 0.5f},
};

constexpr StopRgb kCopperStops[] = {
    {0.00f, 0.0f, 0.0f, 0.0f},
    {0.80f, 1.0f, 0.625f, 0.398f},
    {1.00f, 1.0f, 0.781f, 0.498f},
};

constexpr StopRgb kPinkStops[] = {
    {0.00f, 0.0f, 0.0f, 0.0f},
    {0.375f, 0.59f, 0.43f, 0.43f},
    {0.75f, 0.90f, 0.76f, 0.65f},
    {1.00f, 1.0f, 1.0f, 1.0f},
};

constexpr StopRgb kCoolwarmStops[] = {
    {0.00f, 0.230f, 0.299f, 0.754f},
    {0.25f, 0.553f, 0.690f, 0.996f},
    {0.50f, 0.865f, 0.865f, 0.865f},
    {0.75f, 0.957f, 0.596f, 0.478f},
    {1.00f, 0.706f, 0.016f, 0.150f},
};

constexpr keel::StringRef kBuiltinNames[] = {
    "parula", "viridis", "turbo", "plasma", "inferno", "magma", "cividis",
    "gray", "bone", "hot", "copper", "pink",
    "coolwarm", "jet", "hsv", "cool", "winter", "autumn", "spring", "summer"
};

constexpr ColormapDescriptor kBuiltinDescriptors[] = {
    {"parula",   "Parula",   ColormapCategory::Perceptual},
    {"viridis",  "Viridis",  ColormapCategory::Perceptual},
    {"turbo",    "Turbo",    ColormapCategory::Perceptual},
    {"plasma",   "Plasma",   ColormapCategory::Perceptual},
    {"inferno",  "Inferno",  ColormapCategory::Perceptual},
    {"magma",    "Magma",    ColormapCategory::Perceptual},
    {"cividis",  "Cividis",  ColormapCategory::Perceptual},
    {"gray",     "Gray",     ColormapCategory::Sequential},
    {"bone",     "Bone",     ColormapCategory::Sequential},
    {"hot",      "Hot",      ColormapCategory::Sequential},
    {"copper",   "Copper",   ColormapCategory::Sequential},
    {"pink",     "Pink",     ColormapCategory::Sequential},
    {"coolwarm", "Coolwarm", ColormapCategory::DivergingCyclic},
    {"jet",      "Jet",      ColormapCategory::DivergingCyclic},
    {"hsv",      "HSV",      ColormapCategory::DivergingCyclic},
    {"cool",     "Cool",     ColormapCategory::DivergingCyclic},
    {"winter",   "Winter",   ColormapCategory::DivergingCyclic},
    {"autumn",   "Autumn",   ColormapCategory::DivergingCyclic},
    {"spring",   "Spring",   ColormapCategory::DivergingCyclic},
    {"summer",   "Summer",   ColormapCategory::DivergingCyclic},
};

constexpr Color kClassicCycle[7] = {
    Color(0u, 114u, 189u, 255u),
    Color(217u, 83u, 25u, 255u),
    Color(237u, 177u, 32u, 255u),
    Color(126u, 47u, 142u, 255u),
    Color(119u, 172u, 48u, 255u),
    Color(77u, 190u, 238u, 255u),
    Color(162u, 20u, 47u, 255u),
};

constexpr Color kModernCycle[7] = {
    Color(17u, 113u, 190u, 255u),
    Color(221u, 84u, 0u, 255u),
    Color(237u, 177u, 32u, 255u),
    Color(133u, 22u, 209u, 255u),
    Color(59u, 170u, 50u, 255u),
    Color(47u, 190u, 239u, 255u),
    Color(209u, 4u, 139u, 255u),
};

constexpr Color kOkabeItoCycle[7] = {
    Color(0u, 114u, 178u, 255u),
    Color(230u, 159u, 0u, 255u),
    Color(0u, 158u, 115u, 255u),
    Color(213u, 94u, 0u, 255u),
    Color(86u, 180u, 233u, 255u),
    Color(204u, 121u, 167u, 255u),
    Color(240u, 228u, 66u, 255u),
};

constexpr Color kHighContrastLight[7] = {
    Color(0u, 68u, 136u, 255u),
    Color(187u, 85u, 102u, 255u),
    Color(221u, 170u, 51u, 255u),
    Color(17u, 119u, 51u, 255u),
    Color(136u, 34u, 85u, 255u),
    Color(51u, 187u, 238u, 255u),
    Color(0u, 0u, 0u, 255u),
};

constexpr Color kHighContrastDark[7] = {
    Color(102u, 178u, 255u, 255u),
    Color(255u, 107u, 129u, 255u),
    Color(255u, 214u, 70u, 255u),
    Color(82u, 224u, 130u, 255u),
    Color(209u, 130u, 255u, 255u),
    Color(77u, 230u, 255u, 255u),
    Color(241u, 245u, 249u, 255u),
};

constexpr Color kMonochromeLight[7] = {
    Color(20u, 20u, 20u, 255u),
    Color(68u, 68u, 68u, 255u),
    Color(112u, 112u, 112u, 255u),
    Color(152u, 152u, 152u, 255u),
    Color(44u, 44u, 44u, 255u),
    Color(92u, 92u, 92u, 255u),
    Color(136u, 136u, 136u, 255u),
};

constexpr Color kMonochromeDark[7] = {
    Color(240u, 242u, 245u, 255u),
    Color(196u, 200u, 208u, 255u),
    Color(156u, 163u, 175u, 255u),
    Color(118u, 126u, 138u, 255u),
    Color(218u, 222u, 228u, 255u),
    Color(176u, 182u, 192u, 255u),
    Color(136u, 144u, 156u, 255u),
};

} // namespace

keel::ArrayRef<Color> ResolveGuiColormapLut(Colormap map) noexcept {
    const auto& lut = GetColormapLut(map, false);
    return keel::ArrayRef<Color>(lut.data(), lut.size());
}

keel::ArrayRef<Color> ResolveNamedColormapLut(keel::StringRef name) noexcept {
    static const keel::StaticArray<Color, 256> kParula = BuildGradientLut(kParulaStops, sizeof(kParulaStops) / sizeof(kParulaStops[0]));
    static const keel::StaticArray<Color, 256> kJet = BuildGradientLut(kJetStops, sizeof(kJetStops) / sizeof(kJetStops[0]));
    static const keel::StaticArray<Color, 256> kCool = BuildGradientLut(kCoolStops, sizeof(kCoolStops) / sizeof(kCoolStops[0]));
    static const keel::StaticArray<Color, 256> kSpring = BuildGradientLut(kSpringStops, sizeof(kSpringStops) / sizeof(kSpringStops[0]));
    static const keel::StaticArray<Color, 256> kSummer = BuildGradientLut(kSummerStops, sizeof(kSummerStops) / sizeof(kSummerStops[0]));
    static const keel::StaticArray<Color, 256> kAutumn = BuildGradientLut(kAutumnStops, sizeof(kAutumnStops) / sizeof(kAutumnStops[0]));
    static const keel::StaticArray<Color, 256> kWinter = BuildGradientLut(kWinterStops, sizeof(kWinterStops) / sizeof(kWinterStops[0]));
    static const keel::StaticArray<Color, 256> kCopper = BuildGradientLut(kCopperStops, sizeof(kCopperStops) / sizeof(kCopperStops[0]));
    static const keel::StaticArray<Color, 256> kPink = BuildGradientLut(kPinkStops, sizeof(kPinkStops) / sizeof(kPinkStops[0]));
    static const keel::StaticArray<Color, 256> kCoolwarm = BuildGradientLut(kCoolwarmStops, sizeof(kCoolwarmStops) / sizeof(kCoolwarmStops[0]));
    static const keel::StaticArray<Color, 256> kHsv = BuildHsvLut();

    if (name.empty() || EqualsIgnoreCase(name, "parula")) {
        return keel::ArrayRef<Color>(kParula.data(), kParula.size());
    }
    if (EqualsIgnoreCase(name, "viridis")) return ResolveGuiColormapLut(Colormap::Viridis);
    if (EqualsIgnoreCase(name, "turbo")) return ResolveGuiColormapLut(Colormap::Turbo);
    if (EqualsIgnoreCase(name, "inferno")) return ResolveGuiColormapLut(Colormap::Inferno);
    if (EqualsIgnoreCase(name, "magma")) return ResolveGuiColormapLut(Colormap::Magma);
    if (EqualsIgnoreCase(name, "plasma")) return ResolveGuiColormapLut(Colormap::Plasma);
    if (EqualsIgnoreCase(name, "cividis")) return ResolveGuiColormapLut(Colormap::Cividis);
    if (EqualsIgnoreCase(name, "jet")) return keel::ArrayRef<Color>(kJet.data(), kJet.size());
    if (EqualsIgnoreCase(name, "hot")) return ResolveGuiColormapLut(Colormap::Hot);
    if (EqualsIgnoreCase(name, "gray") || EqualsIgnoreCase(name, "grayscale") || EqualsIgnoreCase(name, "grey")) {
        return ResolveGuiColormapLut(Colormap::Grayscale);
    }
    if (EqualsIgnoreCase(name, "bone")) return ResolveGuiColormapLut(Colormap::Bone);
    if (EqualsIgnoreCase(name, "cool")) return keel::ArrayRef<Color>(kCool.data(), kCool.size());
    if (EqualsIgnoreCase(name, "spring")) return keel::ArrayRef<Color>(kSpring.data(), kSpring.size());
    if (EqualsIgnoreCase(name, "summer")) return keel::ArrayRef<Color>(kSummer.data(), kSummer.size());
    if (EqualsIgnoreCase(name, "autumn")) return keel::ArrayRef<Color>(kAutumn.data(), kAutumn.size());
    if (EqualsIgnoreCase(name, "winter")) return keel::ArrayRef<Color>(kWinter.data(), kWinter.size());
    if (EqualsIgnoreCase(name, "copper")) return keel::ArrayRef<Color>(kCopper.data(), kCopper.size());
    if (EqualsIgnoreCase(name, "pink")) return keel::ArrayRef<Color>(kPink.data(), kPink.size());
    if (EqualsIgnoreCase(name, "coolwarm")) return keel::ArrayRef<Color>(kCoolwarm.data(), kCoolwarm.size());
    if (EqualsIgnoreCase(name, "hsv")) return keel::ArrayRef<Color>(kHsv.data(), kHsv.size());

    return keel::ArrayRef<Color>(kParula.data(), kParula.size());
}

keel::ArrayRef<keel::StringRef> ListBuiltinColormapNames() noexcept {
    return keel::ArrayRef<keel::StringRef>(kBuiltinNames, sizeof(kBuiltinNames) / sizeof(kBuiltinNames[0]));
}

keel::ArrayRef<ColormapDescriptor> ListBuiltinColormaps() noexcept {
    return keel::ArrayRef<ColormapDescriptor>(kBuiltinDescriptors, sizeof(kBuiltinDescriptors) / sizeof(kBuiltinDescriptors[0]));
}

keel::ArrayRef<Color> SeriesPaletteColors(SeriesPalette pal, bool darkSurface) noexcept {
    switch (pal) {
        case SeriesPalette::Classic:
            return keel::ArrayRef<Color>(kClassicCycle, 7u);
        case SeriesPalette::Modern:
            return keel::ArrayRef<Color>(kModernCycle, 7u);
        case SeriesPalette::OkabeIto:
            return keel::ArrayRef<Color>(kOkabeItoCycle, 7u);
        case SeriesPalette::HighContrast:
            return darkSurface
                ? keel::ArrayRef<Color>(kHighContrastDark, 7u)
                : keel::ArrayRef<Color>(kHighContrastLight, 7u);
        case SeriesPalette::Monochrome:
            return darkSurface
                ? keel::ArrayRef<Color>(kMonochromeDark, 7u)
                : keel::ArrayRef<Color>(kMonochromeLight, 7u);
    }
    return keel::ArrayRef<Color>(kClassicCycle, 7u);
}

keel::StringRef SeriesPaletteLabel(SeriesPalette pal) noexcept {
    switch (pal) {
        case SeriesPalette::Classic:      return "Classic";
        case SeriesPalette::Modern:       return "Modern";
        case SeriesPalette::OkabeIto:     return "Okabe-Ito";
        case SeriesPalette::HighContrast: return "High Contrast";
        case SeriesPalette::Monochrome:   return "Monochrome";
    }
    return "Classic";
}

} // namespace guikit::plot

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

constexpr keel::StringRef kBuiltinNames[] = {
    "parula", "viridis", "turbo", "inferno", "magma", "plasma",
    "cividis", "jet", "hot", "cool", "spring", "summer",
    "autumn", "winter", "gray", "bone", "copper", "pink", "hsv"
};

} // namespace

keel::ArrayRef<Color> ResolveGuiColormapLut(Colormap map) noexcept {
    const auto& lut = GetColormapLut(map, false);
    return keel::ArrayRef<Color>(lut.data(), lut.size());
}

keel::ArrayRef<Color> ResolveNamedColormapLut(keel::StringRef name) noexcept {
    static const keel::StaticArray<Color, 256> kParula = BuildGradientLut(kParulaStops, sizeof(kParulaStops) / sizeof(kParulaStops[0]));
    static const keel::StaticArray<Color, 256> kCool = BuildGradientLut(kCoolStops, sizeof(kCoolStops) / sizeof(kCoolStops[0]));
    static const keel::StaticArray<Color, 256> kSpring = BuildGradientLut(kSpringStops, sizeof(kSpringStops) / sizeof(kSpringStops[0]));
    static const keel::StaticArray<Color, 256> kSummer = BuildGradientLut(kSummerStops, sizeof(kSummerStops) / sizeof(kSummerStops[0]));
    static const keel::StaticArray<Color, 256> kAutumn = BuildGradientLut(kAutumnStops, sizeof(kAutumnStops) / sizeof(kAutumnStops[0]));
    static const keel::StaticArray<Color, 256> kWinter = BuildGradientLut(kWinterStops, sizeof(kWinterStops) / sizeof(kWinterStops[0]));
    static const keel::StaticArray<Color, 256> kCopper = BuildGradientLut(kCopperStops, sizeof(kCopperStops) / sizeof(kCopperStops[0]));
    static const keel::StaticArray<Color, 256> kPink = BuildGradientLut(kPinkStops, sizeof(kPinkStops) / sizeof(kPinkStops[0]));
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
    if (EqualsIgnoreCase(name, "jet")) return ResolveGuiColormapLut(Colormap::Jet);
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
    if (EqualsIgnoreCase(name, "hsv")) return keel::ArrayRef<Color>(kHsv.data(), kHsv.size());

    return keel::ArrayRef<Color>(kParula.data(), kParula.size());
}

keel::ArrayRef<keel::StringRef> ListBuiltinColormapNames() noexcept {
    return keel::ArrayRef<keel::StringRef>(kBuiltinNames, sizeof(kBuiltinNames) / sizeof(kBuiltinNames[0]));
}

} // namespace guikit::plot

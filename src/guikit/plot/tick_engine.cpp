#include "guikit/plot/tick_engine.hpp"

#include "keel/format.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

[[nodiscard]] keel::f64 ChooseNiceStep(keel::f64 span, keel::i32 targetTicks) noexcept {
    if (!(span > 0.0) || !keel::is_finite(span)) {
        return 1.0;
    }
    const keel::f64 raw = span / keel::as<keel::f64>(keel::max<keel::i32>(2, targetTicks));
    const keel::f64 exp10 = keel::floor(keel::log10(raw));
    const keel::f64 base = keel::pow(10.0, exp10);
    const keel::f64 frac = raw / base;
    keel::f64 mult = 10.0;
    if (frac <= 1.5) mult = 1.0;
    else if (frac <= 3.0) mult = 2.0;
    else if (frac <= 7.0) mult = 5.0;
    return mult * base;
}

} // namespace

keel::String TickEngine::FormatValueCompact(keel::f64 v) {
    if (!keel::is_finite(v)) {
        return keel::is_nan(v) ? keel::String::from("NaN") : keel::String::from(v > 0.0 ? "Inf" : "-Inf");
    }
    if (keel::abs(v) < 1e-13) {
        return keel::String::from("0");
    }
    const keel::f64 av = keel::abs(v);
    if (av >= 1e-3 && av < 1e6) {
        const keel::i64 iv = keel::round_i64(v);
        if (keel::abs(v - keel::as<keel::f64>(iv)) <= 1e-9 * keel::max(1.0, av)) {
            return keel::format("{}", iv);
        }
    }
    return keel::format("{:.5g}", v);
}

ComputedAxisTicks TickEngine::ComputeLinear(
    keel::f64 lo,
    keel::f64 hi,
    keel::f32 spanPx,
    bool isHorizontal,
    keel::ArrayRef<keel::f64> manualTicks,
    keel::ArrayRef<keel::StringRef> manualLabels
) {
    ComputedAxisTicks out;
    if (!(hi > lo) || !keel::is_finite(lo) || !keel::is_finite(hi)) {
        return out;
    }

    if (!manualTicks.empty()) {
        for (keel::usize i = 0u; i < manualTicks.size(); ++i) {
            const keel::f64 tv = manualTicks[i];
            if (tv < lo - (hi - lo) * 1e-6 || tv > hi + (hi - lo) * 1e-6) continue;
            out.majorValues.push_back(tv);
            if (!manualLabels.empty()) {
                out.majorLabels.push_back(keel::String::from(manualLabels[i % manualLabels.size()]));
            } else {
                out.majorLabels.push_back(FormatValueCompact(tv));
            }
        }
        return out;
    }

    const keel::f32 pxPerTick = isHorizontal ? 72.0f : 44.0f;
    const keel::i32 target = keel::clamp<keel::i32>(
        keel::as<keel::i32>(spanPx / pxPerTick),
        2,
        12
    );
    const keel::f64 span = hi - lo;
    const keel::f64 step = ChooseNiceStep(span, target);
    if (!(step > 0.0)) return out;

    const keel::f64 maxAbs = keel::max(keel::abs(lo), keel::abs(hi));
    keel::f64 scaleInv = 1.0;
    if (manualLabels.empty() && maxAbs > 0.0 && (maxAbs >= 1.0e5 || maxAbs < 1.0e-3)) {
        const keel::i32 expK = keel::as<keel::i32>(keel::floor(keel::log10(maxAbs)));
        if (expK != 0) {
            out.sciExponent = expK;
            scaleInv = keel::pow(10.0, -keel::as<keel::f64>(expK));
        }
    }

    const keel::f64 first = keel::ceil(lo / step - 1e-9) * step;
    for (keel::i32 k = 0; k < 64; ++k) {
        keel::f64 tv = first + keel::as<keel::f64>(k) * step;
        if (tv > hi + step * 1e-9) break;
        if (keel::abs(tv) < step * 1e-10) tv = 0.0;
        out.majorValues.push_back(tv);
        if (!manualLabels.empty()) {
            out.majorLabels.push_back(keel::String::from(manualLabels[keel::as<keel::usize>(k) % manualLabels.size()]));
        } else {
            out.majorLabels.push_back(FormatValueCompact(tv * scaleInv));
        }
    }

    const keel::f64 minorStep = step / 5.0;
    if (minorStep > 0.0) {
        const keel::f64 mFirst = keel::ceil(lo / minorStep - 1e-9) * minorStep;
        for (keel::i32 k = 0; k < 320; ++k) {
            const keel::f64 mv = mFirst + keel::as<keel::f64>(k) * minorStep;
            if (mv > hi + minorStep * 1e-9) break;
            bool onMajor = false;
            for (keel::usize j = 0u; j < out.majorValues.size(); ++j) {
                if (keel::abs(mv - out.majorValues[j]) <= minorStep * 0.08) {
                    onMajor = true;
                    break;
                }
            }
            if (!onMajor) {
                out.minorValues.push_back(mv);
            }
        }
    }

    return out;
}

ComputedAxisTicks TickEngine::ComputeLog10(
    keel::f64 lo,
    keel::f64 hi,
    keel::f32 spanPx,
    keel::ArrayRef<keel::f64> manualTicks,
    keel::ArrayRef<keel::StringRef> manualLabels
) {
    ComputedAxisTicks out;
    if (lo <= 0.0 || hi <= lo || !keel::is_finite(lo) || !keel::is_finite(hi)) {
        return ComputeLinear(lo, hi, spanPx, true, manualTicks, manualLabels);
    }

    if (!manualTicks.empty()) {
        for (keel::usize i = 0u; i < manualTicks.size(); ++i) {
            const keel::f64 tv = manualTicks[i];
            if (tv <= 0.0 || tv < lo * 0.999999 || tv > hi * 1.000001) continue;
            out.majorValues.push_back(tv);
            out.majorLabels.push_back(!manualLabels.empty()
                ? keel::String::from(manualLabels[i % manualLabels.size()])
                : FormatValueCompact(tv));
        }
        return out;
    }

    const keel::i32 eMin = keel::as<keel::i32>(keel::floor(keel::log10(lo)));
    const keel::i32 eMax = keel::as<keel::i32>(keel::ceil(keel::log10(hi)));
    const keel::i32 nDecades = keel::max<keel::i32>(1, eMax - eMin);
    const keel::i32 maxTicks = keel::max<keel::i32>(2, keel::as<keel::i32>(spanPx / 54.0f));
    const keel::i32 decStride = keel::max<keel::i32>(1, (nDecades + maxTicks - 1) / maxTicks);

    for (keel::i32 e = eMin; e <= eMax; e += decStride) {
        const keel::f64 v = keel::pow(10.0, keel::as<keel::f64>(e));
        if (v >= lo * 0.999999 && v <= hi * 1.000001) {
            out.majorValues.push_back(v);
            out.majorLabels.push_back(keel::format("10^{}", e));
        }
    }

    if (out.majorValues.size() < 2u) {
        return ComputeLinear(lo, hi, spanPx, true, manualTicks, manualLabels);
    }

    if (nDecades <= 14) {
        for (keel::i32 e = eMin; e <= eMax; ++e) {
            const keel::f64 base = keel::pow(10.0, keel::as<keel::f64>(e));
            for (keel::i32 m = 2; m <= 9; ++m) {
                const keel::f64 mv = base * keel::as<keel::f64>(m);
                if (mv >= lo && mv <= hi) {
                    out.minorValues.push_back(mv);
                }
            }
        }
    }

    return out;
}

ComputedPolarTicks TickEngine::ComputePolar(
    keel::f64 rLo,
    keel::f64 rHi,
    keel::f32 radiusPx,
    keel::ArrayRef<keel::f64> manualR,
    keel::ArrayRef<keel::f64> manualThetaDeg,
    keel::ArrayRef<keel::StringRef> manualThetaLabels
) {
    ComputedPolarTicks out;
    const ComputedAxisTicks rt = ComputeLinear(rLo, rHi, keel::max(60.0f, radiusPx), false, manualR, {});
    for (keel::usize i = 0u; i < rt.majorValues.size(); ++i) {
        if (rt.majorValues[i] > rLo + (rHi - rLo) * 0.04) {
            out.rValues.push_back(rt.majorValues[i]);
            out.rLabels.push_back(FormatValueCompact(rt.majorValues[i]));
        }
    }

    if (!manualThetaDeg.empty()) {
        for (keel::usize i = 0u; i < manualThetaDeg.size(); ++i) {
            out.thetaDeg.push_back(manualThetaDeg[i]);
            out.thetaLabels.push_back(!manualThetaLabels.empty()
                ? keel::String::from(manualThetaLabels[i % manualThetaLabels.size()])
                : keel::format("{}°", FormatValueCompact(manualThetaDeg[i])));
        }
    } else {
        for (keel::i32 deg = 0; deg < 360; deg += 30) {
            out.thetaDeg.push_back(keel::as<keel::f64>(deg));
            out.thetaLabels.push_back(keel::format("{}°", deg));
        }
    }
    return out;
}

keel::f32 TickEngine::DataToScreenX(
    keel::f64 x,
    keel::f64 xLo,
    keel::f64 xHi,
    bool xLog,
    bool xReverse,
    Rect plotRect
) noexcept {
    keel::f64 t = 0.0;
    if (xLog && x > 0.0 && xLo > 0.0 && xHi > xLo) {
        t = (keel::log10(x) - keel::log10(xLo)) / (keel::log10(xHi) - keel::log10(xLo));
    } else {
        const keel::f64 span = (xHi > xLo) ? (xHi - xLo) : 1.0;
        t = (x - xLo) / span;
    }
    if (xReverse) {
        t = 1.0 - t;
    }
    return plotRect.x + keel::as<keel::f32>(t) * plotRect.w;
}

keel::f32 TickEngine::DataToScreenY(
    keel::f64 y,
    keel::f64 yLo,
    keel::f64 yHi,
    bool yLog,
    bool yReverse,
    Rect plotRect
) noexcept {
    keel::f64 t = 0.0;
    if (yLog && y > 0.0 && yLo > 0.0 && yHi > yLo) {
        t = (keel::log10(y) - keel::log10(yLo)) / (keel::log10(yHi) - keel::log10(yLo));
    } else {
        const keel::f64 span = (yHi > yLo) ? (yHi - yLo) : 1.0;
        t = (y - yLo) / span;
    }
    if (!yReverse) {
        t = 1.0 - t;
    }
    return plotRect.y + keel::as<keel::f32>(t) * plotRect.h;
}

keel::f64 TickEngine::ScreenToDataX(
    keel::f32 sx,
    keel::f64 xLo,
    keel::f64 xHi,
    bool xLog,
    bool xReverse,
    Rect plotRect
) noexcept {
    keel::f64 t = (plotRect.w > 1.0f) ? keel::as<keel::f64>((sx - plotRect.x) / plotRect.w) : 0.0;
    if (xReverse) t = 1.0 - t;
    if (xLog && xLo > 0.0 && xHi > xLo) {
        const keel::f64 l0 = keel::log10(xLo);
        const keel::f64 l1 = keel::log10(xHi);
        return keel::pow(10.0, l0 + t * (l1 - l0));
    }
    return xLo + t * (xHi - xLo);
}

keel::f64 TickEngine::ScreenToDataY(
    keel::f32 sy,
    keel::f64 yLo,
    keel::f64 yHi,
    bool yLog,
    bool yReverse,
    Rect plotRect
) noexcept {
    keel::f64 t = (plotRect.h > 1.0f) ? keel::as<keel::f64>((sy - plotRect.y) / plotRect.h) : 0.0;
    if (!yReverse) t = 1.0 - t;
    if (yLog && yLo > 0.0 && yHi > yLo) {
        const keel::f64 l0 = keel::log10(yLo);
        const keel::f64 l1 = keel::log10(yHi);
        return keel::pow(10.0, l0 + t * (l1 - l0));
    }
    return yLo + t * (yHi - yLo);
}

void TickEngine::ZoomInterval(
    keel::f64& lo,
    keel::f64& hi,
    keel::f64 anchorNorm,
    keel::f64 factor,
    bool isLog,
    bool isReverse
) noexcept {
    if (!(hi > lo) || !(factor > 0.0)) return;
    const keel::f64 a = isReverse ? (1.0 - anchorNorm) : anchorNorm;
    if (isLog && lo > 0.0) {
        const keel::f64 l0 = keel::log10(lo);
        const keel::f64 l1 = keel::log10(hi);
        const keel::f64 span = keel::clamp((l1 - l0) * factor, 1e-8, 300.0);
        const keel::f64 pivot = l0 + a * (l1 - l0);
        lo = keel::pow(10.0, pivot - a * span);
        hi = keel::pow(10.0, pivot + (1.0 - a) * span);
    } else {
        const keel::f64 span = keel::clamp((hi - lo) * factor, 1e-12, 1e200);
        const keel::f64 pivot = lo + a * (hi - lo);
        lo = pivot - a * span;
        hi = pivot + (1.0 - a) * span;
    }
}

void TickEngine::PanInterval(
    keel::f64& lo,
    keel::f64& hi,
    keel::f64 deltaNorm,
    bool isLog,
    bool isReverse
) noexcept {
    if (!(hi > lo)) return;
    const keel::f64 dn = isReverse ? -deltaNorm : deltaNorm;
    if (isLog && lo > 0.0) {
        const keel::f64 l0 = keel::log10(lo);
        const keel::f64 l1 = keel::log10(hi);
        const keel::f64 shift = dn * (l1 - l0);
        lo = keel::pow(10.0, l0 + shift);
        hi = keel::pow(10.0, l1 + shift);
    } else {
        const keel::f64 shift = dn * (hi - lo);
        lo += shift;
        hi += shift;
    }
}

} // namespace guikit::plot

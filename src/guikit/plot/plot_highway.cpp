#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY

#include "guikit/plot/plot_simd.hpp"
#include "keel/math.h"

#undef HWY_TARGET_INCLUDE
#define HWY_TARGET_INCLUDE "guikit/plot/plot_highway.cpp"
#include <hwy/foreach_target.h>
#include <hwy/highway.h>

HWY_BEFORE_NAMESPACE();
namespace guikit::plot::detail::HWY_NAMESPACE {

namespace hn = hwy::HWY_NAMESPACE;

[[nodiscard]] HWY_INLINE keel::u32 PackAbgrScalar(keel::u8 r, keel::u8 g, keel::u8 b, keel::u8 a) noexcept {
    return (keel::as<keel::u32>(a) << 24u) |
           (keel::as<keel::u32>(b) << 16u) |
           (keel::as<keel::u32>(g) << 8u)  |
           keel::as<keel::u32>(r);
}

bool IsMonotonicNonDecreasingF64Impl(const keel::f64* x, keel::usize n) {
    if (!x || n < 2u) return false;
    if (!keel::is_finite(x[0u])) return false;
    keel::usize i = 1u;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df;
    const keel::usize lanes = hn::Lanes(df);
    if (lanes >= 2u) {
        for (; i + lanes <= n; i += lanes) {
            const auto vprev = hn::LoadU(df, x + i - 1u);
            const auto vcur = hn::LoadU(df, x + i);
            const auto ok = hn::And(hn::And(hn::IsFinite(vprev), hn::IsFinite(vcur)), hn::Ge(vcur, vprev));
            if (!hn::AllTrue(df, ok)) {
                return false;
            }
        }
    }
#endif
    keel::f64 prev = x[i - 1u];
    for (; i < n; ++i) {
        const keel::f64 v = x[i];
        if (!keel::is_finite(v) || v < prev) return false;
        prev = v;
    }
    return true;
}

void ScanDecimateBucketF64Impl(
    const keel::f64* x,
    const keel::f64* y,
    keel::usize b0,
    keel::usize b1,
    bool& outHasFinite,
    bool& outSawNan,
    keel::usize& outFirstIdx,
    keel::usize& outLastIdx,
    keel::usize& outMinIdx,
    keel::usize& outMaxIdx,
    keel::f64& outMinY,
    keel::f64& outMaxY
) {
    bool hasFinite = false;
    bool sawNan = false;
    keel::usize firstIdx = b0;
    keel::usize lastIdx = b0;
    keel::usize minIdx = b0;
    keel::usize maxIdx = b0;
    keel::f64 minY = 0.0;
    keel::f64 maxY = 0.0;

    keel::usize i = b0;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df;
    const keel::usize lanes = hn::Lanes(df);
    if (lanes >= 2u && (b1 - b0) >= lanes * 2u) {
        auto vminY = hn::Set(df, keel::Limits<keel::f64>::infinity());
        auto vmaxY = hn::Set(df, -keel::Limits<keel::f64>::infinity());
        bool anyNanVec = false;
        bool anyFinVec = false;
        keel::usize fastStart = b0;
        for (; i + lanes <= b1; i += lanes) {
            const auto vx = hn::LoadU(df, x + i);
            const auto vy = hn::LoadU(df, y + i);
            const auto fin = hn::And(hn::IsFinite(vx), hn::IsFinite(vy));
            if (hn::AllTrue(df, fin)) {
                anyFinVec = true;
                vminY = hn::Min(vminY, vy);
                vmaxY = hn::Max(vmaxY, vy);
            } else {
                anyNanVec = true;
                // Break back to scalar so exact first/last/min/max indices stay bit-identical
                break;
            }
        }
        if (anyFinVec && !anyNanVec && i == b1) {
            // Fast all-finite path: find exact first/last/min/max indices via target values
            minY = hn::ReduceMin(df, vminY);
            maxY = hn::ReduceMax(df, vmaxY);
            firstIdx = fastStart;
            lastIdx = b1 - 1u;
            minIdx = firstIdx;
            maxIdx = firstIdx;
            bool foundMin = false;
            bool foundMax = false;
            for (keel::usize k = fastStart; k < b1; ++k) {
                const keel::f64 yv = y[k];
                if (!foundMin && yv == minY) { minIdx = k; foundMin = true; }
                if (!foundMax && yv == maxY) { maxIdx = k; foundMax = true; }
                if (foundMin && foundMax) break;
            }
            outHasFinite = true;
            outSawNan = false;
            outFirstIdx = firstIdx;
            outLastIdx = lastIdx;
            outMinIdx = minIdx;
            outMaxIdx = maxIdx;
            outMinY = minY;
            outMaxY = maxY;
            return;
        }
        // Fallback: scan from b0 when NaNs encountered for exact index parity
        i = b0;
    }
#endif

    for (; i < b1; ++i) {
        const keel::f64 px = x[i];
        const keel::f64 py = y[i];
        if (!keel::is_finite(px) || !keel::is_finite(py)) {
            sawNan = true;
            continue;
        }
        if (!hasFinite) {
            hasFinite = true;
            firstIdx = lastIdx = minIdx = maxIdx = i;
            minY = maxY = py;
        } else {
            lastIdx = i;
            if (py < minY) { minY = py; minIdx = i; }
            if (py > maxY) { maxY = py; maxIdx = i; }
        }
    }

    outHasFinite = hasFinite;
    outSawNan = sawNan;
    outFirstIdx = firstIdx;
    outLastIdx = lastIdx;
    outMinIdx = minIdx;
    outMaxIdx = maxIdx;
    outMinY = minY;
    outMaxY = maxY;
}

void ScanSignalLinearBBoxAndMonoF64Impl(
    const keel::f64* x,
    const keel::f64* y,
    keel::usize n,
    bool& outValid,
    keel::f64& outUMin,
    keel::f64& outUMax,
    keel::f64& outVMin,
    keel::f64& outVMax,
    bool& outXMonotonic
) {
    keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
    bool hasValid = false;
    bool xMono = (n >= 2u && x != nullptr);
    keel::usize i = 0u;

#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df;
    const keel::usize lanes = hn::Lanes(df);
    if (x && y && n >= lanes) {
        const auto posInf = hn::Set(df, keel::Limits<keel::f64>::infinity());
        const auto negInf = hn::Set(df, -keel::Limits<keel::f64>::infinity());
        auto vuMin = posInf;
        auto vuMax = negInf;
        auto vvMin = posInf;
        auto vvMax = negInf;
        bool anyValid = false;
        for (; i + lanes <= n; i += lanes) {
            const auto vx = hn::LoadU(df, x + i);
            const auto vy = hn::LoadU(df, y + i);
            const auto finX = hn::IsFinite(vx);
            const auto finY = hn::IsFinite(vy);
            if (xMono) {
                if (!hn::AllTrue(df, finX)) {
                    xMono = false;
                } else if (i > 0u) {
                    const auto vprev = hn::LoadU(df, x + i - 1u);
                    if (!hn::AllTrue(df, hn::Ge(vx, vprev))) {
                        xMono = false;
                    }
                } else {
                    for (keel::usize k = 1u; k < lanes; ++k) {
                        if (x[k] < x[k - 1u]) {
                            xMono = false;
                            break;
                        }
                    }
                }
            }
            const auto fin = hn::And(finX, finY);
            if (hn::AllTrue(df, fin)) {
                anyValid = true;
                vuMin = hn::Min(vuMin, vx);
                vuMax = hn::Max(vuMax, vx);
                vvMin = hn::Min(vvMin, vy);
                vvMax = hn::Max(vvMax, vy);
            } else if (!hn::AllFalse(df, fin)) {
                anyValid = true;
                vuMin = hn::Min(vuMin, hn::IfThenElse(fin, vx, posInf));
                vuMax = hn::Max(vuMax, hn::IfThenElse(fin, vx, negInf));
                vvMin = hn::Min(vvMin, hn::IfThenElse(fin, vy, posInf));
                vvMax = hn::Max(vvMax, hn::IfThenElse(fin, vy, negInf));
            }
        }
        if (anyValid) {
            hasValid = true;
            uMin = hn::ReduceMin(df, vuMin);
            uMax = hn::ReduceMax(df, vuMax);
            vMin = hn::ReduceMin(df, vvMin);
            vMax = hn::ReduceMax(df, vvMax);
        }
    }
#endif

    for (; i < n; ++i) {
        const keel::f64 xv = x[i];
        const keel::f64 yv = y[i];
        if (!keel::is_finite(xv) || (xMono && i > 0u && (!keel::is_finite(x[i - 1u]) || xv < x[i - 1u]))) {
            xMono = false;
        }
        if (!keel::is_finite(xv) || !keel::is_finite(yv)) {
            continue;
        }
        if (!hasValid) {
            uMin = uMax = xv;
            vMin = vMax = yv;
            hasValid = true;
        } else {
            uMin = keel::min(uMin, xv);
            uMax = keel::max(uMax, xv);
            vMin = keel::min(vMin, yv);
            vMax = keel::max(vMax, yv);
        }
    }

    outValid = hasValid;
    outUMin = uMin;
    outUMax = uMax;
    outVMin = vMin;
    outVMax = vMax;
    outXMonotonic = xMono;
}

void ProjectLinearSeriesToScreenImpl(
    const keel::f64* x,
    const keel::f64* y,
    keel::usize startIdx,
    keel::usize count,
    keel::f64 xLo,
    keel::f64 invXSpan,
    keel::f64 yLo,
    keel::f64 invYSpan,
    bool xRev,
    bool yRev,
    keel::f32 plotX,
    keel::f32 plotY,
    keel::f32 plotW,
    keel::f32 plotH,
    guikit::Vec2* outPts,
    keel::u8* outValid
) {
    keel::usize i = 0u;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df64;
    const hn::Rebind<keel::f32, decltype(df64)> df32;
    const hn::Rebind<keel::u8, decltype(df64)> du8;
    const keel::usize lanes = hn::Lanes(df64);
    const auto vxLo = hn::Set(df64, xLo);
    const auto vyLo = hn::Set(df64, yLo);
    const auto vinvX = hn::Set(df64, invXSpan);
    const auto vinvY = hn::Set(df64, invYSpan);
    const auto vone = hn::Set(df64, 1.0);
    const auto vpx = hn::Set(df32, plotX);
    const auto vpy = hn::Set(df32, plotY);
    const auto vpw = hn::Set(df32, plotW);
    const auto vph = hn::Set(df32, plotH);

    for (; i + lanes <= count; i += lanes) {
        const auto vx = hn::LoadU(df64, x + startIdx + i);
        const auto vy = hn::LoadU(df64, y + startIdx + i);
        const auto fin = hn::And(hn::IsFinite(vx), hn::IsFinite(vy));
        keel::f64 maskBuf[HWY_MAX_LANES_D(decltype(df64))];
        hn::StoreU(hn::IfThenElseZero(fin, vone), df64, maskBuf);
        keel::unused(du8);
        for (keel::usize k = 0u; k < lanes; ++k) {
            outValid[i + k] = (maskBuf[k] != 0.0) ? 1u : 0u;
        }
        auto tx = hn::Mul(hn::Sub(vx, vxLo), vinvX);
        if (xRev) tx = hn::Sub(vone, tx);
        auto ty = hn::Mul(hn::Sub(vy, vyLo), vinvY);
        if (!yRev) ty = hn::Sub(vone, ty);
        const auto sx = hn::MulAdd(hn::DemoteTo(df32, tx), vpw, vpx);
        const auto sy = hn::MulAdd(hn::DemoteTo(df32, ty), vph, vpy);
        hn::StoreInterleaved2(sx, sy, df32, &outPts[i].x);
    }
#endif
    for (; i < count; ++i) {
        const keel::f64 xv = x[startIdx + i];
        const keel::f64 yv = y[startIdx + i];
        if (!keel::is_finite(xv) || !keel::is_finite(yv)) {
            outValid[i] = 0u;
            outPts[i] = {0.0f, 0.0f};
            continue;
        }
        outValid[i] = 1u;
        keel::f64 tx = (xv - xLo) * invXSpan;
        if (xRev) tx = 1.0 - tx;
        keel::f64 ty = (yv - yLo) * invYSpan;
        if (!yRev) ty = 1.0 - ty;
        outPts[i] = {
            plotX + keel::as<keel::f32>(tx) * plotW,
            plotY + keel::as<keel::f32>(ty) * plotH
        };
    }
}

void DecodeImageRgbRowImpl(
    const keel::u8* srcRowRgba,
    keel::u32* dstRowAbgr,
    keel::usize cols,
    bool flipX
) {
    keel::usize dc = 0u;
#if HWY_TARGET != HWY_SCALAR
    if (!flipX) {
        const hn::ScalableTag<keel::u32> du32;
        const hn::Repartition<keel::u8, decltype(du32)> du8;
        const keel::usize lanes = hn::Lanes(du32);
        // RGBA byte order [r,g,b,a] in little-endian u32 is literally ABGR ((a<<24)|(b<<16)|(g<<8)|r)
        for (; dc + lanes <= cols; dc += lanes) {
            const auto v8 = hn::LoadU(du8, srcRowRgba + dc * 4u);
            hn::StoreU(hn::BitCast(du32, v8), du32, dstRowAbgr + dc);
        }
    }
#endif
    for (; dc < cols; ++dc) {
        const keel::usize sc = flipX ? (cols - 1u - dc) : dc;
        const keel::usize base = sc * 4u;
        dstRowAbgr[dc] = PackAbgrScalar(
            srcRowRgba[base + 0u], srcRowRgba[base + 1u], srcRowRgba[base + 2u], srcRowRgba[base + 3u]
        );
    }
}

void DecodeImageIndexedRowImpl(
    const keel::u8* srcRowIdx,
    keel::u32* dstRowAbgr,
    keel::usize cols,
    bool flipX,
    const keel::u32* lutAbgr255
) {
    keel::usize dc = 0u;
#if HWY_TARGET != HWY_SCALAR
    if (!flipX && lutAbgr255 != nullptr) {
        const hn::ScalableTag<keel::u32> du32;
        const hn::Rebind<keel::u8, decltype(du32)> du8;
        const hn::Rebind<keel::i32, decltype(du32)> di32;
        const keel::usize lanes = hn::Lanes(du32);
        for (; dc + lanes <= cols; dc += lanes) {
            const auto vidx = hn::BitCast(di32, hn::PromoteTo(du32, hn::LoadU(du8, srcRowIdx + dc)));
            hn::StoreU(hn::GatherIndex(du32, lutAbgr255, vidx), du32, dstRowAbgr + dc);
        }
    }
#endif
    for (; dc < cols; ++dc) {
        const keel::usize sc = flipX ? (cols - 1u - dc) : dc;
        const keel::u8 idx = srcRowIdx[sc];
        if (lutAbgr255 != nullptr) {
            dstRowAbgr[dc] = lutAbgr255[idx];
        } else {
            dstRowAbgr[dc] = (idx == 255u) ? PackAbgrScalar(240u, 240u, 240u, 0u) : PackAbgrScalar(idx, idx, idx, 255u);
        }
    }
}

void MapGridCellsFlatAbgrF64Impl(
    const keel::f64* cRow,
    const keel::f64* zRow0,
    const keel::f64* zRow1,
    keel::usize cStart,
    keel::usize visCols,
    keel::f64 clo,
    keel::f64 invCSpan,
    const keel::u32* lutAbgr256,
    keel::u32* outRowAbgr
) {
    keel::usize k = 0u;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df64;
    const hn::Rebind<keel::i32, decltype(df64)> di32;
    const keel::usize lanes = hn::Lanes(df64);
    const auto vclo = hn::Set(df64, clo);
    const auto vinv = hn::Set(df64, invCSpan);
    const auto vzero = hn::Zero(df64);
    const auto vone = hn::Set(df64, 1.0);
    const auto v255 = hn::Set(df64, 255.0);
    const auto vhalf = hn::Set(df64, 0.5);
    for (; k + lanes <= visCols; k += lanes) {
        const keel::usize c = cStart + k;
        const auto vc = hn::LoadU(df64, cRow + c);
        auto valid = hn::IsFinite(vc);
        if (zRow0 != nullptr && zRow1 != nullptr) {
            const auto z00 = hn::LoadU(df64, zRow0 + c);
            const auto z01 = hn::LoadU(df64, zRow0 + c + 1u);
            const auto z10 = hn::LoadU(df64, zRow1 + c);
            const auto z11 = hn::LoadU(df64, zRow1 + c + 1u);
            valid = hn::And(valid, hn::And(hn::And(hn::IsFinite(z00), hn::IsFinite(z01)),
                                           hn::And(hn::IsFinite(z10), hn::IsFinite(z11))));
        }
        const auto nc = hn::Clamp(hn::Mul(hn::Sub(vc, vclo), vinv), vzero, vone);
        const auto li = hn::DemoteTo(di32, hn::MulAdd(nc, v255, vhalf));
        keel::f64 mBuf[HWY_MAX_LANES_D(decltype(df64))];
        keel::i32 liBuf[HWY_MAX_LANES_D(decltype(di32))];
        hn::StoreU(hn::IfThenElseZero(valid, vone), df64, mBuf);
        hn::StoreU(li, di32, liBuf);
        for (keel::usize j = 0u; j < lanes; ++j) {
            outRowAbgr[k + j] = (mBuf[j] != 0.0) ? lutAbgr256[keel::clamp(liBuf[j], 0, 255)] : 0u;
        }
    }
#endif
    for (; k < visCols; ++k) {
        const keel::usize c = cStart + k;
        if (zRow0 != nullptr && zRow1 != nullptr) {
            if (!keel::is_finite(zRow0[c]) || !keel::is_finite(zRow0[c + 1u]) ||
                !keel::is_finite(zRow1[c]) || !keel::is_finite(zRow1[c + 1u])) {
                outRowAbgr[k] = 0u;
                continue;
            }
        }
        const keel::f64 cv = cRow[c];
        if (!keel::is_finite(cv)) {
            outRowAbgr[k] = 0u;
            continue;
        }
        const keel::f64 nc = keel::clamp((cv - clo) * invCSpan, 0.0, 1.0);
        const keel::usize li = keel::as<keel::usize>(nc * 255.0 + 0.5);
        outRowAbgr[k] = lutAbgr256[li < 256u ? li : 255u];
    }
}

void RasterizeRectilinearInterpRowImpl(
    const keel::i32* colCell,
    const keel::f32* colFrac,
    keel::usize rw,
    keel::usize cStart,
    const keel::u8* rowCellValid,
    const guikit::Color* rowC00,
    const guikit::Color* rowC01,
    const guikit::Color* rowC11,
    const guikit::Color* rowC10,
    keel::f32 ty,
    keel::u8 alpha,
    keel::u32* dstRow
) {
    keel::usize px = 0u;
#if HWY_TARGET != HWY_SCALAR
    const keel::u32 alphaShift = keel::as<keel::u32>(alpha) << 24u;
    const hn::ScalableTag<keel::f32> df;
    const hn::Rebind<keel::i32, decltype(df)> di32;
    const hn::Rebind<keel::u32, decltype(df)> du32;
    const keel::usize lanes = hn::Lanes(df);
    const auto vty = hn::Set(df, ty);
    const auto vone = hn::Set(df, 1.0f);
    const auto vzero = hn::Zero(df);
    const auto v255 = hn::Set(df, 255.0f);
    const auto vAlphaShift = hn::Set(du32, alphaShift);
    for (; px + lanes <= rw; px += lanes) {
        keel::f32 c00r[HWY_MAX_LANES_D(decltype(df))], c00g[HWY_MAX_LANES_D(decltype(df))], c00b[HWY_MAX_LANES_D(decltype(df))];
        keel::f32 c01r[HWY_MAX_LANES_D(decltype(df))], c01g[HWY_MAX_LANES_D(decltype(df))], c01b[HWY_MAX_LANES_D(decltype(df))];
        keel::f32 c10r[HWY_MAX_LANES_D(decltype(df))], c10g[HWY_MAX_LANES_D(decltype(df))], c10b[HWY_MAX_LANES_D(decltype(df))];
        keel::f32 c11r[HWY_MAX_LANES_D(decltype(df))], c11g[HWY_MAX_LANES_D(decltype(df))], c11b[HWY_MAX_LANES_D(decltype(df))];
        keel::u8 validLane[HWY_MAX_LANES_D(decltype(df))];
        bool anyValid = false;
        for (keel::usize j = 0u; j < lanes; ++j) {
            const keel::i32 cc = colCell[px + j];
            if (cc < 0) { validLane[j] = 0u; continue; }
            const keel::usize k = keel::as<keel::usize>(cc) - cStart;
            if (!rowCellValid[k]) { validLane[j] = 0u; continue; }
            validLane[j] = 1u;
            anyValid = true;
            c00r[j] = keel::as<keel::f32>(rowC00[k].r); c00g[j] = keel::as<keel::f32>(rowC00[k].g); c00b[j] = keel::as<keel::f32>(rowC00[k].b);
            c01r[j] = keel::as<keel::f32>(rowC01[k].r); c01g[j] = keel::as<keel::f32>(rowC01[k].g); c01b[j] = keel::as<keel::f32>(rowC01[k].b);
            c10r[j] = keel::as<keel::f32>(rowC10[k].r); c10g[j] = keel::as<keel::f32>(rowC10[k].g); c10b[j] = keel::as<keel::f32>(rowC10[k].b);
            c11r[j] = keel::as<keel::f32>(rowC11[k].r); c11g[j] = keel::as<keel::f32>(rowC11[k].g); c11b[j] = keel::as<keel::f32>(rowC11[k].b);
        }
        if (!anyValid) continue;
        const auto vtx = hn::LoadU(df, colFrac + px);
        const auto upper = hn::Ge(vtx, vty);
        const auto w0 = hn::IfThenElse(upper, hn::Sub(vone, vtx), hn::Sub(vone, vty));
        const auto w1 = hn::IfThenElse(upper, hn::Sub(vtx, vty), hn::Sub(vty, vtx));
        const auto w2 = hn::IfThenElse(upper, vty, vtx);
        const auto m1r = hn::IfThenElse(upper, hn::LoadU(df, c01r), hn::LoadU(df, c10r));
        const auto m1g = hn::IfThenElse(upper, hn::LoadU(df, c01g), hn::LoadU(df, c10g));
        const auto m1b = hn::IfThenElse(upper, hn::LoadU(df, c01b), hn::LoadU(df, c10b));
        const auto cr = hn::Clamp(hn::MulAdd(w2, hn::LoadU(df, c11r), hn::MulAdd(w1, m1r, hn::Mul(w0, hn::LoadU(df, c00r)))), vzero, v255);
        const auto cg = hn::Clamp(hn::MulAdd(w2, hn::LoadU(df, c11g), hn::MulAdd(w1, m1g, hn::Mul(w0, hn::LoadU(df, c00g)))), vzero, v255);
        const auto cb = hn::Clamp(hn::MulAdd(w2, hn::LoadU(df, c11b), hn::MulAdd(w1, m1b, hn::Mul(w0, hn::LoadU(df, c00b)))), vzero, v255);
        const auto ir = hn::BitCast(du32, hn::NearestInt(cr));
        const auto ig = hn::BitCast(du32, hn::NearestInt(cg));
        const auto ib = hn::BitCast(du32, hn::NearestInt(cb));
        const auto packed = hn::Or(vAlphaShift, hn::Or(hn::Or(ir, hn::ShiftLeft<8>(ig)), hn::ShiftLeft<16>(ib)));
        keel::u32 pBuf[HWY_MAX_LANES_D(decltype(du32))];
        hn::StoreU(packed, du32, pBuf);
        keel::unused(di32);
        for (keel::usize j = 0u; j < lanes; ++j) {
            if (validLane[j]) dstRow[px + j] = pBuf[j];
        }
    }
#endif
    for (; px < rw; ++px) {
        const keel::i32 ccSigned = colCell[px];
        if (ccSigned < 0) continue;
        const keel::usize k = keel::as<keel::usize>(ccSigned) - cStart;
        if (!rowCellValid[k]) continue;
        const keel::f32 tx = colFrac[px];
        const guikit::Color& c00 = rowC00[k];
        const guikit::Color& c11 = rowC11[k];
        keel::f32 cr = 0.0f, cg = 0.0f, cb = 0.0f;
        if (tx >= ty) {
            const guikit::Color& c01 = rowC01[k];
            const keel::f32 w0 = 1.0f - tx;
            const keel::f32 w1 = tx - ty;
            const keel::f32 w2 = ty;
            cr = w0 * c00.r + w1 * c01.r + w2 * c11.r;
            cg = w0 * c00.g + w1 * c01.g + w2 * c11.g;
            cb = w0 * c00.b + w1 * c01.b + w2 * c11.b;
        } else {
            const guikit::Color& c10 = rowC10[k];
            const keel::f32 w0 = 1.0f - ty;
            const keel::f32 w1 = ty - tx;
            const keel::f32 w2 = tx;
            cr = w0 * c00.r + w1 * c10.r + w2 * c11.r;
            cg = w0 * c00.g + w1 * c10.g + w2 * c11.g;
            cb = w0 * c00.b + w1 * c10.b + w2 * c11.b;
        }
        dstRow[px] = PackAbgrScalar(
            keel::as<keel::u8>(keel::clamp(keel::round_i32(cr), 0, 255)),
            keel::as<keel::u8>(keel::clamp(keel::round_i32(cg), 0, 255)),
            keel::as<keel::u8>(keel::clamp(keel::round_i32(cb), 0, 255)),
            alpha
        );
    }
}

void ScanFiniteMinMaxF64Impl(
    const keel::f64* data,
    keel::usize count,
    bool& outHasValid,
    keel::f64& outMin,
    keel::f64& outMax
) {
    bool hasValid = false;
    keel::f64 minV = 0.0;
    keel::f64 maxV = 0.0;
    keel::usize i = 0u;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df;
    const keel::usize lanes = hn::Lanes(df);
    if (data && count >= lanes) {
        const auto posInf = hn::Set(df, keel::Limits<keel::f64>::infinity());
        const auto negInf = hn::Set(df, -keel::Limits<keel::f64>::infinity());
        auto vmin = posInf;
        auto vmax = negInf;
        for (; i + lanes <= count; i += lanes) {
            const auto v = hn::LoadU(df, data + i);
            const auto fin = hn::IsFinite(v);
            if (!hn::AllFalse(df, fin)) {
                hasValid = true;
                vmin = hn::Min(vmin, hn::IfThenElse(fin, v, posInf));
                vmax = hn::Max(vmax, hn::IfThenElse(fin, v, negInf));
            }
        }
        if (hasValid) {
            minV = hn::ReduceMin(df, vmin);
            maxV = hn::ReduceMax(df, vmax);
        }
    }
#endif
    for (; i < count; ++i) {
        const keel::f64 v = data[i];
        if (!keel::is_finite(v)) continue;
        if (!hasValid) { minV = maxV = v; hasValid = true; }
        else { minV = keel::min(minV, v); maxV = keel::max(maxV, v); }
    }
    outHasValid = hasValid;
    outMin = minV;
    outMax = maxV;
}

void FilterFiniteAndMinMaxF64Impl(
    const keel::f64* src,
    keel::usize count,
    keel::f64* dstFinite,
    keel::usize& outFiniteCount,
    keel::f64& outMin,
    keel::f64& outMax
) {
    keel::usize outN = 0u;
    keel::f64 minV = keel::Limits<keel::f64>::infinity();
    keel::f64 maxV = -keel::Limits<keel::f64>::infinity();
    keel::usize i = 0u;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df;
    const keel::usize lanes = hn::Lanes(df);
    if (src && dstFinite && count >= lanes) {
        auto vmin = hn::Set(df, minV);
        auto vmax = hn::Set(df, maxV);
        bool anyFin = false;
        for (; i + lanes <= count; i += lanes) {
            const auto v = hn::LoadU(df, src + i);
            const auto fin = hn::IsFinite(v);
            if (hn::AllTrue(df, fin)) {
                anyFin = true;
                hn::StoreU(v, df, dstFinite + outN);
                outN += lanes;
                vmin = hn::Min(vmin, v);
                vmax = hn::Max(vmax, v);
            } else if (!hn::AllFalse(df, fin)) {
                anyFin = true;
                const keel::usize wrote = hn::CompressStore(v, fin, df, dstFinite + outN);
                outN += wrote;
                vmin = hn::Min(vmin, hn::IfThenElse(fin, v, hn::Set(df, keel::Limits<keel::f64>::infinity())));
                vmax = hn::Max(vmax, hn::IfThenElse(fin, v, hn::Set(df, -keel::Limits<keel::f64>::infinity())));
            }
        }
        if (anyFin) {
            minV = hn::ReduceMin(df, vmin);
            maxV = hn::ReduceMax(df, vmax);
        }
    }
#endif
    for (; i < count; ++i) {
        const keel::f64 v = src[i];
        if (!keel::is_finite(v)) continue;
        dstFinite[outN++] = v;
        if (v < minV) minV = v;
        if (v > maxV) maxV = v;
    }
    outFiniteCount = outN;
    outMin = minV;
    outMax = maxV;
}

void ComputeMeanVarianceF64Impl(
    const keel::f64* src,
    keel::usize count,
    keel::f64& outMean,
    keel::f64& outVar
) {
    if (!src || count == 0u) {
        outMean = 0.0;
        outVar = 0.0;
        return;
    }
    keel::f64 sum = 0.0;
    keel::usize i = 0u;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df;
    const keel::usize lanes = hn::Lanes(df);
    if (count >= lanes) {
        auto vsum = hn::Zero(df);
        for (; i + lanes <= count; i += lanes) {
            vsum = hn::Add(vsum, hn::LoadU(df, src + i));
        }
        sum = hn::ReduceSum(df, vsum);
    }
#endif
    for (; i < count; ++i) sum += src[i];
    const keel::f64 mean = sum / keel::as<keel::f64>(count);

    keel::f64 varSum = 0.0;
    i = 0u;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    if (count >= lanes) {
        const auto vmean = hn::Set(df, mean);
        auto vvar = hn::Zero(df);
        for (; i + lanes <= count; i += lanes) {
            const auto d = hn::Sub(hn::LoadU(df, src + i), vmean);
            vvar = hn::MulAdd(d, d, vvar);
        }
        varSum = hn::ReduceSum(df, vvar);
    }
#endif
    for (; i < count; ++i) {
        const keel::f64 d = src[i] - mean;
        varSum += d * d;
    }
    outMean = mean;
    outVar = varSum / keel::as<keel::f64>(count);
}

void ProjectGrid3DLinearRowImpl(
    const keel::f64* xRow,
    bool xIs1D,
    keel::f64 yVal,
    const keel::f64* zRow,
    keel::usize cols,
    keel::f64 xLo, keel::f64 invXSpan, keel::f64 xHalf, bool xRev,
    keel::f64 yNorm,
    keel::f64 zLo, keel::f64 invZSpan, keel::f64 zHalf, bool zRev,
    keel::f64 rightUx, keel::f64 rightUy,
    keel::f64 upVx, keel::f64 upVy, keel::f64 upVz,
    keel::f64 viewDx, keel::f64 viewDy, keel::f64 viewDz,
    keel::f64 depthMin, keel::f64 depthInvSpan,
    keel::f32 centerPxX, keel::f32 centerPxY, keel::f32 scalePx,
    keel::f64 boxHalfX, keel::f64 boxHalfY, keel::f64 boxHalfZ,
    keel::f64* outCubeX, keel::f64* outCubeY, keel::f64* outCubeZ,
    guikit::Vec2* outPx,
    keel::f32* outDepth,
    keel::u8* outValid,
    keel::u8* outOutcode,
    keel::u8& ioAnyOutcode
) {
    keel::unused(xIs1D);
    keel::unused(yVal);
    const keel::f64 yTol = 1e-6;
    const keel::u8 yOc = (yNorm < -boxHalfY - yTol) ? 4u : ((yNorm > boxHalfY + yTol) ? 8u : 0u);
    keel::u8 anyOc = ioAnyOutcode;
    keel::usize c = 0u;
#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df64;
    const hn::Rebind<keel::f32, decltype(df64)> df32;
    const keel::usize lanes = hn::Lanes(df64);
    const auto vxLo = hn::Set(df64, xLo);
    const auto vinvX = hn::Set(df64, invXSpan);
    const auto vxHalf2 = hn::Set(df64, 2.0 * xHalf);
    const auto vzLo = hn::Set(df64, zLo);
    const auto vinvZ = hn::Set(df64, invZSpan);
    const auto vzHalf2 = hn::Set(df64, 2.0 * zHalf);
    const auto vyNorm = hn::Set(df64, yNorm);
    const auto vone = hn::Set(df64, 1.0);
    const auto vhalf = hn::Set(df64, 0.5);
    const auto vrux = hn::Set(df64, rightUx);
    const auto vruy = hn::Set(df64, rightUy);
    const auto vuvx = hn::Set(df64, upVx);
    const auto vuvy = hn::Set(df64, upVy);
    const auto vuvz = hn::Set(df64, upVz);
    const auto vvdx = hn::Set(df64, viewDx);
    const auto vvdy = hn::Set(df64, viewDy);
    const auto vvdz = hn::Set(df64, viewDz);
    const auto vdMin = hn::Set(df64, depthMin);
    const auto vdInv = hn::Set(df64, depthInvSpan);
    const auto vcx = hn::Set(df32, centerPxX);
    const auto vcy = hn::Set(df32, centerPxY);
    const auto vsc = hn::Set(df32, scalePx);

    for (; c + lanes <= cols; c += lanes) {
        const auto vx = hn::LoadU(df64, xRow + c);
        const auto vz = hn::LoadU(df64, zRow + c);
        auto tx = hn::Mul(hn::Sub(vx, vxLo), vinvX);
        if (xRev) tx = hn::Sub(vone, tx);
        auto tz = hn::Mul(hn::Sub(vz, vzLo), vinvZ);
        if (zRev) tz = hn::Sub(vone, tz);
        const auto cpx = hn::Mul(hn::Sub(tx, vhalf), vxHalf2);
        const auto cpy = vyNorm;
        const auto cpz = hn::Mul(hn::Sub(tz, vhalf), vzHalf2);
        const auto ok = hn::And(hn::And(hn::IsFinite(vz), hn::IsFinite(cpx)), hn::IsFinite(cpz));

        const auto sx64 = hn::MulAdd(cpy, vruy, hn::Mul(cpx, vrux));
        const auto sy64 = hn::MulAdd(cpz, vuvz, hn::MulAdd(cpy, vuvy, hn::Mul(cpx, vuvx)));
        const auto d64 = hn::MulAdd(cpz, vvdz, hn::MulAdd(cpy, vvdy, hn::Mul(cpx, vvdx)));
        const auto normD = hn::Clamp(
            hn::MulAdd(hn::Mul(hn::Sub(d64, vdMin), vdInv), hn::Set(df64, 1.84), hn::Set(df64, -0.92)),
            hn::Set(df64, -0.96), hn::Set(df64, 0.96)
        );
        const auto pxF = hn::MulAdd(hn::DemoteTo(df32, sx64), vsc, vcx);
        const auto pyF = hn::NegMulAdd(hn::DemoteTo(df32, sy64), vsc, vcy);
        const auto dpF = hn::DemoteTo(df32, normD);

        hn::StoreU(cpx, df64, outCubeX + c);
        hn::StoreU(cpy, df64, outCubeY + c);
        hn::StoreU(cpz, df64, outCubeZ + c);
        hn::StoreInterleaved2(pxF, pyF, df32, &outPx[c].x);
        hn::StoreU(dpF, df32, outDepth + c);

        keel::f64 okBuf[HWY_MAX_LANES_D(decltype(df64))];
        hn::StoreU(hn::IfThenElseZero(ok, vone), df64, okBuf);
        for (keel::usize j = 0u; j < lanes; ++j) {
            if (okBuf[j] != 0.0) {
                outValid[c + j] = 1u;
                keel::u8 oc = yOc;
                if (outCubeX[c + j] < -boxHalfX - yTol) oc |= 1u;
                else if (outCubeX[c + j] > boxHalfX + yTol) oc |= 2u;
                if (outCubeZ[c + j] < -boxHalfZ - yTol) oc |= 16u;
                else if (outCubeZ[c + j] > boxHalfZ + yTol) oc |= 32u;
                outOutcode[c + j] = oc;
                anyOc |= oc;
            } else {
                outValid[c + j] = 0u;
                outOutcode[c + j] = 0u;
            }
        }
    }
#endif
    for (; c < cols; ++c) {
        const keel::f64 zv = zRow[c];
        if (!keel::is_finite(zv) || !keel::is_finite(xRow[c])) {
            outValid[c] = 0u;
            outOutcode[c] = 0u;
            continue;
        }
        keel::f64 tx = (xRow[c] - xLo) * invXSpan;
        if (xRev) tx = 1.0 - tx;
        keel::f64 tz = (zv - zLo) * invZSpan;
        if (zRev) tz = 1.0 - tz;
        const keel::f64 cpx = (tx - 0.5) * 2.0 * xHalf;
        const keel::f64 cpz = (tz - 0.5) * 2.0 * zHalf;
        if (!keel::is_finite(cpx) || !keel::is_finite(cpz) || !keel::is_finite(yNorm)) {
            outValid[c] = 0u;
            outOutcode[c] = 0u;
            continue;
        }
        outCubeX[c] = cpx;
        outCubeY[c] = yNorm;
        outCubeZ[c] = cpz;
        const keel::f64 sx = cpx * rightUx + yNorm * rightUy;
        const keel::f64 sy = cpx * upVx + yNorm * upVy + cpz * upVz;
        const keel::f64 d = cpx * viewDx + yNorm * viewDy + cpz * viewDz;
        outPx[c] = {centerPxX + keel::as<keel::f32>(sx) * scalePx, centerPxY - keel::as<keel::f32>(sy) * scalePx};
        outDepth[c] = keel::as<keel::f32>(keel::clamp(-0.92 + (d - depthMin) * depthInvSpan * 1.84, -0.96, 0.96));
        outValid[c] = 1u;
        keel::u8 oc = yOc;
        if (cpx < -boxHalfX - yTol) oc |= 1u;
        else if (cpx > boxHalfX + yTol) oc |= 2u;
        if (cpz < -boxHalfZ - yTol) oc |= 16u;
        else if (cpz > boxHalfZ + yTol) oc |= 32u;
        outOutcode[c] = oc;
        anyOc |= oc;
    }
    ioAnyOutcode = anyOc;
}

void FindNearestCartesianPointLinearF64Impl(
    const keel::f64* x,
    const keel::f64* y,
    keel::usize n,
    keel::f64 xLo,
    keel::f64 invXSpan,
    keel::f64 yLo,
    keel::f64 invYSpan,
    bool xRev,
    bool yRev,
    keel::f32 plotX,
    keel::f32 plotY,
    keel::f32 plotW,
    keel::f32 plotH,
    keel::f32 cursorX,
    keel::f32 cursorY,
    keel::f64& ioBestDistSq,
    bool& outImproved,
    keel::usize& outBestIdx
) {
    keel::f64 bestD2 = ioBestDistSq;
    bool improved = false;
    keel::usize bestIdx = 0u;
    keel::usize i = 0u;

#if HWY_TARGET != HWY_SCALAR && HWY_HAVE_FLOAT64
    const hn::ScalableTag<keel::f64> df64;
    const hn::Rebind<keel::f32, decltype(df64)> df32;
    const keel::usize lanes = hn::Lanes(df64);
    const auto vxLo = hn::Set(df64, xLo);
    const auto vyLo = hn::Set(df64, yLo);
    const auto vinvX = hn::Set(df64, invXSpan);
    const auto vinvY = hn::Set(df64, invYSpan);
    const auto vone = hn::Set(df64, 1.0);
    const auto vpx = hn::Set(df32, plotX);
    const auto vpy = hn::Set(df32, plotY);
    const auto vpw = hn::Set(df32, plotW);
    const auto vph = hn::Set(df32, plotH);
    const auto vcx = hn::Set(df32, cursorX);
    const auto vcy = hn::Set(df32, cursorY);
    const auto vinf = hn::Set(df64, keel::Limits<keel::f64>::infinity());

    for (; i + lanes <= n; i += lanes) {
        const auto vx = hn::LoadU(df64, x + i);
        const auto vy = hn::LoadU(df64, y + i);
        const auto fin = hn::And(hn::IsFinite(vx), hn::IsFinite(vy));
        auto tx = hn::Mul(hn::Sub(vx, vxLo), vinvX);
        if (xRev) tx = hn::Sub(vone, tx);
        auto ty = hn::Mul(hn::Sub(vy, vyLo), vinvY);
        if (!yRev) ty = hn::Sub(vone, ty);
        const auto dx = hn::PromoteTo(df64, hn::Sub(hn::MulAdd(hn::DemoteTo(df32, tx), vpw, vpx), vcx));
        const auto dy = hn::PromoteTo(df64, hn::Sub(hn::MulAdd(hn::DemoteTo(df32, ty), vph, vpy), vcy));
        const auto d2 = hn::IfThenElse(fin, hn::MulAdd(dy, dy, hn::Mul(dx, dx)), vinf);
        const auto vbest = hn::Set(df64, bestD2);
        if (!hn::AllFalse(df64, hn::Lt(d2, vbest))) {
            keel::f64 d2Buf[HWY_MAX_LANES_D(decltype(df64))];
            hn::StoreU(d2, df64, d2Buf);
            for (keel::usize k = 0u; k < lanes; ++k) {
                if (d2Buf[k] < bestD2) {
                    bestD2 = d2Buf[k];
                    bestIdx = i + k;
                    improved = true;
                }
            }
        }
    }
#endif

    for (; i < n; ++i) {
        const keel::f64 px = x[i];
        const keel::f64 py = y[i];
        if (!keel::is_finite(px) || !keel::is_finite(py)) continue;
        keel::f64 tx = (px - xLo) * invXSpan;
        if (xRev) tx = 1.0 - tx;
        keel::f64 ty = (py - yLo) * invYSpan;
        if (!yRev) ty = 1.0 - ty;
        const keel::f32 sx = plotX + keel::as<keel::f32>(tx) * plotW;
        const keel::f32 sy = plotY + keel::as<keel::f32>(ty) * plotH;
        const keel::f64 dx = keel::as<keel::f64>(sx - cursorX);
        const keel::f64 dy = keel::as<keel::f64>(sy - cursorY);
        const keel::f64 d2 = dx * dx + dy * dy;
        if (d2 < bestD2) {
            bestD2 = d2;
            bestIdx = i;
            improved = true;
        }
    }

    ioBestDistSq = bestD2;
    outImproved = improved;
    outBestIdx = bestIdx;
}

void RasterizeSurfaceTriRowImpl(
    keel::u32* rowPtr,
    keel::i32 minX,
    keel::i32 maxX,
    keel::i64 eRow0,
    keel::i64 eRow1,
    keel::i64 eRow2,
    keel::i64 stepX0,
    keel::i64 stepX1,
    keel::i64 stepX2,
    bool isInterp,
    keel::f32 cRow,
    keel::f32 cStepX,
    const keel::u32* lut256,
    keel::u32 flatAbgr
) {
    if (!rowPtr || minX > maxX) return;
    keel::i32 px = minX;
    keel::i64 e0 = eRow0;
    keel::i64 e1 = eRow1;
    keel::i64 e2 = eRow2;

#if HWY_TARGET != HWY_SCALAR
    const keel::i64 span = keel::as<keel::i64>(maxX - minX);
    auto fitsI32 = [&](keel::i64 startVal, keel::i64 stepVal) noexcept -> bool {
        if (keel::abs(stepVal) > 50000000LL) return false;
        const keel::i64 endVal = startVal + stepVal * span;
        return startVal >= -2000000000LL && startVal <= 2000000000LL &&
               endVal >= -2000000000LL && endVal <= 2000000000LL;
    };
    if (fitsI32(e0, stepX0) && fitsI32(e1, stepX1) && fitsI32(e2, stepX2)) {
        const hn::ScalableTag<keel::f32> df;
        const hn::Rebind<keel::i32, decltype(df)> di32;
        const hn::Rebind<keel::u32, decltype(df)> du32;
        const keel::i32 lanes = keel::as<keel::i32>(hn::Lanes(df));
        const auto viotaI = hn::Iota(di32, 0);
        const auto vlanesI = hn::Set(di32, lanes);
        auto vidxI = viotaI;
        const auto vstep0 = hn::Mul(viotaI, hn::Set(di32, keel::as<keel::i32>(stepX0)));
        const auto vstep1 = hn::Mul(viotaI, hn::Set(di32, keel::as<keel::i32>(stepX1)));
        const auto vstep2 = hn::Mul(viotaI, hn::Set(di32, keel::as<keel::i32>(stepX2)));
        const auto vzeroI = hn::Zero(di32);
        const auto vzeroF = hn::Zero(df);
        const auto voneF = hn::Set(df, 1.0f);
        const auto v255F = hn::Set(df, 255.0f);
        const auto vhalfF = hn::Set(df, 0.5f);
        const auto vcRow = hn::Set(df, cRow);
        const auto vcStepX = hn::Set(df, cStepX);
        const auto vflat = hn::Set(du32, flatAbgr);
        const keel::i64 adv0 = stepX0 * lanes;
        const keel::i64 adv1 = stepX1 * lanes;
        const keel::i64 adv2 = stepX2 * lanes;

        for (; px + lanes <= maxX + 1; px += lanes) {
            const auto ve0 = hn::Add(hn::Set(di32, keel::as<keel::i32>(e0)), vstep0);
            const auto ve1 = hn::Add(hn::Set(di32, keel::as<keel::i32>(e1)), vstep1);
            const auto ve2 = hn::Add(hn::Set(di32, keel::as<keel::i32>(e2)), vstep2);
            const auto inside = hn::Ge(hn::Or(hn::Or(ve0, ve1), ve2), vzeroI);
            if (!hn::AllFalse(di32, inside)) {
                auto vpx = vflat;
                if (isInterp) {
                    const auto vc = hn::Add(vcRow, hn::Mul(hn::ConvertTo(df, vidxI), vcStepX));
                    const auto tc = hn::Clamp(vc, vzeroF, voneF);
                    const auto li = hn::ConvertTo(di32, hn::Add(hn::Mul(tc, v255F), vhalfF));
                    vpx = hn::GatherIndex(du32, lut256, li);
                }
                const auto dst = hn::LoadU(du32, rowPtr + px);
                const auto out = hn::IfThenElse(hn::RebindMask(du32, inside), vpx, dst);
                hn::StoreU(out, du32, rowPtr + px);
            }
            e0 += adv0;
            e1 += adv1;
            e2 += adv2;
            vidxI = hn::Add(vidxI, vlanesI);
        }
    }
#endif

    for (; px <= maxX; ++px) {
        if ((e0 | e1 | e2) >= 0) {
            if (isInterp) {
                const keel::f32 cCur = cRow + keel::as<keel::f32>(px - minX) * cStepX;
                const keel::f32 tc = (cCur <= 0.0f) ? 0.0f : ((cCur >= 1.0f) ? 1.0f : cCur);
                const keel::usize li = keel::as<keel::usize>(tc * 255.0f + 0.5f);
                rowPtr[keel::as<keel::usize>(px)] = lut256[li < 256u ? li : 255u];
            } else {
                rowPtr[keel::as<keel::usize>(px)] = flatAbgr;
            }
        }
        e0 += stepX0;
        e1 += stepX1;
        e2 += stepX2;
    }
}

} // namespace guikit::plot::detail::HWY_NAMESPACE
HWY_AFTER_NAMESPACE();

#if HWY_ONCE
namespace guikit::plot::detail {
namespace {
HWY_EXPORT(IsMonotonicNonDecreasingF64Impl);
HWY_EXPORT(ScanDecimateBucketF64Impl);
HWY_EXPORT(ScanSignalLinearBBoxAndMonoF64Impl);
HWY_EXPORT(ProjectLinearSeriesToScreenImpl);
HWY_EXPORT(DecodeImageRgbRowImpl);
HWY_EXPORT(DecodeImageIndexedRowImpl);
HWY_EXPORT(MapGridCellsFlatAbgrF64Impl);
HWY_EXPORT(RasterizeRectilinearInterpRowImpl);
HWY_EXPORT(ScanFiniteMinMaxF64Impl);
HWY_EXPORT(FilterFiniteAndMinMaxF64Impl);
HWY_EXPORT(ComputeMeanVarianceF64Impl);
HWY_EXPORT(ProjectGrid3DLinearRowImpl);
HWY_EXPORT(FindNearestCartesianPointLinearF64Impl);
HWY_EXPORT(RasterizeSurfaceTriRowImpl);
} // namespace

bool IsMonotonicNonDecreasingF64Hwy(const keel::f64* x, keel::usize n) noexcept {
    return HWY_DYNAMIC_DISPATCH(IsMonotonicNonDecreasingF64Impl)(x, n);
}

void ScanDecimateBucketF64Hwy(
    const keel::f64* x, const keel::f64* y, keel::usize b0, keel::usize b1,
    bool& outHasFinite, bool& outSawNan, keel::usize& outFirstIdx, keel::usize& outLastIdx,
    keel::usize& outMinIdx, keel::usize& outMaxIdx, keel::f64& outMinY, keel::f64& outMaxY
) noexcept {
    HWY_DYNAMIC_DISPATCH(ScanDecimateBucketF64Impl)(
        x, y, b0, b1, outHasFinite, outSawNan, outFirstIdx, outLastIdx, outMinIdx, outMaxIdx, outMinY, outMaxY
    );
}

void ScanSignalLinearBBoxAndMonoF64Hwy(
    const keel::f64* x, const keel::f64* y, keel::usize n,
    bool& outValid, keel::f64& outUMin, keel::f64& outUMax, keel::f64& outVMin, keel::f64& outVMax, bool& outXMonotonic
) noexcept {
    HWY_DYNAMIC_DISPATCH(ScanSignalLinearBBoxAndMonoF64Impl)(x, y, n, outValid, outUMin, outUMax, outVMin, outVMax, outXMonotonic);
}

void ProjectLinearSeriesToScreenHwy(
    const keel::f64* x, const keel::f64* y, keel::usize startIdx, keel::usize count,
    keel::f64 xLo, keel::f64 invXSpan, keel::f64 yLo, keel::f64 invYSpan,
    bool xRev, bool yRev, keel::f32 plotX, keel::f32 plotY, keel::f32 plotW, keel::f32 plotH,
    guikit::Vec2* outPts, keel::u8* outValid
) noexcept {
    HWY_DYNAMIC_DISPATCH(ProjectLinearSeriesToScreenImpl)(
        x, y, startIdx, count, xLo, invXSpan, yLo, invYSpan, xRev, yRev, plotX, plotY, plotW, plotH, outPts, outValid
    );
}

void DecodeImageRgbRowHwy(
    const keel::u8* srcRowRgba, keel::u32* dstRowAbgr, keel::usize cols, bool flipX
) noexcept {
    HWY_DYNAMIC_DISPATCH(DecodeImageRgbRowImpl)(srcRowRgba, dstRowAbgr, cols, flipX);
}

void DecodeImageIndexedRowHwy(
    const keel::u8* srcRowIdx, keel::u32* dstRowAbgr, keel::usize cols, bool flipX, const keel::u32* lutAbgr255
) noexcept {
    HWY_DYNAMIC_DISPATCH(DecodeImageIndexedRowImpl)(srcRowIdx, dstRowAbgr, cols, flipX, lutAbgr255);
}

void MapGridCellsFlatAbgrF64Hwy(
    const keel::f64* cRow, const keel::f64* zRow0, const keel::f64* zRow1,
    keel::usize cStart, keel::usize visCols, keel::f64 clo, keel::f64 invCSpan,
    const keel::u32* lutAbgr256, keel::u32* outRowAbgr
) noexcept {
    HWY_DYNAMIC_DISPATCH(MapGridCellsFlatAbgrF64Impl)(cRow, zRow0, zRow1, cStart, visCols, clo, invCSpan, lutAbgr256, outRowAbgr);
}

void RasterizeRectilinearInterpRowHwy(
    const keel::i32* colCell, const keel::f32* colFrac, keel::usize rw, keel::usize cStart,
    const keel::u8* rowCellValid, const guikit::Color* rowC00, const guikit::Color* rowC01,
    const guikit::Color* rowC11, const guikit::Color* rowC10, keel::f32 ty, keel::u8 alpha, keel::u32* dstRow
) noexcept {
    HWY_DYNAMIC_DISPATCH(RasterizeRectilinearInterpRowImpl)(
        colCell, colFrac, rw, cStart, rowCellValid, rowC00, rowC01, rowC11, rowC10, ty, alpha, dstRow
    );
}

void ScanFiniteMinMaxF64Hwy(
    const keel::f64* data, keel::usize count, bool& outHasValid, keel::f64& outMin, keel::f64& outMax
) noexcept {
    HWY_DYNAMIC_DISPATCH(ScanFiniteMinMaxF64Impl)(data, count, outHasValid, outMin, outMax);
}

void FilterFiniteAndMinMaxF64Hwy(
    const keel::f64* src, keel::usize count, keel::f64* dstFinite,
    keel::usize& outFiniteCount, keel::f64& outMin, keel::f64& outMax
) noexcept {
    HWY_DYNAMIC_DISPATCH(FilterFiniteAndMinMaxF64Impl)(src, count, dstFinite, outFiniteCount, outMin, outMax);
}

void ComputeMeanVarianceF64Hwy(
    const keel::f64* src, keel::usize count, keel::f64& outMean, keel::f64& outVar
) noexcept {
    HWY_DYNAMIC_DISPATCH(ComputeMeanVarianceF64Impl)(src, count, outMean, outVar);
}

void ProjectGrid3DLinearRowHwy(
    const keel::f64* xRow, bool xIs1D, keel::f64 yVal, const keel::f64* zRow, keel::usize cols,
    keel::f64 xLo, keel::f64 invXSpan, keel::f64 xHalf, bool xRev,
    keel::f64 yNorm, keel::f64 zLo, keel::f64 invZSpan, keel::f64 zHalf, bool zRev,
    keel::f64 rightUx, keel::f64 rightUy,
    keel::f64 upVx, keel::f64 upVy, keel::f64 upVz,
    keel::f64 viewDx, keel::f64 viewDy, keel::f64 viewDz,
    keel::f64 depthMin, keel::f64 depthInvSpan,
    keel::f32 centerPxX, keel::f32 centerPxY, keel::f32 scalePx,
    keel::f64 boxHalfX, keel::f64 boxHalfY, keel::f64 boxHalfZ,
    keel::f64* outCubeX, keel::f64* outCubeY, keel::f64* outCubeZ,
    guikit::Vec2* outPx, keel::f32* outDepth, keel::u8* outValid, keel::u8* outOutcode, keel::u8& ioAnyOutcode
) noexcept {
    HWY_DYNAMIC_DISPATCH(ProjectGrid3DLinearRowImpl)(
        xRow, xIs1D, yVal, zRow, cols,
        xLo, invXSpan, xHalf, xRev, yNorm, zLo, invZSpan, zHalf, zRev,
        rightUx, rightUy, upVx, upVy, upVz, viewDx, viewDy, viewDz, depthMin, depthInvSpan,
        centerPxX, centerPxY, scalePx, boxHalfX, boxHalfY, boxHalfZ,
        outCubeX, outCubeY, outCubeZ, outPx, outDepth, outValid, outOutcode, ioAnyOutcode
    );
}

void FindNearestCartesianPointLinearF64Hwy(
    const keel::f64* x, const keel::f64* y, keel::usize n,
    keel::f64 xLo, keel::f64 invXSpan, keel::f64 yLo, keel::f64 invYSpan,
    bool xRev, bool yRev, keel::f32 plotX, keel::f32 plotY, keel::f32 plotW, keel::f32 plotH,
    keel::f32 cursorX, keel::f32 cursorY, keel::f64& ioBestDistSq, bool& outImproved, keel::usize& outBestIdx
) noexcept {
    HWY_DYNAMIC_DISPATCH(FindNearestCartesianPointLinearF64Impl)(
        x, y, n, xLo, invXSpan, yLo, invYSpan, xRev, yRev, plotX, plotY, plotW, plotH,
        cursorX, cursorY, ioBestDistSq, outImproved, outBestIdx
    );
}

void RasterizeSurfaceTriRowHwy(
    keel::u32* rowPtr, keel::i32 minX, keel::i32 maxX,
    keel::i64 eRow0, keel::i64 eRow1, keel::i64 eRow2,
    keel::i64 stepX0, keel::i64 stepX1, keel::i64 stepX2,
    bool isInterp, keel::f32 cRow, keel::f32 cStepX,
    const keel::u32* lut256, keel::u32 flatAbgr
) noexcept {
    HWY_DYNAMIC_DISPATCH(RasterizeSurfaceTriRowImpl)(
        rowPtr, minX, maxX, eRow0, eRow1, eRow2, stepX0, stepX1, stepX2,
        isInterp, cRow, cStepX, lut256, flatAbgr
    );
}

} // namespace guikit::plot::detail
#endif // HWY_ONCE

#endif // GUIKIT_PLOT_WITH_HIGHWAY

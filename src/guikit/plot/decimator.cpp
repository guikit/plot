#include "guikit/plot/decimator.hpp"
#include "guikit/plot/plot_simd.hpp"

#include "keel/algo.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

[[nodiscard]] bool IsFiniteD(keel::f64 v) noexcept {
    return keel::is_finite(v);
}

[[nodiscard]] keel::f64 SampleAxisCoord(keel::ArrayRef<keel::f64> arr, keel::usize idx, keel::usize fallbackCount) noexcept {
    keel::unused(fallbackCount);
    if (arr.empty()) return keel::as<keel::f64>(idx + 1u);
    if (idx < arr.size()) return arr[idx];
    return arr[arr.size() - 1u];
}

} // namespace

QuantizedAxisTileKey Decimator::ComputeQuantized1DTile(
    keel::f64 dataLo,
    keel::f64 dataHi,
    keel::f64 viewLo,
    keel::f64 viewHi,
    bool isLog
) noexcept {
    QuantizedAxisTileKey out{};
    out.winLo = dataLo;
    out.winHi = dataHi;
    out.spanRatio = 1.0;

    if (!IsFiniteD(dataLo) || !IsFiniteD(dataHi) || !(dataHi > dataLo) ||
        !IsFiniteD(viewLo) || !IsFiniteD(viewHi) || !(viewHi > viewLo)) {
        return out;
    }
    if (isLog && (!(dataHi > 0.0) || !(viewHi > 0.0))) {
        return out;
    }
    const keel::f64 safeDataLo = isLog ? keel::max(1e-300, dataLo) : dataLo;
    const keel::f64 safeDataHi = isLog ? keel::max(safeDataLo, dataHi) : dataHi;
    const keel::f64 safeViewLo = isLog ? keel::max(safeDataLo, viewLo) : viewLo;
    const keel::f64 safeViewHi = isLog ? keel::max(safeViewLo, viewHi) : viewHi;

    const keel::f64 uDataLo = isLog ? keel::log10(safeDataLo) : safeDataLo;
    const keel::f64 uDataHi = isLog ? keel::log10(safeDataHi) : safeDataHi;
    const keel::f64 uTotal = uDataHi - uDataLo;
    const keel::f64 uLo = isLog ? keel::log10(safeViewLo) : safeViewLo;
    const keel::f64 uHi = isLog ? keel::log10(safeViewHi) : safeViewHi;
    const keel::f64 uSpan = uHi - uLo;
    if (!(uTotal > 1e-12) || !(uSpan > 0.0) || !IsFiniteD(uTotal) || !IsFiniteD(uSpan)) {
        return out;
    }
    if (uSpan >= 0.75 * uTotal) {
        out.active = false;
        out.winLo = dataLo;
        out.winHi = dataHi;
        out.spanRatio = keel::clamp(uTotal / uSpan, 1.0, 1.5);
        return out;
    }

    const keel::i64 scaleExp = keel::round_i64(keel::floor(keel::log2(uSpan) + 1e-9));
    const keel::f64 step = keel::pow(2.0, keel::as<keel::f64>(scaleExp)) * 0.5;
    if (!(step > 0.0) || !IsFiniteD(step)) {
        return out;
    }

    const keel::i64 minIdx = keel::round_i64(keel::floor(uDataLo / step));
    const keel::i64 maxIdx = keel::round_i64(keel::ceil(uDataHi / step));
    const keel::i64 rawLoIdx = keel::round_i64(keel::floor((uLo - 0.5 * uSpan) / step));
    const keel::i64 rawHiIdx = keel::round_i64(keel::ceil((uHi + 0.5 * uSpan) / step));
    const keel::i64 qLoIdx = keel::clamp(rawLoIdx, minIdx, maxIdx);
    const keel::i64 qHiIdx = keel::clamp(rawHiIdx, qLoIdx, maxIdx);

    const keel::f64 qULo = keel::clamp(keel::as<keel::f64>(qLoIdx) * step, uDataLo, uDataHi);
    const keel::f64 qUHi = keel::clamp(keel::as<keel::f64>(qHiIdx) * step, qULo, uDataHi);
    if (!(qUHi > qULo)) {
        return out;
    }

    out.active = true;
    out.scaleExp = scaleExp;
    out.qLoIdx = qLoIdx;
    out.qHiIdx = qHiIdx;
    out.winLo = isLog ? keel::pow(10.0, qULo) : qULo;
    out.winHi = isLog ? keel::pow(10.0, qUHi) : qUHi;
    out.spanRatio = keel::clamp((qUHi - qULo) / uSpan, 1.0, 3.0);
    return out;
}

bool Decimator::Decimate1DMinMax(
    keel::ArrayRef<keel::f64> x,
    keel::ArrayRef<keel::f64> y,
    keel::f64 xLo,
    keel::f64 xHi,
    keel::u32 maxPoints,
    keel::Arena& arena,
    keel::ArrayRef<keel::f64>& outX,
    keel::ArrayRef<keel::f64>& outY,
    bool xLog,
    bool quantizeViewport
) {
    const keel::usize n = keel::min(x.size(), y.size());
    if (n <= keel::as<keel::usize>(maxPoints) || maxPoints < 16u || n < 32u) {
        outX = x;
        outY = y;
        return false;
    }

    const bool hasRange = IsFiniteD(xLo) && IsFiniteD(xHi) && (xHi > xLo);
    keel::f64 effXLo = xLo;
    keel::f64 effXHi = xHi;
    keel::u32 effMaxPoints = maxPoints;
    bool monotonic = false;
    keel::usize startIdx = 0u;
    keel::usize endIdx = n;
    if (hasRange || xLog) {
        // Check if x is monotonically non-decreasing (fast checkpoint scan, full scan when <= 65536)
        monotonic = true;
        const keel::usize stride = keel::max<keel::usize>(1u, n / 256u);
        for (keel::usize i = stride; i < n; i += stride) {
            if (!IsFiniteD(x[i]) || !IsFiniteD(x[i - stride]) || x[i] < x[i - stride]) {
                monotonic = false;
                break;
            }
        }
        if (monotonic && n <= 65536u) {
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
            monotonic = detail::IsMonotonicNonDecreasingF64Hwy(x.data(), n);
#else
            for (keel::usize i = 1u; i < n; ++i) {
                if (!IsFiniteD(x[i]) || !IsFiniteD(x[i - 1u]) || x[i] < x[i - 1u]) {
                    monotonic = false;
                    break;
                }
            }
#endif
        }
        if (hasRange && monotonic) {
            if (quantizeViewport && n >= 2u) {
                const QuantizedAxisTileKey tile = ComputeQuantized1DTile(x[0u], x[n - 1u], xLo, xHi, xLog);
                effXLo = tile.winLo;
                effXHi = tile.winHi;
                effMaxPoints = keel::as<keel::u32>(keel::clamp(
                    keel::round(keel::as<keel::f64>(maxPoints) * tile.spanRatio),
                    keel::as<keel::f64>(maxPoints),
                    24576.0
                ));
            }
            keel::usize lo = 0u;
            keel::usize hi = n;
            while (lo < hi) {
                const keel::usize mid = lo + (hi - lo) / 2u;
                if (x[mid] < effXLo) lo = mid + 1u;
                else hi = mid;
            }
            startIdx = (lo > 0u) ? (lo - 1u) : 0u;

            lo = startIdx;
            hi = n;
            while (lo < hi) {
                const keel::usize mid = lo + (hi - lo) / 2u;
                if (x[mid] <= effXHi) lo = mid + 1u;
                else hi = mid;
            }
            endIdx = keel::min(n, lo + 1u);
        }
        if (xLog && monotonic && startIdx < endIdx && x[startIdx] <= 0.0) {
            keel::usize lo = startIdx;
            keel::usize hi = endIdx;
            while (lo < hi) {
                const keel::usize mid = lo + (hi - lo) / 2u;
                if (x[mid] <= 0.0) lo = mid + 1u;
                else hi = mid;
            }
            startIdx = lo;
        }
    }

    if (endIdx <= startIdx) {
        outX = {};
        outY = {};
        return true;
    }

    const keel::usize visCount = endIdx - startIdx;
    if (visCount <= keel::as<keel::usize>(effMaxPoints)) {
        if (visCount >= n) {
            outX = x;
            outY = y;
            return false;
        }
        auto cx = arena.copy_slice(x.slice(startIdx, visCount));
        auto cy = arena.copy_slice(y.slice(startIdx, visCount));
        outX = keel::ArrayRef<keel::f64>(cx.data(), cx.size());
        outY = keel::ArrayRef<keel::f64>(cy.data(), cy.size());
        return true;
    }

    const keel::usize buckets = keel::max<keel::usize>(4u, keel::as<keel::usize>(effMaxPoints) / 4u);
    const keel::usize cap = buckets * 6u + 16u;
    auto bx = arena.alloc_slice<keel::f64>(cap);
    auto by = arena.alloc_slice<keel::f64>(cap);
    keel::usize outN = 0u;

    auto emit = [&](keel::f64 px, keel::f64 py) noexcept {
        if (outN < cap) {
            bx[outN] = px;
            by[outN] = py;
            ++outN;
        }
    };

    const bool useLogBuckets = xLog && monotonic && (endIdx > startIdx) && (x[endIdx - 1u] > 0.0);
    keel::f64 logLo = 0.0;
    keel::f64 dlog = 0.0;
    keel::usize cur = startIdx;
    if (useLogBuckets) {
        const keel::f64 rawLo = x[startIdx];
        const keel::f64 rawHi = x[endIdx - 1u];
        const keel::f64 effLo = keel::max(1e-300, (hasRange && effXLo > 0.0) ? keel::max(effXLo, rawLo) : rawLo);
        const keel::f64 effHi = keel::max(effLo * (1.0 + 1e-12), (hasRange && effXHi > effLo) ? keel::min(effXHi, rawHi) : rawHi);
        logLo = keel::log10(effLo);
        dlog = (keel::log10(effHi) - logLo) / keel::as<keel::f64>(buckets);
    }

    bool lastWasNan = false;
    auto processBucket = [&](keel::usize b0, keel::usize b1) noexcept {
        if (useLogBuckets && (b1 - b0 <= 4u)) {
            for (keel::usize i = b0; i < b1; ++i) {
                const keel::f64 px = x[i];
                const keel::f64 py = y[i];
                if (!IsFiniteD(px) || !IsFiniteD(py)) {
                    if (!lastWasNan && outN > 0u) {
                        emit(keel::kNaN, keel::kNaN);
                        lastWasNan = true;
                    }
                } else {
                    emit(px, py);
                    lastWasNan = false;
                }
            }
            return;
        }

        bool hasFinite = false;
        bool sawNan = false;
        keel::usize firstIdx = b0;
        keel::usize lastIdx = b0;
        keel::usize minIdx = b0;
        keel::usize maxIdx = b0;
        keel::f64 minY = 0.0;
        keel::f64 maxY = 0.0;

#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
        detail::ScanDecimateBucketF64Hwy(
            x.data(), y.data(), b0, b1,
            hasFinite, sawNan, firstIdx, lastIdx, minIdx, maxIdx, minY, maxY
        );
#else
        for (keel::usize i = b0; i < b1; ++i) {
            const keel::f64 px = x[i];
            const keel::f64 py = y[i];
            if (!IsFiniteD(px) || !IsFiniteD(py)) {
                sawNan = true;
                continue;
            }
            if (!hasFinite) {
                hasFinite = true;
                firstIdx = lastIdx = minIdx = maxIdx = i;
                minY = maxY = py;
            } else {
                lastIdx = i;
                if (py < minY) {
                    minY = py;
                    minIdx = i;
                }
                if (py > maxY) {
                    maxY = py;
                    maxIdx = i;
                }
            }
        }
#endif

        if (!hasFinite) {
            if (!lastWasNan && outN > 0u) {
                emit(keel::kNaN, keel::kNaN);
                lastWasNan = true;
            }
            return;
        }

        if (sawNan && firstIdx > b0 && !lastWasNan && outN > 0u) {
            emit(keel::kNaN, keel::kNaN);
        }

        keel::usize picks[4] = {firstIdx, minIdx, maxIdx, lastIdx};
        for (keel::usize a = 0u; a < 4u; ++a) {
            for (keel::usize c = a + 1u; c < 4u; ++c) {
                if (picks[c] < picks[a]) {
                    const keel::usize tmp = picks[a];
                    picks[a] = picks[c];
                    picks[c] = tmp;
                }
            }
        }
        for (keel::usize p = 0u; p < 4u; ++p) {
            if (p == 0u || picks[p] != picks[p - 1u]) {
                emit(x[picks[p]], y[picks[p]]);
            }
        }

        if (sawNan && lastIdx + 1u < b1) {
            emit(keel::kNaN, keel::kNaN);
            lastWasNan = true;
        } else {
            lastWasNan = false;
        }
    };

    const keel::f64 bucketSize = keel::as<keel::f64>(visCount) / keel::as<keel::f64>(buckets);
    for (keel::usize b = 0u; b < buckets; ++b) {
        keel::usize b0 = 0u;
        keel::usize b1 = 0u;
        if (useLogBuckets) {
            b0 = cur;
            if (b + 1u == buckets) {
                b1 = endIdx;
            } else {
                const keel::f64 edgeX = keel::pow(10.0, logLo + keel::as<keel::f64>(b + 1u) * dlog);
                keel::usize lo = b0;
                keel::usize hi = endIdx;
                while (lo < hi) {
                    const keel::usize mid = lo + (hi - lo) / 2u;
                    if (x[mid] < edgeX) lo = mid + 1u;
                    else hi = mid;
                }
                b1 = lo;
                cur = b1;
            }
        } else {
            b0 = startIdx + keel::as<keel::usize>(keel::as<keel::f64>(b) * bucketSize);
            b1 = startIdx + keel::as<keel::usize>(keel::as<keel::f64>(b + 1u) * bucketSize);
            if (b + 1u == buckets || b1 > endIdx) b1 = endIdx;
        }
        if (b1 <= b0) continue;
        processBucket(b0, b1);
    }

    outX = keel::ArrayRef<keel::f64>(bx.data(), outN);
    outY = keel::ArrayRef<keel::f64>(by.data(), outN);
    return true;
}

bool Decimator::Decimate2DScatter(
    const SeriesSceneView& src,
    bool clipToViewport,
    keel::f64 xLo,
    keel::f64 xHi,
    keel::f64 yLo,
    keel::f64 yHi,
    keel::Arena& arena,
    SeriesSceneView& outDst
) {
    outDst = src;
    const bool is3D = src.is3D && !src.z.empty();
    const keel::usize n = is3D
        ? keel::min(src.x.size(), keel::min(src.y.size(), src.z.size()))
        : keel::min(src.x.size(), src.y.size());
    constexpr keel::usize kExactScatterMax = 25000u;
    if (n <= kExactScatterMax) {
        return false;
    }

    const bool vecSize = (src.sizes.size() == n);
    const bool rgbCdata = (src.cdataCols == 3u) && (src.cdata.size() >= n * 3u);
    const bool vecCdata = !rgbCdata && (src.cdataCols <= 1u) && (src.cdata.size() == n);

    const bool hasRange = clipToViewport && IsFiniteD(xLo) && IsFiniteD(xHi) && IsFiniteD(yLo) && IsFiniteD(yHi) && (xHi > xLo) && (yHi > yLo);
    const keel::f64 xPad = hasRange ? (xHi - xLo) * 0.05 : 0.0;
    const keel::f64 yPad = hasRange ? (yHi - yLo) * 0.05 : 0.0;
    const keel::f64 vx0 = xLo - xPad;
    const keel::f64 vx1 = xHi + xPad;
    const keel::f64 vy0 = yLo - yPad;
    const keel::f64 vy1 = yHi + yPad;

    constexpr keel::usize kGridW = 320u;
    constexpr keel::usize kGridH = 240u;
    constexpr keel::usize kMaxGridCap = 38400u;

    auto keepIdx = arena.alloc_slice<keel::usize>(hasRange ? kMaxGridCap : (kExactScatterMax + 4u));
    keel::usize outN = 0u;

    if (hasRange) {
        // First check if <= kExactScatterMax points fall inside the current 2D viewport.
        bool overflow = false;
        for (keel::usize i = 0u; i < n; ++i) {
            const keel::f64 xv = src.x[i];
            const keel::f64 yv = src.y[i];
            if (xv >= vx0 && xv <= vx1 && yv >= vy0 && yv <= vy1) {
                if (outN < kExactScatterMax) {
                    keepIdx[outN++] = i;
                } else {
                    overflow = true;
                    break;
                }
            }
        }
        if (overflow) {
            outN = 0u;
            const keel::f64 invDx = keel::as<keel::f64>(kGridW) / (vx1 - vx0);
            const keel::f64 invDy = keel::as<keel::f64>(kGridH) / (vy1 - vy0);
            auto cellCounts = arena.alloc_slice<keel::u8>(kGridW * kGridH);
            for (keel::usize c = 0u; c < cellCounts.size(); ++c) cellCounts[c] = 0u;
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 xv = src.x[i];
                const keel::f64 yv = src.y[i];
                if (!IsFiniteD(xv) || !IsFiniteD(yv)) continue;
                if (xv < vx0 || xv > vx1 || yv < vy0 || yv > vy1) continue;
                const keel::usize gx = keel::min<keel::usize>(kGridW - 1u, keel::as<keel::usize>(keel::max(0.0, (xv - vx0) * invDx)));
                const keel::usize gy = keel::min<keel::usize>(kGridH - 1u, keel::as<keel::usize>(keel::max(0.0, (yv - vy0) * invDy)));
                const keel::usize cell = gy * kGridW + gx;
                if (cellCounts[cell] >= 2u) continue;
                ++cellCounts[cell];
                if (outN < keepIdx.size()) {
                    keepIdx[outN++] = i;
                }
            }
        }
    } else {
        const keel::usize stride = keel::max<keel::usize>(1u, n / kExactScatterMax);
        for (keel::usize i = 0u; i < n; i += stride) {
            const keel::f64 xv = src.x[i];
            const keel::f64 yv = src.y[i];
            if (!IsFiniteD(xv) || !IsFiniteD(yv)) continue;
            if (is3D && !IsFiniteD(src.z[i])) continue;
            if (outN < keepIdx.size()) {
                keepIdx[outN++] = i;
            }
        }
    }

    auto dx = arena.alloc_slice<keel::f64>(outN);
    auto dy = arena.alloc_slice<keel::f64>(outN);
    keel::MutArrayRef<keel::f64> dz{};
    keel::MutArrayRef<keel::f64> ds{};
    keel::MutArrayRef<keel::f64> dc{};
    if (is3D) dz = arena.alloc_slice<keel::f64>(outN);
    if (vecSize) ds = arena.alloc_slice<keel::f64>(outN);
    if (rgbCdata) dc = arena.alloc_slice<keel::f64>(outN * 3u);
    else if (vecCdata) dc = arena.alloc_slice<keel::f64>(outN);

    for (keel::usize k = 0u; k < outN; ++k) {
        const keel::usize i = keepIdx[k];
        dx[k] = src.x[i];
        dy[k] = src.y[i];
        if (is3D) dz[k] = src.z[i];
        if (vecSize) ds[k] = src.sizes[i];
        if (rgbCdata) {
            dc[k * 3u + 0u] = src.cdata[i * 3u + 0u];
            dc[k * 3u + 1u] = src.cdata[i * 3u + 1u];
            dc[k * 3u + 2u] = src.cdata[i * 3u + 2u];
        } else if (vecCdata) {
            dc[k] = src.cdata[i];
        }
    }

    if (outDst.rawPointCount == 0u) {
        outDst.rawPointCount = keel::as<keel::u64>(n);
    }
    outDst.x = keel::ArrayRef<keel::f64>(dx.data(), outN);
    outDst.y = keel::ArrayRef<keel::f64>(dy.data(), outN);
    if (is3D) outDst.z = keel::ArrayRef<keel::f64>(dz.data(), outN);
    if (vecSize) outDst.sizes = keel::ArrayRef<keel::f64>(ds.data(), outN);
    if (rgbCdata || vecCdata) outDst.cdata = keel::ArrayRef<keel::f64>(dc.data(), dc.size());
    outDst.isPreDecimated = true;
    return true;
}

namespace {

enum class MonoDir : keel::u8 {
    None = 0u,
    Asc = 1u,
    Desc = 2u,
};

[[nodiscard]] MonoDir DetectMonotonic1D(keel::ArrayRef<keel::f64> coords, keel::usize count) noexcept {
    if (coords.size() < count || count < 2u) return MonoDir::None;
    for (keel::usize i = 0u; i < count; ++i) {
        if (!IsFiniteD(coords[i])) return MonoDir::None;
    }
    const bool tryAsc = (coords[count - 1u] >= coords[0u]);
    if (tryAsc) {
        for (keel::usize i = 1u; i < count; ++i) {
            if (coords[i] < coords[i - 1u]) return MonoDir::None;
        }
        return MonoDir::Asc;
    }
    for (keel::usize i = 1u; i < count; ++i) {
        if (coords[i] > coords[i - 1u]) return MonoDir::None;
    }
    return MonoDir::Desc;
}

[[nodiscard]] inline keel::f64 CoordAsc(
    keel::ArrayRef<keel::f64> coords,
    keel::usize count,
    MonoDir dir,
    keel::usize ascIdx
) noexcept {
    return (dir == MonoDir::Desc) ? coords[count - 1u - ascIdx] : coords[ascIdx];
}

[[nodiscard]] keel::usize LowerBoundAsc(
    keel::ArrayRef<keel::f64> coords,
    keel::usize count,
    MonoDir dir,
    keel::usize lo,
    keel::usize hi,
    keel::f64 target
) noexcept {
    while (lo < hi) {
        const keel::usize mid = lo + (hi - lo) / 2u;
        if (CoordAsc(coords, count, dir, mid) < target) lo = mid + 1u;
        else hi = mid;
    }
    return lo;
}

[[nodiscard]] keel::usize UpperBoundAsc(
    keel::ArrayRef<keel::f64> coords,
    keel::usize count,
    MonoDir dir,
    keel::usize lo,
    keel::usize hi,
    keel::f64 target
) noexcept {
    while (lo < hi) {
        const keel::usize mid = lo + (hi - lo) / 2u;
        if (CoordAsc(coords, count, dir, mid) <= target) lo = mid + 1u;
        else hi = mid;
    }
    return lo;
}

void ComputeQuantizedAxisWindow(
    keel::ArrayRef<keel::f64> coords,
    keel::usize count,
    MonoDir dir,
    bool isLog,
    keel::f64 limLo,
    keel::f64 limHi,
    keel::usize& outStart,
    keel::usize& outEnd
) noexcept {
    outStart = 0u;
    outEnd = count;
    if (dir == MonoDir::None || count < 8u || !IsFiniteD(limLo) || !IsFiniteD(limHi) || !(limHi > limLo)) {
        return;
    }
    if (isLog && !(limHi > 0.0)) {
        return;
    }

    keel::usize firstValidIdx = 0u;
    if (isLog) {
        firstValidIdx = UpperBoundAsc(coords, count, dir, 0u, count, 0.0);
        if (firstValidIdx >= count) return;
    }
    const keel::f64 firstCoord = CoordAsc(coords, count, dir, firstValidIdx);
    const keel::f64 lastCoord = CoordAsc(coords, count, dir, count - 1u);
    if (isLog && !(lastCoord > firstCoord)) return;

    const keel::f64 uDataMin = isLog ? keel::log10(firstCoord) : firstCoord;
    const keel::f64 uDataMax = isLog ? keel::log10(lastCoord) : lastCoord;
    const keel::f64 uTotal = uDataMax - uDataMin;
    if (!(uTotal > 1e-12)) return;

    const keel::f64 uLo = isLog ? keel::log10(keel::max(firstCoord, keel::max(1e-300, limLo))) : limLo;
    const keel::f64 uHi = isLog ? keel::log10(keel::max(1e-300, limHi)) : limHi;
    const keel::f64 uSpan = uHi - uLo;
    if (!(uSpan > 0.0) || uSpan >= 0.75 * uTotal) return;

    const keel::f64 step = keel::pow(2.0, keel::floor(keel::log2(uSpan) + 1e-9)) * 0.5;
    if (!(step > 0.0) || !IsFiniteD(step)) return;

    const keel::f64 winULo = keel::floor((uLo - 0.5 * uSpan) / step) * step;
    const keel::f64 winUHi = keel::ceil((uHi + 0.5 * uSpan) / step) * step;
    const keel::f64 valLo = isLog ? keel::pow(10.0, winULo) : winULo;
    const keel::f64 valHi = isLog ? keel::pow(10.0, winUHi) : winUHi;

    keel::usize lo = LowerBoundAsc(coords, count, dir, 0u, count, valLo);
    keel::usize hi = UpperBoundAsc(coords, count, dir, lo, count, valHi);
    lo = (lo > 0u) ? (lo - 1u) : 0u;
    hi = keel::min(count, hi + 1u);
    if (isLog && CoordAsc(coords, count, dir, 0u) <= 0.0 && lo == 1u && winULo <= uDataMin) {
        lo = 0u;
    }
    const keel::usize minWin = keel::min<keel::usize>(count, 4u);
    if (hi < lo + minWin) {
        if (lo + minWin <= count) {
            hi = lo + minWin;
        } else {
            hi = count;
            lo = count - minWin;
        }
    }
    if (dir == MonoDir::Desc) {
        outStart = count - hi;
        outEnd = count - lo;
    } else {
        outStart = lo;
        outEnd = hi;
    }
}

void BuildAxisSampleSchedule(
    keel::ArrayRef<keel::f64> coords,
    keel::usize count,
    bool has1DVec,
    keel::usize rStart,
    keel::usize rEnd,
    keel::usize targetN,
    bool isLog,
    MonoDir dir,
    keel::Array<keel::usize>& outIdx,
    keel::Array<keel::usize>& outMidB0,
    keel::Array<keel::usize>& outMidB1
) {
    const keel::usize visN = rEnd - rStart;
    outIdx.clear();
    outMidB0.clear();
    outMidB1.clear();
    if (visN == 0u || targetN == 0u) return;

    const keel::usize effTarget = keel::min(visN, targetN);
    outIdx.reserve(effTarget);

    if (visN <= effTarget) {
        for (keel::usize i = rStart; i < rEnd; ++i) {
            outIdx.push_back(i);
        }
    } else if (isLog && dir != MonoDir::None && has1DVec && effTarget >= 2u) {
        const keel::usize ascStart = (dir == MonoDir::Desc) ? (count - rEnd) : rStart;
        const keel::usize ascEnd = (dir == MonoDir::Desc) ? (count - rStart) : rEnd;
        const keel::f64 lastAsc = CoordAsc(coords, count, dir, ascEnd - 1u);
        if (!(lastAsc > 0.0)) {
            for (keel::usize i = 0u; i < effTarget; ++i) {
                const keel::usize idx = (i + 1u == effTarget)
                    ? (rEnd - 1u)
                    : (rStart + (i * (visN - 1u)) / (effTarget - 1u));
                outIdx.push_back(idx);
            }
        } else {
            keel::ArenaTemp tmp = keel::get_scratch();
            keel::Array<keel::usize> ascIdx(tmp.allocator());
            ascIdx.reserve(effTarget);
            const keel::usize posStart = UpperBoundAsc(coords, count, dir, ascStart, ascEnd, 0.0);
            keel::usize remBudget = effTarget;
            if (posStart > ascStart) {
                ascIdx.push_back(posStart - 1u);
                remBudget = effTarget - 1u;
            }
            const keel::usize posCount = ascEnd - posStart;
            if (posCount <= remBudget) {
                for (keel::usize i = posStart; i < ascEnd; ++i) {
                    ascIdx.push_back(i);
                }
            } else if (remBudget == 1u) {
                ascIdx.push_back(ascEnd - 1u);
            } else {
                keel::usize prev = posStart;
                ascIdx.push_back(prev);
                keel::f64 curLog = keel::log10(CoordAsc(coords, count, dir, prev));
                const keel::f64 logHi = keel::log10(lastAsc);
                keel::usize remSteps = remBudget - 1u;
                while (remSteps > 1u) {
                    if ((ascEnd - 1u - prev) <= remSteps) {
                        for (keel::usize i = prev + 1u; i < ascEnd; ++i) {
                            ascIdx.push_back(i);
                        }
                        remSteps = 0u;
                        break;
                    }
                    const keel::f64 nextTargetLog = curLog + (logHi - curLog) / keel::as<keel::f64>(remSteps);
                    const keel::f64 nextTarget = keel::pow(10.0, nextTargetLog);
                    const keel::usize maxCand = (ascEnd - 1u) - (remSteps - 1u);
                    keel::usize cand = prev + 1u;
                    if (nextTarget > CoordAsc(coords, count, dir, prev + 1u)) {
                        const keel::usize lo = LowerBoundAsc(coords, count, dir, prev + 1u, maxCand + 1u, nextTarget);
                        if (lo > maxCand) {
                            cand = maxCand;
                        } else if (lo > prev + 1u) {
                            const keel::f64 dHi = keel::abs(keel::log10(CoordAsc(coords, count, dir, lo)) - nextTargetLog);
                            const keel::f64 dLo = keel::abs(keel::log10(CoordAsc(coords, count, dir, lo - 1u)) - nextTargetLog);
                            cand = (dLo <= dHi) ? (lo - 1u) : lo;
                        } else {
                            cand = lo;
                        }
                    }
                    ascIdx.push_back(cand);
                    prev = cand;
                    curLog = keel::log10(CoordAsc(coords, count, dir, cand));
                    --remSteps;
                }
                if (remSteps >= 1u) {
                    ascIdx.push_back(ascEnd - 1u);
                }
            }
            if (dir == MonoDir::Desc) {
                for (keel::usize k = ascIdx.size(); k > 0u; --k) {
                    outIdx.push_back((count - 1u) - ascIdx[k - 1u]);
                }
            } else {
                for (keel::usize k = 0u; k < ascIdx.size(); ++k) {
                    outIdx.push_back(ascIdx[k]);
                }
            }
        }
    } else {
        for (keel::usize i = 0u; i < effTarget; ++i) {
            const keel::usize idx = (effTarget <= 1u)
                ? rStart
                : ((i + 1u == effTarget)
                    ? (rEnd - 1u)
                    : (rStart + (i * (visN - 1u)) / (effTarget - 1u)));
            outIdx.push_back(idx);
        }
    }

    const keel::usize outN = outIdx.size();
    outMidB0.resize(outN, rStart);
    outMidB1.resize(outN, rEnd);
    for (keel::usize m = 0u; m < outN; ++m) {
        const keel::usize b0 = (m == 0u) ? rStart : ((outIdx[m - 1u] + outIdx[m] + 1u) / 2u);
        const keel::usize b1 = (m + 1u == outN) ? rEnd : keel::max(b0 + 1u, (outIdx[m] + outIdx[m + 1u] + 1u) / 2u);
        outMidB0[m] = keel::clamp(b0, rStart, rEnd - 1u);
        outMidB1[m] = keel::clamp(b1, outMidB0[m] + 1u, rEnd);
    }
}

} // namespace

bool Decimator::Decimate2DSurface(
    const SeriesSceneView& src,
    keel::u32 maxCells,
    keel::Arena& arena,
    SeriesSceneView& outDst,
    bool xLog,
    bool yLog,
    bool clipToViewport,
    keel::f64 xLo,
    keel::f64 xHi,
    keel::f64 yLo,
    keel::f64 yHi
) {
    outDst = src;
    const keel::usize rows = keel::as<keel::usize>(src.gridRows);
    const keel::usize cols = keel::as<keel::usize>(src.gridCols);
    if (rows < 4u || cols < 4u || maxCells < 64u) {
        return false;
    }
    const keel::usize total = rows * cols;
    const bool hasZ = (src.z.size() >= total);
    const bool hasC = (src.cdata.size() >= total);
    if (total <= keel::as<keel::usize>(maxCells) || (!hasZ && !hasC)) {
        return false;
    }

    const bool hasGridX = (src.x.size() >= total);
    const bool hasGridY = (src.y.size() >= total);
    const bool hasVecX = (!hasGridX && src.x.size() >= cols);
    const bool hasVecY = (!hasGridY && src.y.size() >= rows);
    const MonoDir xDir = hasVecX ? DetectMonotonic1D(src.x, cols) : MonoDir::None;
    const MonoDir yDir = hasVecY ? DetectMonotonic1D(src.y, rows) : MonoDir::None;

    keel::usize rStart = 0u, rEnd = rows;
    keel::usize cStart = 0u, cEnd = cols;
    if (clipToViewport && !src.is3D) {
        ComputeQuantizedAxisWindow(src.x, cols, xDir, xLog, xLo, xHi, cStart, cEnd);
        ComputeQuantizedAxisWindow(src.y, rows, yDir, yLog, yLo, yHi, rStart, rEnd);
    }

    const keel::usize visRows = rEnd - rStart;
    const keel::usize visCols = cEnd - cStart;
    const keel::usize visTotal = visRows * visCols;
    keel::usize targetRows = visRows;
    keel::usize targetCols = visCols;
    if (visTotal > keel::as<keel::usize>(maxCells)) {
        const keel::f64 scale = keel::sqrt(keel::as<keel::f64>(maxCells) / keel::as<keel::f64>(visTotal));
        targetRows = keel::clamp<keel::usize>(
            keel::as<keel::usize>(keel::round_i64(keel::as<keel::f64>(visRows) * scale)),
            keel::min<keel::usize>(visRows, 4u),
            visRows
        );
        targetCols = keel::clamp<keel::usize>(
            keel::as<keel::usize>(keel::round_i64(keel::as<keel::f64>(visCols) * scale)),
            keel::min<keel::usize>(visCols, 4u),
            visCols
        );
    }
    if (targetRows == rows && targetCols == cols && rStart == 0u && cStart == 0u) {
        return false;
    }

    // Compute global range and mean over the full undecimated color/Z matrix.
    const keel::ArrayRef<keel::f64> fullVal = hasC ? src.cdata : src.z;
    keel::f64 cMin = keel::Limits<keel::f64>::infinity();
    keel::f64 cMax = -keel::Limits<keel::f64>::infinity();
    keel::f64 cSum = 0.0;
    keel::usize cCnt = 0u;
    for (keel::usize i = 0u; i < total; ++i) {
        const keel::f64 v = fullVal[i];
        if (IsFiniteD(v)) {
            if (v < cMin) cMin = v;
            if (v > cMax) cMax = v;
            cSum += v;
            ++cCnt;
        }
    }
    const keel::f64 cMean = (cCnt > 0u) ? (cSum / keel::as<keel::f64>(cCnt)) : 0.0;
    if (!(outDst.cMax > outDst.cMin) && IsFiniteD(cMin) && IsFiniteD(cMax) && cMax > cMin) {
        outDst.cMin = cMin;
        outDst.cMax = cMax;
    }

    keel::ArenaTemp scratch = keel::get_scratch();
    keel::Array<keel::usize> idxR(scratch.allocator());
    keel::Array<keel::usize> midB0R(scratch.allocator());
    keel::Array<keel::usize> midB1R(scratch.allocator());
    keel::Array<keel::usize> idxC(scratch.allocator());
    keel::Array<keel::usize> midB0C(scratch.allocator());
    keel::Array<keel::usize> midB1C(scratch.allocator());
    BuildAxisSampleSchedule(src.y, rows, hasVecY, rStart, rEnd, targetRows, yLog, yDir, idxR, midB0R, midB1R);
    BuildAxisSampleSchedule(src.x, cols, hasVecX, cStart, cEnd, targetCols, xLog, xDir, idxC, midB0C, midB1C);

    const keel::usize newRows = idxR.size();
    const keel::usize newCols = idxC.size();
    if (newRows == 0u || newCols == 0u || (newRows == rows && newCols == cols && rStart == 0u && cStart == 0u)) {
        return false;
    }
    const keel::usize newTotal = newRows * newCols;

    keel::MutArrayRef<keel::f64> dstZ{};
    if (hasZ) {
        dstZ = arena.alloc_slice<keel::f64>(newTotal);
    }
    auto dstX = arena.alloc_slice<keel::f64>(hasGridX ? newTotal : newCols);
    auto dstY = arena.alloc_slice<keel::f64>(hasGridY ? newTotal : newRows);
    keel::MutArrayRef<keel::f64> dstC{};
    if (hasC) {
        dstC = arena.alloc_slice<keel::f64>(newTotal);
    }

    if (!hasGridX) {
        for (keel::usize c = 0u; c < newCols; ++c) {
            const keel::usize sc = idxC[c];
            dstX[c] = hasVecX ? src.x[sc] : SampleAxisCoord(src.x, sc, cols);
        }
    }
    if (!hasGridY) {
        for (keel::usize r = 0u; r < newRows; ++r) {
            const keel::usize sr = idxR[r];
            dstY[r] = hasVecY ? src.y[sr] : SampleAxisCoord(src.y, sr, rows);
        }
    }

    const bool doPool = (newRows < visRows || newCols < visCols);
    const bool flat2D = !src.is3D && (src.faceMode != ColorMode::Interp);

    for (keel::usize r = 0u; r < newRows; ++r) {
        const keel::usize sr = idxR[r];
        const bool isLastR = (r + 1u == newRows);
        const bool innerR = (r > 0u && !isLastR);
        const keel::usize pr0 = flat2D ? sr : midB0R[r];
        const keel::usize pr1 = flat2D ? (isLastR ? (sr + 1u) : keel::max(sr + 1u, idxR[r + 1u])) : midB1R[r];
        for (keel::usize c = 0u; c < newCols; ++c) {
            const keel::usize sc = idxC[c];
            const bool isLastC = (c + 1u == newCols);
            const bool innerC = (c > 0u && !isLastC);
            const keel::usize geomIdx = sr * cols + sc;
            keel::usize poolIdx = geomIdx;

            if (doPool && (flat2D ? (!isLastR && !isLastC) : (innerR && innerC))) {
                const keel::usize pc0 = flat2D ? sc : midB0C[c];
                const keel::usize pc1 = flat2D ? keel::max(sc + 1u, idxC[c + 1u]) : midB1C[c];
                if (pr1 > pr0 + 1u || pc1 > pc0 + 1u) {
                    keel::f64 bestDev = -1.0;
                    for (keel::usize rr = pr0; rr < pr1; ++rr) {
                        const keel::usize rowOff = rr * cols;
                        for (keel::usize cc = pc0; cc < pc1; ++cc) {
                            const keel::f64 cv = fullVal[rowOff + cc];
                            if (IsFiniteD(cv)) {
                                const keel::f64 dev = keel::abs(cv - cMean);
                                if (dev > bestDev) {
                                    bestDev = dev;
                                    poolIdx = rowOff + cc;
                                }
                            }
                        }
                    }
                }
            }

            const keel::usize dstIdx = r * newCols + c;
            if (hasGridX) dstX[dstIdx] = src.x[geomIdx];
            if (hasGridY) dstY[dstIdx] = src.y[geomIdx];
            if (hasC) {
                if (hasZ) dstZ[dstIdx] = src.z[geomIdx];
                dstC[dstIdx] = src.cdata[poolIdx];
            } else if (hasZ) {
                dstZ[dstIdx] = src.z[poolIdx];
            }
        }
    }

    outDst.gridRows = keel::as<keel::u32>(newRows);
    outDst.gridCols = keel::as<keel::u32>(newCols);
    outDst.x = keel::ArrayRef<keel::f64>(dstX.data(), dstX.size());
    outDst.y = keel::ArrayRef<keel::f64>(dstY.data(), dstY.size());
    outDst.z = hasZ ? keel::ArrayRef<keel::f64>(dstZ.data(), dstZ.size()) : keel::ArrayRef<keel::f64>{};
    if (hasC) {
        outDst.cdata = keel::ArrayRef<keel::f64>(dstC.data(), dstC.size());
    }
    outDst.isPreDecimated = true;
    return true;
}

} // namespace guikit::plot

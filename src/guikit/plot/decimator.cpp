#include "guikit/plot/decimator.hpp"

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

bool Decimator::Decimate1DMinMax(
    keel::ArrayRef<keel::f64> x,
    keel::ArrayRef<keel::f64> y,
    keel::f64 xLo,
    keel::f64 xHi,
    keel::u32 maxPoints,
    keel::Arena& arena,
    keel::ArrayRef<keel::f64>& outX,
    keel::ArrayRef<keel::f64>& outY,
    bool xLog
) {
    const keel::usize n = keel::min(x.size(), y.size());
    if (n <= keel::as<keel::usize>(maxPoints) || maxPoints < 16u || n < 32u) {
        outX = x;
        outY = y;
        return false;
    }

    const bool hasRange = IsFiniteD(xLo) && IsFiniteD(xHi) && (xHi > xLo);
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
            for (keel::usize i = 1u; i < n; ++i) {
                if (!IsFiniteD(x[i]) || !IsFiniteD(x[i - 1u]) || x[i] < x[i - 1u]) {
                    monotonic = false;
                    break;
                }
            }
        }
        if (hasRange && monotonic) {
            keel::usize lo = 0u;
            keel::usize hi = n;
            while (lo < hi) {
                const keel::usize mid = lo + (hi - lo) / 2u;
                if (x[mid] < xLo) lo = mid + 1u;
                else hi = mid;
            }
            startIdx = (lo > 0u) ? (lo - 1u) : 0u;

            lo = startIdx;
            hi = n;
            while (lo < hi) {
                const keel::usize mid = lo + (hi - lo) / 2u;
                if (x[mid] <= xHi) lo = mid + 1u;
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
    if (visCount <= keel::as<keel::usize>(maxPoints)) {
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

    const keel::usize buckets = keel::max<keel::usize>(4u, keel::as<keel::usize>(maxPoints) / 4u);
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
        const keel::f64 effLo = keel::max(1e-300, (hasRange && xLo > 0.0) ? keel::max(xLo, rawLo) : rawLo);
        const keel::f64 effHi = keel::max(effLo * (1.0 + 1e-12), (hasRange && xHi > effLo) ? keel::min(xHi, rawHi) : rawHi);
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

bool Decimator::Decimate2DSurface(
    const SeriesSceneView& src,
    keel::u32 maxCells,
    keel::Arena& arena,
    SeriesSceneView& outDst
) {
    outDst = src;
    const keel::usize rows = keel::as<keel::usize>(src.gridRows);
    const keel::usize cols = keel::as<keel::usize>(src.gridCols);
    if (rows < 4u || cols < 4u || maxCells < 64u) {
        return false;
    }
    const keel::usize total = rows * cols;
    if (total <= keel::as<keel::usize>(maxCells) || src.z.size() < total) {
        return false;
    }

    const keel::f64 scale = keel::sqrt(keel::as<keel::f64>(maxCells) / keel::as<keel::f64>(total));
    const keel::usize newRows = keel::clamp<keel::usize>(keel::as<keel::usize>(keel::as<keel::f64>(rows) * scale), 4u, rows);
    const keel::usize newCols = keel::clamp<keel::usize>(keel::as<keel::usize>(keel::as<keel::f64>(cols) * scale), 4u, cols);
    const keel::usize newTotal = newRows * newCols;

    const bool hasGridX = (src.x.size() >= total);
    const bool hasGridY = (src.y.size() >= total);
    const bool hasVecX = (!hasGridX && src.x.size() >= cols);
    const bool hasVecY = (!hasGridY && src.y.size() >= rows);
    const bool hasC = (src.cdata.size() >= total);

    auto dstZ = arena.alloc_slice<keel::f64>(newTotal);
    auto dstX = arena.alloc_slice<keel::f64>(hasGridX ? newTotal : newCols);
    auto dstY = arena.alloc_slice<keel::f64>(hasGridY ? newTotal : newRows);
    keel::MutArrayRef<keel::f64> dstC{};
    if (hasC) {
        dstC = arena.alloc_slice<keel::f64>(newTotal);
    }

    keel::f64 cMean = 0.0;
    if (hasC) {
        keel::f64 sum = 0.0;
        keel::usize cnt = 0u;
        for (keel::usize i = 0u; i < total; ++i) {
            if (keel::is_finite(src.cdata[i])) {
                sum += src.cdata[i];
                ++cnt;
            }
        }
        if (cnt > 0u) {
            cMean = sum / keel::as<keel::f64>(cnt);
        }
    }

    for (keel::usize r = 0u; r < newRows; ++r) {
        const keel::usize sr = (r + 1u == newRows)
            ? (rows - 1u)
            : ((newRows > 1u) ? (r * (rows - 1u) / (newRows - 1u)) : 0u);
        const keel::usize r0 = r * rows / newRows;
        const keel::usize r1 = keel::min(rows, keel::max(r0 + 1u, (r + 1u) * rows / newRows));
        if (!hasGridY) {
            dstY[r] = hasVecY ? src.y[sr] : SampleAxisCoord(src.y, sr, rows);
        }
        const bool innerRow = (r > 0u && r + 1u < newRows);
        for (keel::usize c = 0u; c < newCols; ++c) {
            const keel::usize sc = (c + 1u == newCols)
                ? (cols - 1u)
                : ((newCols > 1u) ? (c * (cols - 1u) / (newCols - 1u)) : 0u);
            if (r == 0u && !hasGridX) {
                dstX[c] = hasVecX ? src.x[sc] : SampleAxisCoord(src.x, sc, cols);
            }
            keel::usize srcIdx = sr * cols + sc;
            if (hasC && innerRow && c > 0u && c + 1u < newCols) {
                const keel::usize c0 = c * cols / newCols;
                const keel::usize c1 = keel::min(cols, keel::max(c0 + 1u, (c + 1u) * cols / newCols));
                keel::f64 bestDev = -1.0;
                for (keel::usize rr = r0; rr < r1; ++rr) {
                    const keel::usize rowOff = rr * cols;
                    for (keel::usize cc = c0; cc < c1; ++cc) {
                        const keel::f64 cv = src.cdata[rowOff + cc];
                        if (keel::is_finite(cv)) {
                            const keel::f64 dev = keel::abs(cv - cMean);
                            if (dev > bestDev) {
                                bestDev = dev;
                                srcIdx = rowOff + cc;
                            }
                        }
                    }
                }
            }
            const keel::usize dstIdx = r * newCols + c;
            dstZ[dstIdx] = src.z[srcIdx];
            if (hasGridX) dstX[dstIdx] = src.x[srcIdx];
            if (hasGridY) dstY[dstIdx] = src.y[srcIdx];
            if (hasC) dstC[dstIdx] = src.cdata[srcIdx];
        }
    }

    outDst.gridRows = keel::as<keel::u32>(newRows);
    outDst.gridCols = keel::as<keel::u32>(newCols);
    outDst.x = keel::ArrayRef<keel::f64>(dstX.data(), dstX.size());
    outDst.y = keel::ArrayRef<keel::f64>(dstY.data(), dstY.size());
    outDst.z = keel::ArrayRef<keel::f64>(dstZ.data(), dstZ.size());
    if (hasC) {
        outDst.cdata = keel::ArrayRef<keel::f64>(dstC.data(), dstC.size());
    }
    outDst.isPreDecimated = true;
    return true;
}

} // namespace guikit::plot

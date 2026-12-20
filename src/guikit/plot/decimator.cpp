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
    keel::ArrayRef<keel::f64>& outY
) {
    const keel::usize n = keel::min(x.size(), y.size());
    if (n <= keel::as<keel::usize>(maxPoints) || maxPoints < 16u || n < 32u) {
        outX = x;
        outY = y;
        return false;
    }

    const bool hasRange = IsFiniteD(xLo) && IsFiniteD(xHi) && (xHi > xLo);
    keel::usize startIdx = 0u;
    keel::usize endIdx = n;
    if (hasRange) {
        // Check if x is monotonically non-decreasing (fast binary-search windowing)
        bool monotonic = true;
        const keel::usize stride = keel::max<keel::usize>(1u, n / 64u);
        for (keel::usize i = stride; i < n; i += stride) {
            if (!IsFiniteD(x[i]) || !IsFiniteD(x[i - stride]) || x[i] < x[i - stride]) {
                monotonic = false;
                break;
            }
        }
        if (monotonic) {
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
    }

    if (endIdx <= startIdx) {
        outX = {};
        outY = {};
        return true;
    }

    const keel::usize visCount = endIdx - startIdx;
    if (visCount <= keel::as<keel::usize>(maxPoints)) {
        outX = keel::ArrayRef<keel::f64>(x.data() + startIdx, visCount);
        outY = keel::ArrayRef<keel::f64>(y.data() + startIdx, visCount);
        return (visCount < n);
    }

    const keel::usize buckets = keel::max<keel::usize>(4u, keel::as<keel::usize>(maxPoints) / 2u);
    const keel::usize cap = buckets * 4u + 4u;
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

    const keel::f64 bucketSize = keel::as<keel::f64>(visCount) / keel::as<keel::f64>(buckets);
    for (keel::usize b = 0u; b < buckets; ++b) {
        const keel::usize b0 = startIdx + keel::as<keel::usize>(keel::as<keel::f64>(b) * bucketSize);
        keel::usize b1 = startIdx + keel::as<keel::usize>(keel::as<keel::f64>(b + 1u) * bucketSize);
        if (b + 1u == buckets || b1 > endIdx) b1 = endIdx;
        if (b1 <= b0) continue;

        bool hasFinite = false;
        bool hasNan = false;
        keel::usize minIdx = b0;
        keel::usize maxIdx = b0;
        keel::f64 minY = 0.0;
        keel::f64 maxY = 0.0;

        for (keel::usize i = b0; i < b1; ++i) {
            const keel::f64 px = x[i];
            const keel::f64 py = y[i];
            if (!IsFiniteD(px) || !IsFiniteD(py)) {
                hasNan = true;
                continue;
            }
            if (!hasFinite) {
                hasFinite = true;
                minIdx = maxIdx = i;
                minY = maxY = py;
            } else {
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
            emit(keel::kNaN, keel::kNaN);
            continue;
        }

        if (minIdx == maxIdx) {
            emit(x[minIdx], y[minIdx]);
        } else if (minIdx < maxIdx) {
            emit(x[minIdx], y[minIdx]);
            emit(x[maxIdx], y[maxIdx]);
        } else {
            emit(x[maxIdx], y[maxIdx]);
            emit(x[minIdx], y[minIdx]);
        }

        if (hasNan) {
            emit(keel::kNaN, keel::kNaN);
        }
    }

    outX = keel::ArrayRef<keel::f64>(bx.data(), outN);
    outY = keel::ArrayRef<keel::f64>(by.data(), outN);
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

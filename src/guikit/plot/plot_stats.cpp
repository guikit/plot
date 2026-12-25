#include "guikit/plot/plot_stats.hpp"
#include "guikit/plot/plot_simd.hpp"

#include "guikit/plot/colormaps.hpp"
#include "keel/algo.h"
#include "keel/format.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

constexpr keel::f64 kTwoPi = 6.28318530717958647692;
constexpr keel::f64 kHalfPi = 1.57079632679489661923;

[[nodiscard]] keel::f64 LinearQuantileSorted(keel::ArrayRef<keel::f64> sorted, keel::f64 p) noexcept {
    if (sorted.empty()) return 0.0;
    if (sorted.size() == 1u) return sorted[0u];
    const keel::f64 pos = keel::clamp(p, 0.0, 1.0) * keel::as<keel::f64>(sorted.size() - 1u);
    const keel::usize i0 = keel::as<keel::usize>(keel::floor(pos));
    const keel::usize i1 = keel::min(i0 + 1u, sorted.size() - 1u);
    const keel::f64 frac = pos - keel::as<keel::f64>(i0);
    return sorted[i0] * (1.0 - frac) + sorted[i1] * frac;
}

[[nodiscard]] keel::u32 AutoBinCount1D(keel::ArrayRef<keel::f64> finiteSamples, keel::f64 minV, keel::f64 maxV) noexcept {
    const keel::usize n = finiteSamples.size();
    if (n <= 1u || !(maxV > minV)) return 10u;
    keel::f64 mean = 0.0;
    keel::f64 var = 0.0;
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
    detail::ComputeMeanVarianceF64Hwy(finiteSamples.data(), n, mean, var);
    keel::unused(mean);
    const keel::f64 stdDev = keel::sqrt(var);
#else
    keel::f64 sum = 0.0;
    for (keel::usize i = 0u; i < n; ++i) sum += finiteSamples[i];
    mean = sum / keel::as<keel::f64>(n);
    keel::f64 varSum = 0.0;
    for (keel::usize i = 0u; i < n; ++i) {
        const keel::f64 d = finiteSamples[i] - mean;
        varSum += d * d;
    }
    var = varSum / keel::as<keel::f64>(n);
    const keel::f64 stdDev = keel::sqrt(var);
#endif
    keel::u32 bins = 0u;
    if (stdDev > 1e-12) {
        const keel::f64 bw = 3.49 * stdDev / keel::pow(keel::as<keel::f64>(n), 1.0 / 3.0);
        if (bw > 1e-12) {
            bins = keel::as<keel::u32>(keel::clamp<keel::i64>(keel::ceil_i32((maxV - minV) / bw), 5, 64));
        }
    }
    if (bins == 0u) {
        const keel::f64 sturges = 1.0 + 3.322 * keel::log10(keel::as<keel::f64>(n));
        bins = keel::as<keel::u32>(keel::clamp<keel::i64>(keel::ceil_i32(sturges), 5, 64));
    }
    return bins;
}

void ApplyNorm1D(keel::Array<keel::f64>& counts, keel::ArrayRef<keel::f64> edges, keel::f64 totalValid, HistogramNorm norm) noexcept {
    const keel::usize nbins = counts.size();
    if (nbins == 0u || totalValid <= 0.0) return;
    switch (norm) {
        case HistogramNorm::Count:
            break;
        case HistogramNorm::Probability:
            for (keel::usize b = 0u; b < nbins; ++b) counts[b] /= totalValid;
            break;
        case HistogramNorm::Pdf:
            for (keel::usize b = 0u; b < nbins; ++b) {
                const keel::f64 w = (b + 1u < edges.size()) ? keel::max(1e-12, edges[b + 1u] - edges[b]) : 1.0;
                counts[b] /= (totalValid * w);
            }
            break;
        case HistogramNorm::CountDensity:
            for (keel::usize b = 0u; b < nbins; ++b) {
                const keel::f64 w = (b + 1u < edges.size()) ? keel::max(1e-12, edges[b + 1u] - edges[b]) : 1.0;
                counts[b] /= w;
            }
            break;
        case HistogramNorm::CumCount: {
            keel::f64 acc = 0.0;
            for (keel::usize b = 0u; b < nbins; ++b) {
                acc += counts[b];
                counts[b] = acc;
            }
            break;
        }
        case HistogramNorm::Cdf: {
            keel::f64 acc = 0.0;
            for (keel::usize b = 0u; b < nbins; ++b) {
                acc += counts[b];
                counts[b] = acc / totalValid;
            }
            break;
        }
    }
}

[[nodiscard]] keel::ArrayRef<keel::f64> ArenaCopyF64(keel::Arena& arena, keel::ArrayRef<keel::f64> src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<keel::f64>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) dst[i] = src[i];
    return keel::ArrayRef<keel::f64>(dst.data(), src.size());
}

[[nodiscard]] keel::f64 GridCoordAt(keel::ArrayRef<keel::f64> arr, keel::u32 r, keel::u32 c, keel::u32 rows, keel::u32 cols, bool isX) noexcept {
    const keel::usize n = arr.size();
    const keel::usize total = keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols);
    if (n >= total && total > 0u) {
        return arr[keel::as<keel::usize>(r) * keel::as<keel::usize>(cols) + keel::as<keel::usize>(c)];
    }
    if (isX) {
        return (c < n) ? arr[c] : keel::as<keel::f64>(c + 1u);
    }
    return (r < n) ? arr[r] : keel::as<keel::f64>(r + 1u);
}

} // namespace

void ComputeHistogram1DWithEdges(
    keel::ArrayRef<keel::f64> samples,
    keel::ArrayRef<keel::f64> edges,
    HistogramNorm norm,
    keel::Array<keel::f64>& outValues
) {
    outValues.clear();
    if (edges.size() < 2u) return;
    const keel::usize nbins = edges.size() - 1u;
    outValues.resize(nbins, 0.0);

    const keel::f64 eLo = edges[0u];
    const keel::f64 eHi = edges[nbins];
    const keel::f64 span = eHi - eLo;
    if (!(span > 0.0)) return;

    keel::f64 totalValid = 0.0;
    for (keel::usize i = 0u; i < samples.size(); ++i) {
        const keel::f64 v = samples[i];
        if (!keel::is_finite(v) || v < eLo || v > eHi) continue;
        // Fast uniform-bin lookup fallback to binary search for variable widths.
        keel::usize lo = 0u;
        keel::usize hi = nbins;
        while (lo + 1u < hi) {
            const keel::usize mid = (lo + hi) >> 1u;
            if (v >= edges[mid]) lo = mid;
            else hi = mid;
        }
        outValues[lo] += 1.0;
        totalValid += 1.0;
    }

    ApplyNorm1D(outValues, edges, totalValid, norm);
}

void ComputeHistogram1D(
    keel::ArrayRef<keel::f64> samples,
    keel::u32 numBins,
    HistogramNorm norm,
    keel::Array<keel::f64>& outEdges,
    keel::Array<keel::f64>& outValues
) {
    outEdges.clear();
    outValues.clear();

    keel::Array<keel::f64> finite;
    keel::f64 minV = keel::Limits<keel::f64>::infinity();
    keel::f64 maxV = -keel::Limits<keel::f64>::infinity();
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
    finite.resize(samples.size());
    keel::usize finiteCount = 0u;
    detail::FilterFiniteAndMinMaxF64Hwy(samples.data(), samples.size(), finite.data(), finiteCount, minV, maxV);
    finite.resize(finiteCount);
#else
    finite.reserve(samples.size());
    for (keel::usize i = 0u; i < samples.size(); ++i) {
        const keel::f64 v = samples[i];
        if (!keel::is_finite(v)) continue;
        finite.push_back(v);
        if (v < minV) minV = v;
        if (v > maxV) maxV = v;
    }
#endif
    if (finite.empty()) return;

    if (!(maxV > minV)) {
        minV -= 0.5;
        maxV += 0.5;
    }
    const keel::u32 nbins = (numBins > 0u)
        ? keel::clamp<keel::u32>(numBins, 1u, 512u)
        : AutoBinCount1D(finite.as_ref(), minV, maxV);

    outEdges.resize(keel::as<keel::usize>(nbins) + 1u, 0.0);
    const keel::f64 step = (maxV - minV) / keel::as<keel::f64>(nbins);
    for (keel::u32 b = 0u; b <= nbins; ++b) {
        outEdges[b] = minV + step * keel::as<keel::f64>(b);
    }
    outEdges[nbins] = maxV;

    ComputeHistogram1DWithEdges(finite.as_ref(), outEdges.as_ref(), norm, outValues);
}

void ComputePolarHistogram(
    keel::ArrayRef<keel::f64> thetaRadSamples,
    keel::u32 numBins,
    HistogramNorm norm,
    keel::Array<keel::f64>& outThetaEdges,
    keel::Array<keel::f64>& outValues
) {
    outThetaEdges.clear();
    outValues.clear();
    const keel::u32 nbins = (numBins > 0u) ? keel::clamp<keel::u32>(numBins, 1u, 360u) : 20u;

    outThetaEdges.resize(keel::as<keel::usize>(nbins) + 1u, 0.0);
    outValues.resize(nbins, 0.0);
    const keel::f64 step = kTwoPi / keel::as<keel::f64>(nbins);
    for (keel::u32 b = 0u; b <= nbins; ++b) {
        outThetaEdges[b] = step * keel::as<keel::f64>(b);
    }
    outThetaEdges[nbins] = kTwoPi;

    keel::f64 totalValid = 0.0;
    for (keel::usize i = 0u; i < thetaRadSamples.size(); ++i) {
        keel::f64 th = thetaRadSamples[i];
        if (!keel::is_finite(th)) continue;
        th = keel::fmod(th, kTwoPi);
        if (th < 0.0) th += kTwoPi;
        keel::usize b = keel::as<keel::usize>(keel::floor((th / kTwoPi) * keel::as<keel::f64>(nbins)));
        if (b >= nbins) b = nbins - 1u;
        outValues[b] += 1.0;
        totalValid += 1.0;
    }

    ApplyNorm1D(outValues, outThetaEdges.as_ref(), totalValid, norm);
}

void ComputeHistogram2D(
    keel::ArrayRef<keel::f64> xSamples,
    keel::ArrayRef<keel::f64> ySamples,
    keel::u32 numBinsX,
    keel::u32 numBinsY,
    HistogramNorm norm,
    keel::Array<keel::f64>& outXEdges,
    keel::Array<keel::f64>& outYEdges,
    keel::Array<keel::f64>& outCountsRowMajor
) {
    outXEdges.clear();
    outYEdges.clear();
    outCountsRowMajor.clear();
    const keel::usize n = keel::min(xSamples.size(), ySamples.size());
    if (n == 0u) return;

    keel::f64 xMin = keel::Limits<keel::f64>::infinity();
    keel::f64 xMax = -keel::Limits<keel::f64>::infinity();
    keel::f64 yMin = keel::Limits<keel::f64>::infinity();
    keel::f64 yMax = -keel::Limits<keel::f64>::infinity();
    keel::usize validCount = 0u;
    for (keel::usize i = 0u; i < n; ++i) {
        const keel::f64 xv = xSamples[i];
        const keel::f64 yv = ySamples[i];
        if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
        if (xv < xMin) xMin = xv;
        if (xv > xMax) xMax = xv;
        if (yv < yMin) yMin = yv;
        if (yv > yMax) yMax = yv;
        ++validCount;
    }
    if (validCount == 0u) return;
    if (!(xMax > xMin)) { xMin -= 0.5; xMax += 0.5; }
    if (!(yMax > yMin)) { yMin -= 0.5; yMax += 0.5; }

    const keel::u32 nbx = (numBinsX > 0u) ? keel::clamp<keel::u32>(numBinsX, 1u, 256u) : 16u;
    const keel::u32 nby = (numBinsY > 0u) ? keel::clamp<keel::u32>(numBinsY, 1u, 256u) : 16u;
    const keel::f64 xStep = (xMax - xMin) / keel::as<keel::f64>(nbx);
    const keel::f64 yStep = (yMax - yMin) / keel::as<keel::f64>(nby);

    outXEdges.resize(keel::as<keel::usize>(nbx) + 1u, 0.0);
    outYEdges.resize(keel::as<keel::usize>(nby) + 1u, 0.0);
    for (keel::u32 r = 0u; r <= nbx; ++r) outXEdges[r] = xMin + xStep * keel::as<keel::f64>(r);
    for (keel::u32 c = 0u; c <= nby; ++c) outYEdges[c] = yMin + yStep * keel::as<keel::f64>(c);
    outXEdges[nbx] = xMax;
    outYEdges[nby] = yMax;

    outCountsRowMajor.resize(keel::as<keel::usize>(nbx) * keel::as<keel::usize>(nby), 0.0);
    const keel::f64 invX = keel::as<keel::f64>(nbx) / (xMax - xMin);
    const keel::f64 invY = keel::as<keel::f64>(nby) / (yMax - yMin);
    keel::f64 total = 0.0;
    for (keel::usize i = 0u; i < n; ++i) {
        const keel::f64 xv = xSamples[i];
        const keel::f64 yv = ySamples[i];
        if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
        keel::usize ix = keel::as<keel::usize>(keel::floor((xv - xMin) * invX));
        keel::usize iy = keel::as<keel::usize>(keel::floor((yv - yMin) * invY));
        if (ix >= nbx) ix = nbx - 1u;
        if (iy >= nby) iy = nby - 1u;
        outCountsRowMajor[ix * keel::as<keel::usize>(nby) + iy] += 1.0;
        total += 1.0;
    }

    if (total > 0.0 && norm != HistogramNorm::Count) {
        const keel::f64 cellArea = keel::max(1e-12, xStep * yStep);
        if (norm == HistogramNorm::Probability) {
            for (keel::usize k = 0u; k < outCountsRowMajor.size(); ++k) outCountsRowMajor[k] /= total;
        } else if (norm == HistogramNorm::Pdf) {
            for (keel::usize k = 0u; k < outCountsRowMajor.size(); ++k) outCountsRowMajor[k] /= (total * cellArea);
        } else if (norm == HistogramNorm::CountDensity) {
            for (keel::usize k = 0u; k < outCountsRowMajor.size(); ++k) outCountsRowMajor[k] /= cellArea;
        }
    }
}

bool ComputeBoxSummary(
    keel::f64 xPos,
    keel::f64 boxWidth,
    keel::ArrayRef<keel::f64> samples,
    BoxSummaryDocument& outBox
) {
    keel::Array<keel::f64> sorted;
    sorted.reserve(samples.size());
    for (keel::usize i = 0u; i < samples.size(); ++i) {
        if (keel::is_finite(samples[i])) sorted.push_back(samples[i]);
    }
    if (sorted.empty()) return false;
    keel::sort(sorted.begin(), sorted.end());

    const keel::f64 q1 = LinearQuantileSorted(sorted.as_ref(), 0.25);
    const keel::f64 med = LinearQuantileSorted(sorted.as_ref(), 0.50);
    const keel::f64 q3 = LinearQuantileSorted(sorted.as_ref(), 0.75);
    const keel::f64 iqr = q3 - q1;
    const keel::f64 fLo = q1 - 1.5 * iqr;
    const keel::f64 fHi = q3 + 1.5 * iqr;

    keel::f64 wLo = q1;
    keel::f64 wHi = q3;
    bool gotLo = false;
    keel::Array<keel::f64> outliers;
    for (keel::usize i = 0u; i < sorted.size(); ++i) {
        const keel::f64 v = sorted[i];
        if (v < fLo || v > fHi) {
            outliers.push_back(v);
        } else {
            if (!gotLo) {
                wLo = v;
                gotLo = true;
            }
            wHi = v;
        }
    }

    outBox.xPos = xPos;
    outBox.boxWidth = (boxWidth > 0.0) ? boxWidth : 0.5;
    outBox.q1 = q1;
    outBox.median = med;
    outBox.q3 = q3;
    outBox.whiskerLo = wLo;
    outBox.whiskerHi = wHi;
    outBox.outliers = keel::move(outliers);
    return true;
}

void ComputeGroupedBoxSummaries(
    keel::ArrayRef<keel::f64> groupIds,
    keel::ArrayRef<keel::f64> values,
    keel::Array<BoxSummaryDocument>& outBoxes
) {
    outBoxes.clear();
    if (values.empty()) return;

    if (groupIds.empty() || groupIds.size() != values.size()) {
        BoxSummaryDocument bx;
        if (ComputeBoxSummary(1.0, 0.5, values, bx)) {
            outBoxes.push_back(keel::move(bx));
        }
        return;
    }

    keel::Array<keel::f64> groups;
    for (keel::usize i = 0u; i < groupIds.size(); ++i) {
        const keel::f64 g = groupIds[i];
        if (!keel::is_finite(g)) continue;
        bool exists = false;
        for (keel::usize k = 0u; k < groups.size(); ++k) {
            if (groups[k] == g) {
                exists = true;
                break;
            }
        }
        if (!exists) groups.push_back(g);
    }
    if (groups.empty()) return;
    keel::sort(groups.begin(), groups.end());

    keel::f64 minGap = 1.0;
    for (keel::usize i = 1u; i < groups.size(); ++i) {
        const keel::f64 d = groups[i] - groups[i - 1u];
        if (d > 1e-9) minGap = keel::min(minGap, d);
    }
    const keel::f64 boxW = 0.5 * minGap;

    keel::Array<keel::f64> grpVals;
    for (keel::usize gi = 0u; gi < groups.size(); ++gi) {
        const keel::f64 g = groups[gi];
        grpVals.clear();
        for (keel::usize i = 0u; i < values.size(); ++i) {
            if (groupIds[i] == g && keel::is_finite(values[i])) {
                grpVals.push_back(values[i]);
            }
        }
        BoxSummaryDocument bx;
        if (ComputeBoxSummary(g, boxW, grpVals.as_ref(), bx)) {
            outBoxes.push_back(keel::move(bx));
        }
    }
}

void BuildWaterfallSeries(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    SeriesDocument& outPatch
) {
    outPatch = SeriesDocument{};
    if (rows == 0u || cols < 2u || zRowMajor.size() < keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols)) {
        return;
    }

    keel::f64 zMin = keel::Limits<keel::f64>::infinity();
    keel::f64 zMax = -keel::Limits<keel::f64>::infinity();
    const keel::usize totalZ = keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols);
    for (keel::usize i = 0u; i < totalZ; ++i) {
        const keel::f64 zv = zRowMajor[i];
        if (!keel::is_finite(zv)) continue;
        if (zv < zMin) zMin = zv;
        if (zv > zMax) zMax = zv;
    }
    if (!keel::is_finite(zMin) || !keel::is_finite(zMax)) {
        zMin = 0.0;
        zMax = 1.0;
    }
    const keel::f64 baseZ = (zMax > zMin) ? zMin : (zMin - 1.0);

    const keel::u32 vpf = cols + 2u;
    const keel::usize totalVerts = keel::as<keel::usize>(rows) * keel::as<keel::usize>(vpf);
    outPatch.kind = ChartKind::Patch;
    outPatch.is3D = true;
    outPatch.gridRows = vpf;
    outPatch.gridCols = rows;
    outPatch.x.reserve(totalVerts);
    outPatch.y.reserve(totalVerts);
    outPatch.z.reserve(totalVerts);
    outPatch.cdata.reserve(totalVerts);
    outPatch.cdataCols = 1u;
    outPatch.faceMode = ColorMode::Fixed;
    outPatch.faceColor = Color(255u, 255u, 255u, 255u);
    outPatch.faceAlpha = 1.0f;
    outPatch.edgeMode = ColorMode::Flat;
    outPatch.lineWidth = 1.25f;
    outPatch.cMin = zMin;
    outPatch.cMax = (zMax > zMin) ? zMax : (zMin + 1.0);

    for (keel::u32 r = 0u; r < rows; ++r) {
        const keel::f64 x0 = GridCoordAt(xVecOrGrid, r, 0u, rows, cols, true);
        const keel::f64 y0 = GridCoordAt(yVecOrGrid, r, 0u, rows, cols, false);
        outPatch.x.push_back(x0);
        outPatch.y.push_back(y0);
        outPatch.z.push_back(baseZ);
        outPatch.cdata.push_back(baseZ);

        for (keel::u32 c = 0u; c < cols; ++c) {
            const keel::f64 xv = GridCoordAt(xVecOrGrid, r, c, rows, cols, true);
            const keel::f64 yv = GridCoordAt(yVecOrGrid, r, c, rows, cols, false);
            const keel::f64 zv = zRowMajor[keel::as<keel::usize>(r) * keel::as<keel::usize>(cols) + keel::as<keel::usize>(c)];
            outPatch.x.push_back(xv);
            outPatch.y.push_back(yv);
            outPatch.z.push_back(zv);
            outPatch.cdata.push_back(zv);
        }

        const keel::f64 xL = GridCoordAt(xVecOrGrid, r, cols - 1u, rows, cols, true);
        const keel::f64 yL = GridCoordAt(yVecOrGrid, r, cols - 1u, rows, cols, false);
        outPatch.x.push_back(xL);
        outPatch.y.push_back(yL);
        outPatch.z.push_back(baseZ);
        // NaN marks the bottom horizontal floor-closing edge to be skipped while keeping the curtain polygon finite.
        outPatch.cdata.push_back(keel::Limits<keel::f64>::quiet_nan());
    }
}

void PopulatePieAxes(
    AxesDocument& ax,
    keel::ArrayRef<keel::f64> values,
    keel::ArrayRef<keel::f64> explode,
    keel::ArrayRef<keel::StringRef> labels
) {
    keel::f64 total = 0.0;
    for (keel::usize i = 0u; i < values.size(); ++i) {
        if (keel::is_finite(values[i]) && values[i] > 0.0) {
            total += values[i];
        }
    }
    if (!(total > 0.0)) return;

    ax.visible = false;
    ax.boxOn = false;
    ax.xGrid = false;
    ax.yGrid = false;
    ax.zGrid = false;
    ax.hasDataAspect = true;
    ax.darX = 1.0;
    ax.darY = 1.0;
    ax.darZ = 1.0;
    ax.hasExplicitXLim = true;
    ax.xLo = -1.38;
    ax.xHi = 1.38;
    ax.hasExplicitYLim = true;
    ax.yLo = -1.38;
    ax.yHi = 1.38;

    keel::f64 ang = kHalfPi;
    for (keel::usize i = 0u; i < values.size(); ++i) {
        const keel::f64 v = values[i];
        if (!keel::is_finite(v) || v <= 0.0) continue;
        const keel::f64 frac = v / total;
        const keel::f64 sweep = frac * kTwoPi;
        const keel::f64 mid = ang + sweep * 0.5;
        const keel::f64 expOff = (i < explode.size() && explode[i] > 0.0) ? 0.10 : 0.0;
        const keel::f64 ox = expOff * keel::cos(mid);
        const keel::f64 oy = expOff * keel::sin(mid);

        const keel::u32 arcSteps = keel::max<keel::u32>(8u, keel::as<keel::u32>(keel::ceil_i32(sweep * 24.0)));
        SeriesDocument wedge;
        wedge.nodeId = ax.NextSeriesId();
        wedge.kind = ChartKind::Patch;
        wedge.gridRows = arcSteps + 2u;
        wedge.gridCols = 1u;
        wedge.faceMode = ColorMode::Fixed;
        wedge.faceColor = DefaultSeriesColor(i);
        wedge.faceAlpha = 0.96f;
        wedge.edgeMode = ColorMode::Fixed;
        wedge.edgeColor = Color(38u, 38u, 38u, 220u);
        wedge.lineWidth = 1.0f;
        wedge.x.reserve(keel::as<keel::usize>(arcSteps) + 2u);
        wedge.y.reserve(keel::as<keel::usize>(arcSteps) + 2u);
        wedge.x.push_back(ox);
        wedge.y.push_back(oy);
        for (keel::u32 k = 0u; k <= arcSteps; ++k) {
            const keel::f64 t = keel::as<keel::f64>(k) / keel::as<keel::f64>(arcSteps);
            const keel::f64 a = ang + sweep * t;
            wedge.x.push_back(ox + keel::cos(a));
            wedge.y.push_back(oy + keel::sin(a));
        }
        ax.series.push_back(keel::move(wedge));

        const keel::f64 cs = keel::cos(mid);
        const keel::f64 sn = keel::sin(mid);
        const keel::f64 lr = 1.12 + expOff;
        const keel::String lblStr = (i < labels.size() && !labels[i].empty())
            ? keel::String::from(labels[i])
            : keel::format("{:.0f}%", frac * 100.0);
        SeriesDocument& txt = ax.AddText(lr * cs, lr * sn, lblStr.as_ref(), Color(32u, 34u, 38u, 255u), 9.5f);
        txt.halign = (cs > 0.15) ? 0u : ((cs < -0.15) ? 2u : 1u);
        txt.valign = (sn > 0.35) ? 3u : ((sn < -0.35) ? 1u : 2u);

        ang += sweep;
    }
}

void ComputeHistogram1DArena(
    keel::ArrayRef<keel::f64> samples,
    keel::u32 numBins,
    HistogramNorm norm,
    keel::Arena& arena,
    keel::ArrayRef<keel::f64>& outEdges,
    keel::ArrayRef<keel::f64>& outValues
) {
    keel::Array<keel::f64> edges;
    keel::Array<keel::f64> vals;
    ComputeHistogram1D(samples, numBins, norm, edges, vals);
    outEdges = ArenaCopyF64(arena, edges.as_ref());
    outValues = ArenaCopyF64(arena, vals.as_ref());
}

void ComputePolarHistogramArena(
    keel::ArrayRef<keel::f64> thetaRadSamples,
    keel::u32 numBins,
    HistogramNorm norm,
    keel::Arena& arena,
    keel::ArrayRef<keel::f64>& outThetaEdges,
    keel::ArrayRef<keel::f64>& outValues
) {
    keel::Array<keel::f64> edges;
    keel::Array<keel::f64> vals;
    ComputePolarHistogram(thetaRadSamples, numBins, norm, edges, vals);
    outThetaEdges = ArenaCopyF64(arena, edges.as_ref());
    outValues = ArenaCopyF64(arena, vals.as_ref());
}

void ComputeHistogram2DArena(
    keel::ArrayRef<keel::f64> xSamples,
    keel::ArrayRef<keel::f64> ySamples,
    keel::u32 numBinsX,
    keel::u32 numBinsY,
    HistogramNorm norm,
    keel::Arena& arena,
    keel::ArrayRef<keel::f64>& outXEdges,
    keel::ArrayRef<keel::f64>& outYEdges,
    keel::ArrayRef<keel::f64>& outCountsRowMajor
) {
    keel::Array<keel::f64> xe, ye, counts;
    ComputeHistogram2D(xSamples, ySamples, numBinsX, numBinsY, norm, xe, ye, counts);
    outXEdges = ArenaCopyF64(arena, xe.as_ref());
    outYEdges = ArenaCopyF64(arena, ye.as_ref());
    outCountsRowMajor = ArenaCopyF64(arena, counts.as_ref());
}

void ComputeGroupedBoxSummariesArena(
    keel::ArrayRef<keel::f64> groupIds,
    keel::ArrayRef<keel::f64> values,
    keel::Arena& arena,
    keel::ArrayRef<BoxSummaryView>& outBoxes
) {
    keel::Array<BoxSummaryDocument> docs;
    ComputeGroupedBoxSummaries(groupIds, values, docs);
    if (docs.empty()) {
        outBoxes = {};
        return;
    }
    auto views = arena.alloc_slice<BoxSummaryView>(docs.size());
    for (keel::usize i = 0u; i < docs.size(); ++i) {
        const BoxSummaryDocument& bd = docs[i];
        views[i] = BoxSummaryView{
            bd.xPos, bd.boxWidth, bd.q1, bd.median, bd.q3,
            bd.whiskerLo, bd.whiskerHi, ArenaCopyF64(arena, bd.outliers.as_ref())
        };
    }
    outBoxes = keel::ArrayRef<BoxSummaryView>(views.data(), docs.size());
}

void BuildWaterfallSeriesView(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    keel::Arena& arena,
    SeriesSceneView& outPatch
) {
    SeriesDocument doc;
    BuildWaterfallSeries(xVecOrGrid, yVecOrGrid, zRowMajor, rows, cols, doc);
    outPatch = SeriesSceneView{};
    outPatch.kind = doc.kind;
    outPatch.is3D = doc.is3D;
    outPatch.gridRows = doc.gridRows;
    outPatch.gridCols = doc.gridCols;
    outPatch.x = ArenaCopyF64(arena, doc.x.as_ref());
    outPatch.y = ArenaCopyF64(arena, doc.y.as_ref());
    outPatch.z = ArenaCopyF64(arena, doc.z.as_ref());
    outPatch.cdata = ArenaCopyF64(arena, doc.cdata.as_ref());
    outPatch.cdataCols = doc.cdataCols;
    outPatch.faceMode = doc.faceMode;
    outPatch.faceColor = doc.faceColor;
    outPatch.edgeMode = doc.edgeMode;
    outPatch.edgeColor = doc.edgeColor;
    outPatch.faceAlpha = doc.faceAlpha;
    outPatch.lineWidth = doc.lineWidth;
    outPatch.cMin = doc.cMin;
    outPatch.cMax = doc.cMax;
}

} // namespace guikit::plot

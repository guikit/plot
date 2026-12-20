#include "guikit/plot/scene_finalizer.hpp"

#include "guikit/plot/colormaps.hpp"
#include "guikit/plot/decimator.hpp"
#include "keel/algo.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

struct RangeAccum {
    bool valid = false;
    keel::f64 lo = 0.0;
    keel::f64 hi = 0.0;

    void Include(keel::f64 v, bool requirePositive = false) noexcept {
        if (!keel::is_finite(v)) return;
        if (requirePositive && !(v > 0.0)) return;
        if (!valid) {
            lo = hi = v;
            valid = true;
        } else {
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
    }
};

void FinalizeRange(RangeAccum r, bool isLog, bool addPadding, keel::f64& outLo, keel::f64& outHi) noexcept {
    if (!r.valid) {
        outLo = isLog ? 1.0 : 0.0;
        outHi = isLog ? 10.0 : 1.0;
        return;
    }
    if (isLog) {
        keel::f64 lo = (r.lo > 0.0) ? r.lo : 1.0;
        keel::f64 hi = (r.hi > 0.0) ? r.hi : 10.0;
        if (hi <= lo) {
            lo *= 0.5;
            hi *= 2.0;
        } else if (addPadding) {
            const keel::f64 l0 = keel::log10(lo);
            const keel::f64 l1 = keel::log10(hi);
            const keel::f64 pad = (l1 - l0) * 0.05;
            lo = keel::pow(10.0, l0 - pad);
            hi = keel::pow(10.0, l1 + pad);
        }
        outLo = lo;
        outHi = hi;
        return;
    }
    keel::f64 lo = r.lo;
    keel::f64 hi = r.hi;
    if (hi <= lo) {
        const keel::f64 delta = (keel::abs(lo) > 1e-12) ? (keel::abs(lo) * 0.5) : 1.0;
        lo -= delta;
        hi += delta;
    } else if (addPadding) {
        const keel::f64 pad = (hi - lo) * 0.04;
        lo -= pad;
        hi += pad;
    }
    outLo = lo;
    outHi = hi;
}

[[nodiscard]] bool NeedsColorCycle(const SeriesSceneView& s) noexcept {
    return (s.kind == ChartKind::Line || s.kind == ChartKind::Stairs ||
            s.kind == ChartKind::Stem || s.kind == ChartKind::Area ||
            s.kind == ChartKind::ErrorBar || s.kind == ChartKind::Scatter ||
            s.kind == ChartKind::Bar || s.kind == ChartKind::Histogram) &&
           s.faceMode == ColorMode::Auto;
}

[[nodiscard]] keel::StringRef CloneStr(keel::Arena& arena, keel::StringRef src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<char>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        dst[i] = src[i];
    }
    return keel::StringRef(dst.data(), src.size());
}

template <typename T>
[[nodiscard]] keel::ArrayRef<T> CloneSlice(keel::Arena& arena, keel::ArrayRef<T> src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<T>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        dst[i] = src[i];
    }
    return keel::ArrayRef<T>(dst.data(), src.size());
}

[[nodiscard]] keel::ArrayRef<keel::StringRef> CloneStringRefs(
    keel::Arena& arena,
    keel::ArrayRef<keel::StringRef> src
) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<keel::StringRef>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        dst[i] = CloneStr(arena, src[i]);
    }
    return keel::ArrayRef<keel::StringRef>(dst.data(), src.size());
}

[[nodiscard]] keel::ArrayRef<BoxSummaryView> CloneBoxes(
    keel::Arena& arena,
    keel::ArrayRef<BoxSummaryView> src
) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<BoxSummaryView>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        BoxSummaryView bx = src[i];
        bx.outliers = CloneSlice(arena, bx.outliers);
        dst[i] = bx;
    }
    return keel::ArrayRef<BoxSummaryView>(dst.data(), src.size());
}

} // namespace

AxesSceneView SceneFinalizer::FinalizeAxes(
    const AxesSceneView& raw,
    keel::Arena& arena,
    keel::u32 approxPlotWidthPx,
    bool runDecimation,
    const AxesInteractiveState* interactiveState
) {
    AxesSceneView ax = raw;
    const bool legacyMinorAll = raw.gridMinor && !raw.xMinorGrid && !raw.yMinorGrid && !raw.zMinorGrid;
    if (legacyMinorAll) {
        ax.xMinorGrid = true;
        ax.yMinorGrid = true;
        ax.zMinorGrid = true;
    }
    ax.gridMinor = ax.xMinorGrid || ax.yMinorGrid || ax.zMinorGrid;
    if (interactiveState != nullptr) {
        if (interactiveState->hasGridOverride) {
            ax.xGrid = interactiveState->overrideMajorGrid;
            ax.yGrid = interactiveState->overrideMajorGrid;
            ax.zGrid = interactiveState->overrideMajorGrid;
            ax.gridMinor = interactiveState->overrideMinorGrid;
            ax.xMinorGrid = interactiveState->overrideMinorGrid;
            ax.yMinorGrid = interactiveState->overrideMinorGrid;
            ax.zMinorGrid = interactiveState->overrideMinorGrid;
        }
        if (interactiveState->hasLegendOverride) {
            ax.legendVisible = interactiveState->overrideLegendVisible;
        }
        if (interactiveState->hasColorbarOverride) {
            ax.colorbarVisible = interactiveState->overrideColorbarVisible;
        }
        if (!interactiveState->colormapOverride.empty()) {
            ax.colormapName = interactiveState->colormapOverride.as_ref();
            ax.colormapLut = {};
        }
    }

    // 1. Copy series descriptors into arena so we can mutate colors & LOD slices without touching caller memory.
    const keel::usize nSeries = raw.series.size();
    keel::MutArrayRef<SeriesSceneView> outSeries{};
    if (nSeries > 0u) {
        outSeries = arena.alloc_slice<SeriesSceneView>(nSeries);
    }

    RangeAccum rx, ry, ry2, rz, rr, rc;
    bool hasBarLike = false;
    bool hasImage = false;
    bool hasNonImage = false;
    keel::usize cycleIdx = 0u;
    keel::u32 legendCount = 0u;

    const bool needAutoX = !ax.hasExplicitXLim;
    const bool needAutoY = !ax.hasExplicitYLim;
    const bool needAutoY2 = ax.yyEnabled && !ax.hasExplicitY2Lim;
    const bool needAutoZ = !ax.hasExplicitZLim && ax.is3D;
    const bool needAutoR = ax.polar && !ax.hasExplicitRLim;
    const bool needAutoC = !ax.hasExplicitCLim;

    for (keel::usize i = 0u; i < nSeries; ++i) {
        SeriesSceneView s = raw.series[i];
        if (s.rawPointCount == 0u) {
            s.rawPointCount = keel::as<keel::u64>(keel::max(s.x.size(), s.y.size()));
            if (s.rawPointCount == 0u && !s.z.empty()) {
                s.rawPointCount = keel::as<keel::u64>(s.z.size());
            }
            if (s.rawPointCount == 0u && !s.boxes.empty()) {
                s.rawPointCount = keel::as<keel::u64>(s.boxes.size());
            }
        }

        if (NeedsColorCycle(s)) {
            const Color autoCol = DefaultSeriesColor(cycleIdx++);
            s.color = autoCol;
            s.faceColor = autoCol;
            s.markerFaceColor = autoCol;
            s.markerEdgeColor = autoCol;
            s.faceMode = ColorMode::Fixed;
        }

        if (interactiveState != nullptr && interactiveState->IsSeriesHidden(s.nodeId)) {
            s.visible = !s.visible;
        }

        if (s.visible) {
            const bool isRight = s.rightYAxis && ax.yyEnabled;
            const bool yLog = isRight ? ax.y2Log : ax.yLog;
            const bool needTargetY = isRight ? needAutoY2 : needAutoY;
            RangeAccum& targetY = isRight ? ry2 : ry;

            if (s.kind == ChartKind::ImageIndexed || s.kind == ChartKind::ImageRgb || s.kind == ChartKind::Heatmap) {
                hasImage = true;
                if (needAutoX || needTargetY) {
                    const keel::usize origR = (s.gridRows > 0u) ? keel::as<keel::usize>(s.gridRows)
                                                                : (s.imageRows > 0u ? keel::as<keel::usize>(s.imageRows) : 1u);
                    const keel::usize origC = (s.gridCols > 0u) ? keel::as<keel::usize>(s.gridCols)
                                                                : (s.imageCols > 0u ? keel::as<keel::usize>(s.imageCols) : 1u);
                    keel::f64 xf = 1.0;
                    keel::f64 xl = keel::as<keel::f64>(origC);
                    if (!s.x.empty()) {
                        xf = s.x[0u];
                        xl = (s.x.size() >= 2u) ? s.x[s.x.size() - 1u] : xf;
                        if (xl < xf) keel::swap(xf, xl);
                    }
                    keel::f64 yf = 1.0;
                    keel::f64 yl = keel::as<keel::f64>(origR);
                    if (!s.y.empty()) {
                        yf = s.y[0u];
                        yl = (s.y.size() >= 2u) ? s.y[s.y.size() - 1u] : yf;
                        if (yl < yf) keel::swap(yf, yl);
                    }
                    const keel::f64 hx = (origC > 1u) ? (0.5 * (xl - xf) / keel::as<keel::f64>(origC - 1u)) : 0.5;
                    const keel::f64 hy = (origR > 1u) ? (0.5 * (yl - yf) / keel::as<keel::f64>(origR - 1u)) : 0.5;
                    if (needAutoX) {
                        rx.Include(xf - hx, ax.xLog);
                        rx.Include(xl + hx, ax.xLog);
                    }
                    if (needTargetY) {
                        targetY.Include(yf - hy, yLog);
                        targetY.Include(yl + hy, yLog);
                    }
                }
                if (needAutoC && s.kind != ChartKind::ImageRgb) {
                    for (keel::usize k = 0u; k < s.cdata.size(); ++k) {
                        rc.Include(s.cdata[k]);
                    }
                }
            } else if (s.kind == ChartKind::Text) {
                // Text annotations do not expand data auto-limits by default.
            } else if (s.kind == ChartKind::BoxChart) {
                hasNonImage = true;
                hasBarLike = true;
                if (needAutoX || needTargetY) {
                    for (keel::usize b = 0u; b < s.boxes.size(); ++b) {
                        const BoxSummaryView& bx = s.boxes[b];
                        if (needAutoX) {
                            rx.Include(bx.xPos - bx.boxWidth * 0.75, ax.xLog);
                            rx.Include(bx.xPos + bx.boxWidth * 0.75, ax.xLog);
                        }
                        if (needTargetY) {
                            targetY.Include(bx.whiskerLo, yLog);
                            targetY.Include(bx.whiskerHi, yLog);
                            targetY.Include(bx.q1, yLog);
                            targetY.Include(bx.q3, yLog);
                            for (keel::usize o = 0u; o < bx.outliers.size(); ++o) {
                                targetY.Include(bx.outliers[o], yLog);
                            }
                        }
                    }
                }
            } else if (s.kind == ChartKind::ConstantLine) {
                hasNonImage = true;
                if (!s.x.empty() && s.y.empty()) {
                    const bool isY = !s.aux1.empty() && (s.aux1[0u] > 0.5);
                    if (isY && needTargetY) {
                        for (keel::usize k = 0u; k < s.x.size(); ++k) targetY.Include(s.x[k], yLog);
                    } else if (!isY && needAutoX) {
                        for (keel::usize k = 0u; k < s.x.size(); ++k) rx.Include(s.x[k], ax.xLog);
                    }
                } else if (!s.y.empty() && s.x.empty() && needTargetY) {
                    for (keel::usize k = 0u; k < s.y.size(); ++k) targetY.Include(s.y[k], yLog);
                }
            } else if (s.kind == ChartKind::Surface || s.kind == ChartKind::Contour) {
                hasNonImage = true;
                if (needAutoX) {
                    for (keel::usize k = 0u; k < s.x.size(); ++k) rx.Include(s.x[k], ax.xLog);
                }
                if (needTargetY) {
                    for (keel::usize k = 0u; k < s.y.size(); ++k) targetY.Include(s.y[k], yLog);
                }
                if (needAutoZ) {
                    for (keel::usize k = 0u; k < s.z.size(); ++k) rz.Include(s.z[k], ax.zLog);
                }
                if (needAutoC) {
                    if (!s.cdata.empty()) {
                        for (keel::usize k = 0u; k < s.cdata.size(); ++k) rc.Include(s.cdata[k]);
                    } else {
                        for (keel::usize k = 0u; k < s.z.size(); ++k) rc.Include(s.z[k]);
                    }
                }
            } else {
                hasNonImage = true;
                const keel::usize ny = s.y.size();
                const keel::usize nx = s.x.size();
                if (s.kind == ChartKind::Bar || s.kind == ChartKind::Histogram || s.kind == ChartKind::Area) {
                    hasBarLike = true;
                }
                if (ax.polar) {
                    if (needAutoR) {
                        for (keel::usize k = 0u; k < ny; ++k) {
                            rr.Include(keel::abs(s.y[k]), false);
                        }
                    }
                } else {
                    if (needAutoX) {
                        for (keel::usize k = 0u; k < nx; ++k) rx.Include(s.x[k], ax.xLog);
                    }
                    if (needTargetY) {
                        for (keel::usize k = 0u; k < ny; ++k) targetY.Include(s.y[k], yLog);
                    }
                    if (needAutoZ) {
                        for (keel::usize k = 0u; k < s.z.size(); ++k) rz.Include(s.z[k], ax.zLog);
                    }
                    if (needTargetY && (s.kind == ChartKind::Bar || s.kind == ChartKind::Histogram || s.kind == ChartKind::Area)) {
                        targetY.Include(s.baseValue, yLog);
                    }
                    if (needAutoX && s.kind == ChartKind::Bar && s.barWidth > 0.0 && nx > 0u) {
                        rx.Include(s.x[0u] - s.barWidth * 0.65, ax.xLog);
                        rx.Include(s.x[nx - 1u] + s.barWidth * 0.65, ax.xLog);
                    }
                    if (needTargetY && s.kind == ChartKind::ErrorBar) {
                        const keel::usize nErr = keel::min(ny, s.aux1.size());
                        for (keel::usize k = 0u; k < nErr; ++k) {
                            const keel::f64 loE = s.aux1[k];
                            const keel::f64 hiE = (k < s.aux2.size()) ? s.aux2[k] : loE;
                            targetY.Include(s.y[k] - keel::abs(loE), yLog);
                            targetY.Include(s.y[k] + keel::abs(hiE), yLog);
                        }
                    }
                    if (needAutoC && !s.cdata.empty() && s.cdataCols <= 1u) {
                        for (keel::usize k = 0u; k < s.cdata.size(); ++k) rc.Include(s.cdata[k]);
                    }
                }
            }
        }

        const bool legendEligible = s.handleVisible && !s.label.empty() &&
                                    s.kind != ChartKind::Text &&
                                    s.kind != ChartKind::ImageIndexed &&
                                    s.kind != ChartKind::ImageRgb;
        if (legendEligible) {
            ++legendCount;
        }
        outSeries[i] = s;
    }

    // 2. Apply auto-limits when explicit limits are not supplied.
    const bool imageOnlyTight = (hasImage && !hasNonImage);
    const bool usePad = !ax.tightLimits && !imageOnlyTight && !ax.isHeatmap;
    if (!ax.hasExplicitXLim) {
        FinalizeRange(rx, ax.xLog, !hasBarLike && usePad, ax.autoXLo, ax.autoXHi);
        ax.xLo = ax.autoXLo;
        ax.xHi = ax.autoXHi;
    }
    if (!ax.hasExplicitYLim) {
        FinalizeRange(ry, ax.yLog, usePad, ax.autoYLo, ax.autoYHi);
        ax.yLo = ax.autoYLo;
        ax.yHi = ax.autoYHi;
    }
    if (!ax.hasExplicitY2Lim && ax.yyEnabled) {
        FinalizeRange(ry2, ax.y2Log, !ax.tightLimits, ax.autoY2Lo, ax.autoY2Hi);
        ax.y2Lo = ax.autoY2Lo;
        ax.y2Hi = ax.autoY2Hi;
    }
    if (!ax.hasExplicitZLim && (ax.is3D || rz.valid)) {
        FinalizeRange(rz, ax.zLog, !ax.tightLimits, ax.autoZLo, ax.autoZHi);
        ax.zLo = ax.autoZLo;
        ax.zHi = ax.autoZHi;
    }
    if (!ax.hasExplicitRLim && ax.polar) {
        RangeAccum rrPos = rr;
        rrPos.Include(0.0, false);
        FinalizeRange(rrPos, false, !ax.tightLimits, ax.autoRLo, ax.autoRHi);
        ax.autoRLo = 0.0;
        ax.rLo = 0.0;
        ax.rHi = ax.autoRHi;
    }
    if (!ax.hasExplicitCLim && rc.valid) {
        ax.cLo = rc.lo;
        ax.cHi = (rc.hi > rc.lo) ? rc.hi : (rc.lo + 1.0);
    }

    // 3. Populate built-in colormap LUT when caller did not provide one; otherwise clone into arena.
    if (ax.colormapLut.empty()) {
        const keel::ArrayRef<Color> baseLut = ResolveNamedColormapLut(ax.colormapName);
        if (ax.colormapReversed && !baseLut.empty()) {
            auto rev = arena.alloc_slice<Color>(baseLut.size());
            for (keel::usize k = 0u; k < baseLut.size(); ++k) {
                rev[k] = baseLut[baseLut.size() - 1u - k];
            }
            ax.colormapLut = keel::ArrayRef<Color>(rev.data(), rev.size());
        } else {
            ax.colormapLut = baseLut;
        }
    } else {
        ax.colormapLut = CloneSlice(arena, ax.colormapLut);
    }

    // Clone axes metadata strings & tick/label slices into arena so deferred draw lambdas stay lifetime-safe.
    ax.title = CloneStr(arena, ax.title);
    ax.subtitle = CloneStr(arena, ax.subtitle);
    ax.xLabel = CloneStr(arena, ax.xLabel);
    ax.yLabel = CloneStr(arena, ax.yLabel);
    ax.yLabel2 = CloneStr(arena, ax.yLabel2);
    ax.zLabel = CloneStr(arena, ax.zLabel);
    ax.thetaZeroLoc = CloneStr(arena, ax.thetaZeroLoc);
    ax.colormapName = CloneStr(arena, ax.colormapName);
    ax.colorbarLocation = CloneStr(arena, ax.colorbarLocation);
    ax.colorbarLabel = CloneStr(arena, ax.colorbarLabel);
    ax.legendLocation = CloneStr(arena, ax.legendLocation);

    ax.xTicks = CloneSlice(arena, ax.xTicks);
    ax.yTicks = CloneSlice(arena, ax.yTicks);
    ax.zTicks = CloneSlice(arena, ax.zTicks);
    ax.rTicks = CloneSlice(arena, ax.rTicks);
    ax.thetaTicks = CloneSlice(arena, ax.thetaTicks);
    ax.xTickLabels = CloneStringRefs(arena, ax.xTickLabels);
    ax.yTickLabels = CloneStringRefs(arena, ax.yTickLabels);
    ax.zTickLabels = CloneStringRefs(arena, ax.zTickLabels);
    ax.thetaTickLabels = CloneStringRefs(arena, ax.thetaTickLabels);

    // 4. Auto-build legend entries from visible labeled series when requested, or clone caller entries.
    if (ax.legendVisible && ax.legendEntries.empty() && legendCount > 0u) {
        auto entries = arena.alloc_slice<LegendEntryView>(legendCount);
        keel::usize w = 0u;
        for (keel::usize i = 0u; i < nSeries; ++i) {
            const SeriesSceneView& s = outSeries[i];
            if (!s.handleVisible || s.label.empty() ||
                s.kind == ChartKind::Text ||
                s.kind == ChartKind::ImageIndexed ||
                s.kind == ChartKind::ImageRgb) continue;
            LegendEntryView le{};
            le.seriesNodeId = s.nodeId;
            le.seriesVisible = s.visible;
            le.isPatch = (s.kind == ChartKind::Bar || s.kind == ChartKind::Histogram ||
                          s.kind == ChartKind::Area || s.kind == ChartKind::Patch ||
                          s.kind == ChartKind::Rectangle || s.kind == ChartKind::BoxChart);
            le.color = s.color;
            le.faceColor = s.faceColor;
            le.faceMode = s.faceMode;
            le.lineStyle = s.lineStyle;
            le.lineWidth = s.lineWidth;
            le.marker = CloneStr(arena, s.marker);
            le.label = CloneStr(arena, s.label);
            entries[w++] = le;
        }
        ax.legendEntries = keel::ArrayRef<LegendEntryView>(entries.data(), w);
    } else if (!ax.legendEntries.empty()) {
        auto entries = arena.alloc_slice<LegendEntryView>(ax.legendEntries.size());
        for (keel::usize i = 0u; i < ax.legendEntries.size(); ++i) {
            LegendEntryView le = ax.legendEntries[i];
            le.marker = CloneStr(arena, le.marker);
            le.label = CloneStr(arena, le.label);
            entries[i] = le;
        }
        ax.legendEntries = keel::ArrayRef<LegendEntryView>(entries.data(), ax.legendEntries.size());
    }

    // 5. Client-side LOD decimation for raw dense arrays (`!isPreDecimated`) and arena clone of compact series buffers.
    constexpr keel::usize kMaxInlineSeriesElems = 16384u;
    constexpr keel::usize kMaxInlineImageBytes = 65536u;
    for (keel::usize i = 0u; i < nSeries; ++i) {
        SeriesSceneView& s = outSeries[i];
        bool xDecimated = false;
        bool yDecimated = false;
        bool zDecimated = false;
        bool cDecimated = false;
        if (runDecimation && !s.isPreDecimated && s.visible) {
            const keel::u32 max1D = keel::clamp<keel::u32>(approxPlotWidthPx * 4u, 800u, 8192u);
            if ((s.kind == ChartKind::Line || s.kind == ChartKind::Stairs || s.kind == ChartKind::Area) &&
                !ax.polar && !s.is3D) {
                const keel::f64 decXLo = (interactiveState != nullptr && interactiveState->hasLocalLimits)
                    ? interactiveState->xLo
                    : ax.xLo;
                const keel::f64 decXHi = (interactiveState != nullptr && interactiveState->hasLocalLimits)
                    ? interactiveState->xHi
                    : ax.xHi;
                keel::ArrayRef<keel::f64> dx{};
                keel::ArrayRef<keel::f64> dy{};
                if (Decimator::Decimate1DMinMax(s.x, s.y, decXLo, decXHi, max1D, arena, dx, dy)) {
                    s.x = dx;
                    s.y = dy;
                    s.isPreDecimated = true;
                    xDecimated = true;
                    yDecimated = true;
                }
            } else if (s.kind == ChartKind::Surface || s.kind == ChartKind::Contour) {
                const keel::u32 maxGridCells = (!s.is3D && !ax.is3D && s.kind == ChartKind::Surface) ? 131072u : 14400u;
                SeriesSceneView dec{};
                if (Decimator::Decimate2DSurface(s, maxGridCells, arena, dec)) {
                    s = dec;
                    xDecimated = true;
                    yDecimated = true;
                    zDecimated = true;
                    cDecimated = true;
                }
            }
        }

        s.label = CloneStr(arena, s.label);
        s.marker = CloneStr(arena, s.marker);
        s.boxes = CloneBoxes(arena, s.boxes);
        const bool cloneAll = runDecimation;
        if (!xDecimated && !s.x.empty() && (cloneAll || s.x.size() <= kMaxInlineSeriesElems)) {
            s.x = CloneSlice(arena, s.x);
        }
        if (!yDecimated && !s.y.empty() && (cloneAll || s.y.size() <= kMaxInlineSeriesElems)) {
            s.y = CloneSlice(arena, s.y);
        }
        if (!zDecimated && !s.z.empty() && (cloneAll || s.z.size() <= kMaxInlineSeriesElems)) {
            s.z = CloneSlice(arena, s.z);
        }
        if (!s.aux1.empty() && (cloneAll || s.aux1.size() <= kMaxInlineSeriesElems)) {
            s.aux1 = CloneSlice(arena, s.aux1);
        }
        if (!s.aux2.empty() && (cloneAll || s.aux2.size() <= kMaxInlineSeriesElems)) {
            s.aux2 = CloneSlice(arena, s.aux2);
        }
        if (!s.sizes.empty() && (cloneAll || s.sizes.size() <= kMaxInlineSeriesElems)) {
            s.sizes = CloneSlice(arena, s.sizes);
        }
        if (!cDecimated && !s.cdata.empty() && (cloneAll || s.cdata.size() <= kMaxInlineSeriesElems)) {
            s.cdata = CloneSlice(arena, s.cdata);
        }
        const keel::usize maxImgBytes = cloneAll ? (16u * 1024u * 1024u) : kMaxInlineImageBytes;
        if (!s.imagePixels.empty() && s.imagePixels.size() <= maxImgBytes) {
            s.imagePixels = CloneSlice(arena, s.imagePixels);
        }
    }

    if (nSeries > 0u) {
        ax.series = keel::ArrayRef<SeriesSceneView>(outSeries.data(), nSeries);
    }
    return ax;
}

FigureSceneView SceneFinalizer::FinalizeFigure(
    const FigureSceneView& raw,
    keel::Arena& arena,
    keel::u32 approxPlotWidthPx,
    bool runDecimation,
    keel::ArrayRef<AxesInteractiveState> interactiveStates
) {
    FigureSceneView out = raw;
    out.errorMsg = CloneStr(arena, raw.errorMsg);
    out.name = CloneStr(arena, raw.name);
    out.displayTitle = CloneStr(arena, raw.displayTitle);
    out.superTitle = CloneStr(arena, raw.superTitle);

    const keel::usize nAxes = raw.axes.size();
    if (nAxes > 0u) {
        auto finalized = arena.alloc_slice<AxesSceneView>(nAxes);
        for (keel::usize i = 0u; i < nAxes; ++i) {
            const AxesInteractiveState* stPtr = nullptr;
            const keel::i32 axId = raw.axes[i].nodeId;
            for (keel::usize s = 0u; s < interactiveStates.size(); ++s) {
                if (interactiveStates[s].axesNodeId == axId) {
                    stPtr = &interactiveStates[s];
                    break;
                }
            }
            finalized[i] = FinalizeAxes(raw.axes[i], arena, approxPlotWidthPx, runDecimation, stPtr);
            if (raw.hasCustomSeriesPalette) {
                const bool darkBg = IsDarkFigureSurface(raw.bgColor);
                const keel::ArrayRef<Color> palCols = SeriesPaletteColors(raw.seriesPalette, darkBg);
                if (!palCols.empty()) {
                    const keel::usize ns = finalized[i].series.size();
                    if (ns > 0u) {
                        auto serMut = arena.alloc_slice<SeriesSceneView>(ns);
                        auto recolored = arena.alloc_slice<bool>(ns);
                        keel::usize palOrd = 0u;
                        for (keel::usize j = 0u; j < ns; ++j) {
                            SeriesSceneView s = finalized[i].series[j];
                            const bool eligible =
                                (s.kind == ChartKind::Line ||
                                 s.kind == ChartKind::Stairs ||
                                 s.kind == ChartKind::Stem ||
                                 s.kind == ChartKind::Area ||
                                 s.kind == ChartKind::ErrorBar ||
                                 s.kind == ChartKind::Bar ||
                                 s.kind == ChartKind::Histogram ||
                                 s.kind == ChartKind::BoxChart ||
                                 s.kind == ChartKind::Quiver ||
                                 s.kind == ChartKind::ConstantLine ||
                                 (s.kind == ChartKind::Scatter && s.cdata.empty()));
                            recolored[j] = eligible;
                            if (eligible) {
                                const Color pc = palCols[palOrd++ % palCols.size()];
                                s.color = pc;
                                if (s.faceMode != ColorMode::None) {
                                    s.faceColor = pc;
                                }
                                if (s.markerEdgeMode != ColorMode::None) {
                                    s.markerEdgeColor = pc;
                                }
                                if (s.markerFaceMode != ColorMode::None) {
                                    s.markerFaceColor = pc;
                                }
                            }
                            serMut[j] = s;
                        }
                        finalized[i].series = keel::ArrayRef<SeriesSceneView>(serMut.data(), ns);
                        if (!finalized[i].legendEntries.empty()) {
                            const keel::usize nl = finalized[i].legendEntries.size();
                            auto legMut = arena.alloc_slice<LegendEntryView>(nl);
                            for (keel::usize l = 0u; l < nl; ++l) {
                                LegendEntryView le = finalized[i].legendEntries[l];
                                if (le.seriesNodeId >= 0) {
                                    for (keel::usize j = 0u; j < ns; ++j) {
                                        if (serMut[j].nodeId == le.seriesNodeId) {
                                            if (recolored[j]) {
                                                le.color = serMut[j].color;
                                                if (le.faceMode != ColorMode::None) {
                                                    le.faceColor = serMut[j].faceColor;
                                                }
                                            }
                                            break;
                                        }
                                    }
                                } else if (l < ns && recolored[l]) {
                                    le.color = serMut[l].color;
                                    if (le.faceMode != ColorMode::None) {
                                        le.faceColor = serMut[l].faceColor;
                                    }
                                }
                                legMut[l] = le;
                            }
                            finalized[i].legendEntries = keel::ArrayRef<LegendEntryView>(legMut.data(), nl);
                        }
                    }
                }
            }
        }
        out.axes = keel::ArrayRef<AxesSceneView>(finalized.data(), nAxes);
    }

    const keel::usize nAnn = raw.annotations.size();
    if (nAnn > 0u) {
        auto anns = arena.alloc_slice<AnnotationSceneView>(nAnn);
        for (keel::usize i = 0u; i < nAnn; ++i) {
            AnnotationSceneView a = raw.annotations[i];
            a.shapeType = CloneStr(arena, a.shapeType);
            a.text = CloneStr(arena, a.text);
            anns[i] = a;
        }
        out.annotations = keel::ArrayRef<AnnotationSceneView>(anns.data(), nAnn);
    }
    return out;
}

} // namespace guikit::plot

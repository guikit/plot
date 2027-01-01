#include "guikit/plot/scene_finalizer.hpp"

#include "guikit/plot/colormaps.hpp"
#include "guikit/plot/decimator.hpp"
#include "keel/algo.h"
#include "keel/math.h"
#include "keel/memory.h"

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
            s.kind == ChartKind::Patch || s.kind == ChartKind::Quiver ||
            s.kind == ChartKind::ErrorBar || s.kind == ChartKind::Scatter ||
            s.kind == ChartKind::Bar || s.kind == ChartKind::Histogram ||
            s.kind == ChartKind::BoxChart) &&
           s.faceMode == ColorMode::Auto;
}

[[nodiscard]] keel::StringRef CloneStr(keel::Arena& arena, keel::StringRef src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<char>(src.size());
    keel::mem_copy(dst.data(), src.data(), src.size());
    return keel::StringRef(dst.data(), src.size());
}

template <typename T>
[[nodiscard]] keel::ArrayRef<T> CloneSliceImpl(keel::Arena& arena, keel::ArrayRef<T> src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<T>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        dst[i] = src[i];
    }
    return keel::ArrayRef<T>(dst.data(), src.size());
}

[[nodiscard]] inline keel::ArrayRef<keel::f64> CloneSlice(keel::Arena& arena, keel::ArrayRef<keel::f64> src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<keel::f64>(src.size());
    keel::mem_copy(dst.data(), src.data(), src.size() * sizeof(keel::f64));
    return keel::ArrayRef<keel::f64>(dst.data(), src.size());
}

[[nodiscard]] inline keel::ArrayRef<keel::u8> CloneSlice(keel::Arena& arena, keel::ArrayRef<keel::u8> src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<keel::u8>(src.size());
    keel::mem_copy(dst.data(), src.data(), src.size() * sizeof(keel::u8));
    return keel::ArrayRef<keel::u8>(dst.data(), src.size());
}

[[nodiscard]] inline keel::ArrayRef<Color> CloneSlice(keel::Arena& arena, keel::ArrayRef<Color> src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<Color>(src.size());
    keel::mem_copy(dst.data(), src.data(), src.size() * sizeof(Color));
    return keel::ArrayRef<Color>(dst.data(), src.size());
}

template <typename T>
[[nodiscard]] keel::ArrayRef<T> CloneSlice(keel::Arena& arena, keel::ArrayRef<T> src) {
    return CloneSliceImpl(arena, src);
}

template <typename T>
[[nodiscard]] bool AliasesSlice(keel::ArrayRef<T> cur, keel::ArrayRef<T> orig) noexcept {
    if (cur.empty() || orig.empty()) return false;
    const T* c = cur.data();
    const T* o = orig.data();
    return (c >= o) && (c < (o + orig.size()));
}

[[nodiscard]] bool AliasesStr(keel::StringRef cur, keel::StringRef orig) noexcept {
    if (cur.empty() || orig.empty()) return false;
    const char* c = cur.data();
    const char* o = orig.data();
    return (c >= o) && (c < (o + orig.size()));
}

[[nodiscard]] bool AliasesAnyAxesStr(keel::StringRef s, const AxesSceneView& raw) noexcept {
    if (s.empty()) return false;
    return AliasesStr(s, raw.title) ||
           AliasesStr(s, raw.subtitle) ||
           AliasesStr(s, raw.xLabel) ||
           AliasesStr(s, raw.yLabel) ||
           AliasesStr(s, raw.yLabel2) ||
           AliasesStr(s, raw.zLabel) ||
           AliasesStr(s, raw.thetaZeroLoc) ||
           AliasesStr(s, raw.colormapName) ||
           AliasesStr(s, raw.colorbarLocation) ||
           AliasesStr(s, raw.colorbarLabel) ||
           AliasesStr(s, raw.legendLocation);
}

[[nodiscard]] bool AliasesStringRefSlice(
    keel::ArrayRef<keel::StringRef> cur,
    keel::ArrayRef<keel::StringRef> orig
) noexcept {
    if (AliasesSlice(cur, orig)) return true;
    for (keel::usize i = 0u; i < cur.size(); ++i) {
        for (keel::usize j = 0u; j < orig.size(); ++j) {
            if (AliasesStr(cur[i], orig[j])) return true;
        }
    }
    return false;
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
    keel::Optional<const AxesInteractiveState&> interactiveStateOpt,
    bool retainInArena
) {
    const AxesInteractiveState* interactiveState = interactiveStateOpt ? &*interactiveStateOpt : nullptr;
    AxesSceneView ax = raw;
    const bool legacyMinorAll = raw.gridMinor && !raw.xMinorGrid && !raw.yMinorGrid && !raw.zMinorGrid;
    if (legacyMinorAll) {
        ax.xMinorGrid = true;
        ax.yMinorGrid = true;
        ax.zMinorGrid = true;
    }
    ax.gridMinor = ax.xMinorGrid || ax.yMinorGrid || ax.zMinorGrid;
    if (interactiveState != nullptr) {
        if (interactiveState->hasVisibleOverride) {
            ax.visible = interactiveState->overrideAxesVisible;
        }
        if (interactiveState->hasBoxOverride) {
            ax.boxOn = interactiveState->overrideBoxOn;
        }
        if (interactiveState->overrideReverseMask != 0u) {
            const keel::u8 rm = interactiveState->overrideReverseMask;
            const keel::u8 rv = interactiveState->overrideReverseValueMask;
            if ((rm & kAxisMaskX) != 0u) ax.xReverse = (rv & kAxisMaskX) != 0u;
            if ((rm & kAxisMaskY) != 0u) ax.yReverse = (rv & kAxisMaskY) != 0u;
            if ((rm & kAxisMaskZ) != 0u) ax.zReverse = (rv & kAxisMaskZ) != 0u;
        }
        if (!ax.polar && !ax.isHeatmap && interactiveState->overrideLogMask != 0u) {
            const keel::u8 lm = interactiveState->overrideLogMask;
            const keel::u8 lv = interactiveState->overrideLogValueMask;
            if ((lm & kAxisMaskX) != 0u) { ax.xLog = (lv & kAxisMaskX) != 0u; ax.hasExplicitXLim = false; }
            if ((lm & kAxisMaskY) != 0u) { ax.yLog = (lv & kAxisMaskY) != 0u; ax.hasExplicitYLim = false; }
            if ((lm & kAxisMaskY2) != 0u) { ax.y2Log = (lv & kAxisMaskY2) != 0u; ax.hasExplicitY2Lim = false; }
            if ((lm & kAxisMaskZ) != 0u) { ax.zLog = (lv & kAxisMaskZ) != 0u; ax.hasExplicitZLim = false; }
        }
        if (interactiveState->hasAspectOverride) {
            const AxesAspectPreset p = interactiveState->overrideAspectPreset;
            ax.aspectPreset = p;
            ax.hasDataAspect = false;
            ax.hasPba = false;
            ax.tightLimits = false;
            if (p == AxesAspectPreset::Equal) {
                ax.hasDataAspect = true;
                ax.darX = ax.darY = ax.darZ = 1.0;
            } else if (p == AxesAspectPreset::Square) {
                ax.hasPba = true;
                ax.pbaX = ax.pbaY = ax.pbaZ = 1.0;
            } else if (p == AxesAspectPreset::Tight) {
                ax.tightLimits = true;
            } else if (p == AxesAspectPreset::Image) {
                ax.hasDataAspect = true;
                ax.darX = ax.darY = ax.darZ = 1.0;
                ax.tightLimits = true;
            }
        }
        keel::u8 fitTightMask = 0u;
        if (interactiveState->hasFitTightOverride) {
            fitTightMask = interactiveState->fitTightAxisMask;
            if ((fitTightMask & kAxisMaskX) != 0u) ax.hasExplicitXLim = false;
            if ((fitTightMask & kAxisMaskY) != 0u) ax.hasExplicitYLim = false;
            if ((fitTightMask & kAxisMaskY2) != 0u) ax.hasExplicitY2Lim = false;
            if ((fitTightMask & kAxisMaskZ) != 0u) ax.hasExplicitZLim = false;
            if ((fitTightMask & kAxisMaskR) != 0u) ax.hasExplicitRLim = false;
            if ((fitTightMask & kAxisMaskAll) == kAxisMaskAll) {
                ax.tightLimits = true;
            }
        }
        if (ax.polar) {
            if (interactiveState->hasPolarClockwiseOverride) {
                ax.thetaClockwise = interactiveState->overridePolarClockwise;
            }
            if (!interactiveState->polarZeroLocOverride.empty()) {
                ax.thetaZeroLoc = interactiveState->polarZeroLocOverride.as_ref();
            }
        }
        if (interactiveState->hasGridOverride) {
            ax.xGrid = interactiveState->overrideMajorGrid;
            ax.yGrid = interactiveState->overrideMajorGrid;
            ax.zGrid = interactiveState->overrideMajorGrid;
            ax.gridMinor = interactiveState->overrideMinorGrid;
            ax.xMinorGrid = interactiveState->overrideMinorGrid;
            ax.yMinorGrid = interactiveState->overrideMinorGrid;
            ax.zMinorGrid = interactiveState->overrideMinorGrid;
        }
        if (interactiveState->gridMajorOverrideMask != 0u) {
            const keel::u8 gm = interactiveState->gridMajorOverrideMask;
            const keel::u8 gv = interactiveState->gridMajorOverrideValues;
            if ((gm & kAxisMaskX) != 0u) ax.xGrid = (gv & kAxisMaskX) != 0u;
            if ((gm & kAxisMaskY) != 0u) ax.yGrid = (gv & kAxisMaskY) != 0u;
            if ((gm & kAxisMaskZ) != 0u) ax.zGrid = (gv & kAxisMaskZ) != 0u;
        }
        if (interactiveState->gridMinorOverrideMask != 0u) {
            const keel::u8 nm = interactiveState->gridMinorOverrideMask;
            const keel::u8 nv = interactiveState->gridMinorOverrideValues;
            if ((nm & kAxisMaskX) != 0u) ax.xMinorGrid = (nv & kAxisMaskX) != 0u;
            if ((nm & kAxisMaskY) != 0u) ax.yMinorGrid = (nv & kAxisMaskY) != 0u;
            if ((nm & kAxisMaskZ) != 0u) ax.zMinorGrid = (nv & kAxisMaskZ) != 0u;
        }
        ax.gridMinor = ax.xMinorGrid || ax.yMinorGrid || ax.zMinorGrid;
        if (interactiveState->hasGridStyleOverride) {
            ax.gridLineStyle = interactiveState->overrideGridStyle;
        }
        if (interactiveState->hasGridAlphaOverride) {
            ax.gridAlpha = interactiveState->overrideGridAlpha;
        }
        if (interactiveState->labelVisOverrideMask != 0u) {
            const keel::u8 lvm = interactiveState->labelVisOverrideMask;
            const keel::u8 lvv = interactiveState->labelVisOverrideValues;
            const keel::u8 bTitle = keel::as<keel::u8>(1u << keel::to_underlying(PlotLabelSlot::Title));
            const keel::u8 bX = keel::as<keel::u8>(1u << keel::to_underlying(PlotLabelSlot::XLabel));
            const keel::u8 bY = keel::as<keel::u8>(1u << keel::to_underlying(PlotLabelSlot::YLabel));
            const keel::u8 bY2 = keel::as<keel::u8>(1u << keel::to_underlying(PlotLabelSlot::Y2Label));
            const keel::u8 bZ = keel::as<keel::u8>(1u << keel::to_underlying(PlotLabelSlot::ZLabel));
            if ((lvm & bTitle) != 0u) ax.titleVisible = (lvv & bTitle) != 0u;
            if ((lvm & bX) != 0u) ax.xLabelVisible = (lvv & bX) != 0u;
            if ((lvm & bY) != 0u) ax.yLabelVisible = (lvv & bY) != 0u;
            if ((lvm & bY2) != 0u) ax.y2LabelVisible = (lvv & bY2) != 0u;
            if ((lvm & bZ) != 0u) ax.zLabelVisible = (lvv & bZ) != 0u;
        }
        if (interactiveState->hasCellLabelsOverride) {
            ax.cellLabelVisible = interactiveState->overrideCellLabelsVisible;
        }
        if (interactiveState->hasLegendOverride) {
            ax.legendVisible = interactiveState->overrideLegendVisible;
        }
        if (interactiveState->hasLegendBoxOverride) {
            ax.legendBoxOn = interactiveState->overrideLegendBoxOn;
        }
        if (!interactiveState->legendLocationOverride.empty()) {
            ax.legendLocation = interactiveState->legendLocationOverride.as_ref();
        }
        if (interactiveState->hasColorbarOverride) {
            ax.colorbarVisible = interactiveState->overrideColorbarVisible;
        }
        if (!interactiveState->colorbarLocationOverride.empty()) {
            ax.colorbarLocation = interactiveState->colorbarLocationOverride.as_ref();
        }
        if (!interactiveState->colormapOverride.empty()) {
            ax.colormapName = interactiveState->colormapOverride.as_ref();
            ax.colormapLut = {};
        }
        if (interactiveState->hasColormapReversedOverride) {
            ax.colormapReversed = interactiveState->overrideColormapReversed;
            ax.colormapLut = {};
        }
        if (interactiveState->climOverrideMode == 1u) {
            ax.hasExplicitCLim = false;
            ax.climAuto = true;
        } else if (interactiveState->climOverrideMode == 2u) {
            ax.hasExplicitCLim = false;
            ax.climAuto = false;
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

    const bool hasCallerAutoX = (raw.autoXLo != 0.0 || raw.autoXHi != 1.0);
    const bool hasCallerAutoY = (raw.autoYLo != 0.0 || raw.autoYHi != 1.0);
    const bool hasCallerAutoY2 = (raw.autoY2Lo != 0.0 || raw.autoY2Hi != 1.0);
    const bool hasCallerAutoZ = (raw.autoZLo != 0.0 || raw.autoZHi != 1.0);
    const bool hasCallerAutoR = (raw.autoRLo != 0.0 || raw.autoRHi != 1.0);
    const bool needAutoX = !ax.hasExplicitXLim || !hasCallerAutoX;
    const bool needAutoY = !ax.hasExplicitYLim || !hasCallerAutoY;
    const bool needAutoY2 = ax.yyEnabled && (!ax.hasExplicitY2Lim || !hasCallerAutoY2);
    const bool needAutoZ = ax.is3D && (!ax.hasExplicitZLim || !hasCallerAutoZ);
    const bool needAutoR = ax.polar && (!ax.hasExplicitRLim || !hasCallerAutoR);
    const bool needAutoC = !ax.hasExplicitCLim;

    for (keel::usize i = 0u; i < nSeries; ++i) {
        SeriesSceneView s = raw.series[i];
        if (s.rawPointCount == 0u) {
            s.rawPointCount = keel::as<keel::u64>(keel::max(s.x.size(), s.y.size()));
            if (s.rawPointCount == 0u) {
                s.rawPointCount = keel::as<keel::u64>(!s.z.empty() ? s.z.size() : s.cdata.size());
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

        if (s.kind == ChartKind::Histogram && s.aux1.empty() && s.x.size() == s.y.size() + 1u) {
            s.aux1 = s.x;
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
                    const keel::ArrayRef<keel::f64> cSrc = !s.cdata.empty() ? s.cdata : s.z;
                    if (!cSrc.empty()) {
                        for (keel::usize k = 0u; k < cSrc.size(); ++k) {
                            rc.Include(cSrc[k]);
                        }
                    } else if (!s.imagePixels.empty() && s.cMax > s.cMin) {
                        rc.Include(s.cMin);
                        rc.Include(s.cMax);
                    }
                }
            } else if (s.kind == ChartKind::Text) {
                // Text annotations do not expand data auto-limits by default.
            } else if (s.kind == ChartKind::Rectangle) {
                hasNonImage = true;
                if (s.x.size() >= 4u) {
                    const keel::f64 rx0 = s.x[0u];
                    const keel::f64 ry0 = s.x[1u];
                    const keel::f64 rw = s.x[2u];
                    const keel::f64 rh = s.x[3u];
                    if (needAutoX) {
                        rx.Include(rx0, ax.xLog);
                        rx.Include(rx0 + rw, ax.xLog);
                    }
                    if (needTargetY) {
                        targetY.Include(ry0, yLog);
                        targetY.Include(ry0 + rh, yLog);
                    }
                }
            } else if (s.kind == ChartKind::Histogram2) {
                if (s.is3D || ax.is3D) {
                    hasNonImage = true;
                } else {
                    hasImage = true;
                }
                if (needAutoX) {
                    for (keel::usize k = 0u; k < s.aux1.size(); ++k) rx.Include(s.aux1[k], ax.xLog);
                }
                if (needTargetY) {
                    for (keel::usize k = 0u; k < s.aux2.size(); ++k) targetY.Include(s.aux2[k], yLog);
                }
                if (needAutoZ && (s.is3D || ax.is3D)) {
                    rz.Include(0.0, ax.zLog);
                    for (keel::usize k = 0u; k < s.z.size(); ++k) rz.Include(s.z[k], ax.zLog);
                }
                if (needAutoC) {
                    rc.Include(0.0);
                    for (keel::usize k = 0u; k < s.z.size(); ++k) rc.Include(s.z[k]);
                }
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
            } else if ((s.kind == ChartKind::Surface || s.kind == ChartKind::Contour) && s.cdataCols != 3u) {
                hasNonImage = true;
                if (needAutoX) {
                    for (keel::usize k = 0u; k < s.x.size(); ++k) rx.Include(s.x[k], ax.xLog);
                }
                if (needTargetY) {
                    for (keel::usize k = 0u; k < s.y.size(); ++k) targetY.Include(s.y[k], yLog);
                }
                if (needAutoZ) {
                    if (!s.z.empty()) {
                        for (keel::usize k = 0u; k < s.z.size(); ++k) rz.Include(s.z[k], ax.zLog);
                    } else if (!s.cdata.empty()) {
                        rz.Include(0.0, ax.zLog);
                    }
                }
                if (!(s.cMax > s.cMin) && !s.z.empty()) {
                    RangeAccum zr;
                    for (keel::usize k = 0u; k < s.z.size(); ++k) zr.Include(s.z[k]);
                    if (zr.valid) {
                        s.cMin = zr.lo;
                        s.cMax = (zr.hi > zr.lo) ? zr.hi : (zr.lo + 1.0);
                    }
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
                if (s.kind == ChartKind::Bar || s.kind == ChartKind::Area || s.barStacked) {
                    hasBarLike = true;
                }
                if (ax.polar) {
                    if (needAutoR) {
                        for (keel::usize k = 0u; k < ny; ++k) {
                            rr.Include(keel::abs(s.y[k]), false);
                        }
                    }
                    if (needAutoC && !s.cdata.empty() && s.cdataCols <= 1u) {
                        for (keel::usize k = 0u; k < s.cdata.size(); ++k) rc.Include(s.cdata[k]);
                    }
                } else {
                    if (s.kind == ChartKind::Histogram) {
                        const keel::ArrayRef<keel::f64> edges = !s.aux1.empty() ? s.aux1 : s.x;
                        if (needAutoX && !edges.empty()) {
                            RangeAccum er;
                            for (keel::usize k = 0u; k < edges.size(); ++k) er.Include(edges[k], ax.xLog);
                            if (er.valid) {
                                const keel::f64 pad = (er.hi > er.lo) ? (er.hi - er.lo) * 0.04 : 0.5;
                                rx.Include(er.lo - pad, ax.xLog);
                                rx.Include(er.hi + pad, ax.xLog);
                            }
                        }
                        if (needTargetY) {
                            targetY.Include(0.0, yLog);
                            for (keel::usize k = 0u; k < ny; ++k) targetY.Include(s.y[k], yLog);
                        }
                    } else if (s.kind == ChartKind::Bar && s.barHorizontal) {
                        // Horizontal bars store categories in s.x and widths in s.y.
                        const keel::f64 pad = (s.barWidth > 0.0) ? (s.barWidth * 0.65) : 0.5;
                        if (needTargetY) {
                            for (keel::usize k = 0u; k < nx; ++k) {
                                targetY.Include(s.x[k] - pad, yLog);
                                targetY.Include(s.x[k] + pad, yLog);
                            }
                        }
                        if (needAutoX) {
                            rx.Include(s.baseValue, ax.xLog);
                            for (keel::usize k = 0u; k < ny; ++k) rx.Include(s.y[k], ax.xLog);
                        }
                    } else {
                        if (needAutoX) {
                            for (keel::usize k = 0u; k < nx; ++k) rx.Include(s.x[k], ax.xLog);
                        }
                        if (needTargetY) {
                            for (keel::usize k = 0u; k < ny; ++k) targetY.Include(s.y[k], yLog);
                        }
                    }
                    if (needAutoZ) {
                        for (keel::usize k = 0u; k < s.z.size(); ++k) rz.Include(s.z[k], ax.zLog);
                        if (s.kind == ChartKind::Stem && s.is3D) {
                            rz.Include(s.baseValue, ax.zLog);
                        }
                    }
                    if (s.kind == ChartKind::Quiver) {
                        const keel::usize nq = keel::min(keel::min(nx, ny), keel::min(s.aux1.size(), s.aux2.size()));
                        if (nq > 0u) {
                            keel::f64 qScale = s.quiverScale;
                            if (s.quiverAutoscale) {
                                RangeAccum qx, qy, qz;
                                keel::f64 lenSqSum = 0.0;
                                keel::usize validN = 0u;
                                for (keel::usize k = 0u; k < nq; ++k) {
                                    const keel::f64 u = s.aux1[k];
                                    const keel::f64 v = s.aux2[k];
                                    const keel::f64 w = (s.is3D && k < s.sizes.size()) ? s.sizes[k] : 0.0;
                                    if (!keel::is_finite(s.x[k]) || !keel::is_finite(s.y[k]) || !keel::is_finite(u) || !keel::is_finite(v)) continue;
                                    qx.Include(s.x[k]);
                                    qy.Include(s.y[k]);
                                    if (s.is3D && k < s.z.size()) qz.Include(s.z[k]);
                                    lenSqSum += u * u + v * v + w * w;
                                    ++validN;
                                }
                                if (validN > 0u && lenSqSum > 1e-24) {
                                    const keel::f64 side = s.is3D
                                        ? keel::max(1.0, keel::pow(keel::as<keel::f64>(validN), 1.0 / 3.0) - 1.0)
                                        : keel::max(1.0, keel::sqrt(keel::as<keel::f64>(validN)) - 1.0);
                                    const keel::f64 dx = (qx.valid && qx.hi > qx.lo) ? ((qx.hi - qx.lo) / side) : 1.0;
                                    const keel::f64 dy = (qy.valid && qy.hi > qy.lo) ? ((qy.hi - qy.lo) / side) : 1.0;
                                    const keel::f64 dz = (s.is3D && qz.valid && qz.hi > qz.lo) ? ((qz.hi - qz.lo) / side) : 1.0;
                                    keel::f64 normSq = 0.0;
                                    for (keel::usize k = 0u; k < nq; ++k) {
                                        const keel::f64 u = s.aux1[k];
                                        const keel::f64 v = s.aux2[k];
                                        const keel::f64 w = (s.is3D && k < s.sizes.size()) ? s.sizes[k] : 0.0;
                                        if (!keel::is_finite(u) || !keel::is_finite(v) || !keel::is_finite(w)) continue;
                                        const keel::f64 nu = u / keel::max(1e-12, dx);
                                        const keel::f64 nv = v / keel::max(1e-12, dy);
                                        const keel::f64 nw = s.is3D ? (w / keel::max(1e-12, dz)) : 0.0;
                                        normSq += nu * nu + nv * nv + nw * nw;
                                    }
                                    const keel::f64 rms = keel::sqrt(normSq / keel::as<keel::f64>(validN));
                                    if (rms > 1e-12) qScale = s.quiverScale / rms;
                                }
                            }
                            for (keel::usize k = 0u; k < nq; ++k) {
                                const keel::f64 u = s.aux1[k] * qScale;
                                const keel::f64 v = s.aux2[k] * qScale;
                                const keel::f64 w = (s.is3D && k < s.sizes.size()) ? (s.sizes[k] * qScale) : 0.0;
                                if (needAutoX) rx.Include(s.x[k] + u, ax.xLog);
                                if (needTargetY) targetY.Include(s.y[k] + v, yLog);
                                if (needAutoZ && s.is3D && k < s.z.size()) rz.Include(s.z[k] + w, ax.zLog);
                            }
                        }
                    }
                    if (needTargetY && ((s.kind == ChartKind::Bar && !s.barHorizontal) || s.kind == ChartKind::Area || s.kind == ChartKind::Stem)) {
                        targetY.Include(s.baseValue, yLog);
                    }
                    if (needAutoX && s.kind == ChartKind::Bar && !s.barHorizontal && s.barWidth > 0.0 && nx > 0u) {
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
    const keel::u8 fitTightMask = (interactiveState != nullptr && interactiveState->hasFitTightOverride)
        ? interactiveState->fitTightAxisMask
        : 0u;
    const bool imageOnlyTight = (hasImage && !hasNonImage);
    const bool usePadX = !ax.tightLimits && ((fitTightMask & kAxisMaskX) == 0u) && !imageOnlyTight && !ax.isHeatmap;
    const bool usePadY = !ax.tightLimits && ((fitTightMask & kAxisMaskY) == 0u) && !imageOnlyTight && !ax.isHeatmap;
    const bool usePadY2 = !ax.tightLimits && ((fitTightMask & kAxisMaskY2) == 0u);
    const bool usePadZ = !ax.tightLimits && ((fitTightMask & kAxisMaskZ) == 0u);
    const bool usePadR = !ax.tightLimits && ((fitTightMask & kAxisMaskR) == 0u);
    if (!ax.hasExplicitXLim) {
        FinalizeRange(rx, ax.xLog, !hasBarLike && usePadX, ax.autoXLo, ax.autoXHi);
        ax.xLo = ax.autoXLo;
        ax.xHi = ax.autoXHi;
    } else if (!hasCallerAutoX) {
        FinalizeRange(rx, ax.xLog, !hasBarLike && usePadX, ax.autoXLo, ax.autoXHi);
    }
    if (!ax.hasExplicitYLim) {
        FinalizeRange(ry, ax.yLog, usePadY, ax.autoYLo, ax.autoYHi);
        ax.yLo = ax.autoYLo;
        ax.yHi = ax.autoYHi;
    } else if (!hasCallerAutoY) {
        FinalizeRange(ry, ax.yLog, usePadY, ax.autoYLo, ax.autoYHi);
    }
    if (!ax.hasExplicitY2Lim && ax.yyEnabled) {
        FinalizeRange(ry2, ax.y2Log, usePadY2, ax.autoY2Lo, ax.autoY2Hi);
        ax.y2Lo = ax.autoY2Lo;
        ax.y2Hi = ax.autoY2Hi;
    } else if (ax.yyEnabled && !hasCallerAutoY2) {
        FinalizeRange(ry2, ax.y2Log, usePadY2, ax.autoY2Lo, ax.autoY2Hi);
    }
    if (!ax.hasExplicitZLim && (ax.is3D || rz.valid)) {
        FinalizeRange(rz, ax.zLog, usePadZ, ax.autoZLo, ax.autoZHi);
        ax.zLo = ax.autoZLo;
        ax.zHi = ax.autoZHi;
    } else if (ax.is3D && !hasCallerAutoZ) {
        FinalizeRange(rz, ax.zLog, usePadZ, ax.autoZLo, ax.autoZHi);
    }
    if (!ax.hasExplicitRLim && ax.polar) {
        RangeAccum rrPos = rr;
        rrPos.Include(0.0, false);
        FinalizeRange(rrPos, false, usePadR, ax.autoRLo, ax.autoRHi);
        ax.autoRLo = 0.0;
        ax.rLo = 0.0;
        ax.rHi = ax.autoRHi;
    } else if (ax.polar && !hasCallerAutoR) {
        RangeAccum rrPos = rr;
        rrPos.Include(0.0, false);
        FinalizeRange(rrPos, false, usePadR, ax.autoRLo, ax.autoRHi);
        ax.autoRLo = 0.0;
    }
    if (interactiveState != nullptr && interactiveState->climOverrideMode == 2u) {
        if (!rc.valid) {
            for (keel::usize i = 0u; i < nSeries; ++i) {
                const SeriesSceneView& s = outSeries[i];
                if (!s.visible) continue;
                const bool hasColorDataKind =
                    (s.kind == ChartKind::Surface || s.kind == ChartKind::Contour ||
                     s.kind == ChartKind::ImageIndexed || s.kind == ChartKind::Heatmap);
                if (hasColorDataKind && keel::is_finite(s.cMin) && keel::is_finite(s.cMax) && s.cMax > s.cMin) {
                    rc.Include(s.cMin);
                    rc.Include(s.cMax);
                }
            }
        }
        if (rc.valid) {
            ax.cLo = rc.lo;
            ax.cHi = (rc.hi > rc.lo) ? rc.hi : (rc.lo + 1.0);
        } else {
            ax.cLo = 0.0;
            ax.cHi = 1.0;
        }
        ax.hasExplicitCLim = true;
        ax.climAuto = false;
    } else if (!ax.hasExplicitCLim && rc.valid) {
        ax.cLo = rc.lo;
        ax.cHi = (rc.hi > rc.lo) ? rc.hi : (rc.lo + 1.0);
    }

    // 2b. Synthesize indexed pixel buffers for standalone C++ Heatmap / ImageIndexed / RGB8 ImageRgb,
    //     and auto-populate numeric Heatmap ticks when only labels are provided.
    const keel::f64 effCLo = ax.cLo;
    const keel::f64 effCHi = (ax.cHi > ax.cLo) ? ax.cHi : (ax.cLo + 1.0);
    const keel::f64 invCSpan = 1.0 / (effCHi - effCLo);
    for (keel::usize i = 0u; i < nSeries; ++i) {
        SeriesSceneView& s = outSeries[i];
        if (s.kind == ChartKind::Heatmap || s.kind == ChartKind::ImageIndexed) {
            const keel::u32 rows = (s.imageRows > 0u) ? s.imageRows : s.gridRows;
            const keel::u32 cols = (s.imageCols > 0u) ? s.imageCols : s.gridCols;
            s.imageRows = rows;
            s.imageCols = cols;
            const keel::ArrayRef<keel::f64> rawVals = !s.z.empty() ? s.z : s.cdata;
            if (s.kind == ChartKind::Heatmap && s.z.empty() && !rawVals.empty()) {
                s.z = rawVals;
            }
            const keel::usize nCells = keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols);
            if (s.imagePixels.empty() && nCells > 0u && rawVals.size() >= nCells) {
                auto qpx = arena.alloc_slice<keel::u8>(nCells);
                for (keel::usize k = 0u; k < nCells; ++k) {
                    const keel::f64 v = rawVals[k];
                    if (!keel::is_finite(v)) {
                        qpx[k] = 255u;
                    } else {
                        const keel::f64 t = keel::clamp((v - effCLo) * invCSpan, 0.0, 1.0);
                        qpx[k] = keel::as<keel::u8>(keel::clamp<keel::i64>(keel::round_i64(t * 254.0), 0, 254));
                    }
                }
                s.imagePixels = keel::ArrayRef<keel::u8>(qpx.data(), nCells);
                s.cMin = effCLo;
                s.cMax = effCHi;
            }
        } else if (s.kind == ChartKind::ImageRgb) {
            const keel::u32 rows = (s.imageRows > 0u) ? s.imageRows : s.gridRows;
            const keel::u32 cols = (s.imageCols > 0u) ? s.imageCols : s.gridCols;
            s.imageRows = rows;
            s.imageCols = cols;
            const keel::usize nPx = keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols);
            if (nPx > 0u && s.imagePixels.size() == nPx * 3u) {
                auto rgba = arena.alloc_slice<keel::u8>(nPx * 4u);
                for (keel::usize k = 0u; k < nPx; ++k) {
                    rgba[k * 4u + 0u] = s.imagePixels[k * 3u + 0u];
                    rgba[k * 4u + 1u] = s.imagePixels[k * 3u + 1u];
                    rgba[k * 4u + 2u] = s.imagePixels[k * 3u + 2u];
                    rgba[k * 4u + 3u] = 255u;
                }
                s.imagePixels = keel::ArrayRef<keel::u8>(rgba.data(), rgba.size());
            }
        }
    }
    if (ax.isHeatmap) {
        if (!ax.xTickLabels.empty() && ax.xTicks.empty()) {
            auto xt = arena.alloc_slice<keel::f64>(ax.xTickLabels.size());
            for (keel::usize k = 0u; k < ax.xTickLabels.size(); ++k) xt[k] = keel::as<keel::f64>(k + 1u);
            ax.xTicks = keel::ArrayRef<keel::f64>(xt.data(), xt.size());
        }
        if (!ax.yTickLabels.empty() && ax.yTicks.empty()) {
            auto yt = arena.alloc_slice<keel::f64>(ax.yTickLabels.size());
            for (keel::usize k = 0u; k < ax.yTickLabels.size(); ++k) yt[k] = keel::as<keel::f64>(k + 1u);
            ax.yTicks = keel::ArrayRef<keel::f64>(yt.data(), yt.size());
        }
    }

    // 3. Populate built-in colormap LUT when caller did not provide one; otherwise clone into arena
    //    (applying `colormapReversed` uniformly to both built-in and custom LUTs).
    const keel::ArrayRef<Color> srcLut = ax.colormapLut.empty()
        ? ResolveNamedColormapLut(ax.colormapName)
        : ax.colormapLut;
    if (ax.colormapReversed && !srcLut.empty()) {
        auto rev = arena.alloc_slice<Color>(srcLut.size());
        for (keel::usize k = 0u; k < srcLut.size(); ++k) {
            rev[k] = srcLut[srcLut.size() - 1u - k];
        }
        ax.colormapLut = keel::ArrayRef<Color>(rev.data(), rev.size());
    } else if (!ax.colormapLut.empty()) {
        ax.colormapLut = CloneSlice(arena, srcLut);
    } else {
        ax.colormapLut = srcLut;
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
    ax.lights = CloneSlice(arena, ax.lights);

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
            if (!le.isPatch) {
                if (s.kind == ChartKind::Scatter) {
                    le.lineStyle = LineStyle::None;
                }
                if (!s.marker.empty()) {
                    auto sampleScatterCol = [&]() -> Color {
                        if (s.kind == ChartKind::Scatter && s.cdataCols == 3u && s.cdata.size() >= 3u) {
                            const keel::u8 r8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[0u] * 255.0), keel::i64(0), keel::i64(255)));
                            const keel::u8 g8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[1u] * 255.0), keel::i64(0), keel::i64(255)));
                            const keel::u8 b8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[2u] * 255.0), keel::i64(0), keel::i64(255)));
                            return Color(r8, g8, b8, 255u);
                        }
                        if (s.kind == ChartKind::Scatter && s.cdataCols == 1u && !s.cdata.empty() && !ax.colormapLut.empty()) {
                            const keel::f64 clo = ax.cLo;
                            const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (clo + 1.0);
                            return SampleColormapLut(ax.colormapLut, s.cdata[0u], clo, chi, 255u);
                        }
                        return s.color;
                    };
                    if (s.markerFaceMode == ColorMode::None) {
                        le.faceMode = ColorMode::None;
                    } else {
                        le.faceMode = ColorMode::Fixed;
                        le.faceColor = (s.markerFaceMode == ColorMode::Fixed) ? s.markerFaceColor : sampleScatterCol();
                    }
                    if (s.kind == ChartKind::Scatter) {
                        if (s.markerEdgeMode == ColorMode::Fixed) {
                            le.color = s.markerEdgeColor;
                        } else if (s.markerEdgeMode == ColorMode::None) {
                            le.color = le.faceColor;
                            le.lineWidth = 0.0f;
                        } else {
                            le.color = sampleScatterCol();
                        }
                    }
                }
            }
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
        const SeriesSceneView& rawS = raw.series[i];
        SeriesSceneView& s = outSeries[i];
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
                if (Decimator::Decimate1DMinMax(s.x, s.y, decXLo, decXHi, max1D, arena, dx, dy, ax.xLog, true)) {
                    s.x = dx;
                    s.y = dy;
                    s.isPreDecimated = true;
                }
            } else if (s.kind == ChartKind::Line && ax.polar && !s.is3D) {
                keel::ArrayRef<keel::f64> dx{};
                keel::ArrayRef<keel::f64> dy{};
                if (Decimator::Decimate1DMinMax(s.x, s.y, 1.0, 0.0, max1D, arena, dx, dy, false)) {
                    s.x = dx;
                    s.y = dy;
                    s.isPreDecimated = true;
                }
            } else if (s.kind == ChartKind::Line && s.is3D) {
                const keel::usize n3 = keel::min(s.x.size(), keel::min(s.y.size(), s.z.size()));
                if (n3 > 16000u) {
                    const keel::usize stride = keel::max<keel::usize>(1u, n3 / 16000u);
                    const keel::usize outN = (n3 + stride - 1u) / stride;
                    auto dx = arena.alloc_slice<keel::f64>(outN);
                    auto dy = arena.alloc_slice<keel::f64>(outN);
                    auto dz = arena.alloc_slice<keel::f64>(outN);
                    keel::usize w = 0u;
                    for (keel::usize k = 0u; k < n3; k += stride) {
                        dx[w] = s.x[k];
                        dy[w] = s.y[k];
                        dz[w] = s.z[k];
                        ++w;
                    }
                    s.x = keel::ArrayRef<keel::f64>(dx.data(), w);
                    s.y = keel::ArrayRef<keel::f64>(dy.data(), w);
                    s.z = keel::ArrayRef<keel::f64>(dz.data(), w);
                    s.isPreDecimated = true;
                }
            } else if (s.kind == ChartKind::Scatter) {
                const bool clip2D = !s.is3D && !ax.polar;
                const bool hasLocal = (interactiveState != nullptr && interactiveState->hasLocalLimits);
                const keel::f64 decXLo = hasLocal ? interactiveState->xLo : ax.xLo;
                const keel::f64 decXHi = hasLocal ? interactiveState->xHi : ax.xHi;
                const keel::f64 decYLo = s.rightYAxis
                    ? (hasLocal ? interactiveState->y2Lo : ax.y2Lo)
                    : (hasLocal ? interactiveState->yLo : ax.yLo);
                const keel::f64 decYHi = s.rightYAxis
                    ? (hasLocal ? interactiveState->y2Hi : ax.y2Hi)
                    : (hasLocal ? interactiveState->yHi : ax.yHi);
                SeriesSceneView dec{};
                if (Decimator::Decimate2DScatter(s, clip2D, decXLo, decXHi, decYLo, decYHi, arena, dec)) {
                    s = dec;
                }
            } else if ((s.kind == ChartKind::Surface || s.kind == ChartKind::Contour) && s.cdataCols != 3u) {
                const bool clip2DSurf = (!s.is3D && !ax.is3D && !ax.polar && s.kind == ChartKind::Surface);
                const keel::u32 maxGridCells = clip2DSurf ? 131072u : 14400u;
                const bool hasLocal = (interactiveState != nullptr && interactiveState->hasLocalLimits);
                const keel::f64 decXLo = hasLocal ? interactiveState->xLo : ax.xLo;
                const keel::f64 decXHi = hasLocal ? interactiveState->xHi : ax.xHi;
                const bool yLogEff = s.rightYAxis ? ax.y2Log : ax.yLog;
                const keel::f64 decYLo = s.rightYAxis
                    ? (hasLocal ? interactiveState->y2Lo : ax.y2Lo)
                    : (hasLocal ? interactiveState->yLo : ax.yLo);
                const keel::f64 decYHi = s.rightYAxis
                    ? (hasLocal ? interactiveState->y2Hi : ax.y2Hi)
                    : (hasLocal ? interactiveState->yHi : ax.yHi);
                SeriesSceneView dec{};
                if (Decimator::Decimate2DSurface(s, maxGridCells, arena, dec, ax.xLog, yLogEff, clip2DSurf, decXLo, decXHi, decYLo, decYHi)) {
                    s = dec;
                }
            }
        }

        s.label = CloneStr(arena, s.label);
        s.marker = CloneStr(arena, s.marker);
        s.boxes = CloneBoxes(arena, s.boxes);
        const bool cloneAll = retainInArena;
        if (!s.x.empty() && AliasesSlice(s.x, rawS.x) && (cloneAll || s.x.size() <= kMaxInlineSeriesElems)) {
            s.x = CloneSlice(arena, s.x);
        }
        if (!s.y.empty() && AliasesSlice(s.y, rawS.y) && (cloneAll || s.y.size() <= kMaxInlineSeriesElems)) {
            s.y = CloneSlice(arena, s.y);
        }
        if (!s.z.empty() && AliasesSlice(s.z, rawS.z) && (cloneAll || s.z.size() <= kMaxInlineSeriesElems)) {
            s.z = CloneSlice(arena, s.z);
        }
        if (!s.aux1.empty() && AliasesSlice(s.aux1, rawS.aux1) && (cloneAll || s.aux1.size() <= kMaxInlineSeriesElems)) {
            s.aux1 = CloneSlice(arena, s.aux1);
        }
        if (!s.aux2.empty() && AliasesSlice(s.aux2, rawS.aux2) && (cloneAll || s.aux2.size() <= kMaxInlineSeriesElems)) {
            s.aux2 = CloneSlice(arena, s.aux2);
        }
        if (!s.sizes.empty() && AliasesSlice(s.sizes, rawS.sizes) && (cloneAll || s.sizes.size() <= kMaxInlineSeriesElems)) {
            s.sizes = CloneSlice(arena, s.sizes);
        }
        if (!s.cdata.empty() && AliasesSlice(s.cdata, rawS.cdata) && (cloneAll || s.cdata.size() <= kMaxInlineSeriesElems)) {
            s.cdata = CloneSlice(arena, s.cdata);
        }
        if (!s.z.empty() && AliasesSlice(s.z, rawS.cdata) && (cloneAll || s.z.size() <= kMaxInlineSeriesElems)) {
            s.z = CloneSlice(arena, s.z);
        }
        if (!s.imagePixels.empty() && AliasesSlice(s.imagePixels, rawS.imagePixels) &&
            (cloneAll || s.imagePixels.size() <= kMaxInlineImageBytes)) {
            s.imagePixels = CloneSlice(arena, s.imagePixels);
        }
    }

    if (nSeries > 0u) {
        ax.series = keel::ArrayRef<SeriesSceneView>(outSeries.data(), nSeries);
    }
    if (retainInArena) {
        KEEL_ASSERT(!AliasesRawAxes(ax, raw));
    }
    return ax;
}

bool SceneFinalizer::AliasesRawAxes(const AxesSceneView& ax, const AxesSceneView& raw) noexcept {
    if (AliasesAnyAxesStr(ax.title, raw) ||
        AliasesAnyAxesStr(ax.subtitle, raw) ||
        AliasesAnyAxesStr(ax.xLabel, raw) ||
        AliasesAnyAxesStr(ax.yLabel, raw) ||
        AliasesAnyAxesStr(ax.yLabel2, raw) ||
        AliasesAnyAxesStr(ax.zLabel, raw) ||
        AliasesAnyAxesStr(ax.thetaZeroLoc, raw) ||
        AliasesAnyAxesStr(ax.colormapName, raw) ||
        AliasesAnyAxesStr(ax.colorbarLocation, raw) ||
        AliasesAnyAxesStr(ax.colorbarLabel, raw) ||
        AliasesAnyAxesStr(ax.legendLocation, raw)) {
        return true;
    }

    if (AliasesSlice(ax.xTicks, raw.xTicks) ||
        AliasesSlice(ax.yTicks, raw.yTicks) ||
        AliasesSlice(ax.zTicks, raw.zTicks) ||
        AliasesSlice(ax.rTicks, raw.rTicks) ||
        AliasesSlice(ax.thetaTicks, raw.thetaTicks) ||
        AliasesStringRefSlice(ax.xTickLabels, raw.xTickLabels) ||
        AliasesStringRefSlice(ax.yTickLabels, raw.yTickLabels) ||
        AliasesStringRefSlice(ax.zTickLabels, raw.zTickLabels) ||
        AliasesStringRefSlice(ax.thetaTickLabels, raw.thetaTickLabels) ||
        AliasesSlice(ax.colormapLut, raw.colormapLut) ||
        AliasesSlice(ax.lights, raw.lights) ||
        AliasesSlice(ax.legendEntries, raw.legendEntries) ||
        AliasesSlice(ax.series, raw.series)) {
        return true;
    }

    for (keel::usize i = 0u; i < ax.legendEntries.size(); ++i) {
        const LegendEntryView& le = ax.legendEntries[i];
        for (keel::usize j = 0u; j < raw.legendEntries.size(); ++j) {
            const LegendEntryView& rle = raw.legendEntries[j];
            if (AliasesStr(le.marker, rle.marker) || AliasesStr(le.label, rle.label)) {
                return true;
            }
        }
        for (keel::usize j = 0u; j < raw.series.size(); ++j) {
            const SeriesSceneView& rs = raw.series[j];
            if (AliasesStr(le.marker, rs.marker) || AliasesStr(le.label, rs.label)) {
                return true;
            }
        }
    }

    for (keel::usize i = 0u; i < ax.series.size(); ++i) {
        const SeriesSceneView& s = ax.series[i];
        for (keel::usize j = 0u; j < raw.series.size(); ++j) {
            const SeriesSceneView& rs = raw.series[j];
            if (AliasesStr(s.label, rs.label) ||
                AliasesStr(s.marker, rs.marker) ||
                AliasesSlice(s.x, rs.x) ||
                AliasesSlice(s.y, rs.y) ||
                AliasesSlice(s.z, rs.z) ||
                AliasesSlice(s.z, rs.cdata) ||
                AliasesSlice(s.aux1, rs.aux1) ||
                AliasesSlice(s.aux2, rs.aux2) ||
                AliasesSlice(s.sizes, rs.sizes) ||
                AliasesSlice(s.cdata, rs.cdata) ||
                AliasesSlice(s.imagePixels, rs.imagePixels) ||
                AliasesSlice(s.boxes, rs.boxes)) {
                return true;
            }
            for (keel::usize b = 0u; b < s.boxes.size(); ++b) {
                for (keel::usize rb = 0u; rb < rs.boxes.size(); ++rb) {
                    if (AliasesSlice(s.boxes[b].outliers, rs.boxes[rb].outliers)) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool SceneFinalizer::AliasesRawScene(const FigureSceneView& scene, const FigureSceneView& raw) noexcept {
    if (AliasesStr(scene.errorMsg, raw.errorMsg) ||
        AliasesStr(scene.name, raw.name) ||
        AliasesStr(scene.displayTitle, raw.displayTitle) ||
        AliasesStr(scene.superTitle, raw.superTitle) ||
        AliasesSlice(scene.axes, raw.axes) ||
        AliasesSlice(scene.annotations, raw.annotations) ||
        AliasesSlice(scene.uiNodes, raw.uiNodes) ||
        AliasesSlice(scene.uiDialogs, raw.uiDialogs)) {
        return true;
    }

    for (keel::usize i = 0u; i < scene.annotations.size(); ++i) {
        const AnnotationSceneView& an = scene.annotations[i];
        for (keel::usize j = 0u; j < raw.annotations.size(); ++j) {
            const AnnotationSceneView& ran = raw.annotations[j];
            if (AliasesStr(an.shapeType, ran.shapeType) || AliasesStr(an.text, ran.text)) {
                return true;
            }
        }
    }

    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        for (keel::usize j = 0u; j < raw.axes.size(); ++j) {
            if (AliasesRawAxes(scene.axes[i], raw.axes[j])) {
                return true;
            }
        }
    }

    for (keel::usize i = 0u; i < scene.uiNodes.size(); ++i) {
        const UiNodeView& u = scene.uiNodes[i];
        for (keel::usize j = 0u; j < raw.uiNodes.size(); ++j) {
            const UiNodeView& ru = raw.uiNodes[j];
            if (AliasesStr(u.htmlSource, ru.htmlSource) ||
                AliasesStr(u.htmlDataJson, ru.htmlDataJson) ||
                AliasesSlice(u.htmlEvents, ru.htmlEvents)) {
                return true;
            }
            for (keel::usize ei = 0u; ei < u.htmlEvents.size(); ++ei) {
                for (keel::usize rj = 0u; rj < ru.htmlEvents.size(); ++rj) {
                    if (AliasesStr(u.htmlEvents[ei].name, ru.htmlEvents[rj].name) ||
                        AliasesStr(u.htmlEvents[ei].dataJson, ru.htmlEvents[rj].dataJson)) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

FigureSceneView SceneFinalizer::FinalizeFigure(
    const FigureSceneView& raw,
    keel::Arena& arena,
    keel::u32 approxPlotWidthPx,
    bool runDecimation,
    keel::ArrayRef<AxesInteractiveState> interactiveStates,
    bool retainInArena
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
            finalized[i] = FinalizeAxes(
                raw.axes[i],
                arena,
                approxPlotWidthPx,
                runDecimation,
                stPtr ? keel::Optional<const AxesInteractiveState&>(*stPtr) : keel::kNullOpt,
                retainInArena
            );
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
        for (keel::usize i = 0u; i < nAxes; ++i) {
            if (finalized[i].polar || finalized[i].linkGroupId < 0) continue;
            if (finalized[i].linkX) {
                bool valid = false;
                keel::f64 uLo = 0.0;
                keel::f64 uHi = 0.0;
                for (keel::usize j = 0u; j < nAxes; ++j) {
                    if (finalized[j].polar || finalized[j].linkGroupId != finalized[i].linkGroupId || !finalized[j].linkX) continue;
                    const keel::f64 aLo = finalized[j].autoXLo;
                    const keel::f64 aHi = finalized[j].autoXHi;
                    if (!keel::is_finite(aLo) || !keel::is_finite(aHi) || !(aHi > aLo)) continue;
                    if (finalized[i].xLog && !(aLo > 0.0)) continue;
                    if (!valid) { uLo = aLo; uHi = aHi; valid = true; }
                    else { uLo = keel::min(uLo, aLo); uHi = keel::max(uHi, aHi); }
                }
                if (valid && uHi > uLo) {
                    finalized[i].autoXLo = uLo;
                    finalized[i].autoXHi = uHi;
                    if (!raw.axes[i].hasExplicitXLim) {
                        finalized[i].xLo = uLo;
                        finalized[i].xHi = uHi;
                    }
                }
            }
            if (finalized[i].linkY) {
                bool valid = false;
                keel::f64 uLo = 0.0;
                keel::f64 uHi = 0.0;
                for (keel::usize j = 0u; j < nAxes; ++j) {
                    if (finalized[j].polar || finalized[j].linkGroupId != finalized[i].linkGroupId || !finalized[j].linkY) continue;
                    const keel::f64 aLo = finalized[j].autoYLo;
                    const keel::f64 aHi = finalized[j].autoYHi;
                    if (!keel::is_finite(aLo) || !keel::is_finite(aHi) || !(aHi > aLo)) continue;
                    if (finalized[i].yLog && !(aLo > 0.0)) continue;
                    if (!valid) { uLo = aLo; uHi = aHi; valid = true; }
                    else { uLo = keel::min(uLo, aLo); uHi = keel::max(uHi, aHi); }
                }
                if (valid && uHi > uLo) {
                    finalized[i].autoYLo = uLo;
                    finalized[i].autoYHi = uHi;
                    if (!raw.axes[i].hasExplicitYLim) {
                        finalized[i].yLo = uLo;
                        finalized[i].yHi = uHi;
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

    const keel::usize nUi = raw.uiNodes.size();
    if (nUi > 0u) {
        auto uis = arena.alloc_slice<UiNodeView>(nUi);
        for (keel::usize i = 0u; i < nUi; ++i) {
            UiNodeView u = raw.uiNodes[i];
            u.text = CloneStr(arena, u.text);
            u.title = CloneStr(arena, u.title);
            u.placeholder = CloneStr(arena, u.placeholder);
            u.tooltip = CloneStr(arena, u.tooltip);
            u.valueFormat = CloneStr(arena, u.valueFormat);
            u.url = CloneStr(arena, u.url);
            u.accelerator = CloneStr(arena, u.accelerator);
            u.rowTracks = CloneSlice(arena, u.rowTracks);
            u.colTracks = CloneSlice(arena, u.colTracks);
            u.items = CloneStringRefs(arena, u.items);
            u.selectedIndices1 = CloneSlice(arena, u.selectedIndices1);
            u.tableColNames = CloneStringRefs(arena, u.tableColNames);
            u.tableRowNames = CloneStringRefs(arena, u.tableRowNames);
            u.tableColWidths = CloneSlice(arena, u.tableColWidths);
            u.tableColEditable = CloneSlice(arena, u.tableColEditable);
            u.tableCells = CloneStringRefs(arena, u.tableCells);
            u.imageAbgrPixels = CloneSlice(arena, u.imageAbgrPixels);
            u.htmlSource = CloneStr(arena, u.htmlSource);
            u.htmlDataJson = CloneStr(arena, u.htmlDataJson);
            if (!u.htmlEvents.empty()) {
                const keel::usize nEv = u.htmlEvents.size();
                auto hev = arena.alloc_slice<UiHtmlEventView>(nEv);
                for (keel::usize ei = 0u; ei < nEv; ++ei) {
                    hev[ei] = UiHtmlEventView{
                        u.htmlEvents[ei].seq,
                        CloneStr(arena, u.htmlEvents[ei].name),
                        CloneStr(arena, u.htmlEvents[ei].dataJson)
                    };
                }
                u.htmlEvents = keel::ArrayRef<UiHtmlEventView>(hev.data(), nEv);
            }
            uis[i] = u;
        }
        out.uiNodes = keel::ArrayRef<UiNodeView>(uis.data(), nUi);
    }

    const keel::usize nDlgs = raw.uiDialogs.size();
    if (nDlgs > 0u) {
        auto dlgs = arena.alloc_slice<UiDialogView>(nDlgs);
        for (keel::usize i = 0u; i < nDlgs; ++i) {
            UiDialogView d = raw.uiDialogs[i];
            d.title = CloneStr(arena, d.title);
            d.message = CloneStr(arena, d.message);
            d.icon = CloneStr(arena, d.icon);
            d.options = CloneStringRefs(arena, d.options);
            d.cancelText = CloneStr(arena, d.cancelText);
            dlgs[i] = d;
        }
        out.uiDialogs = keel::ArrayRef<UiDialogView>(dlgs.data(), nDlgs);
    }
    if (retainInArena) {
        KEEL_ASSERT(!AliasesRawScene(out, raw));
    }
    return out;
}

} // namespace guikit::plot

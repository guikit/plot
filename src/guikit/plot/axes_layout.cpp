#include "guikit/plot/axes_layout.hpp"

#include "guikit/plot/tick_engine.hpp"
#include "guikit/text/text_util.hpp"
#include "keel/algo.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

enum class PlotLodTier : keel::u8 {
    Full = 0u,
    NoAxisLabels = 1u,
    NoOutsideAux = 2u,
    Sparkline = 3u,
};

struct LodFlags {
    bool showTitle = true;
    bool showSubtitle = true;
    bool showTickLabels = true;
    bool showAxisLabels = true;
    bool showColorbarLabel = true;
    bool allowColorbar = true;
    bool allowLegend = true;
};

[[nodiscard]] constexpr LodFlags FlagsForTier(PlotLodTier tier) noexcept {
    switch (tier) {
        case PlotLodTier::Full:
            return LodFlags{true, true, true, true, true, true, true};
        case PlotLodTier::NoAxisLabels:
            return LodFlags{true, false, true, false, false, true, true};
        case PlotLodTier::NoOutsideAux:
            return LodFlags{true, false, true, false, false, false, false};
        case PlotLodTier::Sparkline:
        default:
            return LodFlags{false, false, false, false, false, false, false};
    }
}

struct TrackSpan {
    keel::f64 lo = 0.0;
    keel::f64 hi = 0.0;
};

struct GridAxisCell {
    keel::usize c0 = 0u;
    keel::usize c1 = 0u;
    keel::usize r0 = 0u;
    keel::usize r1 = 0u;
};

struct SubplotGrid {
    keel::usize numCols = 0u;
    keel::usize numRows = 0u;
    keel::Array<GridAxisCell> cells{};
};

[[nodiscard]] bool TryExtractSubplotGrid(const FigureSceneView& fig, SubplotGrid& outGrid) {
    outGrid = {};
    const keel::usize nAxes = fig.axes.size();
    if (nAxes < 2u) {
        return false;
    }

    keel::f64 baseW = 1.0e9;
    keel::f64 baseH = 1.0e9;
    for (keel::usize i = 0u; i < nAxes; ++i) {
        const AxesSceneView& ax = fig.axes[i];
        if (!ax.posIsOuterSlot || !(ax.posWidth > 0.03) || !(ax.posHeight > 0.03)) {
            return false;
        }
        baseW = keel::min(baseW, ax.posWidth);
        baseH = keel::min(baseH, ax.posHeight);
    }

    keel::Array<TrackSpan> cols;
    keel::Array<TrackSpan> rows; // Stored top-to-bottom (descending `hi`)

    for (keel::usize i = 0u; i < nAxes; ++i) {
        const AxesSceneView& ax = fig.axes[i];
        if (keel::abs(ax.posWidth - baseW) <= 0.03) {
            const keel::f64 axL = ax.posLeft;
            const keel::f64 axR = ax.posLeft + ax.posWidth;
            bool matched = false;
            for (keel::usize c = 0u; c < cols.size(); ++c) {
                if (keel::abs(cols[c].lo - axL) <= 0.025) {
                    if (keel::abs(cols[c].hi - axR) > 0.03) {
                        return false;
                    }
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                cols.push_back(TrackSpan{axL, axR});
            }
        }
        if (keel::abs(ax.posHeight - baseH) <= 0.03) {
            const keel::f64 axB = ax.posBottom;
            const keel::f64 axT = ax.posBottom + ax.posHeight;
            bool matched = false;
            for (keel::usize r = 0u; r < rows.size(); ++r) {
                if (keel::abs(rows[r].hi - axT) <= 0.025) {
                    if (keel::abs(rows[r].lo - axB) > 0.03) {
                        return false;
                    }
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                rows.push_back(TrackSpan{axB, axT});
            }
        }
    }

    if (cols.empty() || rows.empty()) {
        return false;
    }

    keel::sort(cols.begin(), cols.end(), [](const TrackSpan& a, const TrackSpan& b) noexcept {
        return a.lo < b.lo;
    });
    keel::sort(rows.begin(), rows.end(), [](const TrackSpan& a, const TrackSpan& b) noexcept {
        return a.hi > b.hi;
    });

    // Reject overlapping atomic column/row tracks.
    for (keel::usize c = 0u; c + 1u < cols.size(); ++c) {
        if (cols[c].hi > cols[c + 1u].lo + 0.02) return false;
    }
    for (keel::usize r = 0u; r + 1u < rows.size(); ++r) {
        if (rows[r].lo < rows[r + 1u].hi - 0.02) return false;
    }

    // Infer empty outer phantom tracks when only a subset of the grid is populated.
    {
        keel::f64 stepX = 1.0;
        if (cols.size() >= 2u) {
            stepX = (cols.back().lo - cols.front().lo) / keel::as<keel::f64>(cols.size() - 1u);
        } else if (baseW < 0.48) {
            stepX = baseW + 0.09;
        }
        if (stepX > baseW + 0.01) {
            while (cols.size() < 16u && cols.front().lo - stepX >= 0.04) {
                const TrackSpan f = cols.front();
                cols.push_back(TrackSpan{f.lo - stepX, f.hi - stepX});
                keel::sort(cols.begin(), cols.end(), [](const TrackSpan& a, const TrackSpan& b) noexcept {
                    return a.lo < b.lo;
                });
            }
            while (cols.size() < 16u && cols.back().hi + stepX <= 0.96) {
                const TrackSpan b = cols.back();
                cols.push_back(TrackSpan{b.lo + stepX, b.hi + stepX});
            }
        }
    }
    {
        keel::f64 stepY = 1.0;
        if (rows.size() >= 2u) {
            stepY = (rows.front().hi - rows.back().hi) / keel::as<keel::f64>(rows.size() - 1u);
        } else if (baseH < 0.48) {
            stepY = baseH + 0.09;
        }
        if (stepY > baseH + 0.01) {
            while (rows.size() < 16u && rows.front().hi + stepY <= 0.97) {
                const TrackSpan f = rows.front();
                rows.push_back(TrackSpan{f.lo + stepY, f.hi + stepY});
                keel::sort(rows.begin(), rows.end(), [](const TrackSpan& a, const TrackSpan& b) noexcept {
                    return a.hi > b.hi;
                });
            }
            while (rows.size() < 16u && rows.back().lo - stepY >= 0.04) {
                const TrackSpan b = rows.back();
                rows.push_back(TrackSpan{b.lo - stepY, b.hi - stepY});
            }
        }
    }

    const keel::usize C = cols.size();
    const keel::usize R = rows.size();
    keel::Array<keel::u8> occupied;
    occupied.resize(C * R, 0u);

    outGrid.numCols = C;
    outGrid.numRows = R;
    outGrid.cells.reserve(nAxes);

    for (keel::usize i = 0u; i < nAxes; ++i) {
        const AxesSceneView& ax = fig.axes[i];
        const keel::f64 axL = ax.posLeft;
        const keel::f64 axR = ax.posLeft + ax.posWidth;
        const keel::f64 axB = ax.posBottom;
        const keel::f64 axT = ax.posBottom + ax.posHeight;

        keel::usize c0 = keel::kInvalidIndex, c1 = keel::kInvalidIndex;
        keel::usize r0 = keel::kInvalidIndex, r1 = keel::kInvalidIndex;
        for (keel::usize c = 0u; c < C; ++c) {
            if (keel::abs(cols[c].lo - axL) <= 0.03) c0 = c;
            if (keel::abs(cols[c].hi - axR) <= 0.03) c1 = c;
        }
        for (keel::usize r = 0u; r < R; ++r) {
            if (keel::abs(rows[r].hi - axT) <= 0.03) r0 = r;
            if (keel::abs(rows[r].lo - axB) <= 0.03) r1 = r;
        }
        if (c0 == keel::kInvalidIndex || c1 == keel::kInvalidIndex || c1 < c0 ||
            r0 == keel::kInvalidIndex || r1 == keel::kInvalidIndex || r1 < r0) {
            return false;
        }
        for (keel::usize r = r0; r <= r1; ++r) {
            for (keel::usize c = c0; c <= c1; ++c) {
                if (occupied[r * C + c] != 0u) {
                    return false;
                }
                occupied[r * C + c] = 1u;
            }
        }
        outGrid.cells.push_back(GridAxisCell{c0, c1, r0, r1});
    }

    return true;
}

void ResolveInteractiveLimits(
    const AxesSceneView& ax,
    keel::ArrayRef<AxesInteractiveState> interactiveStates,
    keel::f64& outXLo,
    keel::f64& outXHi,
    keel::f64& outYLo,
    keel::f64& outYHi,
    keel::f64& outY2Lo,
    keel::f64& outY2Hi
) noexcept {
    outXLo = ax.xLo;
    outXHi = ax.xHi;
    outYLo = ax.yLo;
    outYHi = ax.yHi;
    outY2Lo = ax.y2Lo;
    outY2Hi = ax.y2Hi;
    for (keel::usize s = 0u; s < interactiveStates.size(); ++s) {
        if (interactiveStates[s].axesNodeId == ax.nodeId && interactiveStates[s].hasLocalLimits) {
            outXLo = interactiveStates[s].xLo;
            outXHi = interactiveStates[s].xHi;
            outYLo = interactiveStates[s].yLo;
            outYHi = interactiveStates[s].yHi;
            outY2Lo = interactiveStates[s].y2Lo;
            outY2Hi = interactiveStates[s].y2Hi;
            break;
        }
    }
}

[[nodiscard]] keel::f32 MeasureMaxYTickWidth(
    keel::f64 yLo,
    keel::f64 yHi,
    bool isLog,
    keel::f32 spanPx,
    keel::f32 fs,
    ICanvas* canvas,
    keel::ArrayRef<keel::f64> manualTicks,
    keel::ArrayRef<keel::StringRef> manualLabels,
    bool& outHasSciExp
) {
    const ComputedAxisTicks yt = isLog
        ? TickEngine::ComputeLog10(yLo, yHi, keel::max(40.0f, spanPx), manualTicks, manualLabels)
        : TickEngine::ComputeLinear(yLo, yHi, keel::max(40.0f, spanPx), false, manualTicks, manualLabels);
    outHasSciExp = (yt.sciExponent != 0);
    keel::f32 maxW = 14.0f * keel::clamp(fs / 10.5f, 0.7f, 1.2f);
    for (keel::usize ti = 0u; ti < yt.majorLabels.size(); ++ti) {
        maxW = keel::max(maxW, TextUtil::MeasureWidth(yt.majorLabels[ti].as_ref(), fs, canvas));
    }
    return keel::clamp(keel::ceil(maxW), 14.0f * keel::clamp(fs / 10.5f, 0.7f, 1.2f), 58.0f);
}

[[nodiscard]] keel::f32 MeasureXTickBandHeight(
    keel::f64 xLo,
    keel::f64 xHi,
    bool isLog,
    keel::f32 spanPx,
    keel::f32 fs,
    keel::f32 xTickRot,
    ICanvas* canvas,
    keel::ArrayRef<keel::f64> manualTicks,
    keel::ArrayRef<keel::StringRef> manualLabels,
    bool& outHasSciExp
) {
    const ComputedAxisTicks xt = isLog
        ? TickEngine::ComputeLog10(xLo, xHi, keel::max(40.0f, spanPx), manualTicks, manualLabels)
        : TickEngine::ComputeLinear(xLo, xHi, keel::max(40.0f, spanPx), true, manualTicks, manualLabels);
    outHasSciExp = (xt.sciExponent != 0);
    const keel::f32 lineH = (canvas != nullptr)
        ? keel::max(fs * 1.20f, canvas->GetLineHeight(fs))
        : (fs * 1.25f);
    if (keel::abs(xTickRot) <= 1.0f) {
        return lineH;
    }
    keel::f32 maxW = fs;
    for (keel::usize ti = 0u; ti < xt.majorLabels.size(); ++ti) {
        maxW = keel::max(maxW, TextUtil::MeasureWidth(xt.majorLabels[ti].as_ref(), fs, canvas));
    }
    maxW = keel::clamp(maxW, fs, 72.0f);
    const keel::f32 rad = keel::deg_to_rad(keel::abs(xTickRot));
    const keel::f32 cornerPad = 0.55f * fs;
    return keel::clamp(
        keel::ceil(maxW * keel::abs(keel::sin(rad)) + lineH * keel::abs(keel::cos(rad)) + cornerPad + 2.0f),
        lineH,
        82.0f
    );
}

[[nodiscard]] keel::f32 MeasureMaxCbTickWidth(
    const AxesSceneView& ax,
    keel::f32 spanPx,
    keel::f32 fs,
    ICanvas* canvas
) {
    const ComputedAxisTicks ct = TickEngine::ComputeLinear(ax.cLo, ax.cHi, keel::max(40.0f, spanPx), false);
    const keel::f32 minW = 16.0f * keel::clamp(fs / 10.0f, 0.7f, 1.2f);
    keel::f32 maxW = minW;
    for (keel::usize ti = 0u; ti < ct.majorLabels.size(); ++ti) {
        maxW = keel::max(maxW, TextUtil::MeasureWidth(ct.majorLabels[ti].as_ref(), fs, canvas));
    }
    return keel::clamp(keel::ceil(maxW), minW, 56.0f);
}

struct AxisChromeMetrics {
    keel::f32 tickFs = 10.5f;
    keel::f32 lblFs = 11.5f;
    keel::f32 titleFs = 12.6f;
    keel::f32 subFs = 10.5f;
    keel::f32 cbFs = 10.0f;
    keel::f32 legFs = 10.5f;
    keel::f32 cbThick = 16.0f;
    keel::f32 cbGap = 12.0f;
    keel::f32 maxYTickW = 24.0f;
    keel::f32 maxY2TickW = 24.0f;
    keel::f32 maxCbTickW = 24.0f;
    keel::f32 xTickBandH = 13.0f;
    keel::f32 leftNeed = 4.0f;
    keel::f32 rightOverflow = 4.0f;
    keel::f32 topNeed = 4.0f;
    keel::f32 botNeed = 4.0f;
    keel::f32 axisLeftInk = 4.0f;
    keel::f32 axisRightInk = 4.0f;
    keel::f32 axisTopInk = 4.0f;
    keel::f32 axisBotInk = 4.0f;
    keel::f32 barCarveL = 0.0f;
    keel::f32 barCarveR = 0.0f;
    keel::f32 barCarveT = 0.0f;
    keel::f32 barCarveB = 0.0f;
    keel::f32 legW = 0.0f;
    keel::f32 legH = 0.0f;
    keel::f32 legCarveL = 0.0f;
    keel::f32 legCarveR = 0.0f;
    keel::f32 legCarveT = 0.0f;
    keel::f32 legCarveB = 0.0f;
    keel::f32 cbInnerGap = 12.0f;
    keel::f32 cbLabelExtra = 32.0f;
    bool hasYSciExp = false;
    bool hasXSciExp = false;
    bool hasColorbar = false;
    bool colorbarHorizontal = false;
    bool showColorbarTicks = true;
    bool showColorbarLabel = true;
    bool hasOutsideLegend = false;
};

[[nodiscard]] AxisChromeMetrics ComputeAxisChromeMetrics(
    const AxesSceneView& ax,
    PlotLodTier tier,
    keel::f32 fontScale,
    keel::f32 estPlotH,
    keel::f32 estPlotW,
    keel::ArrayRef<AxesInteractiveState> interactiveStates,
    ICanvas* canvas
) {
    const LodFlags flags = FlagsForTier(tier);
    AxisChromeMetrics cm;
    cm.tickFs = keel::max(7.0f, keel::clamp(ax.fontSize * 1.05f, 9.5f, 15.0f) * fontScale);
    cm.lblFs = cm.tickFs * 1.08f;
    cm.titleFs = cm.tickFs * 1.18f;
    cm.subFs = cm.tickFs;
    cm.cbFs = keel::max(7.0f, keel::clamp(ax.fontSize, 9.0f, 13.0f) * fontScale);
    cm.legFs = keel::max(7.5f, keel::clamp(ax.fontSize * 1.05f, 9.5f, 15.0f) * fontScale);
    cm.cbThick = (fontScale >= 0.98f) ? 16.0f : keel::round(keel::clamp(16.0f * fontScale, 10.0f, 16.0f));
    cm.cbGap = (fontScale >= 0.98f) ? 12.0f : keel::round(keel::clamp(12.0f * fontScale, 7.0f, 12.0f));
    cm.showColorbarTicks = flags.showTickLabels;
    cm.showColorbarLabel = flags.showColorbarLabel && flags.showAxisLabels && !ax.colorbarLabel.empty();

    keel::f64 xLo = 0.0, xHi = 1.0, yLo = 0.0, yHi = 1.0, y2Lo = 0.0, y2Hi = 1.0;
    ResolveInteractiveLimits(ax, interactiveStates, xLo, xHi, yLo, yHi, y2Lo, y2Hi);

    const bool drawTicks = ax.visible && flags.showTickLabels;
    const keel::f32 lblLineH = (canvas != nullptr)
        ? keel::max(cm.lblFs * 1.22f, canvas->GetLineHeight(cm.lblFs))
        : (cm.lblFs * 1.28f);
    const keel::f32 labelGap = keel::round(keel::clamp(4.5f * fontScale, 3.0f, 6.0f));
    const keel::f32 yAxisLabelW = (flags.showAxisLabels && ax.yLabelVisible && !ax.yLabel.empty())
        ? (labelGap + lblLineH)
        : 0.0f;
    const keel::f32 y2AxisLabelW = (flags.showAxisLabels && ax.y2LabelVisible && !ax.yLabel2.empty())
        ? (labelGap + lblLineH)
        : 0.0f;

    if (drawTicks && !ax.polar && !ax.is3D) {
        cm.maxYTickW = MeasureMaxYTickWidth(yLo, yHi, ax.yLog, estPlotH, cm.tickFs, canvas, ax.yTicks, ax.yTickLabels, cm.hasYSciExp);
        cm.xTickBandH = MeasureXTickBandHeight(xLo, xHi, ax.xLog, estPlotW, cm.tickFs, ax.xTickRot, canvas, ax.xTicks, ax.xTickLabels, cm.hasXSciExp);
        if (ax.yyEnabled) {
            bool y2SciDummy = false;
            cm.maxY2TickW = MeasureMaxYTickWidth(y2Lo, y2Hi, ax.y2Log, estPlotH, cm.tickFs, canvas, {}, {}, y2SciDummy);
        }
    } else {
        cm.maxYTickW = 0.0f;
        cm.maxY2TickW = 0.0f;
        cm.xTickBandH = cm.tickFs * 1.25f;
        cm.hasYSciExp = false;
        cm.hasXSciExp = false;
    }

    cm.hasColorbar = flags.allowColorbar && ax.colorbarVisible;
    const keel::StringRef cbLoc = ax.colorbarLocation;
    cm.colorbarHorizontal = cm.hasColorbar && (cbLoc == "northoutside" || cbLoc == "southoutside");
    if (cm.hasColorbar) {
        cm.maxCbTickW = cm.showColorbarTicks
            ? MeasureMaxCbTickWidth(ax, cm.colorbarHorizontal ? estPlotW : estPlotH, cm.cbFs, canvas)
            : 0.0f;
    }

    // Left need (outside outerSlot.x)
    if (tier == PlotLodTier::Sparkline || !ax.visible || !flags.showTickLabels) {
        cm.leftNeed = 4.0f;
    } else if (ax.polar) {
        cm.leftNeed = 18.0f * fontScale;
    } else if (ax.is3D) {
        cm.leftNeed = 26.0f * fontScale;
    } else {
        cm.leftNeed = keel::ceil(5.0f + cm.maxYTickW + yAxisLabelW + 3.0f);
    }

    // Right overflow (past outerSlot.Right())
    if (!ax.visible || !flags.showTickLabels) {
        cm.rightOverflow = 4.0f;
    } else if (ax.polar) {
        cm.rightOverflow = 18.0f * fontScale;
    } else if (ax.is3D) {
        cm.rightOverflow = 22.0f * fontScale;
    } else {
        cm.rightOverflow = keel::ceil(10.0f * fontScale);
        if (ax.yyEnabled) {
            cm.rightOverflow = keel::max(cm.rightOverflow, keel::ceil(5.0f + cm.maxY2TickW + y2AxisLabelW + 3.0f));
        }
    }

    // Top need (above outerSlot.y)
    cm.topNeed = (ax.polar && drawTicks) ? (16.0f * fontScale) : 4.0f;
    if (drawTicks && !ax.polar && !ax.is3D && cm.hasYSciExp) {
        cm.topNeed = keel::max(cm.topNeed, keel::ceil(cm.tickFs * 0.90f + 6.0f));
    }
    if (flags.showTitle && ax.titleVisible && !ax.title.empty()) {
        const keel::f32 tickTopClear = (drawTicks && !ax.polar && !ax.is3D)
            ? (cm.hasYSciExp ? (cm.tickFs * 0.90f + 6.0f) : (cm.tickFs * 0.65f))
            : 0.0f;
        const keel::f32 tNeed = (flags.showSubtitle && !ax.subtitle.empty())
            ? (cm.titleFs * 1.30f + cm.subFs * 1.20f + tickTopClear + 6.0f)
            : (cm.titleFs * 1.30f + tickTopClear + 5.0f);
        cm.topNeed = keel::max(cm.topNeed, keel::ceil(tNeed));
    }

    // Bottom need (below outerSlot.Bottom())
    if (!ax.visible || !flags.showTickLabels) {
        cm.botNeed = 4.0f;
    } else if (ax.polar) {
        cm.botNeed = 16.0f * fontScale;
    } else if (ax.is3D) {
        cm.botNeed = 22.0f * fontScale;
    } else {
        const bool hasVisXLabel = (flags.showAxisLabels && ax.xLabelVisible && !ax.xLabel.empty());
        cm.botNeed = keel::ceil(cm.xTickBandH + 5.0f);
        if (hasVisXLabel) {
            cm.botNeed += keel::ceil(cm.lblFs * 1.30f + 3.0f);
        } else if (cm.hasXSciExp) {
            cm.botNeed += keel::ceil(cm.tickFs * 0.90f + 4.0f);
        }
    }

    // Preserve pure axis ink extents (before colorbar/outside-legend outer slot carving)
    cm.axisLeftInk = cm.leftNeed;
    cm.axisRightInk = cm.rightOverflow;
    cm.axisTopInk = cm.topNeed;
    cm.axisBotInk = cm.botNeed;

    // Colorbar carve (inside outerSlot) and outer tick/label overflow
    if (cm.hasColorbar) {
        if (cm.colorbarHorizontal) {
            cm.cbLabelExtra = (cm.showColorbarTicks ? (cm.cbFs + 6.0f) : 2.0f) +
                              (cm.showColorbarLabel ? (cm.cbFs * 1.35f + 4.0f) : 0.0f);
            if (cbLoc == "northoutside") {
                cm.cbInnerGap = keel::max(6.0f, cm.axisTopInk + 2.0f);
                cm.barCarveT = cm.cbInnerGap + cm.cbThick;
                cm.topNeed = keel::ceil(cm.cbLabelExtra);
            } else {
                cm.cbInnerGap = (!ax.visible || !flags.showTickLabels)
                    ? 6.0f
                    : keel::ceil(cm.axisBotInk + 3.0f);
                cm.barCarveB = cm.cbInnerGap + cm.cbThick;
                cm.botNeed = keel::ceil(cm.cbLabelExtra);
            }
        } else if (cbLoc == "westoutside") {
            const keel::f32 cbLblFs = cm.cbFs * 1.05f;
            const keel::f32 cbLblLineH = (canvas != nullptr)
                ? keel::max(cbLblFs * 1.22f, canvas->GetLineHeight(cbLblFs))
                : (cbLblFs * 1.28f);
            cm.cbLabelExtra = (cm.showColorbarTicks ? (5.0f + cm.maxCbTickW) : 2.0f) +
                              (cm.showColorbarLabel ? (4.0f + cbLblLineH + 3.0f) : 3.0f);
            cm.cbInnerGap = (!ax.visible || !flags.showTickLabels)
                ? 8.0f
                : keel::ceil(5.0f + cm.maxYTickW + yAxisLabelW + 6.0f);
            cm.barCarveL = cm.cbInnerGap + cm.cbThick;
            cm.leftNeed = keel::ceil(cm.cbLabelExtra);
        } else {
            // eastoutside (default)
            const keel::f32 cbLblFs = cm.cbFs * 1.05f;
            const keel::f32 cbLblLineH = (canvas != nullptr)
                ? keel::max(cbLblFs * 1.22f, canvas->GetLineHeight(cbLblFs))
                : (cbLblFs * 1.28f);
            cm.cbLabelExtra = (cm.showColorbarTicks ? (5.0f + cm.maxCbTickW) : 2.0f) +
                              (cm.showColorbarLabel ? (4.0f + cbLblLineH + 3.0f) : 3.0f);
            cm.cbInnerGap = ax.yyEnabled
                ? ((!flags.showTickLabels) ? 8.0f : keel::ceil(5.0f + cm.maxY2TickW + y2AxisLabelW + 4.0f))
                : cm.cbGap;
            cm.barCarveR = cm.cbInnerGap + cm.cbThick;
            cm.rightOverflow = keel::max(cm.rightOverflow, keel::ceil(cm.cbLabelExtra));
        }
    }

    // Outside legend carve (inside outerSlot, outside any same-side colorbar and its labels)
    const keel::StringRef legLoc = ax.legendLocation;
    const bool isOutsideLeg = (legLoc == "eastoutside" || legLoc == "westoutside" ||
                               legLoc == "northoutside" || legLoc == "southoutside");
    if (flags.allowLegend && ax.legendVisible && !ax.legendEntries.empty() && isOutsideLeg) {
        const keel::f32 rowH = keel::ceil(cm.legFs * 1.55f);
        keel::f32 maxTxtW = 18.0f;
        for (keel::usize k = 0u; k < ax.legendEntries.size(); ++k) {
            maxTxtW = keel::max(maxTxtW, TextUtil::MeasureWidth(ax.legendEntries[k].label, cm.legFs, canvas));
        }
        cm.legW = keel::round(keel::min(keel::max(44.0f, estPlotW * 0.58f), maxTxtW + 42.0f));
        cm.legH = keel::round(keel::min(keel::max(22.0f, estPlotH * 0.85f), keel::as<keel::f32>(ax.legendEntries.size()) * rowH + 10.0f));
        cm.hasOutsideLegend = true;
        if (legLoc == "eastoutside") {
            const bool hasEastCb = cm.hasColorbar && !cm.colorbarHorizontal && cbLoc != "westoutside";
            const keel::f32 gapAfterBarOrPlot = hasEastCb
                ? (cm.barCarveR + cm.cbLabelExtra + 6.0f)
                : (ax.yyEnabled && drawTicks ? keel::ceil(5.0f + cm.maxY2TickW + y2AxisLabelW + 6.0f) : 10.0f);
            cm.legCarveR = gapAfterBarOrPlot + cm.legW;
            cm.rightOverflow = 4.0f;
        } else if (legLoc == "westoutside") {
            const bool hasWestCb = cm.hasColorbar && !cm.colorbarHorizontal && cbLoc == "westoutside";
            const keel::f32 gapBeforeBarOrPlot = hasWestCb
                ? (cm.barCarveL + cm.cbLabelExtra + 6.0f)
                : ((!ax.visible || !flags.showTickLabels) ? 8.0f : keel::ceil(cm.axisLeftInk + 4.0f));
            cm.legCarveL = gapBeforeBarOrPlot + cm.legW;
            cm.leftNeed = 4.0f;
        } else if (legLoc == "northoutside") {
            const bool hasNorthCb = cm.hasColorbar && cm.colorbarHorizontal && cbLoc == "northoutside";
            const keel::f32 gapAboveBarOrPlot = hasNorthCb
                ? (cm.barCarveT + cm.cbLabelExtra + 6.0f)
                : keel::ceil(cm.axisTopInk + 4.0f);
            cm.legCarveT = gapAboveBarOrPlot + cm.legH;
            cm.topNeed = 4.0f;
        } else {
            const bool hasSouthCb = cm.hasColorbar && cm.colorbarHorizontal && cbLoc == "southoutside";
            const keel::f32 gapBelowBarOrPlot = hasSouthCb
                ? (cm.barCarveB + cm.cbLabelExtra + 6.0f)
                : ((!ax.visible || !flags.showTickLabels) ? 8.0f : keel::ceil(cm.axisBotInk + 4.0f));
            cm.legCarveB = gapBelowBarOrPlot + cm.legH;
            cm.botNeed = 4.0f;
        }
    }

    return cm;
}

void ApplyAspectFit(
    Rect& plotR,
    const AxesSceneView& ax,
    keel::f64 xLo,
    keel::f64 xHi,
    keel::f64 yLo,
    keel::f64 yHi
) noexcept {
    if (ax.polar) {
        const keel::f32 side = keel::min(plotR.w, plotR.h);
        plotR = Rect(
            plotR.x + (plotR.w - side) * 0.5f,
            plotR.y + (plotR.h - side) * 0.5f,
            side,
            side
        );
    } else if (!ax.is3D && ax.hasDataAspect && (xHi > xLo) && (yHi > yLo) && ax.darX > 0.0 && ax.darY > 0.0) {
        const keel::f64 desiredRatio = ((xHi - xLo) / ax.darX) / ((yHi - yLo) / ax.darY);
        if (keel::is_finite(desiredRatio) && desiredRatio > 1e-4 && desiredRatio < 1e4) {
            const keel::f32 curRatio = plotR.w / keel::max(1.0f, plotR.h);
            const keel::f32 r = keel::as<keel::f32>(desiredRatio);
            if (curRatio > r) {
                const keel::f32 nw = plotR.h * r;
                plotR.x += (plotR.w - nw) * 0.5f;
                plotR.w = nw;
            } else {
                const keel::f32 nh = plotR.w / r;
                plotR.y += (plotR.h - nh) * 0.5f;
                plotR.h = nh;
            }
        }
    } else if (!ax.is3D && ax.hasPba && ax.pbaX > 0.0 && ax.pbaY > 0.0) {
        const keel::f32 r = keel::as<keel::f32>(ax.pbaX / ax.pbaY);
        const keel::f32 curRatio = plotR.w / keel::max(1.0f, plotR.h);
        if (curRatio > r) {
            const keel::f32 nw = plotR.h * r;
            plotR.x += (plotR.w - nw) * 0.5f;
            plotR.w = nw;
        } else {
            const keel::f32 nh = plotR.w / r;
            plotR.y += (plotR.h - nh) * 0.5f;
            plotR.h = nh;
        }
    }
}

void PlaceLegend(
    const AxesSceneView& ax,
    const AxisChromeMetrics& cm,
    ResolvedAxesBox& box,
    const Rect& clampBounds,
    keel::f32 eastCbSpan,
    keel::f32 westCbSpan,
    keel::f32 northCbSpan,
    keel::f32 southCbSpan,
    keel::f64 xLo,
    keel::f64 xHi,
    keel::f64 yLo,
    keel::f64 yHi,
    keel::f32 fontScale,
    bool allowLegend,
    ICanvas* canvas
) {
    if (!allowLegend || !ax.legendVisible || ax.legendEntries.empty()) {
        box.hasLegend = false;
        box.legendRect = {};
        return;
    }

    const keel::StringRef loc = ax.legendLocation;
    const bool isOutside = (loc == "eastoutside" || loc == "westoutside" ||
                            loc == "northoutside" || loc == "southoutside");
    if (isOutside && !cm.hasOutsideLegend) {
        box.hasLegend = false;
        box.legendRect = {};
        return;
    }

    const keel::f32 fs = box.legendFontSize;
    const keel::f32 rowH = keel::ceil(fs * 1.55f);
    keel::f32 legW = cm.legW;
    keel::f32 legH = cm.legH;
    if (!isOutside) {
        keel::f32 maxTxtW = 18.0f;
        for (keel::usize k = 0u; k < ax.legendEntries.size(); ++k) {
            maxTxtW = keel::max(maxTxtW, TextUtil::MeasureWidth(ax.legendEntries[k].label, fs, canvas));
        }
        legW = keel::min(box.plotRect.w * 0.7f, maxTxtW + 42.0f);
        legH = keel::min(
            box.plotRect.h * 0.85f,
            keel::as<keel::f32>(ax.legendEntries.size()) * rowH + 10.0f
        );
        if ((box.plotRect.w < 80.0f || box.plotRect.h < 56.0f) &&
            (legW * legH > box.plotRect.w * box.plotRect.h * 0.42f)) {
            box.hasLegend = false;
            box.legendRect = {};
            return;
        }
    }

    const keel::f32 pad = 8.0f * fontScale;
    keel::f32 lx = box.plotRect.Right() - legW - pad;
    keel::f32 ly = box.plotRect.y + pad;

    if (loc == "eastoutside") {
        const keel::f32 eastOff = (eastCbSpan > 0.0f)
            ? (eastCbSpan + 6.0f)
            : (ax.yyEnabled && box.showTickLabels ? cm.axisRightInk + 4.0f : 10.0f);
        lx = keel::min(clampBounds.Right() - legW - 2.0f, box.plotRect.Right() + eastOff);
        ly = box.plotRect.y + (box.plotRect.h - legH) * 0.5f;
    } else if (loc == "westoutside") {
        const keel::f32 westOff = (westCbSpan > 0.0f)
            ? (westCbSpan + 6.0f)
            : ((!ax.visible || !box.showTickLabels) ? 8.0f : cm.axisLeftInk + 4.0f);
        lx = keel::max(clampBounds.x + 2.0f, box.plotRect.x - westOff - legW);
        ly = box.plotRect.y + (box.plotRect.h - legH) * 0.5f;
    } else if (loc == "southoutside") {
        const keel::f32 southOff = (southCbSpan > 0.0f)
            ? (southCbSpan + 6.0f)
            : ((!ax.visible || !box.showTickLabels) ? 8.0f : cm.axisBotInk + 4.0f);
        lx = box.plotRect.x + (box.plotRect.w - legW) * 0.5f;
        ly = keel::min(clampBounds.Bottom() - legH - 2.0f, box.plotRect.Bottom() + southOff);
    } else if (loc == "northoutside") {
        const keel::f32 northOff = (northCbSpan > 0.0f)
            ? (northCbSpan + 6.0f)
            : (cm.axisTopInk + 4.0f);
        lx = box.plotRect.x + (box.plotRect.w - legW) * 0.5f;
        ly = keel::max(clampBounds.y + 2.0f, box.plotRect.y - northOff - legH);
    } else if (loc == "best" && !ax.polar && !ax.is3D) {
        const Rect cands[4] = {
            Rect(box.plotRect.Right() - legW - pad, box.plotRect.y + pad, legW, legH),
            Rect(box.plotRect.x + pad, box.plotRect.y + pad, legW, legH),
            Rect(box.plotRect.Right() - legW - pad, box.plotRect.Bottom() - legH - pad, legW, legH),
            Rect(box.plotRect.x + pad, box.plotRect.Bottom() - legH - pad, legW, legH),
        };
        keel::f64 effXLo = xLo, effXHi = xHi, effYLo = yLo, effYHi = yHi;
        if (!(effXHi > effXLo)) { effXLo = 0.0; effXHi = 1.0; }
        if (!(effYHi > effYLo)) { effYLo = 0.0; effYHi = 1.0; }
        keel::usize bestIdx = 0u;
        keel::usize bestScore = keel::kInvalidIndex;
        for (keel::usize ci = 0u; ci < 4u; ++ci) {
            const Rect cr = cands[ci];
            keel::usize score = 0u;
            for (keel::usize si = 0u; si < ax.series.size(); ++si) {
                const SeriesSceneView& s = ax.series[si];
                if (!s.visible || s.kind == ChartKind::ImageIndexed || s.kind == ChartKind::ImageRgb) continue;
                const keel::usize n = keel::min(s.x.size(), s.y.size());
                if (n == 0u) continue;
                const keel::usize stride = keel::max<keel::usize>(1u, n / 128u);
                for (keel::usize pi = 0u; pi < n; pi += stride) {
                    const keel::f64 dx = s.x[pi];
                    const keel::f64 dy = s.y[pi];
                    if (!keel::is_finite(dx) || !keel::is_finite(dy)) continue;
                    keel::f64 tx = (dx - effXLo) / (effXHi - effXLo);
                    keel::f64 ty = (dy - effYLo) / (effYHi - effYLo);
                    if (ax.xReverse) tx = 1.0 - tx;
                    if (ax.yReverse) ty = 1.0 - ty;
                    const keel::f32 sx = box.plotRect.x + keel::as<keel::f32>(tx) * box.plotRect.w;
                    const keel::f32 sy = box.plotRect.Bottom() - keel::as<keel::f32>(ty) * box.plotRect.h;
                    if (cr.Contains(Vec2(sx, sy))) ++score;
                }
            }
            if (score < bestScore) {
                bestScore = score;
                bestIdx = ci;
            }
        }
        lx = cands[bestIdx].x;
        ly = cands[bestIdx].y;
    } else {
        if (loc.contains("west")) {
            lx = box.plotRect.x + pad;
        } else if (!loc.contains("east")) {
            lx = box.plotRect.x + (box.plotRect.w - legW) * 0.5f;
        }
        if (loc.contains("south")) {
            ly = box.plotRect.Bottom() - legH - pad;
        } else if (!loc.contains("north")) {
            ly = box.plotRect.y + (box.plotRect.h - legH) * 0.5f;
        }
    }
    if (isOutside) {
        lx = keel::clamp(lx, clampBounds.x + 2.0f, keel::max(clampBounds.x + 2.0f, clampBounds.Right() - 2.0f - legW));
        ly = keel::clamp(ly, clampBounds.y + 2.0f, keel::max(clampBounds.y + 2.0f, clampBounds.Bottom() - 2.0f - legH));
    }
    box.hasLegend = true;
    box.legendRect = Rect(keel::round(lx), keel::round(ly), keel::round(legW), keel::round(legH));
}

void PlaceColorbarFromPlotRect(
    const AxesSceneView& ax,
    const AxisChromeMetrics& cm,
    const Rect& work,
    ResolvedAxesBox& box
) noexcept {
    if (!box.hasColorbar) {
        box.colorbarRect = {};
        return;
    }
    const keel::StringRef loc = ax.colorbarLocation;
    if (box.colorbarHorizontal) {
        if (loc == "northoutside") {
            box.colorbarRect = Rect(
                box.plotRect.x,
                keel::max(work.y + 2.0f, box.plotRect.y - cm.cbThick - cm.cbInnerGap),
                box.plotRect.w,
                cm.cbThick
            );
        } else {
            box.colorbarRect = Rect(
                box.plotRect.x,
                box.plotRect.Bottom() + cm.cbInnerGap,
                box.plotRect.w,
                cm.cbThick
            );
        }
    } else if (loc == "westoutside") {
        box.colorbarRect = Rect(
            keel::max(work.x + 2.0f, box.plotRect.x - cm.cbInnerGap - cm.cbThick),
            box.plotRect.y,
            cm.cbThick,
            box.plotRect.h
        );
    } else {
        box.colorbarRect = Rect(
            box.plotRect.Right() + cm.cbInnerGap,
            box.plotRect.y,
            cm.cbThick,
            box.plotRect.h
        );
    }
}

void ComputeCardRect(
    const AxesSceneView& ax,
    const AxisChromeMetrics& cm,
    const Rect& clampBounds,
    ResolvedAxesBox& box,
    ICanvas* canvas
) {
    keel::f32 cardL = box.plotRect.x;
    keel::f32 cardT = box.plotRect.y;
    keel::f32 cardR = box.plotRect.Right();
    keel::f32 cardB = box.plotRect.Bottom();

    const bool hasT = box.showTitle && ax.titleVisible && !ax.title.empty();
    const bool hasSub = hasT && box.showSubtitle && !ax.subtitle.empty();
    if (ax.visible && box.showTickLabels) {
        cardT = keel::min(cardT, box.plotRect.y - cm.axisTopInk + 2.0f);
        cardL = keel::min(cardL, box.plotRect.x - cm.axisLeftInk + 2.0f);
        cardR = keel::max(cardR, box.plotRect.Right() + cm.axisRightInk - 2.0f);
        cardB = keel::max(cardB, box.plotRect.Bottom() + cm.axisBotInk - 2.0f);
    } else if (hasT || hasSub) {
        cardT = keel::min(cardT, box.plotRect.y - cm.axisTopInk + 2.0f);
    }

    if (hasT || hasSub) {
        const keel::f32 titleW = hasT ? TextUtil::MeasureWidth(ax.title, box.titleFontSize, canvas) : 0.0f;
        const keel::f32 subW = hasSub ? TextUtil::MeasureWidth(ax.subtitle, box.subtitleFontSize, canvas) : 0.0f;
        const keel::f32 maxSpanW = (box.maxTitleWidth > 4.0f) ? box.maxTitleWidth : keel::max(box.outerRect.w, box.plotRect.w);
        const keel::f32 spanW = keel::min(maxSpanW, keel::max(box.plotRect.w, keel::max(titleW, subW) + 8.0f));
        const keel::f32 cx = box.plotRect.Center().x;
        cardL = keel::min(cardL, cx - spanW * 0.5f);
        cardR = keel::max(cardR, cx + spanW * 0.5f);
    }

    if (box.hasColorbar) {
        keel::f32 cbL = box.colorbarRect.x;
        keel::f32 cbT = box.colorbarRect.y;
        keel::f32 cbR = box.colorbarRect.Right();
        keel::f32 cbB = box.colorbarRect.Bottom();
        if (box.colorbarHorizontal) {
            if (ax.colorbarLocation == "northoutside") cbT -= cm.cbLabelExtra;
            else cbB += cm.cbLabelExtra;
        } else if (ax.colorbarLocation == "westoutside") {
            cbL -= cm.cbLabelExtra;
        } else {
            cbR += cm.cbLabelExtra;
        }
        cardL = keel::min(cardL, cbL);
        cardT = keel::min(cardT, cbT);
        cardR = keel::max(cardR, cbR);
        cardB = keel::max(cardB, cbB);
    }
    if (box.hasLegend) {
        cardL = keel::min(cardL, box.legendRect.x);
        cardT = keel::min(cardT, box.legendRect.y);
        cardR = keel::max(cardR, box.legendRect.Right());
        cardB = keel::max(cardB, box.legendRect.Bottom());
    }

    const keel::f32 cardPad = (box.showTickLabels ? 4.0f : 2.0f);
    const keel::f32 minX = clampBounds.x + 1.0f;
    const keel::f32 maxX = clampBounds.Right() - 1.0f;
    const keel::f32 minY = clampBounds.y + 1.0f;
    const keel::f32 maxY = clampBounds.Bottom() - 1.0f;
    cardL = keel::round(keel::clamp(cardL - cardPad, minX, maxX));
    cardT = keel::round(keel::clamp(cardT - cardPad, minY, maxY));
    cardR = keel::round(keel::clamp(cardR + cardPad, cardL, maxX));
    cardB = keel::round(keel::clamp(cardB + cardPad, cardT, maxY));
    box.cardRect = Rect(cardL, cardT, keel::max(4.0f, cardR - cardL), keel::max(4.0f, cardB - cardT));
}

[[nodiscard]] bool HasManualAspectConstraint(const AxesSceneView& ax) noexcept {
    if (ax.polar || ax.is3D) return true;
    if (ax.hasDataAspect && ax.darX > 0.0 && ax.darY > 0.0) return true;
    if (ax.hasPba && ax.pbaX > 0.0 && ax.pbaY > 0.0) return true;
    return false;
}

void ApplyMetricsToBox(ResolvedAxesBox& box, const AxisChromeMetrics& cm, LodFlags flags) noexcept {
    box.tickFontSize = cm.tickFs;
    box.labelFontSize = cm.lblFs;
    box.titleFontSize = cm.titleFs;
    box.subtitleFontSize = cm.subFs;
    box.colorbarFontSize = cm.cbFs;
    box.legendFontSize = cm.legFs;
    box.xTickBandHeight = cm.xTickBandH;
    box.hasColorbar = cm.hasColorbar;
    box.colorbarHorizontal = cm.colorbarHorizontal;
    box.showTitle = flags.showTitle;
    box.showSubtitle = flags.showSubtitle;
    box.showAxisLabels = flags.showAxisLabels;
    box.showTickLabels = flags.showTickLabels;
    box.showColorbarTicks = cm.showColorbarTicks;
    box.showColorbarLabel = cm.showColorbarLabel;
}

void ComputeGridLayout(
    const FigureSceneView& fig,
    const SubplotGrid& grid,
    keel::ArrayRef<AxesInteractiveState> interactiveStates,
    const Rect& work,
    ICanvas* canvas,
    keel::Array<ResolvedAxesBox>& outBoxes
) {
    const keel::usize nAxes = fig.axes.size();
    const keel::usize C = grid.numCols;
    const keel::usize R = grid.numRows;
    const keel::f32 rawCellW = work.w / keel::as<keel::f32>(C);
    const keel::f32 rawCellH = work.h / keel::as<keel::f32>(R);

    PlotLodTier chosenTier = PlotLodTier::Sparkline;
    keel::f32 chosenFontScale = 0.70f;
    keel::Array<AxisChromeMetrics> chosenMetrics;
    keel::Array<keel::f32> colLeftPad, colRightOverflow, colGutter;
    keel::Array<keel::f32> rowTopPad, rowBotPad, rowGutter;
    keel::f32 outerLeft = 0.0f, outerRight = 0.0f, outerTop = 0.0f, outerBot = 0.0f;
    keel::f32 colInterGap = 6.0f, rowInterGap = 6.0f;
    keel::f32 colSlotW = rawCellW, rowSlotH = rawCellH;

    for (keel::u8 ti = 0u; ti <= 3u; ++ti) {
        const PlotLodTier tier = keel::from_underlying<PlotLodTier>(ti);
        const keel::f32 minScale = (tier == PlotLodTier::Full) ? 0.74f : 0.70f;
        const keel::f32 fontScale = keel::clamp(
            keel::min(rawCellW / 270.0f, rawCellH / 205.0f),
            minScale,
            1.0f
        );
        keel::Array<keel::f32> estW;
        keel::Array<keel::f32> estH;
        estW.resize(nAxes, keel::max(28.0f, rawCellW * 0.68f));
        estH.resize(nAxes, keel::max(28.0f, rawCellH * 0.68f));

        const keel::f32 outerPadX = (tier == PlotLodTier::Sparkline) ? 3.0f : keel::round(5.0f * fontScale);
        const keel::f32 outerPadY = (tier == PlotLodTier::Sparkline) ? 3.0f : keel::round(4.0f * fontScale);
        const keel::f32 cGap = (tier == PlotLodTier::Sparkline) ? 6.0f : keel::round(10.0f * fontScale);
        const keel::f32 rGap = (tier == PlotLodTier::Sparkline) ? 6.0f : keel::round(8.0f * fontScale);

        keel::Array<AxisChromeMetrics> metrics;
        keel::f32 oLeft = 0.0f, oRight = 0.0f, oTop = 0.0f, oBot = 0.0f;
        keel::f32 availW = 0.0f, availH = 0.0f, cW = 0.0f, rH = 0.0f;
        keel::f32 minInnerW = 1.0e9f, minInnerH = 1.0e9f;

        for (keel::u32 pass = 0u; pass < 2u; ++pass) {
            metrics.clear();
            metrics.reserve(nAxes);
            colLeftPad.clear(); colLeftPad.resize(C, 4.0f);
            colRightOverflow.clear(); colRightOverflow.resize(C, 4.0f);
            rowTopPad.clear(); rowTopPad.resize(R, 4.0f);
            rowBotPad.clear(); rowBotPad.resize(R, 4.0f);

            for (keel::usize i = 0u; i < nAxes; ++i) {
                const GridAxisCell& cell = grid.cells[i];
                AxisChromeMetrics cm = ComputeAxisChromeMetrics(
                    fig.axes[i], tier, fontScale, estH[i], estW[i], interactiveStates, canvas
                );
                colLeftPad[cell.c0] = keel::max(colLeftPad[cell.c0], cm.leftNeed);
                colRightOverflow[cell.c1] = keel::max(colRightOverflow[cell.c1], cm.rightOverflow);
                rowTopPad[cell.r0] = keel::max(rowTopPad[cell.r0], cm.topNeed);
                rowBotPad[cell.r1] = keel::max(rowBotPad[cell.r1], cm.botNeed);
                metrics.push_back(cm);
            }

            oLeft = colLeftPad[0u] + outerPadX;
            oRight = colRightOverflow[C - 1u] + outerPadX;
            oTop = rowTopPad[0u] + outerPadY;
            oBot = rowBotPad[R - 1u] + outerPadY;

            colGutter.clear();
            keel::f32 sumColGutter = 0.0f;
            for (keel::usize c = 0u; c + 1u < C; ++c) {
                const keel::f32 g = colRightOverflow[c] + cGap + colLeftPad[c + 1u];
                colGutter.push_back(g);
                sumColGutter += g;
            }
            rowGutter.clear();
            keel::f32 sumRowGutter = 0.0f;
            for (keel::usize r = 0u; r + 1u < R; ++r) {
                const keel::f32 g = rowBotPad[r] + rGap + rowTopPad[r + 1u];
                rowGutter.push_back(g);
                sumRowGutter += g;
            }

            availW = work.w - oLeft - sumColGutter - oRight;
            availH = work.h - oTop - sumRowGutter - oBot;
            cW = availW / keel::as<keel::f32>(C);
            rH = availH / keel::as<keel::f32>(R);

            minInnerW = 1.0e9f;
            minInnerH = 1.0e9f;
            keel::Array<keel::f32> pCarveL, pCarveR, pCarveT, pCarveB;
            pCarveL.resize(nAxes, 0.0f);
            pCarveR.resize(nAxes, 0.0f);
            pCarveT.resize(nAxes, 0.0f);
            pCarveB.resize(nAxes, 0.0f);
            for (keel::usize i = 0u; i < nAxes; ++i) {
                const AxesSceneView& ax = fig.axes[i];
                const AxisChromeMetrics& cm = metrics[i];
                keel::f32 cL = cm.barCarveL;
                keel::f32 cR = cm.barCarveR;
                keel::f32 cT = cm.barCarveT;
                keel::f32 cB = cm.barCarveB;
                if (cm.hasOutsideLegend) {
                    cL += (cm.hasColorbar && !cm.colorbarHorizontal && ax.colorbarLocation == "westoutside")
                        ? keel::max(0.0f, cm.legCarveL - cm.barCarveL) : cm.legCarveL;
                    cR += (cm.hasColorbar && !cm.colorbarHorizontal && ax.colorbarLocation != "westoutside")
                        ? keel::max(0.0f, cm.legCarveR - cm.barCarveR) : cm.legCarveR;
                    cT += (cm.hasColorbar && cm.colorbarHorizontal && ax.colorbarLocation == "northoutside")
                        ? keel::max(0.0f, cm.legCarveT - cm.barCarveT) : cm.legCarveT;
                    cB += (cm.hasColorbar && cm.colorbarHorizontal && ax.colorbarLocation != "northoutside")
                        ? keel::max(0.0f, cm.legCarveB - cm.barCarveB) : cm.legCarveB;
                }
                pCarveL[i] = cL;
                pCarveR[i] = cR;
                pCarveT[i] = cT;
                pCarveB[i] = cB;
            }
            for (keel::usize i = 0u; i < nAxes; ++i) {
                const AxesSceneView& ax = fig.axes[i];
                const GridAxisCell& cell = grid.cells[i];
                keel::f32 spanW = keel::as<keel::f32>(cell.c1 - cell.c0 + 1u) * cW;
                for (keel::usize c = cell.c0; c < cell.c1; ++c) spanW += colGutter[c];
                keel::f32 spanH = keel::as<keel::f32>(cell.r1 - cell.r0 + 1u) * rH;
                for (keel::usize r = cell.r0; r < cell.r1; ++r) spanH += rowGutter[r];
                keel::f32 effL = pCarveL[i];
                keel::f32 effR = pCarveR[i];
                keel::f32 effT = pCarveT[i];
                keel::f32 effB = pCarveB[i];
                if (ax.visible && !HasManualAspectConstraint(ax) && ax.linkGroupId >= 0) {
                    if (ax.linkX) {
                        keel::f32 maxL = effL;
                        keel::f32 maxR = effR;
                        for (keel::usize j = 0u; j < nAxes; ++j) {
                            const AxesSceneView& other = fig.axes[j];
                            if (other.visible && !HasManualAspectConstraint(other) &&
                                other.linkGroupId == ax.linkGroupId && other.linkX &&
                                grid.cells[j].c0 == cell.c0 && grid.cells[j].c1 == cell.c1) {
                                maxL = keel::max(maxL, pCarveL[j]);
                                maxR = keel::max(maxR, pCarveR[j]);
                            }
                        }
                        if (spanW - maxL - maxR >= 20.0f) {
                            effL = maxL;
                            effR = maxR;
                        }
                    }
                    if (ax.linkY) {
                        keel::f32 maxT = effT;
                        keel::f32 maxB = effB;
                        for (keel::usize j = 0u; j < nAxes; ++j) {
                            const AxesSceneView& other = fig.axes[j];
                            if (other.visible && !HasManualAspectConstraint(other) &&
                                other.linkGroupId == ax.linkGroupId && other.linkY &&
                                grid.cells[j].r0 == cell.r0 && grid.cells[j].r1 == cell.r1) {
                                maxT = keel::max(maxT, pCarveT[j]);
                                maxB = keel::max(maxB, pCarveB[j]);
                            }
                        }
                        if (spanH - maxT - maxB >= 20.0f) {
                            effT = maxT;
                            effB = maxB;
                        }
                    }
                }
                const keel::f32 innerWi = spanW - effL - effR;
                const keel::f32 innerHi = spanH - effT - effB;
                minInnerW = keel::min(minInnerW, innerWi);
                minInnerH = keel::min(minInnerH, innerHi);
                estW[i] = keel::max(24.0f, innerWi);
                estH[i] = keel::max(24.0f, innerHi);
            }
        }

        bool feasible = true;
        if (tier == PlotLodTier::Full) {
            feasible = (minInnerW >= 92.0f && minInnerH >= 58.0f &&
                        availW >= 0.50f * work.w && availH >= 0.52f * work.h);
        } else if (tier == PlotLodTier::NoAxisLabels) {
            feasible = (minInnerW >= 62.0f && minInnerH >= 42.0f &&
                        availW >= 0.46f * work.w && availH >= 0.46f * work.h);
        } else if (tier == PlotLodTier::NoOutsideAux) {
            feasible = (minInnerW >= 44.0f && minInnerH >= 32.0f &&
                        availW >= 0.42f * work.w && availH >= 0.42f * work.h);
        }

        chosenTier = tier;
        chosenFontScale = fontScale;
        chosenMetrics = keel::move(metrics);
        outerLeft = oLeft;
        outerRight = oRight;
        outerTop = oTop;
        outerBot = oBot;
        colInterGap = cGap;
        rowInterGap = rGap;
        colSlotW = keel::max(16.0f, cW);
        rowSlotH = keel::max(16.0f, rH);
        if (feasible) {
            break;
        }
    }

    // Track coordinates & disjoint cellBoundRect splits
    keel::Array<keel::f32> colX;
    colX.resize(C, work.x + outerLeft);
    for (keel::usize c = 1u; c < C; ++c) {
        colX[c] = colX[c - 1u] + colSlotW + colGutter[c - 1u];
    }
    keel::Array<keel::f32> rowY;
    rowY.resize(R, work.y + outerTop);
    for (keel::usize r = 1u; r < R; ++r) {
        rowY[r] = rowY[r - 1u] + rowSlotH + rowGutter[r - 1u];
    }

    keel::Array<keel::f32> splitX;
    splitX.resize(C + 1u, work.x + 1.0f);
    splitX[0u] = work.x + 1.0f;
    splitX[C] = work.Right() - 1.0f;
    for (keel::usize c = 1u; c < C; ++c) {
        splitX[c] = colX[c - 1u] + colSlotW + colRightOverflow[c - 1u] + 0.5f * colInterGap;
    }

    keel::Array<keel::f32> splitY;
    splitY.resize(R + 1u, work.y + 1.0f);
    splitY[0u] = work.y + 1.0f;
    splitY[R] = work.Bottom() - 1.0f;
    for (keel::usize r = 1u; r < R; ++r) {
        splitY[r] = rowY[r - 1u] + rowSlotH + rowBotPad[r - 1u] + 0.5f * rowInterGap;
    }

    const LodFlags flags = FlagsForTier(chosenTier);
    keel::Array<Rect> outerSlots;
    keel::Array<Rect> cellBounds;
    keel::Array<keel::f32> carveL, carveR, carveT, carveB;
    keel::Array<keel::f32> eastSpans, westSpans, northSpans, southSpans;
    keel::Array<bool> barActive;
    outerSlots.resize(nAxes);
    cellBounds.resize(nAxes);
    carveL.resize(nAxes, 0.0f);
    carveR.resize(nAxes, 0.0f);
    carveT.resize(nAxes, 0.0f);
    carveB.resize(nAxes, 0.0f);
    eastSpans.resize(nAxes, 0.0f);
    westSpans.resize(nAxes, 0.0f);
    northSpans.resize(nAxes, 0.0f);
    southSpans.resize(nAxes, 0.0f);
    barActive.resize(nAxes, false);

    for (keel::usize i = 0u; i < nAxes; ++i) {
        const AxesSceneView& ax = fig.axes[i];
        const GridAxisCell& cell = grid.cells[i];
        AxisChromeMetrics& cm = chosenMetrics[i];

        const Rect outerSlot(
            colX[cell.c0],
            rowY[cell.r0],
            keel::max(16.0f, (colX[cell.c1] + colSlotW) - colX[cell.c0]),
            keel::max(16.0f, (rowY[cell.r1] + rowSlotH) - rowY[cell.r0])
        );
        outerSlots[i] = outerSlot;
        cellBounds[i] = Rect(
            splitX[cell.c0],
            splitY[cell.r0],
            keel::max(8.0f, splitX[cell.c1 + 1u] - splitX[cell.c0]),
            keel::max(8.0f, splitY[cell.r1 + 1u] - splitY[cell.r0])
        );

        keel::f32 cL = 0.0f, cR = 0.0f, cT = 0.0f, cB = 0.0f;
        if (cm.hasColorbar) {
            const keel::f32 availBarW = outerSlot.w - cm.barCarveL - cm.barCarveR;
            const keel::f32 availBarH = outerSlot.h - cm.barCarveT - cm.barCarveB;
            if (availBarW >= 16.0f && availBarH >= 16.0f) {
                cL += cm.barCarveL;
                cR += cm.barCarveR;
                cT += cm.barCarveT;
                cB += cm.barCarveB;
                barActive[i] = true;
            } else {
                cm.hasColorbar = false;
            }
        }
        if (cm.hasOutsideLegend) {
            const keel::f32 legCarveOnlyL = (cm.hasColorbar && !cm.colorbarHorizontal && ax.colorbarLocation == "westoutside")
                ? keel::max(0.0f, cm.legCarveL - cm.barCarveL) : cm.legCarveL;
            const keel::f32 legCarveOnlyR = (cm.hasColorbar && !cm.colorbarHorizontal && ax.colorbarLocation != "westoutside")
                ? keel::max(0.0f, cm.legCarveR - cm.barCarveR) : cm.legCarveR;
            const keel::f32 legCarveOnlyT = (cm.hasColorbar && cm.colorbarHorizontal && ax.colorbarLocation == "northoutside")
                ? keel::max(0.0f, cm.legCarveT - cm.barCarveT) : cm.legCarveT;
            const keel::f32 legCarveOnlyB = (cm.hasColorbar && cm.colorbarHorizontal && ax.colorbarLocation != "northoutside")
                ? keel::max(0.0f, cm.legCarveB - cm.barCarveB) : cm.legCarveB;
            const keel::f32 availLegW = (outerSlot.w - cL - cR) - legCarveOnlyL - legCarveOnlyR;
            const keel::f32 availLegH = (outerSlot.h - cT - cB) - legCarveOnlyT - legCarveOnlyB;
            if (availLegW >= 20.0f && availLegH >= 20.0f) {
                cL += legCarveOnlyL;
                cR += legCarveOnlyR;
                cT += legCarveOnlyT;
                cB += legCarveOnlyB;
            } else {
                cm.hasOutsideLegend = false;
            }
        }
        carveL[i] = cL;
        carveR[i] = cR;
        carveT[i] = cT;
        carveB[i] = cB;

        eastSpans[i] = (barActive[i] && !cm.colorbarHorizontal && ax.colorbarLocation != "westoutside")
            ? (cm.barCarveR + cm.cbLabelExtra) : 0.0f;
        westSpans[i] = (barActive[i] && !cm.colorbarHorizontal && ax.colorbarLocation == "westoutside")
            ? (cm.barCarveL + cm.cbLabelExtra) : 0.0f;
        northSpans[i] = (barActive[i] && cm.colorbarHorizontal && ax.colorbarLocation == "northoutside")
            ? (cm.barCarveT + cm.cbLabelExtra) : 0.0f;
        southSpans[i] = (barActive[i] && cm.colorbarHorizontal && ax.colorbarLocation == "southoutside")
            ? (cm.barCarveB + cm.cbLabelExtra) : 0.0f;
    }

    outBoxes.reserve(nAxes);
    for (keel::usize i = 0u; i < nAxes; ++i) {
        const AxesSceneView& ax = fig.axes[i];
        const GridAxisCell& cell = grid.cells[i];
        const AxisChromeMetrics& cm = chosenMetrics[i];

        ResolvedAxesBox box;
        box.axesNodeId = ax.nodeId;
        ApplyMetricsToBox(box, cm, flags);
        box.hasColorbar = barActive[i];
        box.outerRect = outerSlots[i];
        box.cellBoundRect = cellBounds[i];
        box.maxTitleWidth = keel::max(0.0f, box.cellBoundRect.w - 6.0f);

        keel::f32 effL = carveL[i];
        keel::f32 effR = carveR[i];
        keel::f32 effT = carveT[i];
        keel::f32 effB = carveB[i];
        if (ax.visible && !HasManualAspectConstraint(ax) && ax.linkGroupId >= 0) {
            if (ax.linkX) {
                keel::f32 maxL = effL;
                keel::f32 maxR = effR;
                for (keel::usize j = 0u; j < nAxes; ++j) {
                    const AxesSceneView& other = fig.axes[j];
                    if (other.visible && !HasManualAspectConstraint(other) &&
                        other.linkGroupId == ax.linkGroupId && other.linkX &&
                        grid.cells[j].c0 == cell.c0 && grid.cells[j].c1 == cell.c1) {
                        maxL = keel::max(maxL, carveL[j]);
                        maxR = keel::max(maxR, carveR[j]);
                    }
                }
                if (outerSlots[i].w - maxL - maxR >= 20.0f) {
                    effL = maxL;
                    effR = maxR;
                }
            }
            if (ax.linkY) {
                keel::f32 maxT = effT;
                keel::f32 maxB = effB;
                for (keel::usize j = 0u; j < nAxes; ++j) {
                    const AxesSceneView& other = fig.axes[j];
                    if (other.visible && !HasManualAspectConstraint(other) &&
                        other.linkGroupId == ax.linkGroupId && other.linkY &&
                        grid.cells[j].r0 == cell.r0 && grid.cells[j].r1 == cell.r1) {
                        maxT = keel::max(maxT, carveT[j]);
                        maxB = keel::max(maxB, carveB[j]);
                    }
                }
                if (outerSlots[i].h - maxT - maxB >= 20.0f) {
                    effT = maxT;
                    effB = maxB;
                }
            }
        }

        Rect plotR(
            outerSlots[i].x + effL,
            outerSlots[i].y + effT,
            keel::max(16.0f, outerSlots[i].w - effL - effR),
            keel::max(16.0f, outerSlots[i].h - effT - effB)
        );

        keel::f64 xLo = 0.0, xHi = 1.0, yLo = 0.0, yHi = 1.0, y2Lo = 0.0, y2Hi = 1.0;
        ResolveInteractiveLimits(ax, interactiveStates, xLo, xHi, yLo, yHi, y2Lo, y2Hi);
        ApplyAspectFit(plotR, ax, xLo, xHi, yLo, yHi);

        box.plotRect = Rect(
            keel::round(plotR.x),
            keel::round(plotR.y),
            keel::max(16.0f, keel::round(plotR.w)),
            keel::max(16.0f, keel::round(plotR.h))
        );

        PlaceColorbarFromPlotRect(ax, cm, box.cellBoundRect, box);
        PlaceLegend(ax, cm, box, box.cellBoundRect,
                    eastSpans[i], westSpans[i], northSpans[i], southSpans[i],
                    xLo, xHi, yLo, yHi, chosenFontScale, flags.allowLegend, canvas);
        ComputeCardRect(ax, cm, box.cellBoundRect, box, canvas);

        outBoxes.push_back(box);
    }
}

void ComputeFallbackLayout(
    const FigureSceneView& fig,
    keel::ArrayRef<AxesInteractiveState> interactiveStates,
    const Rect& canvasBounds,
    const Rect& work,
    const Rect& superTitleRect,
    keel::i32 focusedAxesId,
    bool singleFocus,
    ICanvas* canvas,
    keel::Array<ResolvedAxesBox>& outBoxes
) {
    const keel::usize nAxes = fig.axes.size();
    const bool isSingle = (nAxes == 1u || singleFocus);

    // Choose LOD tier and font scale cleanly for single-axis and non-grid multi-axis layouts.
    PlotLodTier chosenTier = PlotLodTier::Full;
    keel::f32 chosenFontScale = 1.0f;
    if (isSingle) {
        keel::usize activeIdx = 0u;
        if (singleFocus) {
            for (keel::usize i = 0u; i < nAxes; ++i) {
                if (fig.axes[i].nodeId == focusedAxesId) { activeIdx = i; break; }
            }
        }
        const AxesSceneView& ax = fig.axes[activeIdx];
        for (keel::u8 ti = 0u; ti <= 3u; ++ti) {
            const PlotLodTier tier = keel::from_underlying<PlotLodTier>(ti);
            const keel::f32 minScale = (tier == PlotLodTier::Full) ? 0.74f : 0.70f;
            const keel::f32 fontScale = keel::clamp(
                keel::min(work.w / 270.0f, work.h / 205.0f),
                minScale,
                1.0f
            );
            const AxisChromeMetrics cm = ComputeAxisChromeMetrics(
                ax, tier, fontScale, work.h * 0.7f, work.w * 0.7f, interactiveStates, canvas
            );
            const keel::f32 legOnlyL = (cm.hasColorbar && !cm.colorbarHorizontal && ax.colorbarLocation == "westoutside")
                ? keel::max(0.0f, cm.legCarveL - cm.barCarveL) : cm.legCarveL;
            const keel::f32 legOnlyR = (cm.hasColorbar && !cm.colorbarHorizontal && ax.colorbarLocation != "westoutside")
                ? keel::max(0.0f, cm.legCarveR - cm.barCarveR) : cm.legCarveR;
            const keel::f32 legOnlyT = (cm.hasColorbar && cm.colorbarHorizontal && ax.colorbarLocation == "northoutside")
                ? keel::max(0.0f, cm.legCarveT - cm.barCarveT) : cm.legCarveT;
            const keel::f32 legOnlyB = (cm.hasColorbar && cm.colorbarHorizontal && ax.colorbarLocation != "northoutside")
                ? keel::max(0.0f, cm.legCarveB - cm.barCarveB) : cm.legCarveB;
            const keel::f32 innerW = work.w - cm.leftNeed - cm.rightOverflow - cm.barCarveL - cm.barCarveR - legOnlyL - legOnlyR;
            const keel::f32 innerH = work.h - cm.topNeed - cm.botNeed - cm.barCarveT - cm.barCarveB - legOnlyT - legOnlyB;
            bool feasible = true;
            if (tier == PlotLodTier::Full) {
                feasible = (innerW >= 92.0f && innerH >= 58.0f);
            } else if (tier == PlotLodTier::NoAxisLabels) {
                feasible = (innerW >= 62.0f && innerH >= 42.0f);
            } else if (tier == PlotLodTier::NoOutsideAux) {
                feasible = (innerW >= 44.0f && innerH >= 32.0f);
            }
            chosenTier = tier;
            chosenFontScale = fontScale;
            if (feasible) break;
        }
    } else {
        keel::f32 minSpanW = work.w;
        keel::f32 minSpanH = work.h;
        for (keel::usize i = 0u; i < nAxes; ++i) {
            minSpanW = keel::min(minSpanW, keel::as<keel::f32>(fig.axes[i].posWidth) * work.w);
            minSpanH = keel::min(minSpanH, keel::as<keel::f32>(fig.axes[i].posHeight) * work.h);
        }
        for (keel::u8 ti = 0u; ti <= 3u; ++ti) {
            const PlotLodTier tier = keel::from_underlying<PlotLodTier>(ti);
            const keel::f32 minScale = (tier == PlotLodTier::Full) ? 0.74f : 0.70f;
            const keel::f32 fontScale = keel::clamp(keel::min(minSpanW / 240.0f, minSpanH / 180.0f), minScale, 1.0f);
            bool feasible = true;
            if (tier != PlotLodTier::Sparkline) {
                keel::Array<Rect> pxRects;
                keel::Array<AxisChromeMetrics> tMetrics;
                pxRects.reserve(nAxes);
                tMetrics.reserve(nAxes);
                const keel::f32 reqW = (tier == PlotLodTier::Full) ? 92.0f : ((tier == PlotLodTier::NoAxisLabels) ? 62.0f : 44.0f);
                const keel::f32 reqH = (tier == PlotLodTier::Full) ? 58.0f : ((tier == PlotLodTier::NoAxisLabels) ? 42.0f : 32.0f);
                for (keel::usize i = 0u; i < nAxes; ++i) {
                    const AxesSceneView& ax = fig.axes[i];
                    const keel::f32 pxL = work.x + keel::as<keel::f32>(ax.posLeft) * work.w;
                    const keel::f32 pxW = keel::max(24.0f, keel::as<keel::f32>(ax.posWidth) * work.w);
                    const keel::f32 pxH = keel::max(24.0f, keel::as<keel::f32>(ax.posHeight) * work.h);
                    const keel::f32 pxT = work.y + work.h - keel::as<keel::f32>(ax.posBottom + ax.posHeight) * work.h;
                    const Rect r(pxL, pxT, pxW, pxH);
                    const AxisChromeMetrics cm = ComputeAxisChromeMetrics(ax, tier, fontScale, pxH, pxW, interactiveStates, canvas);
                    pxRects.push_back(r);
                    tMetrics.push_back(cm);
                    const keel::f32 innerW = pxW - (ax.posIsOuterSlot ? (cm.barCarveL + cm.barCarveR + cm.legCarveL + cm.legCarveR) : 0.0f);
                    const keel::f32 innerH = pxH - (ax.posIsOuterSlot ? (cm.barCarveT + cm.barCarveB + cm.legCarveT + cm.legCarveB) : 0.0f);
                    if (innerW < reqW || innerH < reqH) {
                        feasible = false;
                        break;
                    }
                    if (!ax.posIsOuterSlot) {
                        if ((work.Bottom() - r.Bottom()) < cm.botNeed - 4.0f ||
                            (r.x - work.x) < cm.leftNeed - 4.0f ||
                            (r.y - work.y) < cm.topNeed - 4.0f) {
                            feasible = false;
                            break;
                        }
                    }
                }
                if (feasible) {
                    for (keel::usize i = 0u; i < nAxes && feasible; ++i) {
                        for (keel::usize j = i + 1u; j < nAxes && feasible; ++j) {
                            const Rect& ra = pxRects[i];
                            const Rect& rb = pxRects[j];
                            if (ra.Intersects(rb)) continue;
                            const keel::f32 gapX = keel::max(rb.x - ra.Right(), ra.x - rb.Right());
                            const keel::f32 gapY = keel::max(rb.y - ra.Bottom(), ra.y - rb.Bottom());
                            const bool yOverlap = (ra.y < rb.Bottom()) && (rb.y < ra.Bottom());
                            const bool xOverlap = (ra.x < rb.Right()) && (rb.x < ra.Right());
                            if (yOverlap && gapX >= 1.0f && gapX >= gapY) {
                                const bool aLeft = ra.Center().x <= rb.Center().x;
                                const AxisChromeMetrics& mL = aLeft ? tMetrics[i] : tMetrics[j];
                                const AxisChromeMetrics& mR = aLeft ? tMetrics[j] : tMetrics[i];
                                if (gapX < mL.rightOverflow + mR.leftNeed - 4.0f) {
                                    feasible = false;
                                }
                            } else if (xOverlap && gapY >= 1.0f && gapY > gapX) {
                                const bool aTop = ra.Center().y <= rb.Center().y;
                                const AxisChromeMetrics& mT = aTop ? tMetrics[i] : tMetrics[j];
                                const AxisChromeMetrics& mB = aTop ? tMetrics[j] : tMetrics[i];
                                if (gapY < mT.botNeed + mB.topNeed - 4.0f) {
                                    feasible = false;
                                }
                            }
                        }
                    }
                }
            }
            chosenTier = tier;
            chosenFontScale = fontScale;
            if (feasible) break;
        }
    }

    const LodFlags flags = FlagsForTier(chosenTier);
    keel::Array<AxisChromeMetrics> allMetrics;
    allMetrics.reserve(nAxes);
    outBoxes.reserve(nAxes);

    for (keel::usize i = 0u; i < nAxes; ++i) {
        const AxesSceneView& ax = fig.axes[i];
        ResolvedAxesBox box;
        box.axesNodeId = ax.nodeId;
        allMetrics.push_back(AxisChromeMetrics{});

        if (singleFocus && ax.nodeId != focusedAxesId) {
            outBoxes.push_back(box);
            continue;
        }

        const keel::f64 normLeft = singleFocus ? 0.13 : ax.posLeft;
        const keel::f64 normBottom = singleFocus ? 0.11 : ax.posBottom;
        const keel::f64 normWidth = singleFocus ? 0.775 : ax.posWidth;
        const keel::f64 normHeight = singleFocus ? 0.815 : ax.posHeight;

        const keel::f32 pxLeft = work.x + keel::as<keel::f32>(normLeft) * work.w;
        const keel::f32 pxW = keel::max(24.0f, keel::as<keel::f32>(normWidth) * work.w);
        const keel::f32 pxH = keel::max(24.0f, keel::as<keel::f32>(normHeight) * work.h);
        const keel::f32 pxTop = work.y + work.h - keel::as<keel::f32>(normBottom + normHeight) * work.h;

        Rect plotR(pxLeft, pxTop, pxW, pxH);
        AxisChromeMetrics cm = ComputeAxisChromeMetrics(
            ax, chosenTier, chosenFontScale, pxH, pxW, interactiveStates, canvas
        );
        ApplyMetricsToBox(box, cm, flags);

        if (isSingle) {
            const keel::f32 minLeftPad = !ax.visible ? 8.0f : ((!ax.yLabelVisible || ax.yLabel.empty() || !flags.showAxisLabels) ? 46.0f : 62.0f);
            const keel::f32 minRightPad = !ax.visible ? 8.0f : (ax.yyEnabled ? ((!ax.y2LabelVisible || ax.yLabel2.empty() || !flags.showAxisLabels) ? 46.0f : 62.0f) : 20.0f);
            const keel::f32 minTopPad = (flags.showTitle && ((ax.titleVisible && !ax.title.empty()) || !ax.subtitle.empty()))
                ? (!ax.visible ? 30.0f : 34.0f)
                : (!ax.visible ? 8.0f : 16.0f);
            const keel::f32 minBotPad = !ax.visible ? 8.0f : ((!ax.xLabelVisible || ax.xLabel.empty() || !flags.showAxisLabels) ? 32.0f : 48.0f);
            const keel::f32 padL = (chosenFontScale >= 0.98f) ? keel::max(minLeftPad, cm.leftNeed) : keel::max(6.0f, cm.leftNeed);
            const keel::f32 padR = (chosenFontScale >= 0.98f) ? keel::max(minRightPad, cm.rightOverflow) : keel::max(6.0f, cm.rightOverflow);
            const keel::f32 padT = (chosenFontScale >= 0.98f) ? keel::max(minTopPad, cm.topNeed) : keel::max(6.0f, cm.topNeed);
            const keel::f32 padB = (chosenFontScale >= 0.98f) ? keel::max(minBotPad, cm.botNeed) : keel::max(6.0f, cm.botNeed);
            const keel::f32 targetL = keel::max(plotR.x, work.x + padL);
            const keel::f32 targetR = keel::min(plotR.Right(), work.Right() - padR);
            const keel::f32 targetT = keel::max(plotR.y, work.y + padT);
            const keel::f32 targetB = keel::min(plotR.Bottom(), work.Bottom() - padB);
            if (targetR - targetL > 32.0f && targetB - targetT > 32.0f) {
                plotR = Rect(targetL, targetT, targetR - targetL, targetB - targetT);
            }
        } else if (flags.showTitle && (!ax.title.empty() || !ax.subtitle.empty()) && work.h >= 120.0f) {
            const keel::f32 topNeed = (flags.showSubtitle && !ax.subtitle.empty()) ? 26.0f : 18.0f;
            const keel::f32 minTopY = work.y + topNeed;
            if (plotR.y < minTopY && plotR.Bottom() - minTopY > 24.0f) {
                const keel::f32 shift = minTopY - plotR.y;
                plotR.y += shift;
                plotR.h -= shift;
            }
        }
        box.outerRect = plotR;
        box.cellBoundRect = Rect(
            canvasBounds.x + 1.0f,
            work.y + 1.0f,
            keel::max(8.0f, canvasBounds.w - 2.0f),
            keel::max(8.0f, work.h - 2.0f)
        );
        box.maxTitleWidth = keel::max(box.outerRect.w + 16.0f, box.plotRect.w + 16.0f);

        const bool inOuterSlot = ax.posIsOuterSlot || singleFocus;
        keel::f32 eastCbSpan = 0.0f, westCbSpan = 0.0f, northCbSpan = 0.0f, southCbSpan = 0.0f;

        if (cm.hasColorbar) {
            const keel::StringRef loc = ax.colorbarLocation;
            if (cm.colorbarHorizontal) {
                const keel::f32 barSpan = cm.cbInnerGap + cm.cbThick;
                const keel::f32 outerNeed = barSpan + cm.cbLabelExtra;
                const keel::f32 baseCarve = inOuterSlot ? barSpan : 0.0f;
                keel::f32 extra = 0.0f;
                if (loc == "northoutside") {
                    keel::f32 minTop = work.y + 8.0f;
                    for (keel::usize j = 0u; j < nAxes; ++j) {
                        if (j == i || (singleFocus && fig.axes[j].nodeId != focusedAxesId)) continue;
                        const AxesSceneView& other = fig.axes[j];
                        const bool overlapX = (other.posLeft < ax.posLeft + ax.posWidth) &&
                                              (other.posLeft + other.posWidth > ax.posLeft);
                        const bool above = (other.posBottom + other.posHeight * 0.5) >
                                           (ax.posBottom + ax.posHeight * 0.5);
                        if (overlapX && above) {
                            const keel::f32 otherBotPad = !other.visible ? 8.0f : ((!other.xLabelVisible || other.xLabel.empty()) ? 32.0f : 48.0f);
                            const keel::f32 otherBotY = work.y + work.h - keel::as<keel::f32>(other.posBottom) * work.h + otherBotPad + 8.0f;
                            minTop = keel::max(minTop, otherBotY);
                        }
                    }
                    extra = keel::max(0.0f, minTop - ((plotR.y + baseCarve) - outerNeed));
                } else {
                    keel::f32 maxBot = work.Bottom() - 8.0f;
                    for (keel::usize j = 0u; j < nAxes; ++j) {
                        if (j == i || (singleFocus && fig.axes[j].nodeId != focusedAxesId)) continue;
                        const AxesSceneView& other = fig.axes[j];
                        const bool overlapX = (other.posLeft < ax.posLeft + ax.posWidth) &&
                                              (other.posLeft + other.posWidth > ax.posLeft);
                        const bool below = (other.posBottom + other.posHeight * 0.5) <
                                           (ax.posBottom + ax.posHeight * 0.5);
                        if (overlapX && below) {
                            const keel::f32 otherTopPad = ((other.titleVisible && !other.title.empty()) || !other.subtitle.empty())
                                ? (!other.visible ? 30.0f : 34.0f)
                                : (!other.visible ? 8.0f : 16.0f);
                            const keel::f32 otherTopY = work.y + work.h - keel::as<keel::f32>(other.posBottom + other.posHeight) * work.h - otherTopPad - 8.0f;
                            maxBot = keel::min(maxBot, otherTopY);
                        }
                    }
                    extra = keel::max(0.0f, ((plotR.Bottom() - baseCarve) + outerNeed) - maxBot);
                }
                const keel::f32 carve = baseCarve + extra;
                if (plotR.h > carve + 40.0f) {
                    if (loc == "northoutside") {
                        plotR.y += carve;
                        plotR.h -= carve;
                        northCbSpan = outerNeed;
                    } else {
                        plotR.h -= carve;
                        southCbSpan = outerNeed;
                    }
                } else {
                    box.hasColorbar = false;
                    cm.hasColorbar = false;
                }
            } else {
                const keel::f32 barSpan = (loc == "westoutside") ? cm.barCarveL : cm.barCarveR;
                const keel::f32 outerNeed = barSpan + cm.cbLabelExtra;
                const keel::f32 baseCarve = inOuterSlot ? barSpan : 0.0f;
                keel::f32 extra = 0.0f;
                if (loc == "westoutside") {
                    keel::f32 minLeft = work.x + 8.0f;
                    for (keel::usize j = 0u; j < nAxes; ++j) {
                        if (j == i || (singleFocus && fig.axes[j].nodeId != focusedAxesId)) continue;
                        const AxesSceneView& other = fig.axes[j];
                        const bool overlapY = (other.posBottom < ax.posBottom + ax.posHeight) &&
                                              (other.posBottom + other.posHeight > ax.posBottom);
                        const bool toLeft = (other.posLeft + other.posWidth * 0.5) <
                                            (ax.posLeft + ax.posWidth * 0.5);
                        if (overlapY && toLeft) {
                            minLeft = keel::max(minLeft, work.x + keel::as<keel::f32>(other.posLeft + other.posWidth) * work.w + 16.0f);
                        }
                    }
                    extra = keel::max(0.0f, minLeft - ((plotR.x + baseCarve) - outerNeed));
                } else {
                    keel::f32 maxRight = work.Right() - 8.0f;
                    for (keel::usize j = 0u; j < nAxes; ++j) {
                        if (j == i || (singleFocus && fig.axes[j].nodeId != focusedAxesId)) continue;
                        const AxesSceneView& other = fig.axes[j];
                        const bool overlapY = (other.posBottom < ax.posBottom + ax.posHeight) &&
                                              (other.posBottom + other.posHeight > ax.posBottom);
                        const bool toRight = (other.posLeft + other.posWidth * 0.5) >
                                             (ax.posLeft + ax.posWidth * 0.5);
                        if (overlapY && toRight) {
                            const keel::f32 otherLeftPad = !other.visible ? 8.0f : ((!other.yLabelVisible || other.yLabel.empty()) ? 46.0f : 62.0f);
                            const keel::f32 otherLeft = work.x + keel::as<keel::f32>(other.posLeft) * work.w - otherLeftPad - 8.0f;
                            maxRight = keel::min(maxRight, otherLeft);
                        }
                    }
                    extra = keel::max(0.0f, ((plotR.Right() - baseCarve) + outerNeed) - maxRight);
                }
                const keel::f32 carve = baseCarve + extra;
                if (plotR.w > carve + 40.0f) {
                    if (loc == "westoutside") {
                        plotR.x += carve;
                        plotR.w -= carve;
                        westCbSpan = outerNeed;
                    } else {
                        plotR.w -= carve;
                        eastCbSpan = outerNeed;
                    }
                } else {
                    box.hasColorbar = false;
                    cm.hasColorbar = false;
                }
            }
        }

        if (cm.hasOutsideLegend) {
            const keel::StringRef legLoc = ax.legendLocation;
            const bool hasEastCb = cm.hasColorbar && !cm.colorbarHorizontal && ax.colorbarLocation != "westoutside";
            const bool hasWestCb = cm.hasColorbar && !cm.colorbarHorizontal && ax.colorbarLocation == "westoutside";
            const bool hasNorthCb = cm.hasColorbar && cm.colorbarHorizontal && ax.colorbarLocation == "northoutside";
            const bool hasSouthCb = cm.hasColorbar && cm.colorbarHorizontal && ax.colorbarLocation != "northoutside";
            if (legLoc == "eastoutside") {
                const keel::f32 legNeed = hasEastCb ? keel::max(0.0f, cm.legCarveR - cm.barCarveR) : cm.legCarveR;
                const keel::f32 baseCarve = inOuterSlot ? legNeed : 0.0f;
                const keel::f32 extra = inOuterSlot ? 0.0f : keel::max(0.0f, (plotR.Right() + eastCbSpan + cm.legW + 10.0f) - (work.Right() - 4.0f));
                const keel::f32 carve = baseCarve + extra;
                if (plotR.w > carve + 32.0f) {
                    plotR.w -= carve;
                } else {
                    cm.hasOutsideLegend = false;
                }
            } else if (legLoc == "westoutside") {
                const keel::f32 legNeed = hasWestCb ? keel::max(0.0f, cm.legCarveL - cm.barCarveL) : cm.legCarveL;
                const keel::f32 baseCarve = inOuterSlot ? legNeed : 0.0f;
                const keel::f32 extra = inOuterSlot ? 0.0f : keel::max(0.0f, (work.x + 4.0f) - (plotR.x - westCbSpan - cm.legW - 10.0f));
                const keel::f32 carve = baseCarve + extra;
                if (plotR.w > carve + 32.0f) {
                    plotR.x += carve;
                    plotR.w -= carve;
                } else {
                    cm.hasOutsideLegend = false;
                }
            } else if (legLoc == "northoutside") {
                const keel::f32 legNeed = hasNorthCb ? keel::max(0.0f, cm.legCarveT - cm.barCarveT) : cm.legCarveT;
                const keel::f32 baseCarve = inOuterSlot ? legNeed : 0.0f;
                const keel::f32 extra = inOuterSlot ? 0.0f : keel::max(0.0f, (work.y + 4.0f) - (plotR.y - northCbSpan - cm.legH - 10.0f));
                const keel::f32 carve = baseCarve + extra;
                if (plotR.h > carve + 32.0f) {
                    plotR.y += carve;
                    plotR.h -= carve;
                } else {
                    cm.hasOutsideLegend = false;
                }
            } else if (legLoc == "southoutside") {
                const keel::f32 legNeed = hasSouthCb ? keel::max(0.0f, cm.legCarveB - cm.barCarveB) : cm.legCarveB;
                const keel::f32 baseCarve = inOuterSlot ? legNeed : 0.0f;
                const keel::f32 extra = inOuterSlot ? 0.0f : keel::max(0.0f, (plotR.Bottom() + southCbSpan + cm.legH + 10.0f) - (work.Bottom() - 4.0f));
                const keel::f32 carve = baseCarve + extra;
                if (plotR.h > carve + 32.0f) {
                    plotR.h -= carve;
                } else {
                    cm.hasOutsideLegend = false;
                }
            }
        }

        keel::f64 xLo = 0.0, xHi = 1.0, yLo = 0.0, yHi = 1.0, y2Lo = 0.0, y2Hi = 1.0;
        ResolveInteractiveLimits(ax, interactiveStates, xLo, xHi, yLo, yHi, y2Lo, y2Hi);
        ApplyAspectFit(plotR, ax, xLo, xHi, yLo, yHi);

        box.plotRect = Rect(
            keel::round(plotR.x),
            keel::round(plotR.y),
            keel::max(16.0f, keel::round(plotR.w)),
            keel::max(16.0f, keel::round(plotR.h))
        );

        PlaceColorbarFromPlotRect(ax, cm, work, box);
        PlaceLegend(ax, cm, box, work, eastCbSpan, westCbSpan, northCbSpan, southCbSpan,
                    xLo, xHi, yLo, yHi, chosenFontScale, flags.allowLegend, canvas);

        Rect clampR = canvasBounds;
        if (!singleFocus && fig.superTitleVisible && !fig.superTitle.empty() && superTitleRect.h > 0.0f) {
            clampR.y = keel::max(clampR.y, superTitleRect.Bottom() + 1.0f);
            clampR.h = keel::max(8.0f, canvasBounds.Bottom() - clampR.y);
        }
        ComputeCardRect(ax, cm, clampR, box, canvas);

        allMetrics.back() = cm;
        outBoxes.push_back(box);
    }

    // Partition non-overlapping neighbor cardRects and cellBoundRects on multi-axis non-grid layouts.
    if (nAxes > 1u && !singleFocus) {
        // Align plotRect edges symmetrically across linked axes with matching normalized column/row spans.
        keel::Array<bool> alignedModified;
        alignedModified.resize(outBoxes.size(), false);
        for (keel::usize i = 0u; i < nAxes; ++i) {
            const AxesSceneView& ax = fig.axes[i];
            if (!ax.visible || HasManualAspectConstraint(ax) || ax.linkGroupId < 0) continue;
            if (ax.linkX) {
                keel::f32 maxLeft = outBoxes[i].plotRect.x;
                keel::f32 minRight = outBoxes[i].plotRect.Right();
                for (keel::usize j = 0u; j < nAxes; ++j) {
                    const AxesSceneView& other = fig.axes[j];
                    if (other.visible && !HasManualAspectConstraint(other) &&
                        other.linkGroupId == ax.linkGroupId && other.linkX &&
                        keel::abs(other.posLeft - ax.posLeft) <= 1e-4 &&
                        keel::abs(other.posWidth - ax.posWidth) <= 1e-4) {
                        maxLeft = keel::max(maxLeft, outBoxes[j].plotRect.x);
                        minRight = keel::min(minRight, outBoxes[j].plotRect.Right());
                    }
                }
                if (minRight - maxLeft >= 24.0f) {
                    if (keel::abs(outBoxes[i].plotRect.x - maxLeft) > 0.5f ||
                        keel::abs(outBoxes[i].plotRect.Right() - minRight) > 0.5f) {
                        outBoxes[i].plotRect.x = keel::round(maxLeft);
                        outBoxes[i].plotRect.w = keel::round(minRight - maxLeft);
                        alignedModified[i] = true;
                    }
                }
            }
            if (ax.linkY) {
                keel::f32 maxTop = outBoxes[i].plotRect.y;
                keel::f32 minBot = outBoxes[i].plotRect.Bottom();
                for (keel::usize j = 0u; j < nAxes; ++j) {
                    const AxesSceneView& other = fig.axes[j];
                    if (other.visible && !HasManualAspectConstraint(other) &&
                        other.linkGroupId == ax.linkGroupId && other.linkY &&
                        keel::abs(other.posBottom - ax.posBottom) <= 1e-4 &&
                        keel::abs(other.posHeight - ax.posHeight) <= 1e-4) {
                        maxTop = keel::max(maxTop, outBoxes[j].plotRect.y);
                        minBot = keel::min(minBot, outBoxes[j].plotRect.Bottom());
                    }
                }
                if (minBot - maxTop >= 24.0f) {
                    if (keel::abs(outBoxes[i].plotRect.y - maxTop) > 0.5f ||
                        keel::abs(outBoxes[i].plotRect.Bottom() - minBot) > 0.5f) {
                        outBoxes[i].plotRect.y = keel::round(maxTop);
                        outBoxes[i].plotRect.h = keel::round(minBot - maxTop);
                        alignedModified[i] = true;
                    }
                }
            }
        }
        Rect alignClampR = canvasBounds;
        if (fig.superTitleVisible && !fig.superTitle.empty() && superTitleRect.h > 0.0f) {
            alignClampR.y = keel::max(alignClampR.y, superTitleRect.Bottom() + 1.0f);
            alignClampR.h = keel::max(8.0f, canvasBounds.Bottom() - alignClampR.y);
        }
        for (keel::usize i = 0u; i < nAxes; ++i) {
            if (!alignedModified[i]) continue;
            const AxesSceneView& ax = fig.axes[i];
            const AxisChromeMetrics& cm = allMetrics[i];
            ResolvedAxesBox& box = outBoxes[i];
            const keel::f32 eastSpan = (box.hasColorbar && !box.colorbarHorizontal && ax.colorbarLocation != "westoutside")
                ? (cm.barCarveR + cm.cbLabelExtra) : 0.0f;
            const keel::f32 westSpan = (box.hasColorbar && !box.colorbarHorizontal && ax.colorbarLocation == "westoutside")
                ? (cm.barCarveL + cm.cbLabelExtra) : 0.0f;
            const keel::f32 northSpan = (box.hasColorbar && box.colorbarHorizontal && ax.colorbarLocation == "northoutside")
                ? (cm.barCarveT + cm.cbLabelExtra) : 0.0f;
            const keel::f32 southSpan = (box.hasColorbar && box.colorbarHorizontal && ax.colorbarLocation == "southoutside")
                ? (cm.barCarveB + cm.cbLabelExtra) : 0.0f;
            keel::f64 xLo = 0.0, xHi = 1.0, yLo = 0.0, yHi = 1.0, y2Lo = 0.0, y2Hi = 1.0;
            ResolveInteractiveLimits(ax, interactiveStates, xLo, xHi, yLo, yHi, y2Lo, y2Hi);
            PlaceColorbarFromPlotRect(ax, cm, work, box);
            PlaceLegend(ax, cm, box, work, eastSpan, westSpan, northSpan, southSpan,
                        xLo, xHi, yLo, yHi, chosenFontScale, flags.allowLegend, canvas);
            ComputeCardRect(ax, cm, alignClampR, box, canvas);
        }

        for (keel::usize i = 0u; i < outBoxes.size(); ++i) {
            for (keel::usize j = i + 1u; j < outBoxes.size(); ++j) {
                ResolvedAxesBox& a = outBoxes[i];
                ResolvedAxesBox& b = outBoxes[j];
                if (a.plotRect.w < 4.0f || a.plotRect.h < 4.0f ||
                    b.plotRect.w < 4.0f || b.plotRect.h < 4.0f ||
                    a.plotRect.Intersects(b.plotRect)) {
                    continue;
                }
                const keel::f32 gapX = keel::max(b.plotRect.x - a.plotRect.Right(), a.plotRect.x - b.plotRect.Right());
                const keel::f32 gapY = keel::max(b.plotRect.y - a.plotRect.Bottom(), a.plotRect.y - b.plotRect.Bottom());

                if (gapX >= gapY && gapX >= 2.0f) {
                    const bool yOverlap = (a.cardRect.y < b.cardRect.Bottom()) && (b.cardRect.y < a.cardRect.Bottom());
                    if (yOverlap) {
                        const bool aIsLeft = a.plotRect.Center().x <= b.plotRect.Center().x;
                        ResolvedAxesBox& leftBox = aIsLeft ? a : b;
                        ResolvedAxesBox& rightBox = aIsLeft ? b : a;
                        const keel::f32 lo = leftBox.plotRect.Right() + 1.0f;
                        const keel::f32 hi = rightBox.plotRect.x - 1.0f;
                        const keel::f32 rawMid = 0.5f * (leftBox.cardRect.Right() + rightBox.cardRect.x);
                        const keel::f32 midX = keel::round((lo <= hi) ? keel::clamp(rawMid, lo, hi) : (0.5f * (lo + hi)));

                        if (leftBox.cellBoundRect.Right() > midX) {
                            leftBox.cellBoundRect.w = keel::max(8.0f, midX - leftBox.cellBoundRect.x);
                        }
                        if (rightBox.cellBoundRect.x < midX) {
                            const keel::f32 rEdge = rightBox.cellBoundRect.Right();
                            rightBox.cellBoundRect.x = midX;
                            rightBox.cellBoundRect.w = keel::max(8.0f, rEdge - midX);
                        }
                        if (leftBox.cardRect.Right() > rightBox.cardRect.x - 2.0f) {
                            const keel::f32 newLeftR = keel::max(leftBox.cardRect.x + 4.0f, midX - 1.0f);
                            leftBox.cardRect.w = newLeftR - leftBox.cardRect.x;
                            const keel::f32 rightR = rightBox.cardRect.Right();
                            const keel::f32 newRightL = keel::min(rightBox.plotRect.x, midX + 1.0f);
                            if (newRightL > rightBox.cardRect.x && rightR - newRightL >= 4.0f) {
                                rightBox.cardRect.x = newRightL;
                                rightBox.cardRect.w = rightR - newRightL;
                            }
                        }
                    }
                } else if (gapY > gapX && gapY >= 2.0f) {
                    const bool xOverlap = (a.cardRect.x < b.cardRect.Right()) && (b.cardRect.x < a.cardRect.Right());
                    if (xOverlap) {
                        const bool aIsTop = a.plotRect.Center().y <= b.plotRect.Center().y;
                        ResolvedAxesBox& topBox = aIsTop ? a : b;
                        ResolvedAxesBox& botBox = aIsTop ? b : a;
                        const keel::f32 lo = topBox.plotRect.Bottom() + 1.0f;
                        const keel::f32 hi = botBox.plotRect.y - 1.0f;
                        const keel::f32 rawMid = 0.5f * (topBox.cardRect.Bottom() + botBox.cardRect.y);
                        const keel::f32 midY = keel::round((lo <= hi) ? keel::clamp(rawMid, lo, hi) : (0.5f * (lo + hi)));

                        if (topBox.cellBoundRect.Bottom() > midY) {
                            topBox.cellBoundRect.h = keel::max(8.0f, midY - topBox.cellBoundRect.y);
                        }
                        if (botBox.cellBoundRect.y < midY) {
                            const keel::f32 bEdge = botBox.cellBoundRect.Bottom();
                            botBox.cellBoundRect.y = midY;
                            botBox.cellBoundRect.h = keel::max(8.0f, bEdge - midY);
                        }
                        if (topBox.cardRect.Bottom() > botBox.cardRect.y - 2.0f) {
                            const keel::f32 newTopB = keel::max(topBox.cardRect.y + 4.0f, midY - 1.0f);
                            topBox.cardRect.h = newTopB - topBox.cardRect.y;
                            const keel::f32 botB = botBox.cardRect.Bottom();
                            const keel::f32 newBotT = keel::min(botBox.plotRect.y, midY + 1.0f);
                            if (newBotT > botBox.cardRect.y && botB - newBotT >= 4.0f) {
                                botBox.cardRect.y = newBotT;
                                botBox.cardRect.h = botB - newBotT;
                            }
                        }
                    }
                }
            }
        }
        for (keel::usize i = 0u; i < outBoxes.size(); ++i) {
            outBoxes[i].maxTitleWidth = keel::max(0.0f, outBoxes[i].cellBoundRect.w - 6.0f);
        }
    } else if (isSingle && !outBoxes.empty()) {
        for (keel::usize i = 0u; i < outBoxes.size(); ++i) {
            if (outBoxes[i].plotRect.w > 4.0f) {
                outBoxes[i].maxTitleWidth = keel::max(0.0f, outBoxes[i].cellBoundRect.w - 6.0f);
            }
        }
    }
}

void PopulateRulerZones(const FigureSceneView& fig, keel::Array<ResolvedAxesBox>& outBoxes) noexcept {
    for (keel::usize bi = 0u; bi < outBoxes.size(); ++bi) {
        ResolvedAxesBox& box = outBoxes[bi];
        box.xRulerRect = {};
        box.yLeftRulerRect = {};
        box.yRightRulerRect = {};
        box.yLeftAutoBadgeRect = {};
        box.yRightAutoBadgeRect = {};

        const AxesSceneView* ax = nullptr;
        for (keel::usize ai = 0u; ai < fig.axes.size(); ++ai) {
            if (fig.axes[ai].nodeId == box.axesNodeId) {
                ax = &fig.axes[ai];
                break;
            }
        }
        if (ax == nullptr || ax->polar || ax->is3D || ax->has3DContent) continue;
        if (box.plotRect.w < 16.0f || box.plotRect.h < 16.0f) continue;

        const Rect bound = (box.cellBoundRect.w > 0.0f && box.cellBoundRect.h > 0.0f)
            ? box.cellBoundRect
            : box.cardRect;

        // X ruler band directly below plotRect (clamped to cell bounds & excluding horizontal colorbar).
        {
            const keel::f32 top = box.plotRect.Bottom();
            keel::f32 bottom = keel::min(bound.Bottom(), top + 36.0f);
            if (box.hasColorbar && box.colorbarHorizontal && box.colorbarRect.y >= top - 1.0f) {
                bottom = keel::min(bottom, box.colorbarRect.y - 2.0f);
            }
            if (bottom - top >= 10.0f) {
                box.xRulerRect = Rect(box.plotRect.x, top, box.plotRect.w, bottom - top);
            }
        }

        // Left Y ruler band directly left of plotRect (clamped to cell bounds & excluding vertical colorbar).
        {
            const keel::f32 right = box.plotRect.x;
            keel::f32 left = keel::max(bound.x, right - 56.0f);
            if (box.hasColorbar && !box.colorbarHorizontal && box.colorbarRect.Right() <= right + 1.0f) {
                left = keel::max(left, box.colorbarRect.Right() + 2.0f);
            }
            if (right - left >= 12.0f) {
                box.yLeftRulerRect = Rect(left, box.plotRect.y, right - left, box.plotRect.h);
            }
        }

        // Right Y ruler band for yyaxis plots (clamped to cell bounds & excluding vertical colorbar).
        if (ax->yyEnabled) {
            const keel::f32 left = box.plotRect.Right();
            keel::f32 right = keel::min(bound.Right(), left + 56.0f);
            if (box.hasColorbar && !box.colorbarHorizontal && box.colorbarRect.x >= left - 1.0f) {
                right = keel::min(right, box.colorbarRect.x - 2.0f);
            }
            if (right - left >= 12.0f) {
                box.yRightRulerRect = Rect(left, box.plotRect.y, right - left, box.plotRect.h);
            }
        }

        // Corner `[A]` Auto-Fit toggle badges (placed cleanly clear of leftmost/rightmost X tick labels).
        constexpr keel::f32 kBadgeW = 18.0f;
        constexpr keel::f32 kBadgeH = 15.0f;
        if (!ax->isHeatmap) {
            const keel::f32 belowTicksY = box.plotRect.Bottom() + keel::max(6.0f, box.xTickBandHeight + 2.0f);
            const keel::f32 leftElbowX = keel::max(bound.x + 1.0f, box.plotRect.x - kBadgeW - 16.0f);
            if (box.yLeftRulerRect.w >= kBadgeW + 3.0f && bound.Bottom() >= belowTicksY + kBadgeH) {
                box.yLeftAutoBadgeRect = Rect(box.plotRect.x - kBadgeW - 3.0f, belowTicksY, kBadgeW, kBadgeH);
            } else if ((box.plotRect.x - leftElbowX) >= kBadgeW + 12.0f && bound.Bottom() >= box.plotRect.Bottom() + kBadgeH + 4.0f) {
                box.yLeftAutoBadgeRect = Rect(leftElbowX, box.plotRect.Bottom() + 4.0f, kBadgeW, kBadgeH);
            } else if (box.yLeftRulerRect.w >= kBadgeW + 3.0f && box.plotRect.h >= 36.0f) {
                box.yLeftAutoBadgeRect = Rect(box.plotRect.x - kBadgeW - 3.0f, box.plotRect.y + 2.0f, kBadgeW, kBadgeH);
            } else if (box.plotRect.w >= 64.0f && box.plotRect.h >= 48.0f) {
                box.yLeftAutoBadgeRect = Rect(box.plotRect.x + 4.0f, box.plotRect.y + 4.0f, kBadgeW, kBadgeH);
            }

            if (ax->yyEnabled) {
                const keel::f32 rightElbowMax = keel::min(bound.Right() - 1.0f, box.plotRect.Right() + kBadgeW + 16.0f);
                if (box.yRightRulerRect.w >= kBadgeW + 3.0f && bound.Bottom() >= belowTicksY + kBadgeH) {
                    box.yRightAutoBadgeRect = Rect(box.plotRect.Right() + 3.0f, belowTicksY, kBadgeW, kBadgeH);
                } else if ((rightElbowMax - box.plotRect.Right()) >= kBadgeW + 12.0f && bound.Bottom() >= box.plotRect.Bottom() + kBadgeH + 4.0f) {
                    box.yRightAutoBadgeRect = Rect(rightElbowMax - kBadgeW, box.plotRect.Bottom() + 4.0f, kBadgeW, kBadgeH);
                } else if (box.yRightRulerRect.w >= kBadgeW + 3.0f && box.plotRect.h >= 36.0f) {
                    box.yRightAutoBadgeRect = Rect(box.plotRect.Right() + 3.0f, box.plotRect.y + 2.0f, kBadgeW, kBadgeH);
                } else if (box.plotRect.w >= 64.0f && box.plotRect.h >= 48.0f) {
                    box.yRightAutoBadgeRect = Rect(box.plotRect.Right() - kBadgeW - 4.0f, box.plotRect.y + 4.0f, kBadgeW, kBadgeH);
                }
            }
        }
    }
}

} // namespace

void AxesLayout::ComputeFigureLayout(
    const FigureSceneView& fig,
    keel::ArrayRef<AxesInteractiveState> interactiveStates,
    Rect canvasBounds,
    ICanvas* canvas,
    Rect& outSuperTitleRect,
    keel::Array<ResolvedAxesBox>& outBoxes,
    keel::i32 focusedAxesId
) {
    outBoxes.clear();
    outSuperTitleRect = {};

    const keel::usize nAxes = fig.axes.size();
    bool singleFocus = false;
    if (focusedAxesId >= 0 && nAxes > 1u) {
        for (keel::usize i = 0u; i < nAxes; ++i) {
            if (fig.axes[i].nodeId == focusedAxesId) {
                singleFocus = true;
                break;
            }
        }
    }

    Rect work = canvasBounds;
    if (!singleFocus && fig.superTitleVisible && !fig.superTitle.empty()) {
        if (canvasBounds.h >= 95.0f && canvasBounds.w >= 130.0f) {
            const keel::f32 stScale = keel::clamp(keel::min(canvasBounds.w / 480.0f, canvasBounds.h / 340.0f), 0.72f, 1.0f);
            const keel::f32 effStFs = keel::max(8.5f, fig.superTitleFontSize * stScale);
            const keel::f32 stH = keel::ceil(effStFs * 1.45f);
            outSuperTitleRect = Rect(work.x + 6.0f, work.y + 2.0f, keel::max(16.0f, work.w - 12.0f), stH);
            work.y += stH + 3.0f;
            work.h = keel::max(24.0f, work.h - (stH + 3.0f));
        }
    }
    if (!singleFocus && !fig.annotations.empty() && canvasBounds.h >= 120.0f) {
        keel::f64 maxFooterNorm = 0.0;
        for (keel::usize i = 0u; i < fig.annotations.size(); ++i) {
            const AnnotationSceneView& an = fig.annotations[i];
            if (an.shapeType != "textbox") continue;
            const keel::f64 topY = keel::max(an.y1, an.y2);
            if (topY > 0.0 && topY <= 0.08) {
                maxFooterNorm = keel::max(maxFooterNorm, topY);
            }
        }
        if (maxFooterNorm > 0.0) {
            const keel::f32 footPx = keel::ceil(keel::as<keel::f32>(maxFooterNorm) * canvasBounds.h) + 4.0f;
            work.h = keel::max(24.0f, work.h - footPx);
        }
    }

    if (!singleFocus) {
        SubplotGrid grid;
        if (TryExtractSubplotGrid(fig, grid)) {
            ComputeGridLayout(fig, grid, interactiveStates, work, canvas, outBoxes);
            PopulateRulerZones(fig, outBoxes);
            return;
        }
    }

    ComputeFallbackLayout(fig, interactiveStates, canvasBounds, work, outSuperTitleRect, focusedAxesId, singleFocus, canvas, outBoxes);
    PopulateRulerZones(fig, outBoxes);
}

void AxesLayout::CollectVisualSubplotOrder(
    keel::ArrayRef<AxesSceneView> axes,
    keel::Array<keel::usize>& outOrder
) {
    outOrder.clear();
    outOrder.reserve(axes.size());
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        if (axes[i].visible || !axes[i].series.empty() || !axes[i].title.empty() || !axes[i].subtitle.empty()) {
            outOrder.push_back(i);
        }
    }
    if (outOrder.empty()) {
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            outOrder.push_back(i);
        }
    }
    keel::sort(outOrder.begin(), outOrder.end(), [&](keel::usize ia, keel::usize ib) {
        const AxesSceneView& a = axes[ia];
        const AxesSceneView& b = axes[ib];
        const keel::f64 topA = a.posBottom + a.posHeight;
        const keel::f64 topB = b.posBottom + b.posHeight;
        if (keel::abs(topA - topB) > 0.04) {
            return topA > topB;
        }
        if (keel::abs(a.posLeft - b.posLeft) > 0.02) {
            return a.posLeft < b.posLeft;
        }
        return ia < ib;
    });
}

} // namespace guikit::plot

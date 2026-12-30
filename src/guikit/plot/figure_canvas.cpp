#include "guikit/plot/figure_canvas.hpp"

#include "guikit/backend/system_dialogs.hpp"
#include "guikit/display/canvas_widget.hpp"
#include "guikit/graphics/draw_list.hpp"
#include "guikit/overlays/context_menu.hpp"
#include "guikit/plot/axes_layout.hpp"
#include "guikit/plot/decimator.hpp"
#include "guikit/plot/figure_exporter.hpp"
#include "guikit/plot/figure_painter.hpp"
#include "guikit/plot/hit_tester.hpp"
#include "guikit/plot/polar_renderer.hpp"
#include "guikit/plot/scene_finalizer.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "guikit/style/style_painter.hpp"
#include "guikit/surfaces/box.hpp"
#include "keel/algo.h"
#include "keel/arena.h"
#include "keel/atomic.h"
#include "keel/format.h"
#include "keel/hash.h"
#include "keel/math.h"
#include "keel/memory.h"

namespace guikit::plot {

namespace {

keel::Atomic<keel::u64> g_nextCanvasLayerInstanceId{1u};

[[nodiscard]] keel::u64 NextCanvasLayerInstanceId() noexcept {
    return g_nextCanvasLayerInstanceId.fetch_add(1u, keel::MemoryOrder::Relaxed);
}

[[nodiscard]] bool AxesUsesColormap(const AxesSceneView& ax) noexcept {
    if (ax.isHeatmap || ax.colorbarVisible) return true;
    for (keel::usize i = 0u; i < ax.series.size(); ++i) {
        const SeriesSceneView& s = ax.series[i];
        if (s.kind == ChartKind::Surface ||
            s.kind == ChartKind::Contour ||
            s.kind == ChartKind::Heatmap ||
            s.kind == ChartKind::ImageIndexed ||
            s.kind == ChartKind::Histogram2 ||
            (!s.cdata.empty() && s.cdataCols != 3u)) {
            return true;
        }
    }
    return false;
}

void DrawDataTipCallout(
    ICanvas& canvas,
    const UiTheme& theme,
    const PlotDataTip& tip,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    Rect canvasBounds,
    bool isPinned
) {
    if (ax.is3D) return;
    Vec2 pt{};
    keel::f64 dispDeg = tip.x;
    if (ax.polar) {
        pt = PolarRenderer::PolarToScreen(ax, st, box.plotRect, box.showTickLabels, keel::deg_to_rad(tip.x), tip.y);
        while (dispDeg < 0.0) dispDeg += 360.0;
        while (dispDeg >= 360.0) dispDeg -= 360.0;
    } else {
        const keel::f64 yLo = tip.rightY ? st.y2Lo : st.yLo;
        const keel::f64 yHi = tip.rightY ? st.y2Hi : st.yHi;
        const bool yLog = tip.rightY ? ax.y2Log : ax.yLog;
        const bool yRev = tip.rightY ? false : ax.yReverse;
        pt = Vec2(
            TickEngine::DataToScreenX(tip.x, st.xLo, st.xHi, ax.xLog, ax.xReverse, box.plotRect),
            TickEngine::DataToScreenY(tip.y, yLo, yHi, yLog, yRev, box.plotRect)
        );
    }
    if (!box.plotRect.Contains(pt)) return;

    const Color accent = tip.color;
    const Color dotRing = Color::BestTextColor(accent).WithAlpha(245u);
    canvas.DrawRoundRect(Rect(pt.x - 4.5f, pt.y - 4.5f, 9.0f, 9.0f), 4.5f, accent, dotRing, 1.5f);

    const keel::String line1 = ax.polar
        ? (tip.label.empty()
            ? keel::format("Theta: {}\xC2\xB0", TickEngine::FormatValueCompact(dispDeg))
            : keel::format("{}  [#{}]", tip.label, tip.pointIndex + 1u))
        : (tip.label.empty()
            ? keel::format("X: {}", TickEngine::FormatValueCompact(tip.x))
            : keel::format("{}  [#{}]", tip.label, tip.pointIndex + 1u));
    const keel::String line2 = ax.polar
        ? (tip.label.empty()
            ? keel::format("R: {}", TickEngine::FormatValueCompact(tip.y))
            : keel::format("Theta: {}\xC2\xB0   R: {}", TickEngine::FormatValueCompact(dispDeg), TickEngine::FormatValueCompact(tip.y)))
        : (tip.label.empty()
            ? keel::format("Y: {}", TickEngine::FormatValueCompact(tip.y))
            : keel::format("X: {}   Y: {}", TickEngine::FormatValueCompact(tip.x), TickEngine::FormatValueCompact(tip.y)));
    const keel::String line3 = tip.hasC
        ? keel::format("Val: {}", TickEngine::FormatValueCompact(tip.c))
        : (tip.hasZ ? keel::format("Z: {}", TickEngine::FormatValueCompact(tip.z)) : keel::String{});

    const keel::f32 fs = 10.5f;
    const keel::f32 w1 = canvas.MeasureTextStyled(line1.as_ref(), fs, FontStyle::Monospace).x;
    const keel::f32 w2 = canvas.MeasureTextStyled(line2.as_ref(), fs, FontStyle::Monospace).x;
    const keel::f32 w3 = line3.empty() ? 0.0f : canvas.MeasureTextStyled(line3.as_ref(), fs, FontStyle::Monospace).x;
    const keel::f32 cardW = keel::max(108.0f, keel::max(w1, keel::max(w2, w3)) + 18.0f);
    const keel::f32 nRows = line3.empty() ? 2.0f : 3.0f;
    const keel::f32 cardH = nRows * 15.0f + 10.0f;

    keel::f32 cx = pt.x + 10.0f;
    keel::f32 cy = pt.y - cardH - 8.0f;
    if (cx + cardW > canvasBounds.Right() - 6.0f) cx = pt.x - cardW - 10.0f;
    if (cy < canvasBounds.y + 6.0f) cy = pt.y + 10.0f;

    const Rect cardR(keel::round(cx), keel::round(cy), keel::round(cardW), keel::round(cardH));
    const Color cardBg = theme.palette.surfaceElevated.WithAlpha(isPinned ? 246u : 232u);
    const Color cardStroke = theme.EnsureReadableAccent(accent, cardBg, 2.5f);
    const Color textHi = theme.palette.textPrimary;
    const Color textLo = theme.palette.textSecondary;
    const keel::f32 cardRadius = theme.GetRadius(UiSize::Sm);
    canvas.DrawRoundRect(cardR, cardRadius, cardBg, cardStroke, isPinned ? 1.5f : 1.0f);
    canvas.DrawTextBoxStyled(line1.as_ref(), Rect(cardR.x + 8.0f, cardR.y + 4.0f, cardR.w - 14.0f, 15.0f), fs, textHi, FontStyle::Monospace, 0.0f, 0.5f);
    canvas.DrawTextBoxStyled(line2.as_ref(), Rect(cardR.x + 8.0f, cardR.y + 19.0f, cardR.w - 14.0f, 15.0f), fs, textLo, FontStyle::Monospace, 0.0f, 0.5f);
    if (!line3.empty()) {
        canvas.DrawTextBoxStyled(line3.as_ref(), Rect(cardR.x + 8.0f, cardR.y + 34.0f, cardR.w - 14.0f, 15.0f), fs, textLo, FontStyle::Monospace, 0.0f, 0.5f);
    }
}

[[nodiscard]] keel::f64 MapAxisCoord(keel::f64 v, bool isLog) noexcept {
    return isLog ? keel::log10(keel::max(1e-300, v)) : v;
}

[[nodiscard]] keel::f64 UnmapAxisCoord(keel::f64 u, bool isLog) noexcept {
    return isLog ? keel::pow(10.0, u) : u;
}

[[nodiscard]] bool ComputeVisibleAxisFit(
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    bool fitY,
    bool rightY,
    keel::f64& outLo,
    keel::f64& outHi
) noexcept {
    const keel::f64 winLo = fitY ? keel::min(st.xLo, st.xHi) : keel::min(st.yLo, st.yHi);
    const keel::f64 winHi = fitY ? keel::max(st.xLo, st.xHi) : keel::max(st.yLo, st.yHi);
    const keel::f64 win2Lo = keel::min(st.y2Lo, st.y2Hi);
    const keel::f64 win2Hi = keel::max(st.y2Lo, st.y2Hi);
    const bool tgtLog = fitY ? (rightY ? ax.y2Log : ax.yLog) : ax.xLog;

    bool hasPrimary = false;
    keel::f64 pLo = 0.0, pHi = 0.0;
    bool hasConst = false;
    keel::f64 cLo = 0.0, cHi = 0.0;

    auto includeVal = [&](bool isConst, keel::f64 v) noexcept {
        if (!keel::is_finite(v)) return;
        if (tgtLog && v <= 0.0) return;
        if (isConst) {
            if (!hasConst) { cLo = cHi = v; hasConst = true; }
            else { if (v < cLo) cLo = v; if (v > cHi) cHi = v; }
        } else {
            if (!hasPrimary) { pLo = pHi = v; hasPrimary = true; }
            else { if (v < pLo) pLo = v; if (v > pHi) pHi = v; }
        }
    };

    keel::Array<keel::f64> vStackPos, vStackNeg, hStackPos, hStackNeg;
    keel::f64 vStackBase = 0.0;
    keel::f64 hStackBase = 0.0;
    bool hasVStack = false;
    bool hasHStack = false;

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& sd = ax.series[si];
        if (!sd.visible || st.IsSeriesHidden(sd.nodeId)) continue;
        if (fitY && sd.rightYAxis != rightY) continue;
        if (sd.kind == ChartKind::Text || sd.kind == ChartKind::ImageIndexed || sd.kind == ChartKind::ImageRgb) continue;

        const bool isConst = (sd.kind == ChartKind::ConstantLine);
        if (isConst) {
            const bool useYSlice = sd.x.empty() && !sd.y.empty();
            if (sd.x.empty() && !useYSlice) continue;
            const bool isHorizontalYLine = useYSlice || (!sd.aux1.empty() && (sd.aux1[0u] > 0.5));
            const keel::f64 val = useYSlice ? sd.y[0u] : sd.x[0u];
            if (fitY && isHorizontalYLine) includeVal(true, val);
            else if (!fitY && !isHorizontalYLine) includeVal(true, val);
            continue;
        }

        const keel::f64 wLo = (!fitY && sd.rightYAxis) ? win2Lo : winLo;
        const keel::f64 wHi = (!fitY && sd.rightYAxis) ? win2Hi : winHi;
        const bool wLog = fitY ? ax.xLog : (sd.rightYAxis ? ax.y2Log : ax.yLog);

        if (sd.kind == ChartKind::Histogram) {
            const keel::usize nbins = sd.y.size();
            const keel::ArrayRef<keel::f64> edges = !sd.aux1.empty() ? sd.aux1 : sd.x;
            if (nbins > 0u && edges.size() >= nbins + 1u) {
                bool hitAny = false;
                for (keel::usize bi = 0u; bi < nbins; ++bi) {
                    const keel::f64 e0 = keel::min(edges[bi], edges[bi + 1u]);
                    const keel::f64 e1 = keel::max(edges[bi], edges[bi + 1u]);
                    const keel::f64 yv = sd.y[bi];
                    if (!keel::is_finite(e0) || !keel::is_finite(e1) || !keel::is_finite(yv)) continue;
                    if (fitY) {
                        if (e1 >= wLo && e0 <= wHi) {
                            includeVal(false, yv);
                            hitAny = true;
                        }
                    } else {
                        const keel::f64 v0 = keel::min(sd.baseValue, yv);
                        const keel::f64 v1 = keel::max(sd.baseValue, yv);
                        if (v1 >= wLo && v0 <= wHi) {
                            includeVal(false, e0);
                            includeVal(false, e1);
                        }
                    }
                }
                if (fitY && hitAny && keel::is_finite(sd.baseValue)) {
                    includeVal(false, sd.baseValue);
                }
            }
            continue;
        }

        if (sd.kind == ChartKind::BoxChart) {
            for (keel::usize bi = 0u; bi < sd.boxes.size(); ++bi) {
                const BoxSummaryView& b = sd.boxes[bi];
                const keel::f64 hw = keel::max(0.05, b.boxWidth * 0.5);
                if (fitY) {
                    if ((b.xPos + hw) >= wLo && (b.xPos - hw) <= wHi) {
                        includeVal(false, b.q1);
                        includeVal(false, b.median);
                        includeVal(false, b.q3);
                        includeVal(false, b.whiskerLo);
                        includeVal(false, b.whiskerHi);
                        for (keel::usize oi = 0u; oi < b.outliers.size(); ++oi) {
                            includeVal(false, b.outliers[oi]);
                        }
                    }
                } else {
                    bool yOverlap = false;
                    const keel::f64 bVals[5] = {b.q1, b.median, b.q3, b.whiskerLo, b.whiskerHi};
                    keel::f64 bMin = 0.0, bMax = 0.0;
                    bool bInit = false;
                    for (keel::usize vi = 0u; vi < 5u; ++vi) {
                        if (!keel::is_finite(bVals[vi])) continue;
                        if (!bInit) { bMin = bMax = bVals[vi]; bInit = true; }
                        else { if (bVals[vi] < bMin) bMin = bVals[vi]; if (bVals[vi] > bMax) bMax = bVals[vi]; }
                    }
                    if (bInit && bMax >= wLo && bMin <= wHi) yOverlap = true;
                    if (!yOverlap) {
                        for (keel::usize oi = 0u; oi < b.outliers.size(); ++oi) {
                            const keel::f64 ov = b.outliers[oi];
                            if (keel::is_finite(ov) && ov >= wLo && ov <= wHi) { yOverlap = true; break; }
                        }
                    }
                    if (yOverlap) {
                        includeVal(false, b.xPos - hw);
                        includeVal(false, b.xPos + hw);
                    }
                }
            }
            continue;
        }

        if (sd.kind == ChartKind::Bar) {
            const keel::usize n = keel::min(sd.x.size(), sd.y.size());
            if (n == 0u) continue;
            keel::f64 minStep = 0.0;
            for (keel::usize k = 1u; k < sd.x.size(); ++k) {
                const keel::f64 d = keel::abs(sd.x[k] - sd.x[k - 1u]);
                if (keel::is_finite(d) && d > 1e-12 && (minStep <= 0.0 || d < minStep)) {
                    minStep = d;
                }
            }
            if (minStep <= 0.0) minStep = 1.0;
            const keel::f64 halfSpan = 0.5 * minStep * keel::clamp(sd.barWidth, 0.05, 1.0);
            keel::Array<keel::f64>& sPos = sd.barHorizontal ? hStackPos : vStackPos;
            keel::Array<keel::f64>& sNeg = sd.barHorizontal ? hStackNeg : vStackNeg;
            keel::f64& sBase = sd.barHorizontal ? hStackBase : vStackBase;
            bool& hasStack = sd.barHorizontal ? hasHStack : hasVStack;
            if (sd.barStacked) {
                if (!hasStack) { sBase = sd.baseValue; hasStack = true; }
                if (sPos.size() < n) {
                    sPos.resize(n, sBase);
                    sNeg.resize(n, sBase);
                }
            }
            bool hitAny = false;
            for (keel::usize k = 0u; k < n; ++k) {
                const keel::f64 cat = sd.x[k];
                const keel::f64 val = sd.y[k];
                if (!keel::is_finite(cat) || !keel::is_finite(val)) continue;
                keel::f64 v0 = sd.baseValue;
                keel::f64 v1 = val;
                if (sd.barStacked) {
                    if (k < sd.aux1.size() && keel::is_finite(sd.aux1[k])) {
                        v0 = sd.aux1[k];
                        v1 = v0 + val;
                    } else if (val >= 0.0) {
                        v0 = sPos[k];
                        v1 = v0 + val;
                        sPos[k] = v1;
                    } else {
                        v0 = sNeg[k];
                        v1 = v0 + val;
                        sNeg[k] = v1;
                    }
                }
                const keel::f64 cLoI = cat - halfSpan;
                const keel::f64 cHiI = cat + halfSpan;
                const keel::f64 vLoI = keel::min(v0, v1);
                const keel::f64 vHiI = keel::max(v0, v1);
                if (!sd.barHorizontal) {
                    if (fitY) {
                        if (cHiI >= wLo && cLoI <= wHi) {
                            includeVal(false, v0);
                            includeVal(false, v1);
                            hitAny = true;
                        }
                    } else {
                        if (vHiI >= wLo && vLoI <= wHi) {
                            includeVal(false, cLoI);
                            includeVal(false, cHiI);
                        }
                    }
                } else {
                    if (fitY) {
                        if (vHiI >= wLo && vLoI <= wHi) {
                            includeVal(false, cLoI);
                            includeVal(false, cHiI);
                        }
                    } else {
                        if (cHiI >= wLo && cLoI <= wHi) {
                            includeVal(false, v0);
                            includeVal(false, v1);
                            hitAny = true;
                        }
                    }
                }
            }
            if (((fitY && !sd.barHorizontal) || (!fitY && sd.barHorizontal)) &&
                hitAny && keel::is_finite(sd.baseValue)) {
                includeVal(false, sd.baseValue);
            }
            continue;
        }

        const keel::usize n = keel::min(sd.x.size(), sd.y.size());
        if (n == 0u) continue;

        const bool isConnected = (sd.kind == ChartKind::Line || sd.kind == ChartKind::Area || sd.kind == ChartKind::Stairs);
        const bool isStairs = (sd.kind == ChartKind::Stairs);
        const bool hasBaseline = (sd.kind == ChartKind::Area || sd.kind == ChartKind::Bar ||
                                  sd.kind == ChartKind::Stem || sd.kind == ChartKind::Histogram);
        bool seriesHit = false;

        for (keel::usize i = 0u; i < n; ++i) {
            const keel::f64 ind = fitY ? sd.x[i] : sd.y[i];
            const keel::f64 dep = fitY ? sd.y[i] : sd.x[i];
            if (!keel::is_finite(ind) || !keel::is_finite(dep)) continue;
            if (wLog && ind <= 0.0) continue;

            if (ind >= wLo && ind <= wHi) {
                if (!tgtLog || dep > 0.0) {
                    includeVal(false, dep);
                    seriesHit = true;
                }
                if (fitY && sd.kind == ChartKind::ErrorBar) {
                    if (i < sd.aux1.size() && keel::is_finite(sd.aux1[i])) {
                        includeVal(false, dep - keel::abs(sd.aux1[i]));
                    }
                    if (i < sd.aux2.size() && keel::is_finite(sd.aux2[i])) {
                        includeVal(false, dep + keel::abs(sd.aux2[i]));
                    }
                }
            }

            if (isConnected && i + 1u < n) {
                const keel::f64 ind1 = fitY ? sd.x[i + 1u] : sd.y[i + 1u];
                const keel::f64 dep1 = fitY ? sd.y[i + 1u] : sd.x[i + 1u];
                if (!keel::is_finite(ind1) || !keel::is_finite(dep1)) continue;
                if (wLog && ind1 <= 0.0) continue;
                if (tgtLog && (dep <= 0.0 || dep1 <= 0.0)) continue;

                const keel::f64 loI = keel::min(ind, ind1);
                const keel::f64 hiI = keel::max(ind, ind1);
                const keel::f64 bounds[2] = {wLo, wHi};
                for (keel::usize bi = 0u; bi < 2u; ++bi) {
                    const keel::f64 b = bounds[bi];
                    if (b > loI && b < hiI) {
                        if (isStairs && fitY) {
                            const keel::f64 stepDep = (ind <= ind1) ? dep : dep1;
                            includeVal(false, stepDep);
                            seriesHit = true;
                        } else {
                            const keel::f64 u0 = MapAxisCoord(ind, wLog);
                            const keel::f64 u1 = MapAxisCoord(ind1, wLog);
                            const keel::f64 ub = MapAxisCoord(b, wLog);
                            const keel::f64 du = u1 - u0;
                            if (keel::abs(du) > 1e-30) {
                                const keel::f64 t = (ub - u0) / du;
                                const keel::f64 v0 = MapAxisCoord(dep, tgtLog);
                                const keel::f64 v1 = MapAxisCoord(dep1, tgtLog);
                                includeVal(false, UnmapAxisCoord(v0 + t * (v1 - v0), tgtLog));
                                seriesHit = true;
                            }
                        }
                    }
                }
            }
        }

        if (fitY && hasBaseline && seriesHit && keel::is_finite(sd.baseValue)) {
            includeVal(false, sd.baseValue);
        }
    }

    if (!hasPrimary && !hasConst) return false;
    const keel::f64 rawLo = hasPrimary ? pLo : cLo;
    const keel::f64 rawHi = hasPrimary ? pHi : cHi;

    if (tgtLog) {
        const keel::f64 lLo = keel::log10(keel::max(1e-300, rawLo));
        const keel::f64 lHi = keel::log10(keel::max(1e-300, keel::max(rawLo, rawHi)));
        const keel::f64 span = lHi - lLo;
        const keel::f64 pad = (span < 1e-12) ? 0.5 : (span * 0.06);
        outLo = keel::pow(10.0, lLo - pad);
        outHi = keel::pow(10.0, lHi + pad);
    } else {
        const keel::f64 span = rawHi - rawLo;
        const keel::f64 pad = (span < 1e-12)
            ? keel::max(1e-6, keel::abs(rawLo) * 0.05 + 0.5)
            : (span * 0.06);
        outLo = rawLo - pad;
        outHi = rawHi + pad;
    }
    return keel::is_finite(outLo) && keel::is_finite(outHi) && (outHi > outLo);
}

[[nodiscard]] Rect ComputeAdjustedBoxMarquee(
    Rect pr,
    Vec2 startMouse,
    Vec2 curMouse,
    keel::u8 bandMask,
    bool aspectLocked
) noexcept {
    keel::f32 x0 = keel::clamp(keel::min(startMouse.x, curMouse.x), pr.x, pr.Right());
    keel::f32 x1 = keel::clamp(keel::max(startMouse.x, curMouse.x), pr.x, pr.Right());
    keel::f32 y0 = keel::clamp(keel::min(startMouse.y, curMouse.y), pr.y, pr.Bottom());
    keel::f32 y1 = keel::clamp(keel::max(startMouse.y, curMouse.y), pr.y, pr.Bottom());
    if (aspectLocked) {
        const keel::f32 aspect = pr.w / keel::max(1.0f, pr.h);
        keel::f32 bw = x1 - x0;
        keel::f32 bh = y1 - y0;
        if (bw > 2.0f && bh > 2.0f) {
            if (bw / bh < aspect) bw = bh * aspect;
            else bh = bw / aspect;
            const keel::f32 cx = 0.5f * (x0 + x1);
            const keel::f32 cy = 0.5f * (y0 + y1);
            x0 = cx - 0.5f * bw;
            x1 = cx + 0.5f * bw;
            y0 = cy - 0.5f * bh;
            y1 = cy + 0.5f * bh;
            if (x0 < pr.x) { x1 += pr.x - x0; x0 = pr.x; }
            if (x1 > pr.Right()) { x0 -= x1 - pr.Right(); x1 = pr.Right(); }
            if (y0 < pr.y) { y1 += pr.y - y0; y0 = pr.y; }
            if (y1 > pr.Bottom()) { y0 -= y1 - pr.Bottom(); y1 = pr.Bottom(); }
            x0 = keel::max(x0, pr.x);
            x1 = keel::min(x1, pr.Right());
            y0 = keel::max(y0, pr.y);
            y1 = keel::min(y1, pr.Bottom());
        }
        return Rect(x0, y0, x1 - x0, y1 - y0);
    }
    if (bandMask == kAxisMaskX) {
        return Rect(x0, pr.y, x1 - x0, pr.h);
    }
    if (bandMask == kAxisMaskY) {
        return Rect(pr.x, y0, pr.w, y1 - y0);
    }
    return Rect(x0, y0, x1 - x0, y1 - y0);
}

[[nodiscard]] keel::u8 ResolveBoxZoomBandMask(
    const AxesSceneView& ax,
    keel::u8 autoFitMask,
    bool ctrl,
    bool alt,
    bool aspectLocked
) noexcept {
    if (aspectLocked || ax.is3D || ax.polar) return kAxisMaskX | kAxisMaskY;
    if (ctrl && !alt) return kAxisMaskX;
    if (alt && !ctrl) return kAxisMaskY;
    if ((autoFitMask & (kAxisMaskY | kAxisMaskY2)) != 0u && (autoFitMask & kAxisMaskX) == 0u) return kAxisMaskX;
    if ((autoFitMask & kAxisMaskX) != 0u && (autoFitMask & (kAxisMaskY | kAxisMaskY2)) == 0u) return kAxisMaskY;
    return kAxisMaskX | kAxisMaskY;
}

void DrawAutoBadge(
    ICanvas& canvas,
    Rect r,
    bool active,
    bool hovered,
    Color accent,
    const UiTheme& theme
) {
    if (r.w < 10.0f || r.h < 10.0f) return;
    const Color bg = active
        ? accent.WithAlpha(hovered ? 245u : 220u)
        : theme.palette.surfaceElevated.WithAlpha(hovered ? 235u : 195u);
    const Color border = active
        ? accent
        : (hovered ? accent.WithAlpha(180u) : theme.palette.borderSubtle);
    const Color ink = active
        ? Color::BestTextColor(accent)
        : (hovered ? theme.palette.textPrimary : theme.palette.textSecondary);
    canvas.DrawRoundRect(r, 3.0f, bg, border, 1.0f);
    canvas.DrawTextBoxStyled("A", r, 9.5f, ink, FontStyle::Bold, 0.5f, 0.5f);
}

[[nodiscard]] Rect OffsetRectIfNonEmpty(Rect r, keel::f32 dx, keel::f32 dy) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f) return r;
    return Rect(r.x + dx, r.y + dy, r.w, r.h);
}

[[nodiscard]] Rect UnionRectIfNonEmpty(Rect a, Rect b) noexcept {
    const bool aValid = (a.w > 0.0f && a.h > 0.0f);
    const bool bValid = (b.w > 0.0f && b.h > 0.0f);
    if (!aValid) return bValid ? b : Rect{};
    if (!bValid) return a;
    const keel::f32 x0 = keel::min(a.x, b.x);
    const keel::f32 y0 = keel::min(a.y, b.y);
    const keel::f32 x1 = keel::max(a.Right(), b.Right());
    const keel::f32 y1 = keel::max(a.Bottom(), b.Bottom());
    return Rect(x0, y0, x1 - x0, y1 - y0);
}

[[nodiscard]] ResolvedAxesBox OffsetResolvedAxesBox(const ResolvedAxesBox& src, keel::f32 dx, keel::f32 dy) noexcept {
    ResolvedAxesBox out = src;
    out.cellBoundRect = OffsetRectIfNonEmpty(src.cellBoundRect, dx, dy);
    out.outerRect = OffsetRectIfNonEmpty(src.outerRect, dx, dy);
    out.cardRect = OffsetRectIfNonEmpty(src.cardRect, dx, dy);
    out.plotRect = OffsetRectIfNonEmpty(src.plotRect, dx, dy);
    out.colorbarRect = OffsetRectIfNonEmpty(src.colorbarRect, dx, dy);
    out.legendRect = OffsetRectIfNonEmpty(src.legendRect, dx, dy);
    out.xRulerRect = OffsetRectIfNonEmpty(src.xRulerRect, dx, dy);
    out.yLeftRulerRect = OffsetRectIfNonEmpty(src.yLeftRulerRect, dx, dy);
    out.yRightRulerRect = OffsetRectIfNonEmpty(src.yRightRulerRect, dx, dy);
    out.yLeftAutoBadgeRect = OffsetRectIfNonEmpty(src.yLeftAutoBadgeRect, dx, dy);
    out.yRightAutoBadgeRect = OffsetRectIfNonEmpty(src.yRightAutoBadgeRect, dx, dy);
    return out;
}

[[nodiscard]] Rect ComputeAxesCacheTile(
    Rect canvasBounds,
    Rect superTitleRect,
    bool hasSuperTitle,
    const AxesSceneView& ax,
    const ResolvedAxesBox& box
) noexcept {
    const bool hasCell = (box.cellBoundRect.w > 8.0f && box.cellBoundRect.h > 8.0f);
    Rect u{};
    if (hasCell) {
        u = box.cellBoundRect;
    } else if (ax.is3D) {
        const Rect pr = box.plotRect;
        const keel::f32 titlePad = box.titleFontSize * 1.5f + 6.0f;
        u = Rect(pr.x - 28.0f, pr.y - titlePad, pr.w + 52.0f, pr.h + 24.0f + titlePad);
    } else {
        u = box.plotRect;
    }
    u = UnionRectIfNonEmpty(u, box.cardRect);
    u = UnionRectIfNonEmpty(u, box.plotRect);
    if (box.hasColorbar && box.colorbarRect.w > 0.0f && box.colorbarRect.h > 0.0f) {
        Rect cb = box.colorbarRect;
        if (!hasCell) {
            if (box.colorbarHorizontal) {
                if (ax.colorbarLocation == "northoutside") {
                    cb.y -= 36.0f;
                    cb.h += 36.0f;
                } else {
                    cb.h += 36.0f;
                }
            } else {
                if (ax.colorbarLocation == "westoutside") {
                    cb.x -= 68.0f;
                    cb.w += 68.0f;
                } else {
                    cb.w += 68.0f;
                }
            }
        }
        u = UnionRectIfNonEmpty(u, cb);
    }
    if (box.hasLegend) {
        u = UnionRectIfNonEmpty(u, box.legendRect);
    }
    if (u.w <= 0.0f || u.h <= 0.0f) return {};

    keel::f32 x0 = keel::max(canvasBounds.x, keel::floor(u.x));
    keel::f32 y0 = keel::max(canvasBounds.y, keel::floor(u.y));
    const keel::f32 x1 = keel::min(canvasBounds.Right(), keel::ceil(u.Right()));
    const keel::f32 y1 = keel::min(canvasBounds.Bottom(), keel::ceil(u.Bottom()));
    if (hasSuperTitle && box.cellBoundRect.y >= superTitleRect.Bottom() - 0.5f) {
        y0 = keel::max(y0, keel::ceil(superTitleRect.Bottom()));
    }
    if (x1 <= x0 || y1 <= y0) return {};
    return Rect(x0, y0, x1 - x0, y1 - y0);
}

void HashSingleAxesForCache(keel::Fnv1aHasher& h, const AxesSceneView& ax) noexcept {
    h.add_int(ax.nodeId);
    h.add_int(ax.visible ? 1 : 0);
    h.add_int(ax.boxOn ? 1 : 0);
    h.add_int(ax.xGrid ? 1 : 0);
    h.add_int(ax.yGrid ? 1 : 0);
    h.add_int(ax.zGrid ? 1 : 0);
    h.add_int(ax.gridMinor ? 1 : 0);
    h.add_int(ax.xMinorGrid ? 1 : 0);
    h.add_int(ax.yMinorGrid ? 1 : 0);
    h.add_int(ax.zMinorGrid ? 1 : 0);
    h.add_int(keel::to_underlying(ax.gridLineStyle));
    h.add_int(keel::round_i64(keel::as<keel::f64>(ax.gridAlpha) * 1000.0));
    h.add_int(keel::to_underlying(ax.aspectPreset));
    h.add_int(ax.tightLimits ? 1 : 0);
    h.add_int(ax.titleVisible ? 1 : 0);
    h.add_int(ax.xLabelVisible ? 1 : 0);
    h.add_int(ax.yLabelVisible ? 1 : 0);
    h.add_int(ax.y2LabelVisible ? 1 : 0);
    h.add_int(ax.zLabelVisible ? 1 : 0);
    h.add_int(ax.cellLabelVisible ? 1 : 0);
    h.add_int(ax.colormapReversed ? 1 : 0);
    h.add_int(ax.legendVisible ? 1 : 0);
    h.add_int(ax.legendBoxOn ? 1 : 0);
    h.add_bytes(ax.legendLocation.data(), ax.legendLocation.size());
    h.add_int(ax.colorbarVisible ? 1 : 0);
    h.add_bytes(ax.colorbarLocation.data(), ax.colorbarLocation.size());
    h.add_int(ax.thetaClockwise ? 1 : 0);
    h.add_bytes(ax.thetaZeroLoc.data(), ax.thetaZeroLoc.size());
    h.add_int(ax.xReverse ? 1 : 0);
    h.add_int(ax.yReverse ? 1 : 0);
    h.add_int(ax.zReverse ? 1 : 0);
    h.add_int(ax.xLog ? 1 : 0);
    h.add_int(ax.yLog ? 1 : 0);
    h.add_int(ax.y2Log ? 1 : 0);
    h.add_int(ax.zLog ? 1 : 0);
    h.add_int(ax.hasDataAspect ? 1 : 0);
    if (ax.hasDataAspect) {
        h.add_bytes(&ax.darX, sizeof(keel::f64));
        h.add_bytes(&ax.darY, sizeof(keel::f64));
    }
    h.add_int(ax.hasPba ? 1 : 0);
    if (ax.hasPba) {
        h.add_bytes(&ax.pbaX, sizeof(keel::f64));
        h.add_bytes(&ax.pbaY, sizeof(keel::f64));
    }
    h.add_bytes(&ax.posLeft, sizeof(keel::f64));
    h.add_bytes(&ax.posBottom, sizeof(keel::f64));
    h.add_bytes(&ax.posWidth, sizeof(keel::f64));
    h.add_bytes(&ax.posHeight, sizeof(keel::f64));
    h.add_int(ax.posIsOuterSlot ? 1 : 0);
    h.add_int(keel::round_i64(keel::as<keel::f64>(ax.fontSize) * 100.0));
    h.add_int(ax.fontBold ? 1 : 0);
    h.add_int(ax.fontItalic ? 1 : 0);
    h.add_int(keel::round_i64(keel::as<keel::f64>(ax.xTickRot) * 10.0));
    h.add_int(keel::round_i64(keel::as<keel::f64>(ax.yTickRot) * 10.0));
    h.add_int(ax.yyEnabled ? 1 : 0);
    h.add_bytes(&ax.cLo, sizeof(keel::f64));
    h.add_bytes(&ax.cHi, sizeof(keel::f64));
    h.add_bytes(ax.title.data(), ax.title.size());
    h.add_bytes(ax.subtitle.data(), ax.subtitle.size());
    h.add_bytes(ax.xLabel.data(), ax.xLabel.size());
    h.add_bytes(ax.yLabel.data(), ax.yLabel.size());
    h.add_bytes(ax.yLabel2.data(), ax.yLabel2.size());
    h.add_bytes(ax.zLabel.data(), ax.zLabel.size());
    h.add_bytes(ax.colorbarLabel.data(), ax.colorbarLabel.size());
    h.add_int(ax.legendEntries.size());
    h.add_bytes(ax.colormapName.data(), ax.colormapName.size());
    h.add_int(ax.colormapLut.size());
    if (!ax.colormapLut.empty()) {
        const Color c0 = ax.colormapLut[0u];
        const Color c1 = ax.colormapLut[ax.colormapLut.size() - 1u];
        h.add_int(c0.r); h.add_int(c0.g); h.add_int(c0.b);
        h.add_int(c1.r); h.add_int(c1.g); h.add_int(c1.b);
    }
    h.add_int(ax.series.size());
    for (keel::usize s = 0u; s < ax.series.size(); ++s) {
        const SeriesSceneView& sd = ax.series[s];
        h.add_int(sd.nodeId);
        h.add_int(keel::to_underlying(sd.kind));
        h.add_int(sd.visible ? 1 : 0);
        h.add_int(sd.is3D ? 1 : 0);
        h.add_int(sd.gridRows);
        h.add_int(sd.gridCols);
        h.add_int(sd.imageRows);
        h.add_int(sd.imageCols);
        h.add_int(sd.color.r); h.add_int(sd.color.g); h.add_int(sd.color.b);
        h.add_int(keel::to_underlying(sd.lineStyle));
        h.add_int(keel::round_i64(keel::as<keel::f64>(sd.lineWidth) * 100.0));
        h.add_bytes(sd.marker.data(), sd.marker.size());
        h.add_int(keel::round_i64(keel::as<keel::f64>(sd.markerSize) * 100.0));
        h.add_int(keel::to_underlying(sd.faceMode));
        h.add_int(sd.faceColor.r); h.add_int(sd.faceColor.g); h.add_int(sd.faceColor.b);
        h.add_int(keel::round_i64(keel::as<keel::f64>(sd.faceAlpha) * 1000.0));
        h.add_int(keel::to_underlying(sd.edgeMode));
        h.add_int(sd.edgeColor.r); h.add_int(sd.edgeColor.g); h.add_int(sd.edgeColor.b);
        h.add_int(keel::to_underlying(sd.markerFaceMode));
        h.add_int(sd.markerFaceColor.r); h.add_int(sd.markerFaceColor.g); h.add_int(sd.markerFaceColor.b);
        h.add_int(keel::to_underlying(sd.markerEdgeMode));
        h.add_int(sd.markerEdgeColor.r); h.add_int(sd.markerEdgeColor.g); h.add_int(sd.markerEdgeColor.b);
        h.add_int(sd.x.size());
        h.add_int(sd.y.size());
        h.add_int(sd.z.size());
        h.add_int(sd.imagePixels.size());
        if (!sd.x.empty()) {
            h.add_bytes(&sd.x.front(), sizeof(keel::f64));
            h.add_bytes(&sd.x.back(), sizeof(keel::f64));
        }
        if (!sd.y.empty()) {
            h.add_bytes(&sd.y.front(), sizeof(keel::f64));
            h.add_bytes(&sd.y.back(), sizeof(keel::f64));
        }
        h.add_int(sd.cdata.size());
        if (sd.kind == ChartKind::Text) {
            h.add_bytes(sd.label.data(), sd.label.size());
            h.add_int(sd.halign);
            h.add_int(sd.valign);
            h.add_int(sd.textClip ? 1 : 0);
            h.add_int(sd.textBox ? 1 : 0);
            h.add_int(keel::round_i64(keel::as<keel::f64>(sd.textMargin) * 100.0));
            h.add_int(keel::round_i64(keel::as<keel::f64>(sd.textRotation) * 10.0));
            h.add_int(keel::round_i64(keel::as<keel::f64>(sd.fontSize) * 100.0));
            h.add_int(sd.fontBold ? 1 : 0);
            h.add_int(sd.fontItalic ? 1 : 0);
        }
    }
}

void HashAxesLocalStyleOverrides(keel::Fnv1aHasher& h, const AxesInteractiveState& s) noexcept {
    h.add_int(s.hasGridOverride ? 1 : 0);
    h.add_int(s.overrideMajorGrid ? 1 : 0);
    h.add_int(s.overrideMinorGrid ? 1 : 0);
    h.add_int(s.gridMajorOverrideMask);
    h.add_int(s.gridMajorOverrideValues);
    h.add_int(s.gridMinorOverrideMask);
    h.add_int(s.gridMinorOverrideValues);
    h.add_int(s.hasGridStyleOverride ? 1 : 0);
    h.add_int(keel::to_underlying(s.overrideGridStyle));
    h.add_int(s.hasGridAlphaOverride ? 1 : 0);
    h.add_int(keel::round_i64(keel::as<keel::f64>(s.overrideGridAlpha) * 1000.0));
    h.add_int(s.hasVisibleOverride ? 1 : 0);
    h.add_int(s.overrideAxesVisible ? 1 : 0);
    h.add_int(s.hasBoxOverride ? 1 : 0);
    h.add_int(s.overrideBoxOn ? 1 : 0);
    h.add_int(s.overrideReverseMask);
    h.add_int(s.overrideReverseValueMask);
    h.add_int(s.overrideLogMask);
    h.add_int(s.overrideLogValueMask);
    h.add_int(s.hasAspectOverride ? 1 : 0);
    h.add_int(keel::to_underlying(s.overrideAspectPreset));
    h.add_int(s.hasFitTightOverride ? 1 : 0);
    h.add_int(s.fitTightAxisMask);
    h.add_int(s.hasPolarClockwiseOverride ? 1 : 0);
    h.add_int(s.overridePolarClockwise ? 1 : 0);
    h.add_int(s.polarZeroLocOverride.size());
    h.add_bytes(s.polarZeroLocOverride.data(), s.polarZeroLocOverride.size());
    h.add_int(s.labelVisOverrideMask);
    h.add_int(s.labelVisOverrideValues);
    h.add_int(s.hasCellLabelsOverride ? 1 : 0);
    h.add_int(s.overrideCellLabelsVisible ? 1 : 0);
    h.add_int(s.hasLegendOverride ? 1 : 0);
    h.add_int(s.overrideLegendVisible ? 1 : 0);
    h.add_int(s.hasLegendBoxOverride ? 1 : 0);
    h.add_int(s.overrideLegendBoxOn ? 1 : 0);
    h.add_int(s.legendLocationOverride.size());
    h.add_bytes(s.legendLocationOverride.data(), s.legendLocationOverride.size());
    h.add_int(s.hasColorbarOverride ? 1 : 0);
    h.add_int(s.overrideColorbarVisible ? 1 : 0);
    h.add_int(s.colorbarLocationOverride.size());
    h.add_bytes(s.colorbarLocationOverride.data(), s.colorbarLocationOverride.size());
    h.add_int(s.colormapOverride.size());
    h.add_bytes(s.colormapOverride.data(), s.colormapOverride.size());
    h.add_int(s.hasColormapReversedOverride ? 1 : 0);
    h.add_int(s.overrideColormapReversed ? 1 : 0);
    h.add_int(s.climOverrideMode);
    h.add_int(s.hiddenSeriesIds.size());
    for (keel::usize i = 0u; i < s.hiddenSeriesIds.size(); ++i) {
        h.add_int(s.hiddenSeriesIds[i]);
    }
}

void HashAxesStateForCache(keel::Fnv1aHasher& h, const AxesInteractiveState& s) noexcept {
    h.add_int(s.axesNodeId);
    h.add_bytes(&s.xLo, sizeof(keel::f64));
    h.add_bytes(&s.xHi, sizeof(keel::f64));
    h.add_bytes(&s.yLo, sizeof(keel::f64));
    h.add_bytes(&s.yHi, sizeof(keel::f64));
    h.add_bytes(&s.y2Lo, sizeof(keel::f64));
    h.add_bytes(&s.y2Hi, sizeof(keel::f64));
    h.add_bytes(&s.zLo, sizeof(keel::f64));
    h.add_bytes(&s.zHi, sizeof(keel::f64));
    h.add_bytes(&s.rLo, sizeof(keel::f64));
    h.add_bytes(&s.rHi, sizeof(keel::f64));
    h.add_bytes(&s.viewAz, sizeof(keel::f64));
    h.add_bytes(&s.viewEl, sizeof(keel::f64));
    h.add_bytes(&s.zoom3D, sizeof(keel::f64));
    h.add_bytes(&s.pan3DX, sizeof(keel::f64));
    h.add_bytes(&s.pan3DY, sizeof(keel::f64));
    h.add_int(s.autoFitMask);
    HashAxesLocalStyleOverrides(h, s);
}

[[nodiscard]] bool AxesHasWidthDependentClientLod(const AxesSceneView& ax) noexcept {
    if (ax.is3D || ax.polar) return false;
    for (keel::usize i = 0u; i < ax.series.size(); ++i) {
        const SeriesSceneView& sd = ax.series[i];
        if (!sd.visible || sd.isPreDecimated || sd.is3D) continue;
        if ((sd.kind == ChartKind::Line || sd.kind == ChartKind::Stairs || sd.kind == ChartKind::Area) &&
            keel::min(sd.x.size(), sd.y.size()) > 800u) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] keel::u64 ComputeSingleAxesContentHash(
    const FigureSceneView& fig,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    keel::ArrayRef<AxesInteractiveState> allStates,
    keel::i32 focusedAxesId,
    keel::f32 scale,
    keel::u32 finalizedWidthBucket,
    bool opaqueTileBg = true
) noexcept {
    keel::Fnv1aHasher h;
    h.add_int(0x4158434E543031ULL);
    h.add_int(fig.figNodeId);
    h.add_int(fig.sceneGeneration);
    if (AxesHasWidthDependentClientLod(ax)) {
        h.add_int(finalizedWidthBucket);
    }
    h.add_int(opaqueTileBg ? 1 : 0);
    h.add_int(focusedAxesId);
    h.add_int(keel::to_underlying(fig.canvasTheme));
    h.add_int(keel::to_underlying(fig.seriesPalette));
    h.add_int(fig.hasCustomSeriesPalette ? 1 : 0);
    h.add_int(fig.bgColor.r); h.add_int(fig.bgColor.g); h.add_int(fig.bgColor.b);
    h.add_int(keel::round_i64(keel::as<keel::f64>(scale) * 100.0));
    HashSingleAxesForCache(h, ax);
    HashAxesStateForCache(h, st);
    for (keel::usize i = 0u; i < allStates.size(); ++i) {
        h.add_int(allStates[i].axesNodeId);
        h.add_int(allStates[i].hasColorbarOverride ? 1 : 0);
        h.add_int(allStates[i].overrideColorbarVisible ? 1 : 0);
        h.add_int(allStates[i].colorbarLocationOverride.size());
        h.add_bytes(allStates[i].colorbarLocationOverride.data(), allStates[i].colorbarLocationOverride.size());
        h.add_int(allStates[i].hasLegendOverride ? 1 : 0);
        h.add_int(allStates[i].overrideLegendVisible ? 1 : 0);
        h.add_int(allStates[i].legendLocationOverride.size());
        h.add_bytes(allStates[i].legendLocationOverride.data(), allStates[i].legendLocationOverride.size());
    }
    return h.state;
}

[[nodiscard]] bool IsAxisZoomedInForTile(
    keel::f64 limLo,
    keel::f64 limHi,
    keel::f64 autoLo,
    keel::f64 autoHi,
    bool isLog
) noexcept {
    if (!keel::is_finite(limLo) || !keel::is_finite(limHi) || !(limHi > limLo) ||
        !keel::is_finite(autoLo) || !keel::is_finite(autoHi) || !(autoHi > autoLo)) {
        return false;
    }
    if (isLog && (!(limHi > 0.0) || !(autoHi > 0.0))) return false;
    const keel::f64 uLo = isLog ? keel::log10(keel::max(1e-300, limLo)) : limLo;
    const keel::f64 uHi = isLog ? keel::log10(keel::max(1e-300, limHi)) : limHi;
    const keel::f64 aLo = isLog ? keel::log10(keel::max(1e-300, autoLo)) : autoLo;
    const keel::f64 aHi = isLog ? keel::log10(keel::max(1e-300, autoHi)) : autoHi;
    const keel::f64 aSpan = aHi - aLo;
    const keel::f64 uSpan = uHi - uLo;
    return (aSpan > 1e-12 && uSpan > 0.0 && uSpan < 0.78 * aSpan);
}

void HashQuantizedTileAxis(keel::Fnv1aHasher& h, keel::f64 limLo, keel::f64 limHi, bool isLog) noexcept {
    if (!keel::is_finite(limLo) || !keel::is_finite(limHi) || !(limHi > limLo) || (isLog && !(limHi > 0.0))) {
        h.add_int(0);
        return;
    }
    const keel::f64 uLo = isLog ? keel::log10(keel::max(1e-300, limLo)) : limLo;
    const keel::f64 uHi = isLog ? keel::log10(keel::max(1e-300, limHi)) : limHi;
    const keel::f64 uSpan = uHi - uLo;
    if (!(uSpan > 0.0) || !keel::is_finite(uSpan)) {
        h.add_int(0);
        return;
    }
    const keel::f64 exp2 = keel::floor(keel::log2(uSpan) + 1e-9);
    const keel::f64 step = keel::pow(2.0, exp2) * 0.5;
    if (!(step > 0.0) || !keel::is_finite(step)) {
        h.add_int(0);
        return;
    }
    h.add_int(keel::round_i64(keel::floor((uLo - 0.5 * uSpan) / step)));
    h.add_int(keel::round_i64(keel::ceil((uHi + 0.5 * uSpan) / step)));
    h.add_int(keel::round_i64(exp2));
}

[[nodiscard]] bool AxesHasViewportDependentHostLod(
    const AxesSceneView& ax,
    const AxesInteractiveState* st
) noexcept {
    if (ax.is3D || ax.polar) return false;
    for (keel::usize s = 0u; s < ax.series.size(); ++s) {
        const SeriesSceneView& sd = ax.series[s];
        if (!sd.visible || !sd.isPreDecimated) continue;
        if (sd.kind == ChartKind::Line || sd.kind == ChartKind::Stairs ||
            sd.kind == ChartKind::Area || sd.kind == ChartKind::Stem ||
            sd.kind == ChartKind::Scatter) {
            return true;
        }
        if (sd.kind == ChartKind::Surface && !sd.is3D && st != nullptr && st->hasLocalLimits) {
            const bool ry = sd.rightYAxis && ax.yyEnabled;
            const bool zoomedX = IsAxisZoomedInForTile(st->xLo, st->xHi, ax.autoXLo, ax.autoXHi, ax.xLog);
            const bool zoomedY = IsAxisZoomedInForTile(
                ry ? st->y2Lo : st->yLo,
                ry ? st->y2Hi : st->yHi,
                ry ? ax.autoY2Lo : ax.autoYLo,
                ry ? ax.autoY2Hi : ax.autoYHi,
                ry ? ax.y2Log : ax.yLog
            );
            if (zoomedX || zoomedY) return true;
        }
    }
    return false;
}

[[nodiscard]] bool AxesNeedsLiveHostViewportLod(
    const FigureSceneView& scene,
    const AxesSceneView& draggedAx,
    keel::ArrayRef<AxesInteractiveState> states
) noexcept {
    auto findState = [&](keel::i32 id) noexcept -> const AxesInteractiveState* {
        for (keel::usize i = 0u; i < states.size(); ++i) {
            if (states[i].axesNodeId == id) return &states[i];
        }
        return nullptr;
    };
    if (AxesHasViewportDependentHostLod(draggedAx, findState(draggedAx.nodeId))) return true;
    if (draggedAx.linkGroupId >= 0) {
        for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
            const AxesSceneView& other = scene.axes[i];
            if (other.nodeId == draggedAx.nodeId) continue;
            if (other.linkGroupId == draggedAx.linkGroupId && (other.linkX || other.linkY)) {
                if (AxesHasViewportDependentHostLod(other, findState(other.nodeId))) return true;
            }
        }
    }
    return false;
}

[[nodiscard]] keel::u64 ComputeHostViewportLodHash(
    const FigureSceneView& scene,
    keel::ArrayRef<AxesInteractiveState> states
) noexcept {
    keel::Fnv1aHasher h;
    h.add_int(0x484F53544C4F4431ULL);
    h.add_int(scene.figNodeId);
    auto findState = [&](keel::i32 id) noexcept -> const AxesInteractiveState* {
        for (keel::usize i = 0u; i < states.size(); ++i) {
            if (states[i].axesNodeId == id) return &states[i];
        }
        return nullptr;
    };
    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        const AxesSceneView& ax = scene.axes[i];
        if (ax.is3D || ax.polar) continue;
        const AxesInteractiveState* st = findState(ax.nodeId);
        if (st == nullptr || !st->hasLocalLimits) continue;
        bool has1DPreDec = false;
        bool need1DEdgeTileHash = false;
        bool hasSurfPreDec = false;
        bool surfY2 = false;
        bool hasScatterPreDec = false;
        bool scatterY2 = false;
        bool hasValidAutoX = keel::is_finite(ax.autoXLo) && keel::is_finite(ax.autoXHi) &&
                             (ax.autoXHi > ax.autoXLo) && (!ax.xLog || ax.autoXHi > 0.0);
        const keel::f64 uAutoLo = hasValidAutoX
            ? (ax.xLog ? keel::log10(keel::max(1e-300, ax.autoXLo)) : ax.autoXLo)
            : 0.0;
        const keel::f64 uAutoHi = hasValidAutoX
            ? (ax.xLog ? keel::log10(keel::max(1e-300, ax.autoXHi)) : ax.autoXHi)
            : 0.0;
        const keel::f64 uAutoSpan = uAutoHi - uAutoLo;
        if (!(uAutoSpan > 0.0) || !keel::is_finite(uAutoSpan)) {
            hasValidAutoX = false;
        }
        const bool hasValidBaseAx = keel::is_finite(ax.xLo) && keel::is_finite(ax.xHi) &&
                                    (ax.xHi > ax.xLo) && (!ax.xLog || ax.xHi > 0.0);
        const keel::f64 uBaseAxLo = hasValidBaseAx
            ? (ax.xLog ? keel::log10(keel::max(1e-300, ax.xLo)) : ax.xLo)
            : 0.0;
        const keel::f64 uBaseAxHi = hasValidBaseAx
            ? (ax.xLog ? keel::log10(keel::max(1e-300, ax.xHi)) : ax.xHi)
            : 0.0;
        const keel::f64 uBaseAxSpan = (hasValidBaseAx && keel::is_finite(uBaseAxHi - uBaseAxLo))
            ? (uBaseAxHi - uBaseAxLo)
            : 0.0;
        bool all1DCoverAutoDomain = hasValidAutoX;
        for (keel::usize s = 0u; s < ax.series.size(); ++s) {
            const SeriesSceneView& sd = ax.series[s];
            if (!sd.visible || !sd.isPreDecimated) continue;
            if (sd.kind == ChartKind::Line || sd.kind == ChartKind::Stairs ||
                sd.kind == ChartKind::Area || sd.kind == ChartKind::Stem) {
                has1DPreDec = true;
                if (sd.x.size() >= 2u && keel::is_finite(sd.x.front()) && keel::is_finite(sd.x.back()) &&
                    keel::is_finite(st->xLo) && keel::is_finite(st->xHi) && (st->xHi > st->xLo)) {
                    const keel::f64 bufLo = keel::min(sd.x.front(), sd.x.back());
                    const keel::f64 bufHi = keel::max(sd.x.front(), sd.x.back());
                    const keel::f64 uLo = ax.xLog ? keel::log10(keel::max(1e-300, st->xLo)) : st->xLo;
                    const keel::f64 uHi = ax.xLog ? keel::log10(keel::max(1e-300, st->xHi)) : st->xHi;
                    const keel::f64 uBufLo = ax.xLog ? keel::log10(keel::max(1e-300, bufLo)) : bufLo;
                    const keel::f64 uBufHi = ax.xLog ? keel::log10(keel::max(1e-300, bufHi)) : bufHi;
                    const keel::f64 uSpan = uHi - uLo;
                    const keel::f64 uBufSpan = (keel::is_finite(uBufLo) && keel::is_finite(uBufHi)) ? (uBufHi - uBufLo) : 0.0;
                    const bool bufCoversFullAuto =
                        hasValidAutoX &&
                        (uBufSpan > 0.0) &&
                        (uBufLo <= uAutoLo + 0.06 * uAutoSpan) &&
                        (uBufHi >= uAutoHi - 0.06 * uAutoSpan) &&
                        (!ax.hasExplicitXLim || uBaseAxSpan >= 0.85 * uBufSpan);
                    if (!bufCoversFullAuto) {
                        all1DCoverAutoDomain = false;
                        if (uSpan > 0.0 && keel::is_finite(uBufLo) && keel::is_finite(uBufHi)) {
                            const keel::f64 guard = 0.15 * uSpan;
                            if (uLo <= uBufLo + guard || uHi >= uBufHi - guard) {
                                need1DEdgeTileHash = true;
                            }
                        }
                    }
                } else {
                    all1DCoverAutoDomain = false;
                }
            } else if (sd.kind == ChartKind::Surface && !sd.is3D) {
                hasSurfPreDec = true;
                if (sd.rightYAxis && ax.yyEnabled) surfY2 = true;
            } else if (sd.kind == ChartKind::Scatter && !sd.is3D) {
                hasScatterPreDec = true;
                if (sd.rightYAxis && ax.yyEnabled) scatterY2 = true;
            }
        }
        if (!has1DPreDec && !hasSurfPreDec && !hasScatterPreDec) continue;
        if (has1DPreDec && !all1DCoverAutoDomain && (st->xLo < ax.autoXLo || st->xHi > ax.autoXHi)) {
            need1DEdgeTileHash = true;
        }
        const QuantizedAxisTileKey tx = has1DPreDec
            ? Decimator::ComputeQuantized1DTile(ax.autoXLo, ax.autoXHi, st->xLo, st->xHi, ax.xLog)
            : QuantizedAxisTileKey{};
        const bool zx = hasSurfPreDec
            ? IsAxisZoomedInForTile(st->xLo, st->xHi, ax.autoXLo, ax.autoXHi, ax.xLog)
            : false;
        const bool zy = hasSurfPreDec
            ? IsAxisZoomedInForTile(
                surfY2 ? st->y2Lo : st->yLo,
                surfY2 ? st->y2Hi : st->yHi,
                surfY2 ? ax.autoY2Lo : ax.autoYLo,
                surfY2 ? ax.autoY2Hi : ax.autoYHi,
                surfY2 ? ax.y2Log : ax.yLog
            )
            : false;
        const bool lineLodActive = has1DPreDec && (tx.active || need1DEdgeTileHash);
        const bool surfLodActive = hasSurfPreDec && (zx || zy);
        if (!lineLodActive && !surfLodActive && !hasScatterPreDec) {
            continue;
        }
        h.add_int(ax.nodeId);
        if (lineLodActive) {
            h.add_int(tx.active ? 1 : 0);
            h.add_int(tx.scaleExp);
            h.add_int(tx.qLoIdx);
            h.add_int(tx.qHiIdx);
            h.add_int(need1DEdgeTileHash ? 1 : 0);
            if (!tx.active && need1DEdgeTileHash) {
                HashQuantizedTileAxis(h, st->xLo, st->xHi, ax.xLog);
            }
        }
        if (surfLodActive) {
            h.add_int(zx ? 1 : 0);
            h.add_int(zy ? 1 : 0);
            if (zx) HashQuantizedTileAxis(h, st->xLo, st->xHi, ax.xLog);
            if (zy) HashQuantizedTileAxis(h, surfY2 ? st->y2Lo : st->yLo, surfY2 ? st->y2Hi : st->yHi, surfY2 ? ax.y2Log : ax.yLog);
        }
        if (hasScatterPreDec) {
            auto hashQuarterSpan = [&](keel::f64 lo, keel::f64 hi, bool isLog) noexcept {
                if (!keel::is_finite(lo) || !keel::is_finite(hi) || !(hi > lo) || (isLog && !(hi > 0.0))) {
                    h.add_int(0);
                    return;
                }
                const keel::f64 uLo = isLog ? keel::log10(keel::max(1e-300, lo)) : lo;
                const keel::f64 uHi = isLog ? keel::log10(keel::max(1e-300, hi)) : hi;
                const keel::f64 span = uHi - uLo;
                if (!(span > 0.0) || !keel::is_finite(span)) {
                    h.add_int(0);
                    return;
                }
                const keel::f64 step = keel::pow(2.0, keel::floor(keel::log2(span) + 1e-9)) * 0.25;
                if (!(step > 0.0) || !keel::is_finite(step)) {
                    h.add_int(0);
                    return;
                }
                h.add_int(keel::round_i64(keel::floor(uLo / step)));
                h.add_int(keel::round_i64(keel::ceil(uHi / step)));
            };
            hashQuarterSpan(st->xLo, st->xHi, ax.xLog);
            hashQuarterSpan(scatterY2 ? st->y2Lo : st->yLo, scatterY2 ? st->y2Hi : st->yHi, scatterY2 ? ax.y2Log : ax.yLog);
        }
    }
    return h.state;
}

[[nodiscard]] keel::u64 ComputeSceneCacheHash(
    const FigureSceneView& fig,
    keel::ArrayRef<AxesInteractiveState> states,
    Rect bounds,
    keel::i32 focusedAxesId,
    keel::f32 scale,
    keel::u32 finalizedWidthBucket
) noexcept {
    keel::Fnv1aHasher h;
    h.add_int(fig.figNodeId);
    h.add_int(fig.sceneGeneration);
    for (keel::usize a = 0u; a < fig.axes.size(); ++a) {
        if (AxesHasWidthDependentClientLod(fig.axes[a])) {
            h.add_int(finalizedWidthBucket);
            break;
        }
    }
    h.add_int(focusedAxesId);
    h.add_int(fig.superTitleVisible ? 1 : 0);
    h.add_bytes(fig.superTitle.data(), fig.superTitle.size());
    h.add_int(keel::round_i64(keel::as<keel::f64>(fig.superTitleFontSize) * 100.0));
    h.add_int(fig.superTitleBold ? 1 : 0);
    h.add_int(keel::to_underlying(fig.canvasTheme));
    h.add_int(keel::to_underlying(fig.seriesPalette));
    h.add_int(fig.hasCustomSeriesPalette ? 1 : 0);
    h.add_int(fig.bgColor.r); h.add_int(fig.bgColor.g); h.add_int(fig.bgColor.b);
    h.add_int(keel::round_i64(bounds.w));
    h.add_int(keel::round_i64(bounds.h));
    h.add_int(keel::round_i64(keel::as<keel::f64>(scale) * 100.0));
    h.add_int(fig.axes.size());
    for (keel::usize a = 0u; a < fig.axes.size(); ++a) {
        HashSingleAxesForCache(h, fig.axes[a]);
    }
    for (keel::usize i = 0u; i < states.size(); ++i) {
        HashAxesStateForCache(h, states[i]);
    }
    return h.state;
}

} // namespace

void FigureCanvas::CancelPendingWheelCommit(keel::i32 axesId) noexcept {
    if (axesId < 0 || m_wheelAxesId == axesId) {
        m_wheelLodPending = false;
        m_pendingWheelAxisMask = 0u;
        m_wheelAxesId = -1;
    }
}

FigureCanvas::FigureCanvas() noexcept
    : m_layerInstanceId(NextCanvasLayerInstanceId()) {}

FigureCanvas::~FigureCanvas() noexcept {
    if (m_alive) {
        *m_alive = false;
    }
}

void FigureCanvas::Reset() noexcept {
    m_lastFigNodeId = -1;
    m_lastSceneGen = 0u;
    m_activeAxesId = -1;
    m_tool = PlotTool::Pan;
    m_userSelectedTool = false;
    m_axesStates.clear();
    m_layoutBoxes.clear();
    m_pinnedTips.clear();
    m_pendingPinReplaceLast = false;
    m_hasFinalizedScene = false;
    m_finalizedSceneKey = 0u;
    m_frameScene = FigureSceneView{};
    m_frameArena.reset();
    m_lastNotifiedViewportW = 0u;
    m_lastNotifiedViewportH = 0u;
    m_axesBakedGeoms.clear();
    m_prevObservedBounds = {};
    m_prevUiViewport = {};
    m_prevOptFixedW = -1.0f;
    m_prevOptFixedH = -1.0f;
    m_lastResizeSec = -100.0;
    m_lastResizeFrame = 0u;
    m_frozenFinalizeApproxW = 0u;
    m_resizeActive = false;
    m_pendingResizeViewportNotify = false;
    m_hasHoverReadout = false;
    m_hoveredSubplotId = -1;
    m_hasHoverTip = false;
    m_dragMode = DragMode::None;
    m_dragRuler = RulerZone::None;
    m_dragPanAxisMask = 0u;
    m_dragMoved = false;
    m_dragCtrl = false;
    m_dragAlt = false;
    m_hoveredRulerAxesId = -1;
    m_hoveredRulerZone = RulerZone::None;
    m_hoveredAutoBadge = false;
    m_hoveredAutoBadgeRight = false;
    CancelPendingWheelCommit();
    m_lastPanLodSec = -100.0;
    m_lastDragMotionSec = -100.0;
    m_prevDragMotionMouse = {};
    m_hostMotionNotified = false;
    m_lastEmittedHostLodHash = 0u;
    m_lastLayoutBounds = {};
    m_lastLayoutFocusedId = -2;
    m_lastLayoutFigNodeId = -1;
    m_lastLayoutAxesCount = 0u;
    m_baseCache.Invalidate();
    m_surfaceCache.Clear();
    m_figStyle.Reset();
    ++m_layerEpoch;
}

FigureSceneView FigureCanvas::ApplyLocalFigureOverrides(const FigureSceneView& rawScene, bool ideIsDark) const noexcept {
    FigureSceneView eff = rawScene;
    if (m_figStyle.hasCanvasThemeOverride) {
        eff.canvasTheme = m_figStyle.canvasThemeOverride;
    }
    if (m_figStyle.hasSeriesPaletteOverride) {
        eff.seriesPalette = m_figStyle.seriesPaletteOverride;
        eff.hasCustomSeriesPalette = m_figStyle.customSeriesPaletteOverride;
    }
    if (m_figStyle.hasSuperTitleVisibleOverride) {
        eff.superTitleVisible = m_figStyle.superTitleVisibleOverride;
    }
    eff.bgColor = ResolveEffectiveFigureBg(eff, ideIsDark);
    return eff;
}

AxesInteractiveState* FigureCanvas::FindOrCreateAxesState(const AxesSceneView& ax) {
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        if (m_axesStates[i].axesNodeId == ax.nodeId) {
            return &m_axesStates[i];
        }
    }
    AxesInteractiveState st;
    st.axesNodeId = ax.nodeId;
    st.ReconcileRawStyleChanges(ax);
    st.SyncFromSceneIfIdle(ax);
    m_axesStates.push_back(keel::move(st));
    return &m_axesStates.back();
}

const AxesInteractiveState* FigureCanvas::FindAxesState(keel::i32 axesId) const noexcept {
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        if (m_axesStates[i].axesNodeId == axesId) return &m_axesStates[i];
    }
    return nullptr;
}

const AxesSceneView* FigureCanvas::FindAxes(const FigureSceneView& scene, keel::i32 axesId) const noexcept {
    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        if (scene.axes[i].nodeId == axesId) return &scene.axes[i];
    }
    return nullptr;
}

void FigureCanvas::SyncStatesFromScene(const FigureSceneView& scene) {
    if (scene.figNodeId != m_lastFigNodeId) {
        m_lastFigNodeId = scene.figNodeId;
        m_lastSceneGen = scene.sceneGeneration;
        m_axesStates.clear();
        m_pinnedTips.clear();
        m_pendingPinReplaceLast = false;
        m_hasFinalizedScene = false;
        m_finalizedSceneKey = 0u;
        m_lastNotifiedViewportW = 0u;
        m_lastNotifiedViewportH = 0u;
        m_lastEmittedHostLodHash = 0u;
        m_hasHoverTip = false;
        m_hoveredSubplotId = -1;
        m_dragMoved = false;
        CancelPendingWheelCommit();
        m_activeAxesId = scene.currentAxesId;
        m_figStyle.Reset();
        m_baseCache.Invalidate();
        m_surfaceCache.Clear();
    } else if (scene.sceneGeneration != m_lastSceneGen) {
        m_lastSceneGen = scene.sceneGeneration;
        m_baseCache.Invalidate();
    }

    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        AxesInteractiveState* st = FindOrCreateAxesState(scene.axes[i]);
        if (m_dragMode == DragMode::None && !m_wheelLodPending) {
            st->SyncFromSceneIfIdle(scene.axes[i]);
        }
    }

    // Prune closed axes
    keel::usize idx = 0u;
    while (idx < m_axesStates.size()) {
        bool alive = false;
        for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
            if (scene.axes[i].nodeId == m_axesStates[idx].axesNodeId) {
                alive = true;
                break;
            }
        }
        if (!alive) {
            m_axesStates.swap_remove(idx);
        } else {
            ++idx;
        }
    }

    if (m_activeAxesId < 0 || FindAxes(scene, m_activeAxesId) == nullptr) {
        m_activeAxesId = (scene.currentAxesId >= 0)
            ? scene.currentAxesId
            : (scene.axes.empty() ? -1 : scene.axes[0u].nodeId);
    }
}

bool FigureCanvas::IsDataAspectLocked(const AxesSceneView& ax) const noexcept {
    return !ax.polar && !ax.is3D && ax.hasDataAspect && ax.darX > 0.0 && ax.darY > 0.0;
}

bool FigureCanvas::ApplyAutoFitToState(const AxesSceneView& ax, AxesInteractiveState& st) const noexcept {
    if (ax.polar || ax.is3D || ax.has3DContent || ax.isHeatmap || st.autoFitMask == 0u || IsDataAspectLocked(ax)) {
        return false;
    }
    bool changed = false;
    auto updateRange = [&](keel::f64& lo, keel::f64& hi, keel::f64 nLo, keel::f64 nHi, keel::u8 bit) noexcept {
        const keel::f64 tol = 1e-12 * keel::max(1.0, keel::max(keel::abs(hi - lo), keel::abs(nHi - nLo)));
        if (keel::abs(nLo - lo) > tol || keel::abs(nHi - hi) > tol) {
            lo = nLo;
            hi = nHi;
            st.MarkLocalLimitAxes(bit);
            changed = true;
        }
    };
    if ((st.autoFitMask & kAxisMaskY) != 0u) {
        keel::f64 nLo = 0.0, nHi = 0.0;
        if (ComputeVisibleAxisFit(ax, st, true, false, nLo, nHi)) {
            updateRange(st.yLo, st.yHi, nLo, nHi, kAxisMaskY);
        }
    }
    if (ax.yyEnabled && (st.autoFitMask & kAxisMaskY2) != 0u) {
        keel::f64 nLo = 0.0, nHi = 0.0;
        if (ComputeVisibleAxisFit(ax, st, true, true, nLo, nHi)) {
            updateRange(st.y2Lo, st.y2Hi, nLo, nHi, kAxisMaskY2);
        }
    }
    if ((st.autoFitMask & kAxisMaskX) != 0u) {
        keel::f64 nLo = 0.0, nHi = 0.0;
        if (ComputeVisibleAxisFit(ax, st, false, false, nLo, nHi)) {
            updateRange(st.xLo, st.xHi, nLo, nHi, kAxisMaskX);
        }
    }
    return changed;
}

void FigureCanvas::PropagateLinkedAxes(const FigureSceneView& scene, const AxesSceneView& srcAx, const AxesInteractiveState& srcSt) {
    if (srcAx.linkGroupId < 0 || (!srcAx.linkX && !srcAx.linkY)) return;
    const keel::u8 srcMask = keel::as<keel::u8>(srcSt.EffectiveLocalLimitMask() | srcSt.autoFitMask);
    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        const AxesSceneView& other = scene.axes[i];
        if (other.nodeId == srcAx.nodeId || other.linkGroupId != srcAx.linkGroupId) continue;
        AxesInteractiveState* ost = FindOrCreateAxesState(other);
        bool touched = false;
        if (srcAx.linkX && other.linkX) {
            ost->xLo = srcSt.xLo;
            ost->xHi = srcSt.xHi;
            if ((srcMask & kAxisMaskX) != 0u) ost->MarkLocalLimitAxes(kAxisMaskX);
            else ost->ClearLocalLimitAxes(kAxisMaskX);
            touched = true;
        }
        if (srcAx.linkY && other.linkY) {
            ost->yLo = srcSt.yLo;
            ost->yHi = srcSt.yHi;
            if ((srcMask & kAxisMaskY) != 0u) ost->MarkLocalLimitAxes(kAxisMaskY);
            else ost->ClearLocalLimitAxes(kAxisMaskY);
            touched = true;
        }
        if (touched && ost->autoFitMask != 0u) {
            keel::discard(ApplyAutoFitToState(other, *ost));
        }
    }
}

void FigureCanvas::EmitViewportOverrides(const FigureSceneView& scene, keel::Optional<IFigureHost&> host) {
    if (!host.has_value()) return;
    keel::Array<AxesViewportOverride> overrides;
    overrides.reserve(m_axesStates.size());
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        const AxesInteractiveState& st = m_axesStates[i];
        AxesViewportOverride ov;
        ov.axesNodeId = st.axesNodeId;
        for (keel::usize b = 0u; b < m_layoutBoxes.size(); ++b) {
            if (m_layoutBoxes[b].axesNodeId == st.axesNodeId) {
                ov.plotWidthPx = keel::max<keel::u32>(64u, keel::as<keel::u32>(m_layoutBoxes[b].plotRect.w));
                ov.plotHeightPx = keel::max<keel::u32>(64u, keel::as<keel::u32>(m_layoutBoxes[b].plotRect.h));
                break;
            }
        }
        const keel::u8 effMask = keel::as<keel::u8>(st.EffectiveLocalLimitMask() | st.autoFitMask);
        if ((effMask & kAxisMaskX) != 0u) { ov.hasXLim = true; ov.xLo = st.xLo; ov.xHi = st.xHi; }
        if ((effMask & kAxisMaskY) != 0u) { ov.hasYLim = true; ov.yLo = st.yLo; ov.yHi = st.yHi; }
        if ((effMask & kAxisMaskY2) != 0u) { ov.hasY2Lim = true; ov.y2Lo = st.y2Lo; ov.y2Hi = st.y2Hi; }
        if ((effMask & kAxisMaskR) != 0u) { ov.hasRLim = true; ov.rLo = st.rLo; ov.rHi = st.rHi; }
        if (st.hasLocalView) {
            ov.hasView = true; ov.viewAz = st.viewAz; ov.viewEl = st.viewEl;
        }
        overrides.push_back(ov);
    }
    const keel::u32 vw = keel::max<keel::u32>(64u, keel::as<keel::u32>(m_lastCanvasBounds.w));
    const keel::u32 vh = keel::max<keel::u32>(64u, keel::as<keel::u32>(m_lastCanvasBounds.h));
    m_lastNotifiedViewportW = vw;
    m_lastNotifiedViewportH = vh;
    m_lastEmittedHostLodHash = ComputeHostViewportLodHash(scene, m_axesStates.as_ref());
    host->NotifyViewportOverrides(
        scene.figNodeId,
        vw,
        vh,
        overrides.as_ref()
    );
}

void FigureCanvas::CommitLimits(const FigureSceneView& scene, AxesInteractiveState& st, const AxesSceneView& ax, keel::Optional<IFigureHost&> host, keel::u8 axisMask) {
    CancelPendingWheelCommit(st.axesNodeId);
    if (ax.linkGroupId >= 0 && (ax.linkX || ax.linkY)) {
        for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
            const AxesSceneView& other = scene.axes[i];
            if (other.nodeId != ax.nodeId && other.linkGroupId == ax.linkGroupId) {
                CancelPendingWheelCommit(other.nodeId);
            }
        }
    }
    const keel::u8 commitMask = keel::as<keel::u8>(axisMask | st.autoFitMask);
    st.MarkLocalLimitAxes(commitMask);
    st.PushHistorySnapshot();
    PropagateLinkedAxes(scene, ax, st);
    m_baseCache.Invalidate();
    if (host.has_value()) {
        AxesLimitsCommit c;
        if (ax.polar) {
            c.hasRLim = (commitMask & kAxisMaskR) != 0u;
            c.rLo = st.rLo; c.rHi = st.rHi;
        } else {
            if ((commitMask & kAxisMaskX) != 0u) {
                c.hasXLim = true; c.xLo = st.xLo; c.xHi = st.xHi;
            }
            if ((commitMask & kAxisMaskY) != 0u) {
                c.hasYLim = true; c.yLo = st.yLo; c.yHi = st.yHi;
            }
            if (ax.yyEnabled && (commitMask & kAxisMaskY2) != 0u) {
                c.hasY2Lim = true; c.y2Lo = st.y2Lo; c.y2Hi = st.y2Hi;
            }
        }
        if (c.hasXLim || c.hasYLim || c.hasY2Lim || c.hasRLim) {
            host->CommitAxesLimits(scene.figNodeId, st.axesNodeId, c);
        }
        if (ax.linkGroupId >= 0 && (ax.linkX || ax.linkY)) {
            for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                const AxesSceneView& other = scene.axes[i];
                if (other.nodeId == ax.nodeId || other.linkGroupId != ax.linkGroupId) continue;
                const AxesInteractiveState* ost = FindAxesState(other.nodeId);
                if (ost == nullptr) continue;
                AxesLimitsCommit sc;
                if (ax.linkX && other.linkX && (commitMask & kAxisMaskX) != 0u) {
                    sc.hasXLim = true; sc.xLo = ost->xLo; sc.xHi = ost->xHi;
                }
                if ((ax.linkY && other.linkY && (commitMask & kAxisMaskY) != 0u) ||
                    (ost->autoFitMask & kAxisMaskY) != 0u) {
                    sc.hasYLim = true; sc.yLo = ost->yLo; sc.yHi = ost->yHi;
                }
                if (other.yyEnabled && (ost->autoFitMask & kAxisMaskY2) != 0u) {
                    sc.hasY2Lim = true; sc.y2Lo = ost->y2Lo; sc.y2Hi = ost->y2Hi;
                }
                if (sc.hasXLim || sc.hasYLim || sc.hasY2Lim) {
                    host->CommitAxesLimits(scene.figNodeId, other.nodeId, sc);
                }
            }
        }
        EmitViewportOverrides(scene, host);
    }
}

void FigureCanvas::CommitView3D(const FigureSceneView& scene, AxesInteractiveState& st, keel::Optional<IFigureHost&> host) {
    CancelPendingWheelCommit(st.axesNodeId);
    st.hasLocalView = true;
    st.PushHistorySnapshot();
    m_baseCache.Invalidate();
    if (host.has_value()) {
        host->CommitAxesView3D(scene.figNodeId, st.axesNodeId, st.viewAz, st.viewEl);
    }
}

PlotTool FigureCanvas::EffectiveToolForAxes(const AxesSceneView* ax) const noexcept {
    if (!m_userSelectedTool && ax != nullptr && ax->is3D) {
        return PlotTool::Orbit3D;
    }
    if (m_tool == PlotTool::Orbit3D && ax != nullptr && !ax->is3D) {
        return PlotTool::Pan;
    }
    return m_tool;
}

void FigureCanvas::RestoreAxesAutoView(const FigureSceneView& scene, keel::i32 axesId, keel::Optional<IFigureHost&> host) {
    const AxesSceneView* ax = FindAxes(scene, axesId);
    if (ax == nullptr) return;
    CancelPendingWheelCommit(axesId);
    if (ax->linkGroupId >= 0 && (ax->linkX || ax->linkY)) {
        CancelPendingWheelCommit();
    }
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    const bool wasFitTight = st->hasFitTightOverride;
    st->xLo = ax->autoXLo; st->xHi = ax->autoXHi;
    st->yLo = ax->autoYLo; st->yHi = ax->autoYHi;
    st->y2Lo = ax->autoY2Lo; st->y2Hi = ax->autoY2Hi;
    st->zLo = ax->autoZLo; st->zHi = ax->autoZHi;
    st->rLo = ax->autoRLo; st->rHi = ax->autoRHi;
    if (ax->is3D) {
        if (!host.has_value()) {
            st->viewAz = ax->viewAz;
            st->viewEl = ax->viewEl;
        }
        st->zoom3D = 1.0;
        st->pan3DX = 0.0;
        st->pan3DY = 0.0;
        st->hasLocalView = false;
    }
    st->ClearAllLocalLimits();
    st->autoFitMask = 0u;
    m_lastEmittedHostLodHash = 0u;
    if (host.has_value()) {
        st->history.clear();
        st->historyPos = 0u;
        PropagateLinkedAxes(scene, *ax, *st);
        InvalidateCache();
        host->ResetAxesView(scene.figNodeId, axesId);
        if (ax->linkGroupId >= 0 && (ax->linkX || ax->linkY)) {
            for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                const AxesSceneView& other = scene.axes[i];
                if (other.nodeId == axesId || other.linkGroupId != ax->linkGroupId) continue;
                keel::u8 resetMask = 0u;
                if (ax->linkX && other.linkX) resetMask |= kAxisMaskX;
                if (ax->linkY && other.linkY) resetMask |= kAxisMaskY;
                if (resetMask == 0u) continue;
                const AxesInteractiveState* ost = FindAxesState(other.nodeId);
                if (ost == nullptr) continue;
                if (ost->localLimitMask == 0u && ost->autoFitMask == 0u && !other.is3D) {
                    host->ResetAxesView(scene.figNodeId, other.nodeId);
                } else {
                    FigureStylePatch sp;
                    sp.op = FigurePatchOp::ResetCategory;
                    sp.u8Param = keel::to_underlying(StyleResetCategory::Fit);
                    sp.axisMask = resetMask;
                    host->ApplyStylePatch(scene.figNodeId, other.nodeId, sp);
                    if (ost->autoFitMask != 0u) {
                        AxesLimitsCommit sc;
                        if ((ost->autoFitMask & kAxisMaskY) != 0u) { sc.hasYLim = true; sc.yLo = ost->yLo; sc.yHi = ost->yHi; }
                        if (other.yyEnabled && (ost->autoFitMask & kAxisMaskY2) != 0u) { sc.hasY2Lim = true; sc.y2Lo = ost->y2Lo; sc.y2Hi = ost->y2Hi; }
                        if (sc.hasYLim || sc.hasY2Lim) {
                            host->CommitAxesLimits(scene.figNodeId, other.nodeId, sc);
                        }
                    }
                }
            }
            EmitViewportOverrides(scene, host);
        }
    } else {
        st->hasFitTightOverride = false;
        st->fitTightAxisMask = 0u;
        if (wasFitTight) {
            st->history.clear();
            st->historyPos = 0u;
        } else {
            st->PushHistorySnapshot();
        }
        PropagateLinkedAxes(scene, *ax, *st);
        InvalidateCache();
    }
}

void FigureCanvas::RestoreSingleAxisAutoView(const FigureSceneView& scene, keel::i32 axesId, keel::u8 axisMask, keel::Optional<IFigureHost&> host) {
    const AxesSceneView* ax = FindAxes(scene, axesId);
    if (ax == nullptr || axisMask == 0u) return;
    if (m_wheelAxesId == axesId) {
        m_pendingWheelAxisMask = keel::as<keel::u8>(m_pendingWheelAxisMask & ~axisMask);
        if (m_pendingWheelAxisMask == 0u) {
            CancelPendingWheelCommit(axesId);
        }
    }
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    if (st == nullptr) return;
    const bool clearedFitTight = (!host.has_value()) && ((st->fitTightAxisMask & axisMask) != 0u);
    if (clearedFitTight) {
        st->fitTightAxisMask = keel::as<keel::u8>(st->fitTightAxisMask & ~axisMask);
        st->hasFitTightOverride = (st->fitTightAxisMask != 0u);
    }
    if ((axisMask & kAxisMaskX) != 0u) { st->xLo = ax->autoXLo; st->xHi = ax->autoXHi; }
    if ((axisMask & kAxisMaskY) != 0u) { st->yLo = ax->autoYLo; st->yHi = ax->autoYHi; }
    if ((axisMask & kAxisMaskY2) != 0u) { st->y2Lo = ax->autoY2Lo; st->y2Hi = ax->autoY2Hi; }
    if ((axisMask & kAxisMaskR) != 0u) { st->rLo = ax->autoRLo; st->rHi = ax->autoRHi; }
    st->autoFitMask = keel::as<keel::u8>(st->autoFitMask & ~axisMask);
    st->ClearLocalLimitAxes(axisMask);
    m_lastEmittedHostLodHash = 0u;
    if (st->autoFitMask != 0u) {
        keel::discard(ApplyAutoFitToState(*ax, *st));
    }
    if (clearedFitTight) {
        st->history.clear();
        st->historyPos = 0u;
    } else {
        st->PushHistorySnapshot();
    }
    PropagateLinkedAxes(scene, *ax, *st);
    InvalidateCache();
    if (host.has_value()) {
        if (st->localLimitMask == 0u && st->autoFitMask == 0u && !ax->is3D) {
            host->ResetAxesView(scene.figNodeId, axesId);
        } else {
            FigureStylePatch p;
            p.op = FigurePatchOp::ResetCategory;
            p.u8Param = keel::to_underlying(StyleResetCategory::Fit);
            p.axisMask = axisMask;
            host->ApplyStylePatch(scene.figNodeId, axesId, p);
            if (st->autoFitMask != 0u) {
                AxesLimitsCommit c;
                if ((st->autoFitMask & kAxisMaskX) != 0u) { c.hasXLim = true; c.xLo = st->xLo; c.xHi = st->xHi; }
                if ((st->autoFitMask & kAxisMaskY) != 0u) { c.hasYLim = true; c.yLo = st->yLo; c.yHi = st->yHi; }
                if (ax->yyEnabled && (st->autoFitMask & kAxisMaskY2) != 0u) { c.hasY2Lim = true; c.y2Lo = st->y2Lo; c.y2Hi = st->y2Hi; }
                if (c.hasXLim || c.hasYLim || c.hasY2Lim) {
                    host->CommitAxesLimits(scene.figNodeId, axesId, c);
                }
            }
        }
        if (ax->linkGroupId >= 0 && (ax->linkX || ax->linkY)) {
            for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                const AxesSceneView& other = scene.axes[i];
                if (other.nodeId == ax->nodeId || other.linkGroupId != ax->linkGroupId) continue;
                const AxesInteractiveState* ost = FindAxesState(other.nodeId);
                if (ost == nullptr) continue;
                keel::u8 resetMask = 0u;
                if (ax->linkX && other.linkX && (axisMask & kAxisMaskX) != 0u) resetMask |= kAxisMaskX;
                if (ax->linkY && other.linkY && (axisMask & kAxisMaskY) != 0u) resetMask |= kAxisMaskY;
                if (resetMask != 0u) {
                    if (ost->localLimitMask == 0u && ost->autoFitMask == 0u && !other.is3D) {
                        host->ResetAxesView(scene.figNodeId, other.nodeId);
                    } else {
                        FigureStylePatch sp;
                        sp.op = FigurePatchOp::ResetCategory;
                        sp.u8Param = keel::to_underlying(StyleResetCategory::Fit);
                        sp.axisMask = resetMask;
                        host->ApplyStylePatch(scene.figNodeId, other.nodeId, sp);
                    }
                }
                if (ost->autoFitMask != 0u) {
                    AxesLimitsCommit sc;
                    if ((ost->autoFitMask & kAxisMaskY) != 0u) { sc.hasYLim = true; sc.yLo = ost->yLo; sc.yHi = ost->yHi; }
                    if (other.yyEnabled && (ost->autoFitMask & kAxisMaskY2) != 0u) { sc.hasY2Lim = true; sc.y2Lo = ost->y2Lo; sc.y2Hi = ost->y2Hi; }
                    if (sc.hasYLim || sc.hasY2Lim) {
                        host->CommitAxesLimits(scene.figNodeId, other.nodeId, sc);
                    }
                }
            }
        }
        EmitViewportOverrides(scene, host);
    }
}

void FigureCanvas::SetAxesAutoFitMask(const FigureSceneView& scene, keel::i32 axesId, keel::u8 mask, keel::Optional<IFigureHost&> host) {
    if (axesId == kAllAxesScope) {
        for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
            const AxesSceneView& ax = scene.axes[i];
            if (ax.polar || ax.is3D || ax.has3DContent || ax.isHeatmap || IsDataAspectLocked(ax)) continue;
            SetAxesAutoFitMask(scene, ax.nodeId, mask, host);
        }
        return;
    }
    const AxesSceneView* ax = FindAxes(scene, axesId);
    if (ax == nullptr) return;
    if (ax->polar || ax->is3D || ax->has3DContent || ax->isHeatmap || IsDataAspectLocked(*ax)) return;
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    if (st == nullptr) return;
    keel::u8 clean = keel::as<keel::u8>(mask & (kAxisMaskX | kAxisMaskY | kAxisMaskY2));
    if (!ax->yyEnabled) clean = keel::as<keel::u8>(clean & ~kAxisMaskY2);
    if (st->autoFitMask == clean) return;
    st->autoFitMask = clean;
    if (clean != 0u) {
        keel::discard(ApplyAutoFitToState(*ax, *st));
        CommitLimits(scene, *st, *ax, host, clean);
    } else {
        st->PushHistorySnapshot();
        m_baseCache.Invalidate();
    }
}

void FigureCanvas::ToggleAxesAutoFit(const FigureSceneView& scene, keel::i32 axesId, keel::u8 axisBit, keel::Optional<IFigureHost&> host) {
    if (axisBit == 0u) return;
    if (axesId == kAllAxesScope) {
        keel::usize compatCount = 0u;
        keel::usize enabledCount = 0u;
        for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
            const AxesSceneView& ax = scene.axes[i];
            if (ax.polar || ax.is3D || ax.has3DContent || ax.isHeatmap || IsDataAspectLocked(ax)) continue;
            if (axisBit == kAxisMaskY2 && !ax.yyEnabled) continue;
            ++compatCount;
            const AxesInteractiveState* st = FindAxesState(ax.nodeId);
            if (st != nullptr && (st->autoFitMask & axisBit) != 0u) ++enabledCount;
        }
        if (compatCount == 0u) return;
        const bool turnOff = (enabledCount == compatCount);
        for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
            const AxesSceneView& ax = scene.axes[i];
            if (ax.polar || ax.is3D || ax.has3DContent || ax.isHeatmap || IsDataAspectLocked(ax)) continue;
            if (axisBit == kAxisMaskY2 && !ax.yyEnabled) continue;
            AxesInteractiveState* st = FindOrCreateAxesState(ax);
            if (st == nullptr) continue;
            keel::u8 next = st->autoFitMask;
            if (turnOff) {
                next = keel::as<keel::u8>(next & ~axisBit);
            } else {
                next = (axisBit == kAxisMaskX)
                    ? kAxisMaskX
                    : keel::as<keel::u8>((next & ~kAxisMaskX) | axisBit);
            }
            SetAxesAutoFitMask(scene, ax.nodeId, next, host);
        }
        return;
    }
    const AxesSceneView* ax = FindAxes(scene, axesId);
    if (ax == nullptr) return;
    if (ax->polar || ax->is3D || ax->has3DContent || ax->isHeatmap || IsDataAspectLocked(*ax)) return;
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    if (st == nullptr) return;
    keel::u8 next = st->autoFitMask;
    if ((next & axisBit) != 0u) {
        next = keel::as<keel::u8>(next & ~axisBit);
    } else {
        if (axisBit == kAxisMaskX) {
            next = kAxisMaskX;
        } else {
            next = keel::as<keel::u8>((next & ~kAxisMaskX) | axisBit);
        }
    }
    SetAxesAutoFitMask(scene, axesId, next, host);
}

void FigureCanvas::ApplyHistoryStep(const FigureSceneView& scene, bool forward, keel::Optional<IFigureHost&> host) {
    const AxesSceneView* ax = FindAxes(scene, m_activeAxesId);
    if (ax == nullptr) return;
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    const bool moved = forward ? st->Redo() : st->Undo();
    if (!moved) return;
    CancelPendingWheelCommit(ax->nodeId);
    PropagateLinkedAxes(scene, *ax, *st);
    m_baseCache.Invalidate();
    if (host.has_value()) {
        if (ax->is3D) {
            host->CommitAxesView3D(scene.figNodeId, st->axesNodeId, st->viewAz, st->viewEl);
        } else {
            const keel::u8 eff = keel::as<keel::u8>(st->EffectiveLocalLimitMask() | st->autoFitMask);
            if (eff == 0u) {
                host->ResetAxesView(scene.figNodeId, st->axesNodeId);
            } else {
                const keel::u8 allAxes = ax->polar ? kAxisMaskR : (ax->yyEnabled ? (kAxisMaskX | kAxisMaskY | kAxisMaskY2) : (kAxisMaskX | kAxisMaskY));
                const keel::u8 clearMask = keel::as<keel::u8>(allAxes & ~eff);
                if (clearMask != 0u) {
                    FigureStylePatch rp;
                    rp.op = FigurePatchOp::ResetCategory;
                    rp.u8Param = keel::to_underlying(StyleResetCategory::Fit);
                    rp.axisMask = clearMask;
                    host->ApplyStylePatch(scene.figNodeId, st->axesNodeId, rp);
                }
                AxesLimitsCommit c;
                if (ax->polar) {
                    if ((eff & kAxisMaskR) != 0u) { c.hasRLim = true; c.rLo = st->rLo; c.rHi = st->rHi; }
                } else {
                    if ((eff & kAxisMaskX) != 0u) { c.hasXLim = true; c.xLo = st->xLo; c.xHi = st->xHi; }
                    if ((eff & kAxisMaskY) != 0u) { c.hasYLim = true; c.yLo = st->yLo; c.yHi = st->yHi; }
                    if (ax->yyEnabled && (eff & kAxisMaskY2) != 0u) { c.hasY2Lim = true; c.y2Lo = st->y2Lo; c.y2Hi = st->y2Hi; }
                }
                if (c.hasXLim || c.hasYLim || c.hasY2Lim || c.hasRLim) {
                    host->CommitAxesLimits(scene.figNodeId, st->axesNodeId, c);
                }
            }
        }
        EmitViewportOverrides(scene, host);
    }
}

void FigureCanvas::ApplyStepZoom(const FigureSceneView& scene, keel::f64 factor, keel::Optional<IFigureHost&> host) {
    const AxesSceneView* ax = FindAxes(scene, m_activeAxesId);
    if (ax == nullptr) return;
    CancelPendingWheelCommit(ax->nodeId);
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    if (ax->is3D) {
        const keel::f64 oldZ = (st->zoom3D > 1e-6) ? st->zoom3D : 1.0;
        const keel::f64 newZ = keel::clamp(oldZ / keel::max(1e-6, factor), 0.25, 16.0);
        const keel::f64 ratio = newZ / oldZ;
        st->zoom3D = newZ;
        st->pan3DX *= ratio;
        st->pan3DY *= ratio;
        st->hasLocalView = true;
        st->PushHistorySnapshot();
        m_baseCache.Invalidate();
        return;
    }
    if (ax->polar) {
        st->rHi = st->rLo + keel::max(1e-12, (st->rHi - st->rLo) * factor);
    } else {
        TickEngine::ZoomInterval(st->xLo, st->xHi, 0.5, factor, ax->xLog, ax->xReverse);
        TickEngine::ZoomInterval(st->yLo, st->yHi, 0.5, factor, ax->yLog, ax->yReverse);
        if (ax->yyEnabled) {
            TickEngine::ZoomInterval(st->y2Lo, st->y2Hi, 0.5, factor, ax->y2Log, false);
        }
    }
    CommitLimits(scene, *st, *ax, host);
}

bool FigureCanvas::ExportToFile(
    const FigureSceneView& rawScene,
    ExportFormat fmt,
    keel::StringRef filePath,
    keel::Optional<IFigureHost&> host,
    keel::u32 widthPx,
    keel::u32 heightPx,
    keel::i32 focusedAxesId
) {
    if (filePath.empty()) return false;
    const keel::i32 reqFocusId = (focusedAxesId == -2) ? m_frameFocusedId : focusedAxesId;
    const bool isFocusedSubplot = (reqFocusId >= 0) &&
                                  (rawScene.axes.size() > 1u) &&
                                  (FindAxes(rawScene, reqFocusId) != nullptr);
    const keel::i32 exportFocusId = isFocusedSubplot ? reqFocusId : -1;
    const bool allowHostWholeFigureExport = !isFocusedSubplot || (fmt != ExportFormat::Png && fmt != ExportFormat::Svg);
    if (host.has_value() && allowHostWholeFigureExport &&
        host->ExportFigureToFile(rawScene.figNodeId, fmt, filePath, widthPx, heightPx, m_exportBgMode)) {
        return true;
    }
    const FigureSceneView effExportScene = (!host.has_value())
        ? ApplyLocalFigureOverrides(rawScene, m_lastIdeDark)
        : rawScene;
    if (fmt == ExportFormat::Svg) {
        const bool ok = FigureExporter::SaveSvgToFile(effExportScene, filePath, widthPx, heightPx, m_axesStates.as_ref(), exportFocusId, m_exportBgMode);
        m_statusBanner = ok
            ? keel::format("Exported SVG '{}'", filePath)
            : keel::format("SVG export failed: '{}'", filePath);
        return ok;
    }
    if (fmt == ExportFormat::Png) {
        if (FigureExporter::SavePngToFile(effExportScene, filePath, widthPx, heightPx, m_axesStates.as_ref(), exportFocusId, m_exportBgMode)) {
            m_statusBanner = keel::format("Exported PNG '{}' ({}x{})", filePath, widthPx, heightPx);
            return true;
        }
        if (m_frameFocusedId == exportFocusId &&
            m_baseCache.valid && !m_baseCache.pixels.empty() && m_baseCache.width > 0u && m_baseCache.height > 0u) {
            const bool ok = FigureExporter::SaveAbgrPixelsToPng(
                m_baseCache.pixels.as_ref(), m_baseCache.width, m_baseCache.height, filePath
            );
            m_statusBanner = ok
                ? keel::format("Exported PNG '{}' ({}x{})", filePath, m_baseCache.width, m_baseCache.height)
                : keel::format("PNG export failed: '{}'", filePath);
            return ok;
        }
        m_statusBanner = keel::format("PNG export failed: '{}'", filePath);
        return false;
    }
    m_statusBanner = keel::String::from("Format requires a vector print host backend");
    return false;
}

void FigureCanvas::TriggerExportDialog(
    Context& ui,
    const FigureSceneView& rawScene,
    ExportFormat fmt,
    keel::Optional<IFigureHost&> host,
    keel::StringRef defaultDir
) {
    keel::StringRef title = "Export Figure as PNG";
    keel::StringRef ext = "png";
    FileDialogFilter filter{"PNG Images (*.png)", "*.png"};
    switch (fmt) {
        case ExportFormat::Png: break;
        case ExportFormat::Svg:
            title = "Export Figure as Vector SVG";
            ext = "svg";
            filter = {"SVG Vector Graphics (*.svg)", "*.svg"};
            break;
        case ExportFormat::Pdf:
            title = "Export Figure as PDF";
            ext = "pdf";
            filter = {"PDF Documents (*.pdf)", "*.pdf"};
            break;
        case ExportFormat::Eps:
            title = "Export Figure as EPS";
            ext = "eps";
            filter = {"PostScript (*.eps)", "*.eps"};
            break;
    }
    const keel::i32 figNum = rawScene.figNumber > 0 ? rawScene.figNumber : 1;
    keel::String defName = keel::format("figure_{}.{}", figNum, ext);
    if ((fmt == ExportFormat::Png || fmt == ExportFormat::Svg) &&
        m_frameFocusedId >= 0 && rawScene.axes.size() > 1u &&
        FindAxes(rawScene, m_frameFocusedId) != nullptr) {
        keel::Array<keel::usize> order;
        AxesLayout::CollectVisualSubplotOrder(rawScene.axes, order);
        for (keel::usize k = 0u; k < order.size(); ++k) {
            if (rawScene.axes[order[k]].nodeId == m_frameFocusedId) {
                defName = keel::format("figure_{}_subplot_{}.{}", figNum, k + 1u, ext);
                break;
            }
        }
    }
    const FileDialogFilter filters[2] = {filter, {"All Files (*.*)", "*.*"}};

    FileDialogOptions dopts;
    dopts.kind = FileDialogKind::SaveFile;
    dopts.title = title;
    dopts.defaultPath = defaultDir;
    dopts.defaultName = defName.as_ref();
    dopts.filters = keel::ArrayRef<FileDialogFilter>(filters, 2u);
    dopts.suggestHostDownload = true;

    keel::Arc<bool> alive = m_alive;
    FigureCanvas* self = this;
    Context* uiPtr = &ui;
    ShowFileDialogAsync(ui, dopts, [alive, self, uiPtr, fmt](FileDialogResult sel) {
        if (!*alive) {
            return;
        }
        if (sel.accepted && !sel.paths.empty()) {
            self->m_pendingAsyncExport.active = true;
            self->m_pendingAsyncExport.fmt = fmt;
            self->m_pendingAsyncExport.path = sel.paths[0u].clone();
            self->m_pendingAsyncExport.downloadToHost = sel.downloadToHost;
            uiPtr->RequestRepaint(2);
        }
    });
    keel::unused(rawScene, host);
}

FigureCanvasResponse FigureCanvas::Render(
    Context& ui,
    const FigureSceneView& rawScene,
    const FigureCanvasOptions& opts
) {
    FigureCanvasResponse out;

    if (m_pendingAsyncExport.active) {
        PendingAsyncExport exp = keel::move(m_pendingAsyncExport);
        m_pendingAsyncExport = {};
        const bool isFocusedSubplot = (m_frameFocusedId >= 0) &&
                                      (rawScene.axes.size() > 1u) &&
                                      (FindAxes(rawScene, m_frameFocusedId) != nullptr);
        const bool allowHostWholeFigureExport = !isFocusedSubplot || (exp.fmt != ExportFormat::Png && exp.fmt != ExportFormat::Svg);
        if (opts.host.has_value() && allowHostWholeFigureExport) {
            keel::Arc<bool> alive = m_alive;
            Context* uiPtr = &ui;
            const bool wantDl = exp.downloadToHost;
            const bool started = opts.host->ExportFigureToFileAsync(
                rawScene.figNodeId,
                exp.fmt,
                exp.path.as_ref(),
                1400u,
                980u,
                m_exportBgMode,
                [alive, uiPtr, wantDl](bool ok, keel::StringRef outPath) {
                    if (!*alive) {
                        return;
                    }
                    SyncVirtualFilesystem(*uiPtr);
                    if (ok && wantDl) {
                        keel::discard(DownloadVirtualFileToHost(*uiPtr, outPath));
                    }
                    uiPtr->RequestRepaint(2);
                }
            );
            if (!started) {
                const bool ok = ExportToFile(rawScene, exp.fmt, exp.path.as_ref(), keel::kNullOpt);
                SyncVirtualFilesystem(ui);
                if (ok && wantDl) {
                    keel::discard(DownloadVirtualFileToHost(ui, exp.path.as_ref()));
                }
            }
        } else {
            const bool ok = ExportToFile(rawScene, exp.fmt, exp.path.as_ref(), opts.host);
            SyncVirtualFilesystem(ui);
            if (ok && exp.downloadToHost) {
                keel::discard(DownloadVirtualFileToHost(ui, exp.path.as_ref()));
            }
        }
    }

    // Reset per-figure state before finalizing so zoom-window LOD & local overrides apply to the right figure.
    if (rawScene.figNodeId != m_lastFigNodeId) {
        if (m_lastFigNodeId >= 0) {
            m_tool = PlotTool::Pan;
            m_userSelectedTool = false;
        }
        m_lastFigNodeId = rawScene.figNodeId;
        m_lastSceneGen = rawScene.sceneGeneration;
        m_axesStates.clear();
        m_pinnedTips.clear();
        m_pendingPinReplaceLast = false;
        m_hasFinalizedScene = false;
        m_finalizedSceneKey = 0u;
        m_lastNotifiedViewportW = 0u;
        m_lastNotifiedViewportH = 0u;
        m_lastEmittedHostLodHash = 0u;
        m_axesBakedGeoms.clear();
        m_prevObservedBounds = {};
        m_prevUiViewport = {};
        m_prevOptFixedW = -1.0f;
        m_prevOptFixedH = -1.0f;
        m_lastResizeSec = -100.0;
        m_lastResizeFrame = 0u;
        m_frozenFinalizeApproxW = 0u;
        m_resizeActive = false;
        m_pendingResizeViewportNotify = false;
        m_hasHoverTip = false;
        m_hoveredSubplotId = -1;
        m_dragMoved = false;
        m_dragMode = DragMode::None;
        m_dragRuler = RulerZone::None;
        m_dragPanAxisMask = 0u;
        m_prevDragMotionMouse = {};
        m_lastDragMotionSec = -100.0;
        if (m_hostMotionNotified && opts.host.has_value()) {
            opts.host->SetInteractiveViewportMotion(m_lastFigNodeId, false);
        }
        m_hostMotionNotified = false;
        m_hoveredRulerAxesId = -1;
        m_hoveredRulerZone = RulerZone::None;
        m_hoveredAutoBadge = false;
        m_hoveredAutoBadgeRight = false;
        CancelPendingWheelCommit();
        m_activeAxesId = rawScene.currentAxesId;
        m_hasLastIdeDark = false;
        m_figStyle.Reset();
        m_baseCache.Invalidate();
        m_surfaceCache.Clear();
    } else {
        auto axesAliveInRaw = [&](keel::i32 axId) noexcept -> bool {
            for (keel::usize i = 0u; i < rawScene.axes.size(); ++i) {
                if (rawScene.axes[i].nodeId == axId) {
                    return true;
                }
            }
            return false;
        };
        bool prunedDeadAxes = false;
        keel::usize s = 0u;
        while (s < m_axesStates.size()) {
            if (!axesAliveInRaw(m_axesStates[s].axesNodeId)) {
                m_axesStates.swap_remove(s);
                prunedDeadAxes = true;
            } else {
                ++s;
            }
        }
        keel::usize t = 0u;
        while (t < m_pinnedTips.size()) {
            if (!axesAliveInRaw(m_pinnedTips[t].axesNodeId)) {
                m_pinnedTips.swap_remove(t);
                prunedDeadAxes = true;
            } else {
                ++t;
            }
        }
        if (m_wheelLodPending && !axesAliveInRaw(m_wheelAxesId)) {
            CancelPendingWheelCommit();
        }
        if (prunedDeadAxes || (m_activeAxesId >= 0 && !axesAliveInRaw(m_activeAxesId))) {
            m_activeAxesId = rawScene.currentAxesId;
            if (prunedDeadAxes) {
                m_tool = PlotTool::Pan;
                m_userSelectedTool = false;
            }
            m_hasHoverTip = false;
            m_hoveredSubplotId = -1;
            m_baseCache.Invalidate();
        }
        for (keel::usize i = 0u; i < rawScene.axes.size(); ++i) {
            const keel::i32 axId = rawScene.axes[i].nodeId;
            for (keel::usize si = 0u; si < m_axesStates.size(); ++si) {
                if (m_axesStates[si].axesNodeId == axId) {
                    m_axesStates[si].ReconcileRawStyleChanges(rawScene.axes[i]);
                    break;
                }
            }
        }
        if (!opts.host.has_value()) {
            m_figStyle.ReconcileRawFigureChanges(rawScene);
        }
    }

    const keel::f64 nowSec = ui.GetCurrentTimeSec();
    const keel::u64 frameIdx = ui.GetFrameIndex();
    m_frameTimeSec = nowSec;
    m_frameIndex = frameIdx;
    const Vec2 curUiVp = ui.GetLogicalViewport();
    const keel::f32 curOptW = opts.width.IsFixed() ? opts.width.Dp() : -1.0f;
    const keel::f32 curOptH = opts.height.IsFixed() ? opts.height.Dp() : -1.0f;
    if (m_prevUiViewport.x <= 4.0f) {
        m_prevUiViewport = curUiVp;
        m_prevOptFixedW = curOptW;
        m_prevOptFixedH = curOptH;
    } else if (keel::abs(curUiVp.x - m_prevUiViewport.x) > 0.5f ||
               keel::abs(curUiVp.y - m_prevUiViewport.y) > 0.5f ||
               keel::abs(curOptW - m_prevOptFixedW) > 0.5f ||
               keel::abs(curOptH - m_prevOptFixedH) > 0.5f) {
        m_prevUiViewport = curUiVp;
        m_prevOptFixedW = curOptW;
        m_prevOptFixedH = curOptH;
        if (m_prevObservedBounds.w > 4.0f) {
            m_lastResizeSec = nowSec;
            m_lastResizeFrame = frameIdx;
            m_resizeActive = true;
        }
    }
    if (m_resizeActive) {
        const bool settledByTime = (nowSec - m_lastResizeSec) >= 0.09;
        const bool settledByIdleFrames = (nowSec == m_lastResizeSec) && (frameIdx >= m_lastResizeFrame + 3u);
        if (settledByTime || settledByIdleFrames) {
            m_resizeActive = false;
        } else {
            ui.RequestRepaint(2);
        }
    }

    const keel::u32 rawApproxW = keel::max<keel::u32>(200u, keel::as<keel::u32>(m_lastCanvasBounds.w > 10.0f ? m_lastCanvasBounds.w : 800.0f));
    if (!m_resizeActive || m_frozenFinalizeApproxW == 0u) {
        m_frozenFinalizeApproxW = rawApproxW;
    }
    const keel::u32 approxW = m_resizeActive ? m_frozenFinalizeApproxW : rawApproxW;
    m_frameFinalizedBucket = approxW / 32u;
    const bool curIdeDark = ui.GetTheme().palette.background.IsDarkSurface();
    if (rawScene.ok && rawScene.canvasTheme == FigureCanvasTheme::FollowIde && opts.host.has_value()) {
        const Color expectedBg = curIdeDark ? Color(20u, 24u, 32u, 255u) : Color(255u, 255u, 255u, 255u);
        const bool hostBgMismatch = (rawScene.bgColor.r != expectedBg.r ||
                                     rawScene.bgColor.g != expectedBg.g ||
                                     rawScene.bgColor.b != expectedBg.b);
        if ((!m_hasLastIdeDark || m_lastIdeDark != curIdeDark) && hostBgMismatch) {
            FigureStylePatch syncPatch;
            syncPatch.op = FigurePatchOp::SetCanvasTheme;
            syncPatch.u8Param = keel::to_underlying(FigureCanvasTheme::FollowIde);
            syncPatch.ideIsDark = curIdeDark;
            opts.host->ApplyStylePatch(rawScene.figNodeId, kAllAxesScope, syncPatch);
            m_baseCache.Invalidate();
        }
    }
    m_hasLastIdeDark = true;
    m_lastIdeDark = curIdeDark;
    FigureSceneView effRaw = rawScene;
    if (!opts.host.has_value()) {
        effRaw = ApplyLocalFigureOverrides(rawScene, curIdeDark);
    } else {
        effRaw.bgColor = ResolveEffectiveFigureBg(rawScene, curIdeDark);
    }

    auto hashF64Bits = [](keel::Fnv1aHasher& hasher, keel::f64 v) noexcept {
        keel::u64 bits = 0u;
        keel::mem_copy(&bits, &v, sizeof(bits));
        hasher.add_int(bits);
    };
    auto hashPtr = [](keel::Fnv1aHasher& hasher, const void* p) noexcept {
        keel::usize bits = 0u;
        keel::mem_copy(&bits, &p, sizeof(bits));
        hasher.add_int(bits);
    };
    auto hashStr = [](keel::Fnv1aHasher& hasher, keel::StringRef s) noexcept {
        hasher.add_int(s.size());
        hasher.add_chars(s.data(), s.size());
    };
    keel::Fnv1aHasher fk;
    fk.add_int(effRaw.ok ? 1 : 0);
    fk.add_int(effRaw.figNodeId);
    fk.add_int(effRaw.sceneGeneration);
    fk.add_int(effRaw.bgColor.r);
    fk.add_int(effRaw.bgColor.g);
    fk.add_int(effRaw.bgColor.b);
    fk.add_int(effRaw.bgColor.a);
    fk.add_int(keel::to_underlying(effRaw.canvasTheme));
    fk.add_int(keel::to_underlying(effRaw.seriesPalette));
    fk.add_int(effRaw.hasCustomSeriesPalette ? 1 : 0);
    fk.add_int(approxW / 32u);
    hashStr(fk, effRaw.superTitle);
    fk.add_int(effRaw.superTitleVisible ? 1 : 0);
    fk.add_int(effRaw.annotations.size());
    fk.add_int(effRaw.axes.size());
    for (keel::usize i = 0u; i < effRaw.axes.size(); ++i) {
        const AxesSceneView& ax = effRaw.axes[i];
        fk.add_int(ax.nodeId);
        fk.add_int(ax.visible ? 1 : 0);
        fk.add_int(ax.boxOn ? 1 : 0);
        fk.add_int(ax.xGrid ? 1 : 0);
        fk.add_int(ax.yGrid ? 1 : 0);
        fk.add_int(ax.zGrid ? 1 : 0);
        fk.add_int(ax.gridMinor ? 1 : 0);
        fk.add_int(ax.xMinorGrid ? 1 : 0);
        fk.add_int(ax.yMinorGrid ? 1 : 0);
        fk.add_int(ax.zMinorGrid ? 1 : 0);
        fk.add_int(keel::to_underlying(ax.gridLineStyle));
        fk.add_int(keel::to_underlying(ax.minorGridLineStyle));
        fk.add_int(keel::round_i64(keel::as<keel::f64>(ax.gridAlpha) * 1000.0));
        fk.add_int(ax.colorbarVisible ? 1 : 0);
        hashStr(fk, ax.colorbarLocation);
        hashStr(fk, ax.colorbarLabel);
        fk.add_int(ax.legendVisible ? 1 : 0);
        hashStr(fk, ax.legendLocation);
        hashStr(fk, ax.colormapName);
        fk.add_int(ax.colormapReversed ? 1 : 0);
        fk.add_int(ax.colormapLut.size());
        hashStr(fk, ax.title);
        hashStr(fk, ax.xLabel);
        hashStr(fk, ax.yLabel);
        fk.add_int(ax.xReverse ? 1 : 0);
        fk.add_int(ax.yReverse ? 1 : 0);
        fk.add_int(ax.zReverse ? 1 : 0);
        fk.add_int(ax.xLog ? 1 : 0);
        fk.add_int(ax.yLog ? 1 : 0);
        fk.add_int(ax.y2Log ? 1 : 0);
        fk.add_int(ax.zLog ? 1 : 0);
        fk.add_int(ax.hasDataAspect ? 1 : 0);
        fk.add_int(ax.hasPba ? 1 : 0);
        hashF64Bits(fk, ax.xLo);
        hashF64Bits(fk, ax.xHi);
        hashF64Bits(fk, ax.yLo);
        hashF64Bits(fk, ax.yHi);
        hashF64Bits(fk, ax.y2Lo);
        hashF64Bits(fk, ax.y2Hi);
        hashF64Bits(fk, ax.zLo);
        hashF64Bits(fk, ax.zHi);
        hashF64Bits(fk, ax.rLo);
        hashF64Bits(fk, ax.rHi);
        hashF64Bits(fk, ax.cLo);
        hashF64Bits(fk, ax.cHi);
        hashF64Bits(fk, ax.viewAz);
        hashF64Bits(fk, ax.viewEl);
        hashF64Bits(fk, ax.posLeft);
        hashF64Bits(fk, ax.posBottom);
        hashF64Bits(fk, ax.posWidth);
        hashF64Bits(fk, ax.posHeight);
        fk.add_int(ax.posIsOuterSlot ? 1 : 0);
        fk.add_int(ax.series.size());
        for (keel::usize si = 0u; si < ax.series.size(); ++si) {
            const SeriesSceneView& sd = ax.series[si];
            fk.add_int(sd.visible ? 1 : 0);
            fk.add_int(keel::to_underlying(sd.kind));
            fk.add_int(sd.x.size());
            fk.add_int(sd.y.size());
            fk.add_int(sd.z.size());
            fk.add_int(sd.cdata.size());
            fk.add_int(sd.imagePixels.size());
            hashPtr(fk, sd.x.data());
            hashPtr(fk, sd.y.data());
            hashPtr(fk, sd.z.data());
            hashPtr(fk, sd.aux1.data());
            hashPtr(fk, sd.aux2.data());
            hashPtr(fk, sd.sizes.data());
            hashPtr(fk, sd.cdata.data());
            hashPtr(fk, sd.imagePixels.data());
            if (!sd.x.empty()) {
                hashF64Bits(fk, sd.x.front());
                hashF64Bits(fk, sd.x.back());
            }
            if (!sd.y.empty()) {
                hashF64Bits(fk, sd.y.front());
                hashF64Bits(fk, sd.y.back());
            }
        }
        if (const AxesInteractiveState* st = FindAxesState(ax.nodeId)) {
            bool axesHasScatterClientDecimation = false;
            bool axesHasLineTileDecimation = false;
            bool axesHasSurfaceTileDecimation = false;
            bool surfTileY2 = false;
            const keel::usize max1DClient = keel::as<keel::usize>(keel::clamp<keel::u32>(approxW * 4u, 800u, 8192u));
            for (keel::usize si = 0u; si < ax.series.size(); ++si) {
                const SeriesSceneView& sd = ax.series[si];
                if (!sd.visible || sd.isPreDecimated || st->IsSeriesHidden(sd.nodeId)) continue;
                const bool is2DLineLike = (sd.kind == ChartKind::Line || sd.kind == ChartKind::Stairs || sd.kind == ChartKind::Area) &&
                                          !ax.polar && !sd.is3D &&
                                          keel::min(sd.x.size(), sd.y.size()) > max1DClient;
                const bool is2DScatter = (sd.kind == ChartKind::Scatter && !sd.is3D && !ax.polar &&
                                          keel::min(sd.x.size(), sd.y.size()) > 25000u);
                const bool is2DDenseSurface = (sd.kind == ChartKind::Surface && !sd.is3D && !ax.is3D && !ax.polar &&
                                               keel::as<keel::usize>(sd.gridRows) * keel::as<keel::usize>(sd.gridCols) > 131072u);
                if (is2DScatter) {
                    axesHasScatterClientDecimation = true;
                    break;
                }
                if (is2DLineLike) {
                    axesHasLineTileDecimation = true;
                }
                if (is2DDenseSurface) {
                    axesHasSurfaceTileDecimation = true;
                    if (sd.rightYAxis && ax.yyEnabled) surfTileY2 = true;
                }
            }
            if (axesHasScatterClientDecimation) {
                fk.add_int(st->hasLocalLimits ? 1 : 0);
                fk.add_int(st->localLimitMask);
                if (st->hasLocalLimits) {
                    hashF64Bits(fk, st->xLo);
                    hashF64Bits(fk, st->xHi);
                    hashF64Bits(fk, st->yLo);
                    hashF64Bits(fk, st->yHi);
                    hashF64Bits(fk, st->y2Lo);
                    hashF64Bits(fk, st->y2Hi);
                }
            } else if (axesHasLineTileDecimation || axesHasSurfaceTileDecimation) {
                fk.add_int(st->hasLocalLimits ? 1 : 0);
                if (st->hasLocalLimits) {
                    if (axesHasLineTileDecimation) {
                        const QuantizedAxisTileKey tx = Decimator::ComputeQuantized1DTile(ax.autoXLo, ax.autoXHi, st->xLo, st->xHi, ax.xLog);
                        fk.add_int(tx.active ? 1 : 0);
                        fk.add_int(tx.scaleExp);
                        fk.add_int(tx.qLoIdx);
                        fk.add_int(tx.qHiIdx);
                    } else {
                        HashQuantizedTileAxis(fk, st->xLo, st->xHi, ax.xLog);
                    }
                    if (axesHasSurfaceTileDecimation) {
                        HashQuantizedTileAxis(fk, st->yLo, st->yHi, ax.yLog);
                        if (surfTileY2) {
                            HashQuantizedTileAxis(fk, st->y2Lo, st->y2Hi, ax.y2Log);
                        }
                    }
                }
            }
            HashAxesLocalStyleOverrides(fk, *st);
        }
    }
    const bool canReuseFinalized = (effRaw.sceneGeneration > 0u) && m_hasFinalizedScene && (m_finalizedSceneKey == fk.state);
    if (!canReuseFinalized) {
        m_frameArena.reset();
        m_frameScene = SceneFinalizer::FinalizeFigure(effRaw, m_frameArena, approxW, true, m_axesStates.as_ref());
        m_finalizedSceneKey = fk.state;
        m_hasFinalizedScene = (effRaw.sceneGeneration > 0u);
    }
    const FigureSceneView scene = m_frameScene;

    SyncStatesFromScene(scene);

    if (m_lastEmittedHostLodHash == 0u && m_dragMode == DragMode::None && !m_wheelLodPending) {
        m_lastEmittedHostLodHash = ComputeHostViewportLodHash(scene, m_axesStates.as_ref());
    }

    // Apply dynamic Auto-Fit when fresh host data arrives or viewport changed
    bool anyAutoFitChanged = false;
    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        const AxesSceneView& ax = scene.axes[i];
        AxesInteractiveState* st = FindOrCreateAxesState(ax);
        if (st == nullptr || st->autoFitMask == 0u) continue;
        if (ApplyAutoFitToState(ax, *st)) {
            anyAutoFitChanged = true;
            if (!st->history.empty() && st->historyPos < st->history.size()) {
                st->history[st->historyPos] = st->CurrentSnapshot();
            }
        }
        if (opts.host.has_value() && m_dragMode == DragMode::None && !m_wheelLodPending) {
            AxesLimitsCommit ac;
            if ((st->autoFitMask & kAxisMaskY) != 0u) {
                const keel::f64 tolY = 1e-6 * keel::max(1.0, keel::max(keel::abs(st->yHi - st->yLo), keel::abs(ax.yHi - ax.yLo)));
                if (keel::abs(st->yLo - ax.yLo) > tolY || keel::abs(st->yHi - ax.yHi) > tolY) {
                    ac.hasYLim = true; ac.yLo = st->yLo; ac.yHi = st->yHi;
                }
            }
            if (ax.yyEnabled && (st->autoFitMask & kAxisMaskY2) != 0u) {
                const keel::f64 tolY2 = 1e-6 * keel::max(1.0, keel::max(keel::abs(st->y2Hi - st->y2Lo), keel::abs(ax.y2Hi - ax.y2Lo)));
                if (keel::abs(st->y2Lo - ax.y2Lo) > tolY2 || keel::abs(st->y2Hi - ax.y2Hi) > tolY2) {
                    ac.hasY2Lim = true; ac.y2Lo = st->y2Lo; ac.y2Hi = st->y2Hi;
                }
            }
            if ((st->autoFitMask & kAxisMaskX) != 0u) {
                const keel::f64 tolX = 1e-6 * keel::max(1.0, keel::max(keel::abs(st->xHi - st->xLo), keel::abs(ax.xHi - ax.xLo)));
                if (keel::abs(st->xLo - ax.xLo) > tolX || keel::abs(st->xHi - ax.xHi) > tolX) {
                    ac.hasXLim = true; ac.xLo = st->xLo; ac.xHi = st->xHi;
                }
            }
            if (ac.hasXLim || ac.hasYLim || ac.hasY2Lim) {
                opts.host->CommitAxesLimits(scene.figNodeId, ax.nodeId, ac);
                out.limitsCommitted = true;
            }
        }
    }
    if (anyAutoFitChanged) {
        m_baseCache.Invalidate();
    }

    // Poll async exact hit-test refinements from remote host (if any)
    if (opts.host.has_value()) {
        HitTestResult asyncHit;
        if (opts.host->PollAsyncHitTest(asyncHit) && asyncHit.found) {
            PlotDataTip tip;
            tip.axesNodeId = asyncHit.axesNodeId;
            tip.seriesNodeId = asyncHit.seriesNodeId;
            tip.pointIndex = asyncHit.pointIndex;
            tip.x = asyncHit.exactX;
            tip.y = asyncHit.exactY;
            tip.z = asyncHit.exactZ;
            tip.c = asyncHit.exactC;
            tip.hasZ = asyncHit.hasZ;
            tip.hasC = asyncHit.hasC;
            tip.rightY = asyncHit.rightYAxis;
            tip.color = asyncHit.seriesColor;
            tip.label = keel::move(asyncHit.seriesLabel);
            if (asyncHit.pinOnResult) {
                if (m_pendingPinReplaceLast && !m_pinnedTips.empty()) {
                    m_pinnedTips.back() = tip.clone();
                } else {
                    if (!asyncHit.appendPin) m_pinnedTips.clear();
                    m_pinnedTips.push_back(tip.clone());
                }
                m_pendingPinReplaceLast = false;
                ui.RequestRepaint(2);
            } else {
                m_hasHoverTip = true;
                m_hoverTip = keel::move(tip);
            }
        }
        keel::String hostBanner = opts.host->ConsumeStatusBanner();
        if (!hostBanner.empty()) {
            m_statusBanner = keel::move(hostBanner);
        }
    }

    // Debounce wheel LOD refresh for remote hosts
    if (m_wheelLodPending && (ui.GetCurrentTimeSec() - m_lastWheelSec) >= 0.14) {
        const keel::u8 wheelMask = m_pendingWheelAxisMask ? m_pendingWheelAxisMask : kAxisMaskAll;
        const keel::i32 targetWheelAxId = (m_wheelAxesId >= 0) ? m_wheelAxesId : m_activeAxesId;
        CancelPendingWheelCommit();
        if (const AxesSceneView* ax = FindAxes(scene, targetWheelAxId)) {
            if (AxesInteractiveState* st = FindOrCreateAxesState(*ax)) {
                if (ax->is3D) {
                    st->hasLocalView = true;
                    st->PushHistorySnapshot();
                    m_baseCache.Invalidate();
                } else {
                    CommitLimits(scene, *st, *ax, opts.host, wheelMask);
                    out.limitsCommitted = true;
                }
            }
        }
    }

    const bool curSubplotFocused = (opts.focusedAxesId >= 0) && (scene.axes.size() > 1u) && (FindAxes(scene, opts.focusedAxesId) != nullptr);
    const keel::i32 effectiveFocusedId = curSubplotFocused ? opts.focusedAxesId : -1;
    if (curSubplotFocused) {
        m_activeAxesId = effectiveFocusedId;
    }
    const AxesSceneView* activeAx = FindAxes(scene, m_activeAxesId);
    if (activeAx == nullptr && !scene.axes.empty()) {
        activeAx = &scene.axes[0u];
        m_activeAxesId = activeAx->nodeId;
    }
    const AxesInteractiveState* activeSt = (activeAx != nullptr) ? FindAxesState(activeAx->nodeId) : nullptr;
    const bool hasFocusSubplotCb = opts.onFocusSubplot ? true : false;
    const bool isMultiSubplotOverview = (scene.axes.size() > 1u) && !curSubplotFocused;
    const keel::i32 patchTargetAxesId = isMultiSubplotOverview ? kAllAxesScope : m_activeAxesId;

    bool anyAxes3D = false;
    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        if (scene.axes[i].is3D || scene.axes[i].has3DContent) {
            anyAxes3D = true;
            break;
        }
    }

    const UiTheme& curTheme = ui.GetTheme();
    const ChromeMetrics chrome = curTheme.Painter().GetChromeMetrics(curTheme);
    const bool useSunkenWell = (opts.border.width > 0.0f) ||
                               (!opts.border.color.IsNone() && chrome.recessedRegions);
    const keel::f32 effWellBorderW = (opts.border.width > 0.0f)
        ? opts.border.width
        : (useSunkenWell ? 1.0f : 0.0f);

    if (opts.showToolbar) {
        FigureToolbarOptions tOpts;
        tOpts.hostConnected = opts.hostConnected;
        tOpts.hasActiveFigure = (scene.figNodeId >= 0 || !scene.axes.empty());
        tOpts.scene = scene;
        tOpts.activeAxes = activeAx ? keel::Optional<const AxesSceneView&>(*activeAx) : keel::kNullOpt;
        tOpts.anyAxes3D = anyAxes3D;
        tOpts.activeTool = EffectiveToolForAxes(activeAx);
        if (isMultiSubplotOverview) {
            keel::usize compatCount = 0u;
            keel::u8 allMask = 0x3Fu;
            bool anyAF = false;
            for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                const AxesSceneView& sa = scene.axes[i];
                if (sa.polar || sa.is3D || sa.has3DContent || sa.isHeatmap || IsDataAspectLocked(sa)) continue;
                ++compatCount;
                const AxesInteractiveState* sst = FindAxesState(sa.nodeId);
                const keel::u8 sm = sst ? sst->autoFitMask : 0u;
                allMask = keel::as<keel::u8>(allMask & sm);
                if (sm != 0u) anyAF = true;
            }
            tOpts.activeAutoFitMask = (compatCount > 0u) ? allMask : 0u;
            tOpts.anyAutoFitActive = anyAF;
            tOpts.activeDataAspectLocked = (compatCount == 0u);
        } else {
            if (activeSt != nullptr) {
                tOpts.activeAutoFitMask = activeSt->autoFitMask;
                tOpts.anyAutoFitActive = (activeSt->autoFitMask != 0u);
            }
            tOpts.activeDataAspectLocked = (activeAx != nullptr) && IsDataAspectLocked(*activeAx);
        }
        if (activeSt != nullptr) {
            tOpts.hasActiveViewOverride = true;
            tOpts.activeViewAz = activeSt->viewAz;
            tOpts.activeViewEl = activeSt->viewEl;
        }
        tOpts.exportBgMode = m_exportBgMode;
        tOpts.canBack = (activeSt != nullptr) && activeSt->CanUndo();
        tOpts.canForward = (activeSt != nullptr) && activeSt->CanRedo();
        tOpts.isSubplotFocused = curSubplotFocused;
        tOpts.isMultiSubplotOverview = isMultiSubplotOverview;
        tOpts.showNewFigureButton = opts.showNewFigureButton;
        tOpts.showClearButton = opts.showClearButton;
        tOpts.showPopoutButton = opts.showPopoutButton;
        tOpts.showVectorPrintExport = opts.showVectorPrintExport || (opts.host.has_value() && opts.host->SupportsVectorPrintExport());
        tOpts.border = Border{
            .width = (useSunkenWell && chrome.recessedRegions) ? 0.0f : 1.0f,
            .radius = 0.0f
        };

        FigureToolbarCallbacks tCb;
        tCb.onSelectTool = [&](PlotTool t) { m_tool = t; m_userSelectedTool = true; m_hasHoverTip = false; };
        tCb.onStepZoom = [&](keel::f64 f) { ApplyStepZoom(scene, f, opts.host); out.limitsCommitted = true; };
        tCb.onRestoreView = [&]() { RestoreAxesAutoView(scene, m_activeAxesId, opts.host); };
        tCb.onToggleAutoFit = [&](keel::u8 axisBit) { ToggleAxesAutoFit(scene, patchTargetAxesId, axisBit, opts.host); };
        tCb.onHistoryBack = [&]() { ApplyHistoryStep(scene, false, opts.host); };
        tCb.onHistoryForward = [&]() { ApplyHistoryStep(scene, true, opts.host); };
        tCb.onShowAllSubplots = [&]() { if (opts.onShowAllSubplots) opts.onShowAllSubplots(); };
        tCb.onPopout = [&]() { if (opts.onPopout) opts.onPopout(); };
        tCb.onSetExportBgMode = [&](ExportBackgroundMode mode) { m_exportBgMode = mode; };
        tCb.onNewFigure = [&]() {
            if (opts.onNewFigure) opts.onNewFigure();
            else if (opts.host.has_value()) opts.host->CreateFigure();
        };
        tCb.onClearFigure = [&]() {
            if (opts.onClearFigure) opts.onClearFigure();
            else if (opts.host.has_value()) opts.host->ClearFigure(scene.figNodeId);
        };
        tCb.onApplyStylePatch = [&](const FigureStylePatch& rawPatch) {
            FigureStylePatch patch = rawPatch.clone();
            patch.ideIsDark = ui.GetTheme().palette.background.IsDarkSurface();

            const bool clearsLimits =
                (patch.op == FigurePatchOp::ResetCategory &&
                 (keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::All ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::Fit ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::Axes)) ||
                (patch.op == FigurePatchOp::FitAxes) ||
                (patch.op == FigurePatchOp::SetAspectPreset) ||
                (patch.op == FigurePatchOp::SetAxisLog) ||
                (patch.op == FigurePatchOp::SetAxisReverse);
            const bool clearsView =
                (patch.op == FigurePatchOp::ResetCategory &&
                 (keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::All ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::View)) ||
                (patch.op == FigurePatchOp::SetView3D);
            const bool clearsZoom3D =
                (patch.op == FigurePatchOp::FitAxes) ||
                (patch.op == FigurePatchOp::ResetCategory &&
                 (keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::All ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::Fit ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::View)) ||
                (patch.op == FigurePatchOp::SetView3D);

            if (clearsLimits || clearsView || clearsZoom3D) {
                if (patchTargetAxesId < 0) CancelPendingWheelCommit();
                else CancelPendingWheelCommit(patchTargetAxesId);
            }
            if (opts.host.has_value()) {
                if (clearsLimits || clearsView || clearsZoom3D) {
                    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
                        if (patchTargetAxesId >= 0 && m_axesStates[i].axesNodeId != patchTargetAxesId) continue;
                        if (clearsLimits) {
                            if (patch.op == FigurePatchOp::FitAxes && patch.axisMask != kAxisMaskAll) {
                                m_axesStates[i].ClearLocalLimitAxes(patch.axisMask);
                                m_axesStates[i].autoFitMask = keel::as<keel::u8>(m_axesStates[i].autoFitMask & ~patch.axisMask);
                            } else {
                                m_axesStates[i].ClearAllLocalLimits();
                                m_axesStates[i].autoFitMask = 0u;
                            }
                        }
                        if (clearsView) m_axesStates[i].hasLocalView = false;
                        if (clearsZoom3D) {
                            m_axesStates[i].zoom3D = 1.0;
                            m_axesStates[i].pan3DX = 0.0;
                            m_axesStates[i].pan3DY = 0.0;
                        }
                        m_axesStates[i].history.clear();
                        m_axesStates[i].historyPos = 0u;
                    }
                }
                opts.host->ApplyStylePatch(scene.figNodeId, patchTargetAxesId, patch);
            } else {
                // Ensure raw baseline tracking is initialized before applying local overrides.
                if (!opts.host.has_value()) {
                    m_figStyle.ReconcileRawFigureChanges(rawScene);
                }
                if (patch.op == FigurePatchOp::SetCanvasTheme) {
                    m_figStyle.hasCanvasThemeOverride = true;
                    m_figStyle.canvasThemeOverride = keel::from_underlying<FigureCanvasTheme>(patch.u8Param);
                } else if (patch.op == FigurePatchOp::SetSeriesPalette) {
                    m_figStyle.hasSeriesPaletteOverride = true;
                    m_figStyle.seriesPaletteOverride = keel::from_underlying<SeriesPalette>(patch.u8Param);
                    m_figStyle.customSeriesPaletteOverride = true;
                } else if (patch.op == FigurePatchOp::SetLabelVisible &&
                           keel::from_underlying<PlotLabelSlot>(patch.u8Param) == PlotLabelSlot::SuperTitle) {
                    m_figStyle.hasSuperTitleVisibleOverride = true;
                    m_figStyle.superTitleVisibleOverride = patch.boolParam;
                } else {
                    if (patch.op == FigurePatchOp::ResetCategory) {
                        const StyleResetCategory cat = keel::from_underlying<StyleResetCategory>(patch.u8Param);
                        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Theme) {
                            m_figStyle.hasCanvasThemeOverride = false;
                            m_figStyle.hasSeriesPaletteOverride = false;
                        }
                        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Decoration) {
                            m_figStyle.hasSuperTitleVisibleOverride = false;
                        }
                    }
                    auto expandLegacyGridOverride = [](AxesInteractiveState& s) noexcept {
                        if (!s.hasGridOverride) return;
                        const keel::u8 allAxes = kAxisMaskX | kAxisMaskY | kAxisMaskZ;
                        s.gridMajorOverrideMask = keel::as<keel::u8>(s.gridMajorOverrideMask | allAxes);
                        if (s.overrideMajorGrid) s.gridMajorOverrideValues = keel::as<keel::u8>(s.gridMajorOverrideValues | allAxes);
                        else s.gridMajorOverrideValues = keel::as<keel::u8>(s.gridMajorOverrideValues & ~allAxes);
                        s.gridMinorOverrideMask = keel::as<keel::u8>(s.gridMinorOverrideMask | allAxes);
                        if (s.overrideMinorGrid) s.gridMinorOverrideValues = keel::as<keel::u8>(s.gridMinorOverrideValues | allAxes);
                        else s.gridMinorOverrideValues = keel::as<keel::u8>(s.gridMinorOverrideValues & ~allAxes);
                        s.hasGridOverride = false;
                    };
                    bool anyCmapAxes = false;
                    if (patch.op == FigurePatchOp::SetColorbarVisible && patch.boolParam && patchTargetAxesId < 0) {
                        for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                            if (AxesUsesColormap(scene.axes[i])) {
                                anyCmapAxes = true;
                                break;
                            }
                        }
                    }
                    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                        const AxesSceneView& targetAx = scene.axes[i];
                        if (patchTargetAxesId >= 0 && targetAx.nodeId != patchTargetAxesId) continue;
                        if (patch.op == FigurePatchOp::SetColorbarVisible && patch.boolParam &&
                            patchTargetAxesId < 0 && anyCmapAxes && !AxesUsesColormap(targetAx)) {
                            continue;
                        }
                        AxesInteractiveState* st = FindOrCreateAxesState(targetAx);
                        if (st == nullptr) continue;
                        if (patch.op == FigurePatchOp::SetAxesVisible) {
                            st->hasVisibleOverride = true;
                            st->overrideAxesVisible = patch.boolParam;
                        } else if (patch.op == FigurePatchOp::SetBoxOn) {
                            st->hasBoxOverride = true;
                            st->overrideBoxOn = patch.boolParam;
                        } else if (patch.op == FigurePatchOp::SetAxisReverse) {
                            keel::u8 revBits = 0u;
                            if ((patch.axisMask & kAxisMaskX) != 0u) revBits |= kAxisMaskX;
                            if ((patch.axisMask & (kAxisMaskY | kAxisMaskR)) != 0u) revBits |= kAxisMaskY;
                            if ((patch.axisMask & kAxisMaskZ) != 0u) revBits |= kAxisMaskZ;
                            st->overrideReverseMask = keel::as<keel::u8>(st->overrideReverseMask | revBits);
                            if (patch.boolParam) st->overrideReverseValueMask = keel::as<keel::u8>(st->overrideReverseValueMask | revBits);
                            else st->overrideReverseValueMask = keel::as<keel::u8>(st->overrideReverseValueMask & ~revBits);
                        } else if (patch.op == FigurePatchOp::SetAxisLog) {
                            if (!targetAx.polar && !targetAx.isHeatmap) {
                                const keel::u8 logBits = keel::as<keel::u8>(patch.axisMask & (kAxisMaskX | kAxisMaskY | kAxisMaskY2 | kAxisMaskZ));
                                st->overrideLogMask = keel::as<keel::u8>(st->overrideLogMask | logBits);
                                if (patch.boolParam) st->overrideLogValueMask = keel::as<keel::u8>(st->overrideLogValueMask | logBits);
                                else st->overrideLogValueMask = keel::as<keel::u8>(st->overrideLogValueMask & ~logBits);
                                st->ClearLocalLimitAxes(logBits);
                                st->autoFitMask = keel::as<keel::u8>(st->autoFitMask & ~logBits);
                                st->history.clear();
                                st->historyPos = 0u;
                            }
                        } else if (patch.op == FigurePatchOp::SetAspectPreset) {
                            st->hasAspectOverride = true;
                            st->overrideAspectPreset = keel::from_underlying<AxesAspectPreset>(patch.u8Param);
                            st->hasFitTightOverride = false;
                            st->fitTightAxisMask = 0u;
                            st->ClearAllLocalLimits();
                            st->autoFitMask = 0u;
                            st->history.clear();
                            st->historyPos = 0u;
                        } else if (patch.op == FigurePatchOp::SetPolarClockwise) {
                            if (targetAx.polar) {
                                st->hasPolarClockwiseOverride = true;
                                st->overridePolarClockwise = patch.boolParam;
                            }
                        } else if (patch.op == FigurePatchOp::SetPolarZeroLoc) {
                            if (targetAx.polar && !patch.strParam.empty()) {
                                st->polarZeroLocOverride = patch.strParam.clone();
                            }
                        } else if (patch.op == FigurePatchOp::SetGridMajor) {
                            expandLegacyGridOverride(*st);
                            keel::u8 gridBits = 0u;
                            if ((patch.axisMask & (kAxisMaskX | kAxisMaskTheta)) != 0u) gridBits |= kAxisMaskX;
                            if ((patch.axisMask & (kAxisMaskY | kAxisMaskR)) != 0u) gridBits |= kAxisMaskY;
                            if ((patch.axisMask & kAxisMaskZ) != 0u) gridBits |= kAxisMaskZ;
                            st->gridMajorOverrideMask = keel::as<keel::u8>(st->gridMajorOverrideMask | gridBits);
                            if (patch.boolParam) st->gridMajorOverrideValues = keel::as<keel::u8>(st->gridMajorOverrideValues | gridBits);
                            else st->gridMajorOverrideValues = keel::as<keel::u8>(st->gridMajorOverrideValues & ~gridBits);
                        } else if (patch.op == FigurePatchOp::SetGridMinor) {
                            expandLegacyGridOverride(*st);
                            keel::u8 gridBits = 0u;
                            if ((patch.axisMask & (kAxisMaskX | kAxisMaskTheta)) != 0u) gridBits |= kAxisMaskX;
                            if ((patch.axisMask & (kAxisMaskY | kAxisMaskR)) != 0u) gridBits |= kAxisMaskY;
                            if ((patch.axisMask & kAxisMaskZ) != 0u) gridBits |= kAxisMaskZ;
                            st->gridMinorOverrideMask = keel::as<keel::u8>(st->gridMinorOverrideMask | gridBits);
                            if (patch.boolParam) st->gridMinorOverrideValues = keel::as<keel::u8>(st->gridMinorOverrideValues | gridBits);
                            else st->gridMinorOverrideValues = keel::as<keel::u8>(st->gridMinorOverrideValues & ~gridBits);
                        } else if (patch.op == FigurePatchOp::SetGridStyle) {
                            st->hasGridStyleOverride = true;
                            st->overrideGridStyle = keel::from_underlying<LineStyle>(patch.u8Param);
                        } else if (patch.op == FigurePatchOp::SetGridAlpha) {
                            const keel::f32 a = keel::as<keel::f32>(patch.f64A);
                            st->hasGridAlphaOverride = true;
                            st->overrideGridAlpha = (a < 0.04f) ? 0.04f : ((a > 0.65f) ? 0.65f : a);
                        } else if (patch.op == FigurePatchOp::SetLabelVisible) {
                            const keel::u8 slotIdx = patch.u8Param;
                            if (slotIdx >= 1u && slotIdx <= 5u) {
                                const keel::u8 bit = keel::as<keel::u8>(1u << slotIdx);
                                st->labelVisOverrideMask = keel::as<keel::u8>(st->labelVisOverrideMask | bit);
                                if (patch.boolParam) st->labelVisOverrideValues = keel::as<keel::u8>(st->labelVisOverrideValues | bit);
                                else st->labelVisOverrideValues = keel::as<keel::u8>(st->labelVisOverrideValues & ~bit);
                            }
                        } else if (patch.op == FigurePatchOp::SetCellLabelsVisible) {
                            st->hasCellLabelsOverride = true;
                            st->overrideCellLabelsVisible = patch.boolParam;
                        } else if (patch.op == FigurePatchOp::SetLegendVisible) {
                            st->hasLegendOverride = true;
                            st->overrideLegendVisible = patch.boolParam;
                        } else if (patch.op == FigurePatchOp::SetLegendBox) {
                            st->hasLegendBoxOverride = true;
                            st->overrideLegendBoxOn = patch.boolParam;
                        } else if (patch.op == FigurePatchOp::SetLegendLocation) {
                            if (!patch.strParam.empty()) {
                                st->legendLocationOverride = patch.strParam.clone();
                            }
                        } else if (patch.op == FigurePatchOp::SetColorbarVisible) {
                            st->hasColorbarOverride = true;
                            st->overrideColorbarVisible = patch.boolParam;
                        } else if (patch.op == FigurePatchOp::SetColorbarLocation) {
                            if (!patch.strParam.empty()) {
                                st->colorbarLocationOverride = patch.strParam.clone();
                            }
                        } else if (patch.op == FigurePatchOp::SetColormap) {
                            st->colormapOverride = patch.strParam.clone();
                        } else if (patch.op == FigurePatchOp::SetColormapReversed) {
                            st->hasColormapReversedOverride = true;
                            st->overrideColormapReversed = patch.boolParam;
                        } else if (patch.op == FigurePatchOp::SetCLimAuto) {
                            st->climOverrideMode = 1u;
                        } else if (patch.op == FigurePatchOp::FitCLim) {
                            st->climOverrideMode = 2u;
                        } else if (patch.op == FigurePatchOp::SetView3D) {
                            if (!targetAx.polar && !targetAx.isHeatmap) {
                                st->viewAz = patch.f64A;
                                st->viewEl = keel::clamp(patch.f64B, -90.0, 90.0);
                                st->zoom3D = 1.0;
                                st->pan3DX = 0.0;
                                st->pan3DY = 0.0;
                                st->hasLocalView = true;
                                st->PushHistorySnapshot();
                            }
                        } else if (patch.op == FigurePatchOp::FitAxes) {
                            if (patch.axisMask != kAxisMaskAll) {
                                st->ClearLocalLimitAxes(patch.axisMask);
                                st->autoFitMask = keel::as<keel::u8>(st->autoFitMask & ~patch.axisMask);
                            } else {
                                st->ClearAllLocalLimits();
                                st->autoFitMask = 0u;
                            }
                            st->hasFitTightOverride = true;
                            st->fitTightAxisMask = keel::as<keel::u8>(st->fitTightAxisMask | patch.axisMask);
                            st->zoom3D = 1.0;
                            st->pan3DX = 0.0;
                            st->pan3DY = 0.0;
                            st->history.clear();
                            st->historyPos = 0u;
                        } else if (patch.op == FigurePatchOp::ResetCategory) {
                            const StyleResetCategory cat = keel::from_underlying<StyleResetCategory>(patch.u8Param);
                            if (cat == StyleResetCategory::All || cat == StyleResetCategory::Axes) {
                                st->hasVisibleOverride = false;
                                st->hasBoxOverride = false;
                                st->overrideReverseMask = 0u;
                                st->overrideReverseValueMask = 0u;
                                st->overrideLogMask = 0u;
                                st->overrideLogValueMask = 0u;
                                st->hasAspectOverride = false;
                                st->hasFitTightOverride = false;
                                st->fitTightAxisMask = 0u;
                                st->hasPolarClockwiseOverride = false;
                                st->polarZeroLocOverride.clear();
                            }
                            if (cat == StyleResetCategory::All || cat == StyleResetCategory::Grid) {
                                st->hasGridOverride = false;
                                st->gridMajorOverrideMask = 0u;
                                st->gridMajorOverrideValues = 0u;
                                st->gridMinorOverrideMask = 0u;
                                st->gridMinorOverrideValues = 0u;
                                st->hasGridStyleOverride = false;
                                st->hasGridAlphaOverride = false;
                            }
                            if (cat == StyleResetCategory::All || cat == StyleResetCategory::Decoration) {
                                st->labelVisOverrideMask = 0u;
                                st->labelVisOverrideValues = 0u;
                                st->hasCellLabelsOverride = false;
                                st->hasLegendOverride = false;
                                st->hasLegendBoxOverride = false;
                                st->legendLocationOverride.clear();
                                st->hasColorbarOverride = false;
                                st->colorbarLocationOverride.clear();
                            }
                            if (cat == StyleResetCategory::All || cat == StyleResetCategory::Colormap) {
                                st->colormapOverride.clear();
                                st->hasColormapReversedOverride = false;
                                st->climOverrideMode = 0u;
                            }
                            if (cat == StyleResetCategory::All || cat == StyleResetCategory::Fit) {
                                st->hasFitTightOverride = false;
                                st->fitTightAxisMask = 0u;
                                st->ClearAllLocalLimits();
                                st->autoFitMask = 0u;
                                st->zoom3D = 1.0;
                                st->pan3DX = 0.0;
                                st->pan3DY = 0.0;
                            }
                            if (cat == StyleResetCategory::All || cat == StyleResetCategory::View) {
                                st->hasLocalView = false;
                                st->viewAz = targetAx.viewAz;
                                st->viewEl = targetAx.viewEl;
                                st->zoom3D = 1.0;
                                st->pan3DX = 0.0;
                                st->pan3DY = 0.0;
                            }
                            if (clearsLimits || clearsView || clearsZoom3D) {
                                st->history.clear();
                                st->historyPos = 0u;
                            }
                        }
                    }
                }
            }
            InvalidateCache();
            ui.RequestRepaint(2);
        };
        tCb.onSetGrid = [&](bool maj, bool minOn) {
            if (opts.host.has_value()) {
                opts.host->SetAxesGrid(scene.figNodeId, m_activeAxesId, maj, minOn);
            } else if (activeAx != nullptr) {
                if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasGridOverride = true;
                    st->overrideMajorGrid = maj;
                    st->overrideMinorGrid = minOn;
                    st->gridMajorOverrideMask = 0u;
                    st->gridMinorOverrideMask = 0u;
                }
            }
            InvalidateCache();
            ui.RequestRepaint(2);
        };
        tCb.onToggleLegend = [&]() {
            if (opts.host.has_value()) {
                opts.host->ToggleAxesLegend(scene.figNodeId, m_activeAxesId);
            } else if (activeAx != nullptr) {
                if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasLegendOverride = true;
                    st->overrideLegendVisible = !activeAx->legendVisible;
                }
            }
            InvalidateCache();
            ui.RequestRepaint(2);
        };
        tCb.onToggleColorbar = [&]() {
            if (opts.host.has_value()) {
                opts.host->ToggleAxesColorbar(scene.figNodeId, m_activeAxesId);
            } else if (activeAx != nullptr) {
                if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasColorbarOverride = true;
                    st->overrideColorbarVisible = !activeAx->colorbarVisible;
                }
            }
            InvalidateCache();
            ui.RequestRepaint(2);
        };
        tCb.onSelectColormap = [&](keel::StringRef cname) {
            if (opts.host.has_value()) {
                opts.host->SetFigureColormap(scene.figNodeId, m_activeAxesId, cname);
            } else if (activeAx != nullptr) {
                if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->colormapOverride = keel::String::from(cname);
                }
            } else {
                for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                    if (AxesInteractiveState* st = FindOrCreateAxesState(scene.axes[i])) {
                        st->colormapOverride = keel::String::from(cname);
                    }
                }
            }
            InvalidateCache();
            ui.RequestRepaint(2);
        };
        tCb.onExport = [&](ExportFormat fmt) {
            TriggerExportDialog(ui, effRaw, fmt, opts.host, opts.defaultExportDir);
        };

        FigureToolbar::Render(ui, tOpts, tCb);
    }

    const Color activeAccent = ui.GetTheme().GetSemanticAccent(UiVariant::Primary);
    m_frameFocusedId = effectiveFocusedId;
    m_frameActiveAccent = activeAccent;
    m_frameTheme = ui.GetTheme();

    const keel::f32 curScale = (ui.GetCanvas() != nullptr) ? ui.GetCanvas()->GetScale() : 1.0f;
    keel::Fnv1aHasher dmgH;
    dmgH.state = ComputeSceneCacheHash(scene, m_axesStates.as_ref(), m_lastCanvasBounds, effectiveFocusedId, curScale, m_frameFinalizedBucket);
    dmgH.add_int(m_hoveredSubplotId);
    dmgH.add_int(m_hoveredRulerAxesId);
    dmgH.add_int(keel::to_underlying(m_hoveredRulerZone));
    dmgH.add_int(m_hoveredAutoBadge ? 1 : 0);
    dmgH.add_int(m_hoveredAutoBadgeRight ? 1 : 0);
    dmgH.add_int(m_pinnedTips.size());
    dmgH.add_int(m_hasHoverTip ? 1 : 0);
    dmgH.add_int(keel::to_underlying(m_dragMode));
    dmgH.add_int(m_resizeActive ? 1 : 0);
    if (m_dragMode == DragMode::BoxZoom) {
        const KeyModifiers km = ui.GetKeyModifiers();
        dmgH.add_int(km.ctrl ? 1 : 0);
        dmgH.add_int(km.alt ? 1 : 0);
    }
    const keel::u64 widgetDamageHash = dmgH.state;

    FigureCanvas* self = this;
    const bool fitW = (opts.width.ResolveMode(SizeMode::Stretch) == SizeMode::Fit);
    const bool fitH = (opts.height.ResolveMode(SizeMode::Stretch) == SizeMode::Fit);
    Border wellBorder = opts.border;
    wellBorder.width = effWellBorderW;
    if (!opts.border.radius.has_value()) {
        wellBorder.radius = 0.0f;
    }

    Response cres{};
    if (auto well = Box(ui, {
        .gap = 0.0f,
        .padding = Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .background = StateColor::None(),
        .border = useSunkenWell ? wellBorder : Border{.width = 0.0f, .radius = 0.0f},
        .surface = useSunkenWell ? SurfaceRole::Sunken : SurfaceRole::None,
        .clipChildren = useSunkenWell
    })) {
        cres = CanvasWidget(
            ui,
            {
                .intrinsicSize = {320.0f, 240.0f},
                .focusable = true,
                .clip = true,
                .contentHash = widgetDamageHash,
                .width = fitW ? AxisSize(SizeMode::Fit) : AxisSize(SizeMode::Stretch),
                .height = fitH ? AxisSize(SizeMode::Fit) : AxisSize(SizeMode::Stretch),
            },
            [self, uiPtr = &ui](ICanvas& canvas, Rect bounds, const Response& state, const UiTheme& /*th*/) {
                if (bounds.w < 4.0f || bounds.h < 4.0f) return;
                self->m_lastCanvasBounds = bounds;
                if (self->m_prevObservedBounds.w <= 4.0f || self->m_prevObservedBounds.h <= 4.0f) {
                    self->m_prevObservedBounds = bounds;
                } else if (keel::abs(bounds.w - self->m_prevObservedBounds.w) > 0.5f ||
                           keel::abs(bounds.h - self->m_prevObservedBounds.h) > 0.5f) {
                    self->m_prevObservedBounds = bounds;
                    self->m_lastResizeSec = self->m_frameTimeSec;
                    self->m_lastResizeFrame = self->m_frameIndex;
                    self->m_resizeActive = true;
                    uiPtr->RequestRepaint(2);
                }

                const FigureSceneView& fscene = self->m_frameScene;
                const keel::i32 focusedId = self->m_frameFocusedId;
                const Color accent = self->m_frameActiveAccent;

                const AxesSceneView* activePanAx =
                    (self->m_dragMode == DragMode::Pan && self->m_dragMoved && !self->m_resizeActive)
                        ? self->FindAxes(fscene, self->m_dragAxesId)
                        : nullptr;
                const bool freezePanLayout =
                    (activePanAx != nullptr && !activePanAx->is3D && !activePanAx->polar &&
                     self->m_layoutBoxes.size() == fscene.axes.size() &&
                     self->m_lastLayoutAxesCount == fscene.axes.size() &&
                     self->m_lastLayoutFigNodeId == fscene.figNodeId &&
                     self->m_lastLayoutFocusedId == focusedId &&
                     keel::abs(bounds.x - self->m_lastLayoutBounds.x) < 0.5f &&
                     keel::abs(bounds.y - self->m_lastLayoutBounds.y) < 0.5f &&
                     keel::abs(bounds.w - self->m_lastLayoutBounds.w) < 0.5f &&
                     keel::abs(bounds.h - self->m_lastLayoutBounds.h) < 0.5f);
                if (!freezePanLayout) {
                    AxesLayout::ComputeFigureLayout(
                        fscene, self->m_axesStates.as_ref(), bounds, &canvas, self->m_superTitleRect, self->m_layoutBoxes, focusedId
                    );
                    self->m_lastLayoutBounds = bounds;
                    self->m_lastLayoutFocusedId = focusedId;
                    self->m_lastLayoutFigNodeId = fscene.figNodeId;
                    self->m_lastLayoutAxesCount = fscene.axes.size();
                }

                const keel::u64 curHash = ComputeSceneCacheHash(
                    fscene, self->m_axesStates.as_ref(), bounds, focusedId, canvas.GetScale(), self->m_frameFinalizedBucket
                );
                const bool interactiveDrag =
                    (self->m_dragMode == DragMode::Orbit3D || self->m_dragMode == DragMode::Pan);
                bool restored = false;
                if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
                    const bool hasAxes =
                        (!fscene.axes.empty() && fscene.axes.size() == self->m_layoutBoxes.size());
                    const bool isMultiSubplot = (focusedId < 0 && fscene.axes.size() > 1u && hasAxes);
                    bool usePerAxes = false;
                    keel::Array<Rect> tiles;
                    keel::Array<keel::u8> overlapsOther;
                    if (hasAxes) {
                        const bool hasSuperTitle =
                            fscene.superTitleVisible && !fscene.superTitle.empty() && self->m_superTitleRect.h > 4.0f;
                        const keel::usize nAx = fscene.axes.size();
                        tiles.reserve(nAx);
                        overlapsOther.resize(nAx, 0u);
                        for (keel::usize i = 0u; i < nAx; ++i) {
                            tiles.push_back(ComputeAxesCacheTile(bounds, self->m_superTitleRect, hasSuperTitle, fscene.axes[i], self->m_layoutBoxes[i]));
                        }
                        bool anyOverlaps = false;
                        if (isMultiSubplot) {
                            for (keel::usize i = 0u; i < nAx; ++i) {
                                if (self->m_layoutBoxes[i].plotRect.w < 4.0f || self->m_layoutBoxes[i].plotRect.h < 4.0f) continue;
                                const Rect ti = tiles[i];
                                if (ti.w < 8.0f || ti.h < 8.0f) continue;
                                for (keel::usize j = i + 1u; j < nAx; ++j) {
                                    if (self->m_layoutBoxes[j].plotRect.w < 4.0f || self->m_layoutBoxes[j].plotRect.h < 4.0f) continue;
                                    const Rect tj = tiles[j];
                                    if (tj.w < 8.0f || tj.h < 8.0f) continue;
                                    const keel::f32 ovX = keel::min(ti.Right(), tj.Right()) - keel::max(ti.x, tj.x);
                                    const keel::f32 ovY = keel::min(ti.Bottom(), tj.Bottom()) - keel::max(ti.y, tj.y);
                                    if (ovX > 2.0f && ovY > 2.0f) {
                                        overlapsOther[i] = 1u;
                                        overlapsOther[j] = 1u;
                                        anyOverlaps = true;
                                    }
                                }
                            }
                        }
                        // Use unified per-axes layers in Idle, Hover, BoxZoom, Wheel, Orbit3D, Pan, and Live Resize;
                        // only fall back to whole-figure FBO when idle with overlapping custom inset axes.
                        usePerAxes = (!anyOverlaps || interactiveDrag || self->m_wheelLodPending || self->m_resizeActive);
                    }

                    if (usePerAxes) {
                        const keel::f32 scale = canvas.GetScale();
                        const AxesSceneView* draggedAx = interactiveDrag ? self->FindAxes(fscene, self->m_dragAxesId) : nullptr;
                        const AxesSceneView* wheelAx = self->m_wheelLodPending ? self->FindAxes(fscene, self->m_wheelAxesId) : nullptr;
                        const bool allowScaledSeries =
                            self->m_resizeActive || self->m_wheelLodPending || (self->m_dragMode == DragMode::Pan);
                        const keel::usize nAx = fscene.axes.size();

                        canvas.PushClip(bounds);
                        FigurePainter::PaintFigureBackdropAndSuperTitle(canvas, bounds, fscene, self->m_superTitleRect);

                        auto findOrAddGeom = [&](keel::i32 axId) -> FigureCanvas::AxesBakedGeom* {
                            for (keel::usize g = 0u; g < self->m_axesBakedGeoms.size(); ++g) {
                                if (self->m_axesBakedGeoms[g].axesNodeId == axId) {
                                    return &self->m_axesBakedGeoms[g];
                                }
                            }
                            FigureCanvas::AxesBakedGeom ng{};
                            ng.axesNodeId = axId;
                            self->m_axesBakedGeoms.push_back(ng);
                            return &self->m_axesBakedGeoms.back();
                        };

                        self->m_surfaceCache.allowScaledLayerReuse = allowScaledSeries;
                        self->m_surfaceCache.activeDragMemoEpoch =
                            ((interactiveDrag || self->m_wheelLodPending || self->m_resizeActive) && self->m_hasFinalizedScene)
                                ? (self->m_finalizedSceneKey | 1ULL)
                                : 0u;
                        for (keel::usize i = 0u; i < nAx; ++i) {
                            const AxesSceneView& ax = fscene.axes[i];
                            const ResolvedAxesBox& box = self->m_layoutBoxes[i];
                            if (box.plotRect.w < 4.0f || box.plotRect.h < 4.0f) continue;

                            AxesInteractiveState fallback{};
                            fallback.axesNodeId = ax.nodeId;
                            fallback.SyncFromSceneIfIdle(ax);
                            const AxesInteractiveState* stPtr = &fallback;
                            for (keel::usize s = 0u; s < self->m_axesStates.size(); ++s) {
                                if (self->m_axesStates[s].axesNodeId == ax.nodeId) {
                                    stPtr = &self->m_axesStates[s];
                                    break;
                                }
                            }

                            const bool linkedToDragged =
                                (interactiveDrag && draggedAx != nullptr && self->m_dragMode == DragMode::Pan &&
                                 !draggedAx->is3D && ax.linkGroupId >= 0 && ax.linkGroupId == draggedAx->linkGroupId &&
                                 (ax.linkX || ax.linkY));
                            const bool isActivelyDragged =
                                interactiveDrag && ((ax.nodeId == self->m_dragAxesId) || linkedToDragged);
                            const bool linkedToWheel =
                                (self->m_wheelLodPending && wheelAx != nullptr && !wheelAx->is3D &&
                                 ax.linkGroupId >= 0 && ax.linkGroupId == wheelAx->linkGroupId &&
                                 (ax.linkX || ax.linkY));
                            const bool isActivelyWheelZoomed =
                                self->m_wheelLodPending && ((ax.nodeId == self->m_wheelAxesId) || linkedToWheel);
                            const Rect tile = tiles[i];
                            const keel::i32 pw = keel::max(1, keel::round_i32(tile.w * scale));
                            const keel::i32 ph = keel::max(1, keel::round_i32(tile.h * scale));
                            const bool canUseAxesLayer =
                                !isActivelyDragged && !isActivelyWheelZoomed && (overlapsOther[i] == 0u) &&
                                tile.w >= 8.0f && tile.h >= 8.0f && pw <= 4096 && ph <= 4096;

                            if (self->m_resizeActive && !isActivelyDragged) {
                                if ((ax.is3D || ax.polar) && tile.w >= 8.0f && tile.h >= 8.0f) {
                                    const bool opaqueBg = (overlapsOther[i] == 0u);
                                    const Rect isoClip = (!opaqueBg && box.cellBoundRect.w > 8.0f && box.cellBoundRect.h > 8.0f)
                                        ? box.cellBoundRect
                                        : tile;
                                    FigureCanvas::AxesBakedGeom* geom = findOrAddGeom(ax.nodeId);
                                    const ResolvedAxesBox localBox = OffsetResolvedAxesBox(box, -tile.x, -tile.y);
                                    const keel::u64 axesLayerKey = keel::hash_args(
                                        0x4641584C5F4C5952ULL,
                                        self->m_layerInstanceId,
                                        self->m_layerEpoch,
                                        state.id.value,
                                        fscene.figNodeId,
                                        ax.nodeId
                                    );
                                    const keel::u64 axesContentHash = ComputeSingleAxesContentHash(
                                        fscene, ax, *stPtr, self->m_axesStates.as_ref(), focusedId, scale, self->m_frameFinalizedBucket, opaqueBg
                                    );
                                    bool drewIso = false;
                                    if (geom != nullptr && geom->contentHash == axesContentHash &&
                                        keel::abs(geom->localPlotRect.w - localBox.plotRect.w) < 0.5f &&
                                        keel::abs(geom->localPlotRect.h - localBox.plotRect.h) < 0.5f &&
                                        gpuLayer->DrawCachedLayer(axesLayerKey, axesContentHash, tile)) {
                                        drewIso = true;
                                    } else if (geom != nullptr && geom->tileSize.x >= 8.0f && geom->tileSize.y >= 8.0f &&
                                               geom->localPlotRect.w >= 4.0f && geom->localPlotRect.h >= 4.0f) {
                                        const keel::f32 sIso = keel::min(
                                            box.plotRect.w / geom->localPlotRect.w,
                                            box.plotRect.h / geom->localPlotRect.h
                                        );
                                        const Vec2 oldC = geom->localPlotRect.Center();
                                        const Vec2 newC = box.plotRect.Center();
                                        const Rect isoDest(
                                            newC.x - oldC.x * sIso,
                                            newC.y - oldC.y * sIso,
                                            geom->tileSize.x * sIso,
                                            geom->tileSize.y * sIso
                                        );
                                        canvas.PushClip(isoClip);
                                        if (opaqueBg) {
                                            canvas.DrawRect(isoClip, fscene.bgColor);
                                        }
                                        drewIso = gpuLayer->DrawCachedLayerScaled(axesLayerKey, axesContentHash, isoDest, 1.75f);
                                        canvas.PopClip();
                                    }
                                    if (!drewIso) {
                                        if (pw <= 4096 && ph <= 4096) {
                                            DrawList localList;
                                            DrawListRecorder localRec(localList, &canvas);
                                            localRec.Begin(keel::as<keel::u32>(pw), keel::as<keel::u32>(ph), scale);
                                            if (opaqueBg) {
                                                localRec.DrawRect(Rect(0.0f, 0.0f, tile.w, tile.h), fscene.bgColor);
                                            }
                                            FigurePainter::PaintSingleAxes(
                                                localRec, fscene, ax, *stPtr, localBox, fscene.bgColor, false, accent, self->m_surfaceCache
                                            );
                                            if (gpuLayer->BakeCachedLayer(axesLayerKey, axesContentHash, Vec2{tile.w, tile.h}, localList)) {
                                                if (geom != nullptr) {
                                                    geom->contentHash = axesContentHash;
                                                    geom->tileSize = Vec2{tile.w, tile.h};
                                                    geom->localPlotRect = localBox.plotRect;
                                                }
                                                keel::discard(gpuLayer->DrawCachedLayer(axesLayerKey, axesContentHash, tile));
                                            } else {
                                                FigurePainter::PaintSingleAxes(
                                                    canvas, fscene, ax, *stPtr, box, fscene.bgColor, false, accent, self->m_surfaceCache
                                                );
                                            }
                                        } else {
                                            FigurePainter::PaintSingleAxes(
                                                canvas, fscene, ax, *stPtr, box, fscene.bgColor, false, accent, self->m_surfaceCache
                                            );
                                        }
                                    }
                                } else {
                                    // 2D Cartesian axes render razor-sharp chrome/text live while dense data layers blit scaled
                                    FigurePainter::PaintSingleAxes(
                                        canvas, fscene, ax, *stPtr, box, fscene.bgColor, false, accent, self->m_surfaceCache
                                    );
                                }
                            } else if (canUseAxesLayer) {
                                FigureCanvas::AxesBakedGeom* geom = findOrAddGeom(ax.nodeId);
                                const ResolvedAxesBox localBox = OffsetResolvedAxesBox(box, -tile.x, -tile.y);
                                const keel::u64 axesLayerKey = keel::hash_args(
                                    0x4641584C5F4C5952ULL,
                                    self->m_layerInstanceId,
                                    self->m_layerEpoch,
                                    state.id.value,
                                    fscene.figNodeId,
                                    ax.nodeId
                                );
                                const keel::u64 axesContentHash = ComputeSingleAxesContentHash(
                                    fscene, ax, *stPtr, self->m_axesStates.as_ref(), focusedId, scale, self->m_frameFinalizedBucket, true
                                );
                                const bool plotRectMatches = (geom != nullptr &&
                                    geom->contentHash == axesContentHash &&
                                    keel::abs(geom->localPlotRect.w - localBox.plotRect.w) < 0.5f &&
                                    keel::abs(geom->localPlotRect.h - localBox.plotRect.h) < 0.5f);
                                if (plotRectMatches && gpuLayer->DrawCachedLayer(axesLayerKey, axesContentHash, tile)) {
                                    geom->consecutiveHashMisses = 0u;
                                } else {
                                    if (geom != nullptr && geom->consecutiveHashMisses < 1000u) {
                                        ++geom->consecutiveHashMisses;
                                    }
                                    const bool streaming3DAnim =
                                        ax.is3D && geom != nullptr && geom->consecutiveHashMisses >= 2u;
                                    if (streaming3DAnim) {
                                        geom->contentHash = axesContentHash;
                                        geom->tileSize = Vec2{tile.w, tile.h};
                                        geom->localPlotRect = localBox.plotRect;
                                        FigurePainter::PaintSingleAxes(
                                            canvas, fscene, ax, *stPtr, box, fscene.bgColor, false, accent, self->m_surfaceCache
                                        );
                                    } else {
                                        self->m_surfaceCache.allowScaledLayerReuse = false;
                                        DrawList localList;
                                        DrawListRecorder localRec(localList, &canvas);
                                        localRec.Begin(keel::as<keel::u32>(pw), keel::as<keel::u32>(ph), scale);
                                        localRec.DrawRect(Rect(0.0f, 0.0f, tile.w, tile.h), fscene.bgColor);
                                        FigurePainter::PaintSingleAxes(
                                            localRec, fscene, ax, *stPtr, localBox, fscene.bgColor, false, accent, self->m_surfaceCache
                                        );
                                        if (gpuLayer->BakeCachedLayer(axesLayerKey, axesContentHash, Vec2{tile.w, tile.h}, localList)) {
                                            if (geom != nullptr) {
                                                geom->contentHash = axesContentHash;
                                                geom->tileSize = Vec2{tile.w, tile.h};
                                                geom->localPlotRect = localBox.plotRect;
                                            }
                                            keel::discard(gpuLayer->DrawCachedLayer(axesLayerKey, axesContentHash, tile));
                                        } else {
                                            FigurePainter::PaintSingleAxes(
                                                canvas, fscene, ax, *stPtr, box, fscene.bgColor, false, accent, self->m_surfaceCache
                                            );
                                        }
                                        self->m_surfaceCache.allowScaledLayerReuse = allowScaledSeries;
                                    }
                                }
                            } else {
                                FigurePainter::PaintSingleAxes(
                                    canvas, fscene, ax, *stPtr, box, fscene.bgColor, false, accent, self->m_surfaceCache
                                );
                            }
                        }
                        self->m_surfaceCache.allowScaledLayerReuse = false;
                        self->m_surfaceCache.activeDragMemoEpoch = 0u;

                        FigurePainter::PaintFigureAnnotations(canvas, bounds, fscene);
                        canvas.PopClip();
                        restored = true;
                    } else if (!interactiveDrag) {
                        const keel::u64 layerKey = keel::hash_args(
                            0x4643414E5F4C5952ULL,
                            self->m_layerInstanceId,
                            self->m_layerEpoch,
                            state.id.value,
                            fscene.figNodeId
                        );
                        if (gpuLayer->DrawCachedLayer(layerKey, curHash, bounds)) {
                            restored = true;
                        } else {
                            Rect localSuperTitle{};
                            keel::Array<ResolvedAxesBox> localBoxes;
                            const Rect localBounds(0.0f, 0.0f, bounds.w, bounds.h);
                            AxesLayout::ComputeFigureLayout(
                                fscene, self->m_axesStates.as_ref(), localBounds, &canvas, localSuperTitle, localBoxes, focusedId
                            );
                            DrawList localList;
                            DrawListRecorder localRec(localList, &canvas);
                            localRec.Begin(
                                keel::as<keel::u32>(keel::max(1, keel::round_i32(bounds.w * canvas.GetScale()))),
                                keel::as<keel::u32>(keel::max(1, keel::round_i32(bounds.h * canvas.GetScale()))),
                                canvas.GetScale()
                            );
                            FigurePainter::PaintBaseScene(
                                localRec, localBounds, fscene, self->m_axesStates.as_ref(), localBoxes.as_ref(),
                                localSuperTitle, self->m_activeAxesId, accent, self->m_surfaceCache
                            );
                            if (gpuLayer->BakeCachedLayer(layerKey, curHash, Vec2{bounds.w, bounds.h}, localList)) {
                                restored = gpuLayer->DrawCachedLayer(layerKey, curHash, bounds);
                            }
                        }
                    }
                }
                const bool canUseCache = !interactiveDrag && !restored && canvas.UsesCpuFramebuffer();
                if (canUseCache && self->m_baseCache.valid && self->m_baseCache.stateHash == curHash &&
                    keel::abs(self->m_baseCache.rect.x - bounds.x) < 0.5f &&
                    keel::abs(self->m_baseCache.rect.y - bounds.y) < 0.5f &&
                    keel::abs(self->m_baseCache.rect.w - bounds.w) < 0.5f &&
                    keel::abs(self->m_baseCache.rect.h - bounds.h) < 0.5f) {
                    restored = canvas.RestoreRegion(
                        bounds, PixelRef(self->m_baseCache.pixels.as_ref(), self->m_baseCache.width, self->m_baseCache.height)
                    );
                }

                if (!restored) {
                    self->m_surfaceCache.activeDragMemoEpoch =
                        ((interactiveDrag || self->m_wheelLodPending || self->m_resizeActive) && self->m_hasFinalizedScene)
                            ? (self->m_finalizedSceneKey | 1ULL)
                            : 0u;
                    FigurePainter::PaintBaseScene(
                        canvas, bounds, fscene, self->m_axesStates.as_ref(), self->m_layoutBoxes.as_ref(),
                        self->m_superTitleRect, self->m_activeAxesId, accent, self->m_surfaceCache
                    );
                    self->m_surfaceCache.activeDragMemoEpoch = 0u;
                    if (canUseCache) {
                        keel::u32 cw = 0u, ch = 0u;
                        if (canvas.CaptureRegion(bounds, self->m_baseCache.pixels, cw, ch)) {
                            self->m_baseCache.width = cw;
                            self->m_baseCache.height = ch;
                            self->m_baseCache.rect = bounds;
                            self->m_baseCache.stateHash = curHash;
                            self->m_baseCache.valid = true;
                        }
                    }
                }

                // Post-cache subplot hover highlight card overlay (zero base-cache invalidation)
                if (focusedId < 0 && fscene.axes.size() > 1u && self->m_hoveredSubplotId >= 0) {
                    for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                        const ResolvedAxesBox& hbox = self->m_layoutBoxes[b];
                        if (hbox.axesNodeId == self->m_hoveredSubplotId &&
                            hbox.cardRect.w >= 4.0f && hbox.cardRect.h >= 4.0f) {
                            const Color hoverAccent = self->m_frameTheme.EnsureReadableAccent(accent, fscene.bgColor, 2.6f);
                            canvas.DrawRoundRect(hbox.cardRect, 5.0f, hoverAccent.WithAlpha(16u), hoverAccent.WithAlpha(175u), 1.25f);
                            break;
                        }
                    }
                }

                // Post-cache interactive ruler highlight overlay (zero base-cache invalidation)
                {
                    const keel::i32 rAxId = (self->m_dragMode == DragMode::Pan && self->m_dragRuler != RulerZone::None)
                        ? self->m_dragAxesId
                        : self->m_hoveredRulerAxesId;
                    const RulerZone rZone = (self->m_dragMode == DragMode::Pan && self->m_dragRuler != RulerZone::None)
                        ? self->m_dragRuler
                        : self->m_hoveredRulerZone;
                    if (rAxId >= 0 && rZone != RulerZone::None) {
                        const bool activeDrag = (self->m_dragMode == DragMode::Pan && self->m_dragRuler != RulerZone::None);
                        for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                            const ResolvedAxesBox& rbox = self->m_layoutBoxes[b];
                            if (rbox.axesNodeId != rAxId) continue;
                            Rect hr{};
                            Rect edge{};
                            if (rZone == RulerZone::X && rbox.xRulerRect.w >= 4.0f) {
                                hr = rbox.xRulerRect;
                                edge = Rect(rbox.plotRect.x, rbox.plotRect.Bottom() - 1.0f, rbox.plotRect.w, 2.5f);
                            } else if (rZone == RulerZone::YLeft && rbox.yLeftRulerRect.h >= 4.0f) {
                                hr = rbox.yLeftRulerRect;
                                edge = Rect(rbox.plotRect.x - 1.5f, rbox.plotRect.y, 2.5f, rbox.plotRect.h);
                            } else if (rZone == RulerZone::YRight && rbox.yRightRulerRect.h >= 4.0f) {
                                hr = rbox.yRightRulerRect;
                                edge = Rect(rbox.plotRect.Right() - 1.0f, rbox.plotRect.y, 2.5f, rbox.plotRect.h);
                            }
                            if (hr.w >= 4.0f && hr.h >= 4.0f) {
                                const Color hAccent = self->m_frameTheme.EnsureReadableAccent(accent, fscene.bgColor, 2.4f);
                                canvas.DrawRoundRect(hr, 3.0f, hAccent.WithAlpha(activeDrag ? 42u : 22u), hAccent.WithAlpha(activeDrag ? 160u : 85u), 1.0f);
                                canvas.DrawRect(edge, hAccent.WithAlpha(activeDrag ? 235u : 175u));
                            }
                            break;
                        }
                    }
                }

                // Post-cache corner `[A]` Auto-Fit toggle badges
                for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                    const ResolvedAxesBox& bbox = self->m_layoutBoxes[b];
                    if (focusedId >= 0 && bbox.axesNodeId != focusedId) continue;
                    const AxesSceneView* bax = self->FindAxes(fscene, bbox.axesNodeId);
                    const AxesInteractiveState* bst = self->FindAxesState(bbox.axesNodeId);
                    if (bax == nullptr || bst == nullptr || bax->polar || bax->is3D || bax->isHeatmap) continue;
                    if (self->IsDataAspectLocked(*bax)) continue;
                    const bool hoveringThisAx = (self->m_hoveredRulerAxesId == bbox.axesNodeId);
                    const bool autoY = (bst->autoFitMask & kAxisMaskY) != 0u;
                    const bool showL = autoY || (hoveringThisAx && (self->m_hoveredRulerZone == RulerZone::YLeft || self->m_hoveredAutoBadge));
                    if (showL && bbox.yLeftAutoBadgeRect.w >= 10.0f) {
                        const Color hAccent = self->m_frameTheme.EnsureReadableAccent(accent, fscene.bgColor, 2.6f);
                        DrawAutoBadge(canvas, bbox.yLeftAutoBadgeRect, autoY, hoveringThisAx && self->m_hoveredAutoBadge, hAccent, self->m_frameTheme);
                    }
                    if (bax->yyEnabled) {
                        const bool autoY2 = (bst->autoFitMask & kAxisMaskY2) != 0u;
                        const bool showR = autoY2 || (hoveringThisAx && (self->m_hoveredRulerZone == RulerZone::YRight || self->m_hoveredAutoBadgeRight));
                        if (showR && bbox.yRightAutoBadgeRect.w >= 10.0f) {
                            const Color hAccent = self->m_frameTheme.EnsureReadableAccent(accent, fscene.bgColor, 2.6f);
                            DrawAutoBadge(canvas, bbox.yRightAutoBadgeRect, autoY2, hoveringThisAx && self->m_hoveredAutoBadgeRight, hAccent, self->m_frameTheme);
                        }
                    }
                }

                // Box-zoom marquee overlay (supports live Ctrl=X band, Alt=Y band, and aspect-locked 2D rect)
                if (self->m_dragMode == DragMode::BoxZoom) {
                    const AxesSceneView* dax = self->FindAxes(fscene, self->m_dragAxesId);
                    const AxesInteractiveState* dst = self->FindAxesState(self->m_dragAxesId);
                    Rect pr{};
                    for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                        if (self->m_layoutBoxes[b].axesNodeId == self->m_dragAxesId) {
                            pr = self->m_layoutBoxes[b].plotRect;
                            break;
                        }
                    }
                    if (dax != nullptr && pr.w > 4.0f && pr.h > 4.0f) {
                        const bool locked = self->IsDataAspectLocked(*dax);
                        const keel::u8 band = ResolveBoxZoomBandMask(*dax, dst ? dst->autoFitMask : 0u, self->m_dragCtrl, self->m_dragAlt, locked);
                        const Rect mr = ComputeAdjustedBoxMarquee(pr, self->m_dragStartMouse, self->m_dragCurMouse, band, locked);
                        if (mr.w > 2.0f && mr.h > 2.0f) {
                            canvas.DrawRoundRect(mr, 0.0f, accent.WithAlpha(40u), accent, 1.5f);
                        }
                    }
                }

                // Pinned & hovered DataTips
                for (keel::usize ti = 0u; ti < self->m_pinnedTips.size(); ++ti) {
                    const PlotDataTip& tip = self->m_pinnedTips[ti];
                    if (focusedId >= 0 && tip.axesNodeId != focusedId) continue;
                    const AxesSceneView* tax = self->FindAxes(fscene, tip.axesNodeId);
                    const AxesInteractiveState* tst = self->FindAxesState(tip.axesNodeId);
                    if (tax == nullptr || tst == nullptr) continue;
                    for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                        if (self->m_layoutBoxes[b].axesNodeId == tip.axesNodeId) {
                            DrawDataTipCallout(canvas, self->m_frameTheme, tip, *tax, *tst, self->m_layoutBoxes[b], bounds, true);
                            break;
                        }
                    }
                }
                if (self->m_hasHoverTip && self->m_tool == PlotTool::DataCursor) {
                    const AxesSceneView* tax = self->FindAxes(fscene, self->m_hoverTip.axesNodeId);
                    const AxesInteractiveState* tst = self->FindAxesState(self->m_hoverTip.axesNodeId);
                    if (tax != nullptr && tst != nullptr) {
                        for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                            if (self->m_layoutBoxes[b].axesNodeId == self->m_hoverTip.axesNodeId) {
                                DrawDataTipCallout(canvas, self->m_frameTheme, self->m_hoverTip, *tax, *tst, self->m_layoutBoxes[b], bounds, false);
                                break;
                            }
                        }
                    }
                }
            }
        );
    }
    m_canvasId = cres.id;

    // Ensure layout boxes match current focus state immediately and refresh LOD on substantial resize
    if (cres.rect.w > 16.0f && cres.rect.h > 16.0f) {
        m_lastCanvasBounds = cres.rect;

        bool layoutFocusMismatch = (m_layoutBoxes.size() != scene.axes.size());
        if (!layoutFocusMismatch && scene.axes.size() > 1u) {
            for (keel::usize i = 0u; i < m_layoutBoxes.size(); ++i) {
                const bool shouldBeVisible = (effectiveFocusedId < 0) ||
                                             (m_layoutBoxes[i].axesNodeId == effectiveFocusedId);
                const bool isVisible = (m_layoutBoxes[i].plotRect.w >= 2.0f && m_layoutBoxes[i].plotRect.h >= 2.0f);
                if (shouldBeVisible != isVisible) {
                    layoutFocusMismatch = true;
                    break;
                }
            }
        }
        if (layoutFocusMismatch) {
            AxesLayout::ComputeFigureLayout(
                scene, m_axesStates.as_ref(), cres.rect, ui.GetCanvas(), m_superTitleRect, m_layoutBoxes, effectiveFocusedId
            );
        }

        if (opts.host.has_value() && !scene.axes.empty()) {
            const keel::u32 curVw = keel::as<keel::u32>(keel::max(320.0f, cres.rect.w));
            const keel::u32 curVh = keel::as<keel::u32>(keel::max(240.0f, cres.rect.h));
            if (m_lastNotifiedViewportW == 0u) {
                m_lastNotifiedViewportW = curVw;
                m_lastNotifiedViewportH = curVh;
                if (curVw > 1140u || curVh > 780u) {
                    EmitViewportOverrides(scene, opts.host);
                }
            } else {
                const bool vpShifted =
                    keel::abs(keel::as<keel::i32>(curVw) - keel::as<keel::i32>(m_lastNotifiedViewportW)) > 180 ||
                    keel::abs(keel::as<keel::i32>(curVh) - keel::as<keel::i32>(m_lastNotifiedViewportH)) > 140;
                if (vpShifted) {
                    if (m_resizeActive) {
                        m_pendingResizeViewportNotify = true;
                    } else {
                        m_pendingResizeViewportNotify = false;
                        EmitViewportOverrides(scene, opts.host);
                    }
                } else if (!m_resizeActive && m_pendingResizeViewportNotify) {
                    m_pendingResizeViewportNotify = false;
                    EmitViewportOverrides(scene, opts.host);
                }
            }
        }
    }

    // ── Interaction Handling ───────────────────────────────────────────────
    const Vec2 mouse = ui.GetMousePos();
    const KeyModifiers mods = ui.GetKeyModifiers();
    m_dragCtrl = mods.ctrl;
    m_dragAlt = mods.alt;
    m_hasHoverReadout = false;
    keel::usize hitIdx = keel::kInvalidIndex;
    bool overXRuler = false;
    bool overYLeftRuler = false;
    bool overYRightRuler = false;
    bool overAutoBadgeL = false;
    bool overAutoBadgeR = false;

    const bool canDrillDownSubplots = (scene.axes.size() > 1u) && (effectiveFocusedId < 0) && hasFocusSubplotCb;
    const bool mouseOverOpenPopup = ui.IsPointInOpenPopup(mouse);

    if ((cres.hovered && !mouseOverOpenPopup) || m_dragMode != DragMode::None) {
        // Zeroth pass: corner `[A]` Auto-Fit toggle badges (only when visible / active or ruler hoverable)
        if (m_dragMode == DragMode::None) {
            for (keel::usize k = scene.axes.size(); k > 0u; --k) {
                const keel::usize i = k - 1u;
                if (i >= m_layoutBoxes.size()) continue;
                const AxesSceneView& ax = scene.axes[i];
                if (effectiveFocusedId >= 0 && ax.nodeId != effectiveFocusedId) continue;
                if (!ax.visible || ax.polar || ax.is3D || ax.isHeatmap || IsDataAspectLocked(ax)) continue;
                const ResolvedAxesBox& b = m_layoutBoxes[i];
                const AxesInteractiveState* bst = FindAxesState(ax.nodeId);
                const bool outsideL = !b.plotRect.Intersects(b.yLeftAutoBadgeRect);
                const bool activeL = (bst != nullptr) && ((bst->autoFitMask & kAxisMaskY) != 0u);
                const bool revealedL = (m_hoveredRulerAxesId == ax.nodeId) &&
                                       (m_hoveredRulerZone == RulerZone::YLeft || m_hoveredAutoBadge);
                if (b.yLeftAutoBadgeRect.w >= 10.0f && (outsideL || activeL || revealedL) && b.yLeftAutoBadgeRect.Contains(mouse)) {
                    hitIdx = i;
                    overAutoBadgeL = true;
                    break;
                }
                if (ax.yyEnabled) {
                    const bool outsideR = !b.plotRect.Intersects(b.yRightAutoBadgeRect);
                    const bool activeR = (bst != nullptr) && ((bst->autoFitMask & kAxisMaskY2) != 0u);
                    const bool revealedR = (m_hoveredRulerAxesId == ax.nodeId) &&
                                           (m_hoveredRulerZone == RulerZone::YRight || m_hoveredAutoBadgeRight);
                    if (b.yRightAutoBadgeRect.w >= 10.0f && (outsideR || activeR || revealedR) && b.yRightAutoBadgeRect.Contains(mouse)) {
                        hitIdx = i;
                        overAutoBadgeR = true;
                        break;
                    }
                }
            }
        }
        // First pass: strict plotRect hit (topmost / reverse paint order)
        if (hitIdx == keel::kInvalidIndex) {
            for (keel::usize k = scene.axes.size(); k > 0u; --k) {
                const keel::usize i = k - 1u;
                if (i >= m_layoutBoxes.size()) continue;
                if (effectiveFocusedId >= 0 && scene.axes[i].nodeId != effectiveFocusedId) continue;
                const Rect pr = m_layoutBoxes[i].plotRect;
                if (pr.w < 4.0f || pr.h < 4.0f) continue;
                if (pr.Contains(mouse)) { hitIdx = i; break; }
            }
        }
        // Second pass: precomputed ruler zones from AxesLayout (clamped to cell bounds & excluding colorbars)
        if (hitIdx == keel::kInvalidIndex) {
            for (keel::usize k = scene.axes.size(); k > 0u; --k) {
                const keel::usize i = k - 1u;
                if (i >= m_layoutBoxes.size()) continue;
                const AxesSceneView& ax = scene.axes[i];
                if (effectiveFocusedId >= 0 && ax.nodeId != effectiveFocusedId) continue;
                if (!ax.visible || ax.polar || ax.is3D) continue;
                const ResolvedAxesBox& b = m_layoutBoxes[i];
                if (b.plotRect.w < 4.0f || b.plotRect.h < 4.0f) continue;
                if (b.xRulerRect.w >= 4.0f && b.xRulerRect.Contains(mouse)) { hitIdx = i; overXRuler = true; break; }
                if (b.yLeftRulerRect.h >= 4.0f && b.yLeftRulerRect.Contains(mouse)) { hitIdx = i; overYLeftRuler = true; break; }
                if (ax.yyEnabled && b.yRightRulerRect.h >= 4.0f && b.yRightRulerRect.Contains(mouse)) { hitIdx = i; overYRightRuler = true; break; }
            }
        }
    }

    // Track hovered ruler & badge state for zero-cost post-cache highlights
    {
        const keel::i32 prevAx = m_hoveredRulerAxesId;
        const RulerZone prevZone = m_hoveredRulerZone;
        const bool prevBL = m_hoveredAutoBadge;
        const bool prevBR = m_hoveredAutoBadgeRight;
        m_hoveredRulerAxesId = -1;
        m_hoveredRulerZone = RulerZone::None;
        m_hoveredAutoBadge = false;
        m_hoveredAutoBadgeRight = false;
        if (hitIdx != keel::kInvalidIndex && m_dragMode == DragMode::None) {
            if (overAutoBadgeL || overAutoBadgeR || overXRuler || overYLeftRuler || overYRightRuler) {
                m_hoveredRulerAxesId = scene.axes[hitIdx].nodeId;
                m_hoveredAutoBadge = overAutoBadgeL;
                m_hoveredAutoBadgeRight = overAutoBadgeR;
                if (overXRuler) m_hoveredRulerZone = RulerZone::X;
                else if (overYLeftRuler) m_hoveredRulerZone = RulerZone::YLeft;
                else if (overYRightRuler) m_hoveredRulerZone = RulerZone::YRight;
            }
        }
        if (m_hoveredRulerAxesId != prevAx || m_hoveredRulerZone != prevZone ||
            m_hoveredAutoBadge != prevBL || m_hoveredAutoBadgeRight != prevBR) {
            ui.RequestRepaint(2);
        }
    }

    keel::usize cardHitIdx = keel::kInvalidIndex;
    if (cres.hovered && !mouseOverOpenPopup) {
        for (keel::usize k = scene.axes.size(); k > 0u; --k) {
            const keel::usize i = k - 1u;
            if (i >= m_layoutBoxes.size()) continue;
            if (effectiveFocusedId >= 0 && scene.axes[i].nodeId != effectiveFocusedId) continue;
            const Rect pr = m_layoutBoxes[i].plotRect;
            if (pr.w >= 4.0f && pr.h >= 4.0f && pr.Contains(mouse)) {
                cardHitIdx = i;
                break;
            }
        }
        if (cardHitIdx == keel::kInvalidIndex) {
            for (keel::usize k = scene.axes.size(); k > 0u; --k) {
                const keel::usize i = k - 1u;
                if (i >= m_layoutBoxes.size()) continue;
                if (effectiveFocusedId >= 0 && scene.axes[i].nodeId != effectiveFocusedId) continue;
                const Rect cr = m_layoutBoxes[i].cardRect;
                if (cr.w >= 4.0f && cr.h >= 4.0f && cr.Contains(mouse)) {
                    cardHitIdx = i;
                    break;
                }
            }
        }
    }

    const keel::i32 nextHoveredSubplot = (canDrillDownSubplots && m_dragMode == DragMode::None && cardHitIdx != keel::kInvalidIndex)
        ? scene.axes[cardHitIdx].nodeId
        : -1;
    if (nextHoveredSubplot != m_hoveredSubplotId) {
        m_hoveredSubplotId = nextHoveredSubplot;
        ui.RequestRepaint(2);
    }

    if (cres.hovered && !mouseOverOpenPopup && ui.IsMouseClicked(MouseButton::Right) && cardHitIdx != keel::kInvalidIndex) {
        m_activeAxesId = scene.axes[cardHitIdx].nodeId;
    }

    const bool overLegend = (cardHitIdx != keel::kInvalidIndex) &&
                            m_layoutBoxes[cardHitIdx].hasLegend &&
                            m_layoutBoxes[cardHitIdx].legendRect.Contains(mouse);
    const bool overRulerOrBadge = overAutoBadgeL || overAutoBadgeR || overXRuler || overYLeftRuler || overYRightRuler;
    bool subplotDrilledDown = false;
    if (canDrillDownSubplots && cardHitIdx != keel::kInvalidIndex && !overLegend && !overRulerOrBadge && ui.IsMouseDoubleClicked()) {
        ui.ConsumeMouseClick();
        m_dragMode = DragMode::None;
        m_dragMoved = false;
        m_activeAxesId = scene.axes[cardHitIdx].nodeId;
        m_hoveredSubplotId = -1;
        opts.onFocusSubplot(m_activeAxesId);
        ui.RequestRepaint(2);
        subplotDrilledDown = true;
    } else if (cres.hovered && !mouseOverOpenPopup && cardHitIdx != keel::kInvalidIndex && hitIdx == keel::kInvalidIndex && ui.IsMouseClicked(MouseButton::Left)) {
        m_activeAxesId = scene.axes[cardHitIdx].nodeId;
    }

    if (!subplotDrilledDown && hitIdx != keel::kInvalidIndex) {
        const AxesSceneView& ax = scene.axes[hitIdx];
        const ResolvedAxesBox& box = m_layoutBoxes[hitIdx];
        AxesInteractiveState* st = FindOrCreateAxesState(ax);

        if (box.plotRect.Contains(mouse) && ax.polar) {
            if (PolarRenderer::ScreenToPolar(mouse, ax, *st, box, m_hoverDataX, m_hoverDataY)) {
                m_hasHoverReadout = true;
                m_hoverAxesId = ax.nodeId;
                out.hoverIsPolar = true;
            }
            if (m_tool == PlotTool::DataCursor) {
                const HitTestResult localHit = HitTester::FindNearestPoint(ax, *st, box.plotRect, mouse, 24.0f, box.showTickLabels);
                if (localHit.found) {
                    m_hasHoverTip = true;
                    m_hoverTip.axesNodeId = ax.nodeId;
                    m_hoverTip.seriesNodeId = localHit.seriesNodeId;
                    m_hoverTip.pointIndex = localHit.pointIndex;
                    m_hoverTip.x = localHit.exactX;
                    m_hoverTip.y = localHit.exactY;
                    m_hoverTip.z = localHit.exactZ;
                    m_hoverTip.c = localHit.exactC;
                    m_hoverTip.hasZ = localHit.hasZ;
                    m_hoverTip.hasC = localHit.hasC;
                    m_hoverTip.rightY = localHit.rightYAxis;
                    m_hoverTip.color = localHit.seriesColor;
                    m_hoverTip.label = localHit.seriesLabel.clone();
                } else {
                    m_hasHoverTip = false;
                }
            }
        } else if (box.plotRect.Contains(mouse) && !ax.polar && !ax.is3D) {
            m_hasHoverReadout = true;
            m_hoverAxesId = ax.nodeId;
            m_hoverDataX = TickEngine::ScreenToDataX(mouse.x, st->xLo, st->xHi, ax.xLog, ax.xReverse, box.plotRect);
            m_hoverDataY = TickEngine::ScreenToDataY(mouse.y, st->yLo, st->yHi, ax.yLog, ax.yReverse, box.plotRect);

            if (m_tool == PlotTool::DataCursor) {
                const HitTestResult localHit = HitTester::FindNearestPoint(ax, *st, box.plotRect, mouse, 24.0f, box.showTickLabels);
                if (localHit.found) {
                    m_hasHoverTip = true;
                    m_hoverTip.axesNodeId = ax.nodeId;
                    m_hoverTip.seriesNodeId = localHit.seriesNodeId;
                    m_hoverTip.pointIndex = localHit.pointIndex;
                    m_hoverTip.x = localHit.exactX;
                    m_hoverTip.y = localHit.exactY;
                    m_hoverTip.z = localHit.exactZ;
                    m_hoverTip.c = localHit.exactC;
                    m_hoverTip.hasZ = localHit.hasZ;
                    m_hoverTip.hasC = localHit.hasC;
                    m_hoverTip.rightY = localHit.rightYAxis;
                    m_hoverTip.color = localHit.seriesColor;
                    m_hoverTip.label = localHit.seriesLabel.clone();
                } else {
                    m_hasHoverTip = false;
                }
                if (opts.host.has_value()) {
                    AsyncHitTestQuery hq;
                    hq.figNodeId = scene.figNodeId;
                    hq.axesNodeId = ax.nodeId;
                    hq.queryX = m_hoverDataX;
                    hq.queryY = m_hoverDataY;
                    hq.xLo = st->xLo; hq.xHi = st->xHi;
                    hq.yLo = st->yLo; hq.yHi = st->yHi;
                    hq.y2Lo = st->y2Lo; hq.y2Hi = st->y2Hi;
                    hq.xLog = ax.xLog; hq.yLog = ax.yLog; hq.y2Log = ax.y2Log;
                    opts.host->RequestAsyncHitTest(hq);
                }
            }
        }

        // Wheel Zoom (supports Ctrl=X, Alt=Y, horizontal wheel pan, ruler override, DataAspectRatio lock & Auto-Fit disengage)
        const Vec2 wheel = ui.GetMouseWheel();
        auto flushOtherPendingWheel = [&]() {
            if (m_wheelLodPending && m_wheelAxesId >= 0 && m_wheelAxesId != ax.nodeId) {
                const keel::i32 prevId = m_wheelAxesId;
                const keel::u8 prevMask = m_pendingWheelAxisMask ? m_pendingWheelAxisMask : kAxisMaskAll;
                CancelPendingWheelCommit();
                if (const AxesSceneView* prevAx = FindAxes(scene, prevId)) {
                    if (AxesInteractiveState* prevSt = FindOrCreateAxesState(*prevAx)) {
                        if (prevAx->is3D) {
                            prevSt->hasLocalView = true;
                            prevSt->PushHistorySnapshot();
                        } else {
                            CommitLimits(scene, *prevSt, *prevAx, opts.host, prevMask);
                            out.limitsCommitted = true;
                        }
                    }
                }
            }
        };
        if (keel::abs(wheel.x) > 0.001f && !ax.is3D && !ax.polar) {
            ui.ConsumeMouseWheel();
            flushOtherPendingWheel();
            m_activeAxesId = ax.nodeId;
            if (mods.ctrl && !IsDataAspectLocked(ax)) {
                const keel::f64 factor = (wheel.x > 0.0f) ? 0.88 : (1.0 / 0.88);
                const keel::f64 axNorm = keel::clamp(keel::as<keel::f64>((mouse.x - box.plotRect.x) / keel::max(1.0f, box.plotRect.w)), 0.0, 1.0);
                TickEngine::ZoomInterval(st->xLo, st->xHi, axNorm, factor, ax.xLog, ax.xReverse);
            } else {
                TickEngine::PanInterval(st->xLo, st->xHi, -keel::as<keel::f64>(wheel.x) * 0.08, ax.xLog, ax.xReverse);
            }
            if ((st->autoFitMask & kAxisMaskX) != 0u) {
                st->autoFitMask = keel::as<keel::u8>(st->autoFitMask & ~kAxisMaskX);
            }
            st->MarkLocalLimitAxes(kAxisMaskX);
            if (st->autoFitMask != 0u) {
                keel::discard(ApplyAutoFitToState(ax, *st));
            }
            PropagateLinkedAxes(scene, ax, *st);
            m_wheelAxesId = ax.nodeId;
            m_pendingWheelAxisMask = keel::as<keel::u8>(m_pendingWheelAxisMask | kAxisMaskX);
            m_wheelLodPending = true;
            m_lastWheelSec = ui.GetCurrentTimeSec();
            m_baseCache.Invalidate();
            ui.RequestRepaint(2);
        } else if (keel::abs(wheel.y) > 0.001f) {
            ui.ConsumeMouseWheel();
            flushOtherPendingWheel();
            m_activeAxesId = ax.nodeId;
            const keel::f64 factor = (wheel.y > 0.0f) ? 0.82 : (1.0 / 0.82);
            const Rect pr = box.plotRect;
            const keel::f64 axNorm = keel::clamp(keel::as<keel::f64>((mouse.x - pr.x) / keel::max(1.0f, pr.w)), 0.0, 1.0);
            const keel::f64 ayNorm = keel::clamp(1.0 - keel::as<keel::f64>((mouse.y - pr.y) / keel::max(1.0f, pr.h)), 0.0, 1.0);

            if (ax.is3D) {
                const keel::f64 oldZ = (st->zoom3D > 1e-6) ? st->zoom3D : 1.0;
                const keel::f64 newZ = keel::clamp(oldZ / factor, 0.25, 16.0);
                const keel::f64 ratio = newZ / oldZ;
                const keel::f64 mxOff = keel::as<keel::f64>(mouse.x - pr.Center().x) / keel::max(1.0, keel::as<keel::f64>(pr.w));
                const keel::f64 myOff = keel::as<keel::f64>(mouse.y - pr.Center().y) / keel::max(1.0, keel::as<keel::f64>(pr.h));
                st->zoom3D = newZ;
                st->pan3DX = mxOff * (1.0 - ratio) + st->pan3DX * ratio;
                st->pan3DY = myOff * (1.0 - ratio) + st->pan3DY * ratio;
                st->hasLocalView = true;
            } else {
                keel::u8 zoomMask = 0u;
                if (ax.polar) {
                    st->rHi = st->rLo + keel::max(1e-12, (st->rHi - st->rLo) * factor);
                    zoomMask = kAxisMaskR;
                } else {
                    const bool aspectLocked = IsDataAspectLocked(ax);
                    if (aspectLocked) {
                        zoomMask = kAxisMaskX | kAxisMaskY;
                    } else if (overXRuler) {
                        zoomMask = kAxisMaskX;
                    } else if (overYLeftRuler) {
                        zoomMask = kAxisMaskY;
                    } else if (overYRightRuler) {
                        zoomMask = kAxisMaskY2;
                    } else if (mods.ctrl && !mods.alt) {
                        zoomMask = kAxisMaskX;
                    } else if (mods.alt && !mods.ctrl) {
                        zoomMask = ax.yyEnabled ? (kAxisMaskY | kAxisMaskY2) : kAxisMaskY;
                    } else if ((st->autoFitMask & (kAxisMaskY | kAxisMaskY2)) != 0u && (st->autoFitMask & kAxisMaskX) == 0u) {
                        zoomMask = kAxisMaskX;
                    } else if ((st->autoFitMask & kAxisMaskX) != 0u && (st->autoFitMask & (kAxisMaskY | kAxisMaskY2)) == 0u) {
                        zoomMask = ax.yyEnabled ? (kAxisMaskY | kAxisMaskY2) : kAxisMaskY;
                    } else {
                        zoomMask = ax.yyEnabled ? (kAxisMaskX | kAxisMaskY | kAxisMaskY2) : (kAxisMaskX | kAxisMaskY);
                    }

                    // Manual zoom on an auto-fitted axis gracefully disengages Auto-Fit for that axis.
                    st->autoFitMask = keel::as<keel::u8>(st->autoFitMask & ~zoomMask);

                    if ((zoomMask & kAxisMaskX) != 0u) {
                        TickEngine::ZoomInterval(st->xLo, st->xHi, axNorm, factor, ax.xLog, ax.xReverse);
                    }
                    if ((zoomMask & kAxisMaskY) != 0u) {
                        TickEngine::ZoomInterval(st->yLo, st->yHi, ayNorm, factor, ax.yLog, ax.yReverse);
                    }
                    if (ax.yyEnabled && (zoomMask & kAxisMaskY2) != 0u) {
                        TickEngine::ZoomInterval(st->y2Lo, st->y2Hi, ayNorm, factor, ax.y2Log, false);
                    }
                    if (st->autoFitMask != 0u) {
                        keel::discard(ApplyAutoFitToState(ax, *st));
                    }
                }
                st->MarkLocalLimitAxes(zoomMask);
                m_pendingWheelAxisMask = keel::as<keel::u8>(m_pendingWheelAxisMask | zoomMask);
                PropagateLinkedAxes(scene, ax, *st);
            }
            m_wheelAxesId = ax.nodeId;
            m_wheelLodPending = true;
            m_lastWheelSec = ui.GetCurrentTimeSec();
            m_baseCache.Invalidate();
            ui.RequestRepaint(2);
        }

        // Click / Double-click / Drag start
        if ((overAutoBadgeL || overAutoBadgeR) && ui.IsMouseClicked(MouseButton::Left)) {
            ui.ConsumeMouseClick();
            m_activeAxesId = ax.nodeId;
            ToggleAxesAutoFit(scene, ax.nodeId, overAutoBadgeL ? kAxisMaskY : kAxisMaskY2, opts.host);
            out.limitsCommitted = true;
            ui.RequestRepaint(2);
        } else if (ui.IsMouseDoubleClicked() && (overXRuler || overYLeftRuler || overYRightRuler)) {
            ui.ConsumeMouseClick();
            m_activeAxesId = ax.nodeId;
            const keel::u8 rm = overXRuler ? kAxisMaskX : (overYLeftRuler ? kAxisMaskY : kAxisMaskY2);
            RestoreSingleAxisAutoView(scene, ax.nodeId, rm, opts.host);
            out.limitsCommitted = true;
            ui.RequestRepaint(2);
        } else if (!canDrillDownSubplots && ui.IsMouseDoubleClicked() && box.plotRect.Contains(mouse) &&
                   !(box.hasLegend && box.legendRect.Contains(mouse))) {
            ui.ConsumeMouseClick();
            m_activeAxesId = ax.nodeId;
            RestoreAxesAutoView(scene, ax.nodeId, opts.host);
        } else if (ui.IsMouseClicked(MouseButton::Left) && (overXRuler || overYLeftRuler || overYRightRuler)) {
            m_activeAxesId = ax.nodeId;
            m_dragMode = DragMode::Pan;
            m_dragRuler = overXRuler ? RulerZone::X : (overYLeftRuler ? RulerZone::YLeft : RulerZone::YRight);
            m_dragPanAxisMask = 0u;
            m_dragAxesId = ax.nodeId;
            m_dragMoved = false;
            m_dragStartMouse = mouse;
            m_dragCurMouse = mouse;
            m_dragLastMovedMouse = mouse;
            m_dragStartSnap = st->CurrentSnapshot();
            m_lastPanLodSec = ui.GetCurrentTimeSec();
        } else if (ui.IsMouseClicked(MouseButton::Left)) {
            m_activeAxesId = ax.nodeId;
            bool clickedLegend = false;
            if (box.hasLegend && box.legendRect.Contains(mouse) && !ax.legendEntries.empty()) {
                const keel::f32 fs = box.legendFontSize;
                const keel::f32 rowH = keel::ceil(fs * 1.55f);
                const keel::i32 rowI = keel::as<keel::i32>(keel::floor((mouse.y - (box.legendRect.y + 5.0f)) / rowH));
                if (rowI >= 0 && keel::as<keel::usize>(rowI) < ax.legendEntries.size()) {
                    const keel::i32 sid = ax.legendEntries[keel::as<keel::usize>(rowI)].seriesNodeId;
                    if (opts.host.has_value() && sid > 0) {
                        clickedLegend = true;
                        opts.host->ToggleSeriesVisible(scene.figNodeId, ax.nodeId, sid);
                        m_baseCache.Invalidate();
                        ui.RequestRepaint(2);
                    } else if (!opts.host.has_value() && sid >= 0) {
                        clickedLegend = true;
                        st->ToggleSeriesHidden(sid);
                        m_baseCache.Invalidate();
                        ui.RequestRepaint(2);
                    }
                }
            }

            if (!clickedLegend && !opts.disableDragInteraction && box.plotRect.Contains(mouse)) {
                const bool shift = ui.GetKeyModifiers().shift;
                const PlotTool effTool = EffectiveToolForAxes(&ax);
                if (effTool == PlotTool::DataCursor) {
                    bool pinnedLocally = false;
                    if (m_hasHoverTip && m_hoverTip.axesNodeId == ax.nodeId) {
                        if (!shift) m_pinnedTips.clear();
                        m_pinnedTips.push_back(m_hoverTip.clone());
                        pinnedLocally = true;
                        ui.RequestRepaint(2);
                    } else if (!ax.is3D) {
                        const HitTestResult clickHit = HitTester::FindNearestPoint(ax, *st, box.plotRect, mouse, 28.0f, box.showTickLabels);
                        if (clickHit.found) {
                            if (!shift) m_pinnedTips.clear();
                            PlotDataTip tip;
                            tip.axesNodeId = ax.nodeId;
                            tip.seriesNodeId = clickHit.seriesNodeId;
                            tip.pointIndex = clickHit.pointIndex;
                            tip.x = clickHit.exactX;
                            tip.y = clickHit.exactY;
                            tip.z = clickHit.exactZ;
                            tip.c = clickHit.exactC;
                            tip.hasZ = clickHit.hasZ;
                            tip.hasC = clickHit.hasC;
                            tip.rightY = clickHit.rightYAxis;
                            tip.color = clickHit.seriesColor;
                            tip.label = clickHit.seriesLabel.clone();
                            m_pinnedTips.push_back(keel::move(tip));
                            pinnedLocally = true;
                            ui.RequestRepaint(2);
                        }
                    }
                    if (opts.host.has_value() && !ax.polar && !ax.is3D) {
                        m_pendingPinReplaceLast = pinnedLocally;
                        AsyncHitTestQuery hq;
                        hq.figNodeId = scene.figNodeId;
                        hq.axesNodeId = ax.nodeId;
                        hq.queryX = TickEngine::ScreenToDataX(mouse.x, st->xLo, st->xHi, ax.xLog, ax.xReverse, box.plotRect);
                        hq.queryY = TickEngine::ScreenToDataY(mouse.y, st->yLo, st->yHi, ax.yLog, ax.yReverse, box.plotRect);
                        hq.xLo = st->xLo; hq.xHi = st->xHi;
                        hq.yLo = st->yLo; hq.yHi = st->yHi;
                        hq.y2Lo = st->y2Lo; hq.y2Hi = st->y2Hi;
                        hq.xLog = ax.xLog; hq.yLog = ax.yLog; hq.y2Log = ax.y2Log;
                        hq.pinOnResult = true;
                        hq.appendPin = shift;
                        opts.host->RequestAsyncHitTest(hq);
                    }
                } else if (effTool == PlotTool::ZoomIn || effTool == PlotTool::ZoomOut) {
                    const keel::f64 factor = (effTool == PlotTool::ZoomIn) ? 0.68 : (1.0 / 0.68);
                    const Rect pr = box.plotRect;
                    if (ax.is3D) {
                        const keel::f64 oldZ = (st->zoom3D > 1e-6) ? st->zoom3D : 1.0;
                        const keel::f64 newZ = keel::clamp(oldZ / factor, 0.25, 16.0);
                        const keel::f64 ratio = newZ / oldZ;
                        const keel::f64 mxOff = keel::as<keel::f64>(mouse.x - pr.Center().x) / keel::max(1.0, keel::as<keel::f64>(pr.w));
                        const keel::f64 myOff = keel::as<keel::f64>(mouse.y - pr.Center().y) / keel::max(1.0, keel::as<keel::f64>(pr.h));
                        st->zoom3D = newZ;
                        st->pan3DX = mxOff * (1.0 - ratio) + st->pan3DX * ratio;
                        st->pan3DY = myOff * (1.0 - ratio) + st->pan3DY * ratio;
                        st->hasLocalView = true;
                        st->PushHistorySnapshot();
                        m_baseCache.Invalidate();
                    } else {
                        const keel::f64 axNorm = keel::clamp(keel::as<keel::f64>((mouse.x - pr.x) / keel::max(1.0f, pr.w)), 0.0, 1.0);
                        const keel::f64 ayNorm = keel::clamp(1.0 - keel::as<keel::f64>((mouse.y - pr.y) / keel::max(1.0f, pr.h)), 0.0, 1.0);
                        const bool locked = IsDataAspectLocked(ax);
                        keel::u8 zm = kAxisMaskX | kAxisMaskY;
                        if (!locked && mods.ctrl && !mods.alt) zm = kAxisMaskX;
                        else if (!locked && mods.alt && !mods.ctrl) zm = ax.yyEnabled ? (kAxisMaskY | kAxisMaskY2) : kAxisMaskY;
                        else if (ax.yyEnabled) zm |= kAxisMaskY2;
                        st->autoFitMask = keel::as<keel::u8>(st->autoFitMask & ~zm);
                        if ((zm & kAxisMaskX) != 0u) TickEngine::ZoomInterval(st->xLo, st->xHi, axNorm, factor, ax.xLog, ax.xReverse);
                        if ((zm & kAxisMaskY) != 0u) TickEngine::ZoomInterval(st->yLo, st->yHi, ayNorm, factor, ax.yLog, ax.yReverse);
                        if (ax.yyEnabled && (zm & kAxisMaskY2) != 0u) TickEngine::ZoomInterval(st->y2Lo, st->y2Hi, ayNorm, factor, ax.y2Log, false);
                        CommitLimits(scene, *st, ax, opts.host, zm);
                        out.limitsCommitted = true;
                    }
                } else if (ax.is3D && effTool == PlotTool::Orbit3D && !shift) {
                    m_dragMode = DragMode::Orbit3D;
                    m_dragRuler = RulerZone::None;
                    m_dragAxesId = ax.nodeId;
                    m_dragMoved = false;
                    m_dragStartMouse = mouse;
                    m_dragCurMouse = mouse;
                    m_dragStartSnap = st->CurrentSnapshot();
                } else if (effTool == PlotTool::BoxZoom || shift) {
                    m_dragMode = DragMode::BoxZoom;
                    m_dragRuler = RulerZone::None;
                    m_dragAxesId = ax.nodeId;
                    m_dragMoved = false;
                    m_dragStartMouse = mouse;
                    m_dragCurMouse = mouse;
                    m_dragStartSnap = st->CurrentSnapshot();
                } else {
                    m_dragMode = DragMode::Pan;
                    m_dragRuler = RulerZone::None;
                    m_dragPanAxisMask = 0u;
                    m_dragAxesId = ax.nodeId;
                    m_dragMoved = false;
                    m_dragStartMouse = mouse;
                    m_dragCurMouse = mouse;
                    m_dragLastMovedMouse = mouse;
                    m_prevDragMotionMouse = mouse;
                    m_lastDragMotionSec = -100.0;
                    m_dragStartSnap = st->CurrentSnapshot();
                    m_lastPanLodSec = ui.GetCurrentTimeSec();
                }
            }
        } else if (!opts.disableDragInteraction && ui.IsMouseClicked(MouseButton::Middle) && box.plotRect.Contains(mouse)) {
            m_activeAxesId = ax.nodeId;
            m_dragMode = DragMode::Pan;
            m_dragRuler = RulerZone::None;
            m_dragPanAxisMask = 0u;
            m_dragAxesId = ax.nodeId;
            m_dragMoved = false;
            m_dragStartMouse = mouse;
            m_dragCurMouse = mouse;
            m_dragLastMovedMouse = mouse;
            m_prevDragMotionMouse = mouse;
            m_lastDragMotionSec = -100.0;
            m_dragStartSnap = st->CurrentSnapshot();
            m_lastPanLodSec = ui.GetCurrentTimeSec();
        }
    }

    // Active drag update & release
    if (m_dragMode != DragMode::None) {
        const bool held = ui.IsMouseDown(MouseButton::Left) || ui.IsMouseDown(MouseButton::Middle);
        m_dragCurMouse = mouse;
        const AxesSceneView* dax = FindAxes(scene, m_dragAxesId);
        AxesInteractiveState* st = (dax != nullptr) ? FindOrCreateAxesState(*dax) : nullptr;
        Rect pr{};
        for (keel::usize b = 0u; b < m_layoutBoxes.size(); ++b) {
            if (m_layoutBoxes[b].axesNodeId == m_dragAxesId) {
                pr = m_layoutBoxes[b].plotRect;
                break;
            }
        }

        if (held && dax != nullptr && st != nullptr && pr.w > 8.0f && pr.h > 8.0f) {
            const keel::f32 dx = mouse.x - m_dragStartMouse.x;
            const keel::f32 dy = mouse.y - m_dragStartMouse.y;
            if (!m_dragMoved && (keel::abs(dx) > 1.5f || keel::abs(dy) > 1.5f)) {
                m_dragMoved = true;
                m_prevDragMotionMouse = mouse;
                m_lastDragMotionSec = ui.GetCurrentTimeSec();
            }
            if (m_dragMode == DragMode::Pan && m_dragMoved) {
                if (keel::abs(mouse.x - m_prevDragMotionMouse.x) > 0.5f ||
                    keel::abs(mouse.y - m_prevDragMotionMouse.y) > 0.5f) {
                    m_prevDragMotionMouse = mouse;
                    m_lastDragMotionSec = ui.GetCurrentTimeSec();
                }
                if (dax->is3D) {
                    st->pan3DX = m_dragStartSnap.pan3DX + keel::as<keel::f64>(dx / pr.w);
                    st->pan3DY = m_dragStartSnap.pan3DY + keel::as<keel::f64>(dy / pr.h);
                    st->hasLocalView = true;
                    m_baseCache.Invalidate();
                } else {
                    st->xLo = m_dragStartSnap.xLo;
                    st->xHi = m_dragStartSnap.xHi;
                    st->yLo = m_dragStartSnap.yLo;
                    st->yHi = m_dragStartSnap.yHi;
                    st->y2Lo = m_dragStartSnap.y2Lo;
                    st->y2Hi = m_dragStartSnap.y2Hi;

                    keel::u8 candidateMask = 0u;
                    if (m_dragRuler == RulerZone::X) {
                        candidateMask = kAxisMaskX;
                    } else if (m_dragRuler == RulerZone::YLeft) {
                        candidateMask = kAxisMaskY;
                    } else if (m_dragRuler == RulerZone::YRight) {
                        candidateMask = kAxisMaskY2;
                    } else if (mods.ctrl && !mods.alt) {
                        candidateMask = kAxisMaskX;
                    } else if (mods.alt && !mods.ctrl) {
                        candidateMask = dax->yyEnabled ? (kAxisMaskY | kAxisMaskY2) : kAxisMaskY;
                    } else if ((m_dragStartSnap.autoFitMask & (kAxisMaskY | kAxisMaskY2)) != 0u &&
                               (m_dragStartSnap.autoFitMask & kAxisMaskX) == 0u) {
                        candidateMask = kAxisMaskX;
                    } else if ((m_dragStartSnap.autoFitMask & kAxisMaskX) != 0u &&
                               (m_dragStartSnap.autoFitMask & (kAxisMaskY | kAxisMaskY2)) == 0u) {
                        candidateMask = dax->yyEnabled ? (kAxisMaskY | kAxisMaskY2) : kAxisMaskY;
                    } else {
                        candidateMask = dax->yyEnabled ? (kAxisMaskX | kAxisMaskY | kAxisMaskY2) : (kAxisMaskX | kAxisMaskY);
                    }
                    const bool movedSinceLast = (keel::abs(mouse.x - m_dragLastMovedMouse.x) > 1.0f ||
                                                 keel::abs(mouse.y - m_dragLastMovedMouse.y) > 1.0f);
                    if (m_dragPanAxisMask == 0u || m_dragRuler != RulerZone::None || movedSinceLast) {
                        m_dragPanAxisMask = candidateMask;
                        if (movedSinceLast) m_dragLastMovedMouse = mouse;
                    }
                    const keel::u8 panMask = m_dragPanAxisMask;

                    // Restore start autoFitMask & localLimitMask while dragging, then disengage/mark panned axes.
                    st->autoFitMask = keel::as<keel::u8>(m_dragStartSnap.autoFitMask & ~panMask);
                    st->localLimitMask = m_dragStartSnap.localLimitMask;

                    if ((panMask & kAxisMaskX) != 0u) {
                        TickEngine::PanInterval(st->xLo, st->xHi, -keel::as<keel::f64>(dx / pr.w), dax->xLog, dax->xReverse);
                    }
                    if ((panMask & kAxisMaskY) != 0u) {
                        TickEngine::PanInterval(st->yLo, st->yHi, keel::as<keel::f64>(dy / pr.h), dax->yLog, dax->yReverse);
                    }
                    if (dax->yyEnabled && (panMask & kAxisMaskY2) != 0u) {
                        TickEngine::PanInterval(st->y2Lo, st->y2Hi, keel::as<keel::f64>(dy / pr.h), dax->y2Log, false);
                    }
                    st->MarkLocalLimitAxes(panMask);
                    if (st->autoFitMask != 0u) {
                        keel::discard(ApplyAutoFitToState(*dax, *st));
                    }
                    PropagateLinkedAxes(scene, *dax, *st);
                    m_baseCache.Invalidate();

                    // Live streaming LOD refresh during sustained drag when a quantized tile boundary changes
                    if (opts.host.has_value() &&
                        AxesNeedsLiveHostViewportLod(scene, *dax, m_axesStates.as_ref()) &&
                        (ui.GetCurrentTimeSec() - m_lastPanLodSec) >= 0.08) {
                        const keel::u64 curLodHash = ComputeHostViewportLodHash(scene, m_axesStates.as_ref());
                        if (curLodHash != m_lastEmittedHostLodHash) {
                            EmitViewportOverrides(scene, opts.host);
                            m_lastPanLodSec = ui.GetCurrentTimeSec();
                        }
                    }
                }
            } else if (m_dragMode == DragMode::Orbit3D && m_dragMoved) {
                st->viewAz = m_dragStartSnap.viewAz - keel::as<keel::f64>(dx) * 0.45;
                st->viewEl = keel::clamp(m_dragStartSnap.viewEl + keel::as<keel::f64>(dy) * 0.45, -89.9, 89.9);
                st->hasLocalView = true;
                m_baseCache.Invalidate();
            }
            ui.RequestRepaint(2);
        } else if (!held) {
            if (dax != nullptr && st != nullptr && pr.w > 8.0f && pr.h > 8.0f) {
                if (m_dragMode == DragMode::Pan) {
                    if (m_dragMoved) {
                        if (dax->is3D) {
                            st->hasLocalView = true;
                            st->PushHistorySnapshot();
                            m_baseCache.Invalidate();
                        } else {
                            keel::u8 panMask = m_dragPanAxisMask;
                            if (panMask == 0u) {
                                if (m_dragRuler == RulerZone::X) panMask = kAxisMaskX;
                                else if (m_dragRuler == RulerZone::YLeft) panMask = kAxisMaskY;
                                else if (m_dragRuler == RulerZone::YRight) panMask = kAxisMaskY2;
                                else if (mods.ctrl && !mods.alt) panMask = kAxisMaskX;
                                else if (mods.alt && !mods.ctrl) panMask = dax->yyEnabled ? (kAxisMaskY | kAxisMaskY2) : kAxisMaskY;
                                else if ((m_dragStartSnap.autoFitMask & (kAxisMaskY | kAxisMaskY2)) != 0u &&
                                         (m_dragStartSnap.autoFitMask & kAxisMaskX) == 0u) panMask = kAxisMaskX;
                                else if ((m_dragStartSnap.autoFitMask & kAxisMaskX) != 0u &&
                                         (m_dragStartSnap.autoFitMask & (kAxisMaskY | kAxisMaskY2)) == 0u) panMask = dax->yyEnabled ? (kAxisMaskY | kAxisMaskY2) : kAxisMaskY;
                                else panMask = dax->yyEnabled ? (kAxisMaskX | kAxisMaskY | kAxisMaskY2) : (kAxisMaskX | kAxisMaskY);
                            }
                            CommitLimits(scene, *st, *dax, opts.host, panMask);
                            out.limitsCommitted = true;
                        }
                    }
                } else if (m_dragMode == DragMode::Orbit3D) {
                    if (m_dragMoved) {
                        CommitView3D(scene, *st, opts.host);
                        out.view3DCommitted = true;
                    } else {
                        st->viewAz = m_dragStartSnap.viewAz;
                        st->viewEl = m_dragStartSnap.viewEl;
                    }
                } else if (m_dragMode == DragMode::BoxZoom) {
                    const bool aspectLocked = IsDataAspectLocked(*dax);
                    const keel::u8 band = ResolveBoxZoomBandMask(*dax, st->autoFitMask, mods.ctrl, mods.alt, aspectLocked);
                    const Rect mr = ComputeAdjustedBoxMarquee(pr, m_dragStartMouse, m_dragCurMouse, band, aspectLocked);
                    const bool validX = (band == kAxisMaskX) && (mr.w > 6.0f);
                    const bool validY = (band == kAxisMaskY) && (mr.h > 6.0f);
                    const bool valid2D = (band == (kAxisMaskX | kAxisMaskY)) && (mr.w > 6.0f && mr.h > 6.0f);
                    if ((validX || validY || valid2D) && !dax->polar) {
                        if (dax->is3D) {
                            const keel::f64 boxW = keel::as<keel::f64>(mr.w);
                            const keel::f64 boxH = keel::as<keel::f64>(mr.h);
                            const keel::f64 scaleMul = keel::min(keel::as<keel::f64>(pr.w) / boxW, keel::as<keel::f64>(pr.h) / boxH);
                            const keel::f64 oldZ = (st->zoom3D > 1e-6) ? st->zoom3D : 1.0;
                            const keel::f64 newZ = keel::clamp(oldZ * scaleMul, 0.25, 16.0);
                            const keel::f64 ratio = newZ / oldZ;
                            const keel::f64 bxOff = keel::as<keel::f64>(mr.Center().x - pr.Center().x) / keel::max(1.0, keel::as<keel::f64>(pr.w));
                            const keel::f64 byOff = keel::as<keel::f64>(mr.Center().y - pr.Center().y) / keel::max(1.0, keel::as<keel::f64>(pr.h));
                            st->zoom3D = newZ;
                            st->pan3DX = (st->pan3DX - bxOff) * ratio;
                            st->pan3DY = (st->pan3DY - byOff) * ratio;
                            st->hasLocalView = true;
                            st->PushHistorySnapshot();
                            m_baseCache.Invalidate();
                        } else {
                            keel::u8 commitMask = band;
                            if ((band & kAxisMaskX) != 0u) {
                                const keel::f64 dx0 = TickEngine::ScreenToDataX(mr.x, st->xLo, st->xHi, dax->xLog, dax->xReverse, pr);
                                const keel::f64 dx1 = TickEngine::ScreenToDataX(mr.Right(), st->xLo, st->xHi, dax->xLog, dax->xReverse, pr);
                                st->xLo = keel::min(dx0, dx1);
                                st->xHi = keel::max(dx0, dx1);
                            }
                            if ((band & kAxisMaskY) != 0u) {
                                const keel::f64 dy0 = TickEngine::ScreenToDataY(mr.Bottom(), st->yLo, st->yHi, dax->yLog, dax->yReverse, pr);
                                const keel::f64 dy1 = TickEngine::ScreenToDataY(mr.y, st->yLo, st->yHi, dax->yLog, dax->yReverse, pr);
                                st->yLo = keel::min(dy0, dy1);
                                st->yHi = keel::max(dy0, dy1);
                                if (dax->yyEnabled) {
                                    const keel::f64 dy20 = TickEngine::ScreenToDataY(mr.Bottom(), st->y2Lo, st->y2Hi, dax->y2Log, false, pr);
                                    const keel::f64 dy21 = TickEngine::ScreenToDataY(mr.y, st->y2Lo, st->y2Hi, dax->y2Log, false, pr);
                                    st->y2Lo = keel::min(dy20, dy21);
                                    st->y2Hi = keel::max(dy20, dy21);
                                    commitMask |= kAxisMaskY2;
                                }
                            }
                            st->autoFitMask = keel::as<keel::u8>(st->autoFitMask & ~commitMask);
                            if (st->autoFitMask != 0u) {
                                keel::discard(ApplyAutoFitToState(*dax, *st));
                            }
                            CommitLimits(scene, *st, *dax, opts.host, commitMask);
                            out.limitsCommitted = true;
                        }
                    }
                }
            }
            m_dragMode = DragMode::None;
            m_dragRuler = RulerZone::None;
            m_dragPanAxisMask = 0u;
            m_dragMoved = false;
            m_lastDragMotionSec = -100.0;
            ui.RequestRepaint(2);
        }
    }

    if (opts.host.has_value()) {
        const bool mouseStillHeld = ui.IsMouseDown(MouseButton::Left) || ui.IsMouseDown(MouseButton::Middle);
        const bool panMotionActive =
            (m_dragMode == DragMode::Pan && m_dragMoved && mouseStillHeld &&
             (ui.GetCurrentTimeSec() - m_lastDragMotionSec) < 0.085);
        if (panMotionActive != m_hostMotionNotified) {
            m_hostMotionNotified = panMotionActive;
            opts.host->SetInteractiveViewportMotion(scene.figNodeId, panMotionActive);
        }
    }

    // Manipulation cursors (Pointer for badges; ResizeEW/ResizeNS for rulers & 1D drag; Grabbing for pan/orbit; Crosshair for BoxZoom / DataCursor)
    if (m_dragMode == DragMode::Pan && m_dragRuler == RulerZone::X) {
        ui.SetCursor(CursorType::ResizeEW);
    } else if (m_dragMode == DragMode::Pan && (m_dragRuler == RulerZone::YLeft || m_dragRuler == RulerZone::YRight)) {
        ui.SetCursor(CursorType::ResizeNS);
    } else if (m_dragMode == DragMode::Pan && m_dragMoved) {
        if (mods.ctrl && !mods.alt) ui.SetCursor(CursorType::ResizeEW);
        else if (mods.alt && !mods.ctrl) ui.SetCursor(CursorType::ResizeNS);
        else ui.SetCursor(CursorType::Grabbing);
    } else if (m_dragMode == DragMode::Orbit3D && m_dragMoved) {
        ui.SetCursor(CursorType::Grabbing);
    } else if (m_dragMode == DragMode::BoxZoom) {
        ui.SetCursor(CursorType::Crosshair);
    } else if (cres.hovered && !mouseOverOpenPopup) {
        if (overAutoBadgeL || overAutoBadgeR) {
            ui.SetCursor(CursorType::Pointer);
        } else if (overXRuler) {
            ui.SetCursor(CursorType::ResizeEW);
        } else if (overYLeftRuler || overYRightRuler) {
            ui.SetCursor(CursorType::ResizeNS);
        } else if (hitIdx != keel::kInvalidIndex && m_layoutBoxes[hitIdx].plotRect.Contains(mouse)) {
            const bool shiftBoxZoom = mods.shift &&
                                      m_tool != PlotTool::ZoomIn && m_tool != PlotTool::ZoomOut;
            if (m_tool == PlotTool::BoxZoom || m_tool == PlotTool::DataCursor || shiftBoxZoom) {
                ui.SetCursor(CursorType::Crosshair);
            }
        }
    }

    // Keyboard shortcuts while canvas is hovered/focused (no ConsumeShortcut!)
    if (cres.hovered || cres.focused) {
        if (ui.IsKeyPressed(Key::Escape) && !m_pinnedTips.empty()) {
            m_pinnedTips.clear();
            m_pendingPinReplaceLast = false;
            ui.RequestRepaint(2);
        } else if (ui.IsKeyPressed(Key::Home) || ui.IsKeyPressed(Key::R)) {
            RestoreAxesAutoView(scene, m_activeAxesId, opts.host);
        }
    }

    // Right-click context menu
    if (auto cmenu = ContextMenuOnRightClick(ui, cres, {.size = UiSize::Sm})) {
        if (scene.axes.size() > 1u) {
            if (curSubplotFocused) {
                if (cmenu.Item("Show All Subplots", {.icon = Icon::Collapse()})) {
                    if (opts.onShowAllSubplots) opts.onShowAllSubplots();
                }
            } else if (opts.onFocusSubplot) {
                if (cmenu.Item("Focus Subplot", {.icon = Icon::Expand(), .disabled = (m_activeAxesId < 0)})) {
                    opts.onFocusSubplot(m_activeAxesId);
                }
            }
            cmenu.Separator();
        }
        if (opts.onOpenOverview) {
            if (cmenu.Item("Figures Overview", {.icon = Icon::ArrowUp()})) {
                opts.onOpenOverview();
            }
            cmenu.Separator();
        }
        if (cmenu.Item("Restore Auto View", {.disabled = (m_activeAxesId < 0)})) {
            RestoreAxesAutoView(scene, m_activeAxesId, opts.host);
        }
        if (activeAx != nullptr && !activeAx->polar && !activeAx->is3D && !activeAx->isHeatmap) {
            const bool afLocked = IsDataAspectLocked(*activeAx);
            const bool afYOn = (activeSt != nullptr) && ((activeSt->autoFitMask & kAxisMaskY) != 0u);
            if (cmenu.Item("Auto-Fit Y", {.checked = afYOn, .hasCheck = true, .disabled = afLocked})) {
                ToggleAxesAutoFit(scene, m_activeAxesId, kAxisMaskY, opts.host);
                out.limitsCommitted = true;
            }
        }
        if (cmenu.Item("Clear Pinned Data Tips", {.disabled = m_pinnedTips.empty()})) {
            m_pinnedTips.clear();
            m_pendingPinReplaceLast = false;
        }
        if (activeAx != nullptr) {
            cmenu.Separator();
            if (cmenu.Item("Toggle Grid")) {
                const bool gon = activeAx->xGrid || activeAx->yGrid;
                if (opts.host.has_value()) {
                    opts.host->SetAxesGrid(scene.figNodeId, m_activeAxesId, !gon, false);
                } else if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasGridOverride = true;
                    st->overrideMajorGrid = !gon;
                    st->overrideMinorGrid = false;
                    st->gridMajorOverrideMask = 0u;
                    st->gridMinorOverrideMask = 0u;
                }
                InvalidateCache();
                ui.RequestRepaint(2);
            }
            if (cmenu.Item("Toggle Legend")) {
                if (opts.host.has_value()) {
                    opts.host->ToggleAxesLegend(scene.figNodeId, m_activeAxesId);
                } else if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasLegendOverride = true;
                    st->overrideLegendVisible = !activeAx->legendVisible;
                }
                InvalidateCache();
                ui.RequestRepaint(2);
            }
        }
        cmenu.Separator();
        if (cmenu.Item("Export PNG Image...")) {
            TriggerExportDialog(ui, rawScene, ExportFormat::Png, opts.host, opts.defaultExportDir);
        }
        if (cmenu.Item("Export Vector SVG...")) {
            TriggerExportDialog(ui, rawScene, ExportFormat::Svg, opts.host, opts.defaultExportDir);
        }
    }

    // Aggregate point/LOD metrics for caller status bar
    keel::u64 totalPts = 0u;
    keel::usize renderPts = 0u;
    bool anyDec = false;
    for (keel::usize a = 0u; a < scene.axes.size(); ++a) {
        if (effectiveFocusedId >= 0 && scene.axes[a].nodeId != effectiveFocusedId) continue;
        for (keel::usize s = 0u; s < scene.axes[a].series.size(); ++s) {
            const SeriesSceneView& sd = scene.axes[a].series[s];
            totalPts += sd.rawPointCount;
            renderPts += sd.x.size();
            anyDec = anyDec || sd.isPreDecimated;
        }
    }

    out.hasHoverReadout = m_hasHoverReadout;
    out.hoverAxesId = m_hoverAxesId;
    out.hoverSubplotId = m_hoveredSubplotId;
    out.hoverDataX = m_hoverDataX;
    out.hoverDataY = m_hoverDataY;
    out.activeAxesId = m_activeAxesId;
    out.focusedAxesId = effectiveFocusedId;
    out.totalRawPoints = totalPts;
    out.totalRenderPoints = renderPts;
    out.anyDecimated = anyDec;
    out.statusBanner = m_statusBanner.clone();
    return out;
}

} // namespace guikit::plot

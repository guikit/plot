#include "guikit/plot/axes_layout.hpp"

#include "guikit/plot/tick_engine.hpp"
#include "guikit/text/text_util.hpp"
#include "keel/algo.h"
#include "keel/math.h"

namespace guikit::plot {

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
        const keel::f32 stH = keel::max(26.0f, fig.superTitleFontSize * 1.9f);
        outSuperTitleRect = Rect(work.x, work.y + 2.0f, work.w, stH);
        work.y += stH * 0.55f;
        work.h = keel::max(40.0f, work.h - stH * 0.55f);
    }

    outBoxes.reserve(nAxes);

    for (keel::usize i = 0u; i < nAxes; ++i) {
        const AxesSceneView& ax = fig.axes[i];
        ResolvedAxesBox box;
        box.axesNodeId = ax.nodeId;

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
        const keel::f32 minLeftPad = !ax.visible ? 8.0f : ((!ax.yLabelVisible || ax.yLabel.empty()) ? 46.0f : 62.0f);
        const keel::f32 minRightPad = !ax.visible ? 8.0f : (ax.yyEnabled ? ((!ax.y2LabelVisible || ax.yLabel2.empty()) ? 46.0f : 62.0f) : 20.0f);
        const keel::f32 minTopPad = ((ax.titleVisible && !ax.title.empty()) || !ax.subtitle.empty())
            ? (!ax.visible ? 30.0f : 34.0f)
            : (!ax.visible ? 8.0f : 16.0f);
        const keel::f32 minBotPad = !ax.visible ? 8.0f : ((!ax.xLabelVisible || ax.xLabel.empty()) ? 32.0f : 48.0f);

        if (nAxes == 1u || singleFocus) {
            const keel::f32 targetL = keel::max(plotR.x, work.x + minLeftPad);
            const keel::f32 targetR = keel::min(plotR.Right(), work.Right() - minRightPad);
            const keel::f32 targetT = keel::max(plotR.y, work.y + minTopPad);
            const keel::f32 targetB = keel::min(plotR.Bottom(), work.Bottom() - minBotPad);
            if (targetR - targetL > 48.0f && targetB - targetT > 48.0f) {
                plotR = Rect(targetL, targetT, targetR - targetL, targetB - targetT);
            }
        } else if ((!ax.title.empty() || !ax.subtitle.empty()) && work.h >= 120.0f) {
            const keel::f32 topNeed = !ax.subtitle.empty() ? 26.0f : 18.0f;
            const keel::f32 minTopY = work.y + topNeed;
            if (plotR.y < minTopY && plotR.Bottom() - minTopY > 24.0f) {
                const keel::f32 shift = minTopY - plotR.y;
                plotR.y += shift;
                plotR.h -= shift;
            }
        }
        box.outerRect = plotR;

        const bool inOuterSlot = ax.posIsOuterSlot || singleFocus;
        keel::f32 eastCbSpan = 0.0f;
        keel::f32 westCbSpan = 0.0f;
        keel::f32 northCbSpan = 0.0f;
        keel::f32 southCbSpan = 0.0f;

        const keel::f32 cbThick = 16.0f;
        const keel::f32 cbFs = keel::clamp(ax.fontSize, 9.0f, 13.0f);
        keel::f32 cbLabelExtra = 38.0f;
        keel::f32 cbGap = 12.0f;
        if (ax.colorbarVisible) {
            box.hasColorbar = true;
            const keel::StringRef loc = ax.colorbarLocation;
            if (loc == "northoutside" || loc == "southoutside") {
                box.colorbarHorizontal = true;
                cbLabelExtra = ax.colorbarLabel.empty() ? 22.0f : (cbFs * 1.4f + 22.0f);
                const keel::f32 pad = (loc == "northoutside")
                    ? ((ax.titleVisible && !ax.title.empty()) ? (keel::clamp(ax.fontSize * 1.05f, 9.5f, 15.0f) * 1.6f + 6.0f) : 8.0f)
                    : ((!ax.visible) ? 8.0f : ((!ax.xLabelVisible || ax.xLabel.empty()) ? 24.0f : 42.0f));
                const keel::f32 barSpan = pad + cbThick;
                const keel::f32 outerNeed = barSpan + cbLabelExtra;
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
                if (plotR.h > carve + 48.0f) {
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
                }
            } else {
                box.colorbarHorizontal = false;
                const ComputedAxisTicks ct = TickEngine::ComputeLinear(
                    ax.cLo, ax.cHi, keel::max(64.0f, plotR.h), false
                );
                keel::f32 maxTickW = 22.0f;
                for (keel::usize ti = 0u; ti < ct.majorLabels.size(); ++ti) {
                    maxTickW = keel::max(maxTickW, TextUtil::MeasureWidth(ct.majorLabels[ti].as_ref(), cbFs, canvas));
                }
                maxTickW = keel::clamp(maxTickW, 22.0f, 64.0f);
                cbLabelExtra = 5.0f + maxTickW + (ax.colorbarLabel.empty() ? 8.0f : (cbFs * 1.4f + 10.0f));
                cbGap = (loc == "westoutside")
                    ? ((!ax.visible) ? 10.0f : ((!ax.yLabelVisible || ax.yLabel.empty()) ? 36.0f : 54.0f))
                    : (ax.yyEnabled ? ((!ax.y2LabelVisible || ax.yLabel2.empty()) ? 44.0f : 60.0f) : 12.0f);
                const keel::f32 barSpan = (loc == "westoutside") ? (cbGap + cbThick + 8.0f) : (cbGap + cbThick);
                const keel::f32 outerNeed = barSpan + cbLabelExtra;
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
                if (plotR.w > carve + 48.0f) {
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
                }
            }
        }

        keel::f64 xLo = ax.xLo;
        keel::f64 xHi = ax.xHi;
        keel::f64 yLo = ax.yLo;
        keel::f64 yHi = ax.yHi;
        for (keel::usize s = 0u; s < interactiveStates.size(); ++s) {
            if (interactiveStates[s].axesNodeId == ax.nodeId && interactiveStates[s].hasLocalLimits) {
                xLo = interactiveStates[s].xLo;
                xHi = interactiveStates[s].xHi;
                yLo = interactiveStates[s].yLo;
                yHi = interactiveStates[s].yHi;
                break;
            }
        }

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

        box.plotRect = Rect(
            keel::round(plotR.x),
            keel::round(plotR.y),
            keel::max(16.0f, keel::round(plotR.w)),
            keel::max(16.0f, keel::round(plotR.h))
        );

        if (ax.legendVisible && !ax.legendEntries.empty()) {
            const keel::f32 fs = keel::max(10.0f, ax.fontSize * 1.05f);
            const keel::f32 rowH = keel::ceil(fs * 1.55f);
            keel::f32 maxTxtW = 18.0f;
            for (keel::usize k = 0u; k < ax.legendEntries.size(); ++k) {
                const keel::StringRef lbl = ax.legendEntries[k].label;
                const keel::f32 tw = TextUtil::MeasureWidth(lbl, fs, canvas);
                maxTxtW = keel::max(maxTxtW, tw);
            }
            const keel::f32 legW = keel::min(box.plotRect.w * 0.7f, maxTxtW + 42.0f);
            const keel::f32 legH = keel::min(
                box.plotRect.h * 0.85f,
                keel::as<keel::f32>(ax.legendEntries.size()) * rowH + 10.0f
            );
            const keel::f32 pad = 8.0f;
            const keel::StringRef loc = ax.legendLocation;

            keel::f32 lx = box.plotRect.Right() - legW - pad;
            keel::f32 ly = box.plotRect.y + pad;

            if (loc == "eastoutside") {
                if (inOuterSlot && box.plotRect.w > legW + 84.0f) {
                    box.plotRect.w = keel::round(box.plotRect.w - legW - 14.0f);
                }
                const keel::f32 eastOff = (eastCbSpan > 0.0f)
                    ? (eastCbSpan + 6.0f)
                    : (ax.yyEnabled ? 46.0f : 12.0f);
                lx = keel::min(work.Right() - legW - 4.0f, box.plotRect.Right() + eastOff);
                ly = box.plotRect.y + (box.plotRect.h - legH) * 0.5f;
            } else if (loc == "westoutside") {
                if (inOuterSlot && box.plotRect.w > legW + 84.0f) {
                    box.plotRect.x = keel::round(box.plotRect.x + legW + 14.0f);
                    box.plotRect.w = keel::round(box.plotRect.w - legW - 14.0f);
                }
                const keel::f32 westOff = (westCbSpan > 0.0f) ? (westCbSpan + 6.0f) : 14.0f;
                lx = keel::max(work.x + 4.0f, box.plotRect.x - westOff - legW);
                ly = box.plotRect.y + (box.plotRect.h - legH) * 0.5f;
            } else if (loc == "southoutside") {
                if (inOuterSlot && box.plotRect.h > legH + 64.0f) {
                    box.plotRect.h = keel::round(box.plotRect.h - legH - 18.0f);
                }
                const keel::f32 southOff = (southCbSpan > 0.0f)
                    ? (southCbSpan + 6.0f)
                    : ((!ax.visible) ? 10.0f : ((!ax.xLabelVisible || ax.xLabel.empty()) ? 26.0f : 44.0f));
                lx = box.plotRect.x + (box.plotRect.w - legW) * 0.5f;
                ly = keel::min(work.Bottom() - legH - 4.0f, box.plotRect.Bottom() + southOff);
            } else if (loc == "northoutside") {
                if (inOuterSlot && box.plotRect.h > legH + 64.0f) {
                    box.plotRect.y = keel::round(box.plotRect.y + legH + 10.0f);
                    box.plotRect.h = keel::round(box.plotRect.h - legH - 10.0f);
                }
                const keel::f32 northOff = (northCbSpan > 0.0f)
                    ? (northCbSpan + 6.0f)
                    : ((ax.titleVisible && !ax.title.empty()) ? (keel::clamp(ax.fontSize * 1.05f, 9.5f, 15.0f) * 1.6f + 8.0f) : 10.0f);
                lx = box.plotRect.x + (box.plotRect.w - legW) * 0.5f;
                ly = keel::max(work.y + 4.0f, box.plotRect.y - northOff - legH);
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
            box.hasLegend = true;
            box.legendRect = Rect(keel::round(lx), keel::round(ly), keel::round(legW), keel::round(legH));
        }

        if (box.hasColorbar) {
            const keel::StringRef loc = ax.colorbarLocation;
            if (box.colorbarHorizontal) {
                if (loc == "northoutside") {
                    const keel::f32 titlePad = (ax.titleVisible && !ax.title.empty())
                        ? (keel::clamp(ax.fontSize * 1.05f, 9.5f, 15.0f) * 1.6f + 6.0f)
                        : 8.0f;
                    box.colorbarRect = Rect(
                        box.plotRect.x,
                        keel::max(work.y + 2.0f, box.plotRect.y - cbThick - titlePad),
                        box.plotRect.w,
                        cbThick
                    );
                } else {
                    const keel::f32 botPad = (!ax.visible)
                        ? 8.0f
                        : ((!ax.xLabelVisible || ax.xLabel.empty()) ? 24.0f : 42.0f);
                    box.colorbarRect = Rect(box.plotRect.x, box.plotRect.Bottom() + botPad, box.plotRect.w, cbThick);
                }
            } else if (loc == "westoutside") {
                const keel::f32 leftPad = (!ax.visible)
                    ? 10.0f
                    : ((!ax.yLabelVisible || ax.yLabel.empty()) ? 36.0f : 54.0f);
                box.colorbarRect = Rect(
                    keel::max(work.x + 4.0f, box.plotRect.x - leftPad - cbThick - 8.0f),
                    box.plotRect.y,
                    cbThick,
                    box.plotRect.h
                );
            } else {
                const keel::f32 rightGap = ax.yyEnabled
                    ? ((!ax.y2LabelVisible || ax.yLabel2.empty()) ? 44.0f : 60.0f)
                    : 12.0f;
                box.colorbarRect = Rect(box.plotRect.Right() + rightGap, box.plotRect.y, cbThick, box.plotRect.h);
            }
        }

        const keel::f32 baseFs = keel::clamp(ax.fontSize * 1.05f, 9.5f, 15.0f);
        const keel::f32 lblFs = baseFs * 1.1f;
        const keel::f32 titleFs = baseFs * 1.2f;
        keel::f32 cardL = box.plotRect.x;
        keel::f32 cardT = box.plotRect.y;
        keel::f32 cardR = box.plotRect.Right();
        keel::f32 cardB = box.plotRect.Bottom();

        const keel::f32 topExtra = (!ax.title.empty() && !ax.subtitle.empty())
            ? (titleFs * 2.45f)
            : (!ax.title.empty() ? (titleFs * 1.55f) : 0.0f);
        cardT = keel::min(cardT, box.plotRect.y - topExtra);

        if (!ax.title.empty() || !ax.subtitle.empty()) {
            const keel::f32 titleW = ax.title.empty() ? 0.0f : TextUtil::MeasureWidth(ax.title, titleFs, canvas);
            const keel::f32 subW = ax.subtitle.empty() ? 0.0f : TextUtil::MeasureWidth(ax.subtitle, baseFs, canvas);
            const keel::f32 tw = keel::max(titleW, subW);
            const keel::f32 maxSpanW = keel::max(box.outerRect.w + 16.0f, box.plotRect.w + 16.0f);
            const keel::f32 spanW = keel::min(maxSpanW, keel::max(box.plotRect.w, tw + 12.0f));
            const keel::f32 cx = box.plotRect.Center().x;
            cardL = keel::min(cardL, cx - spanW * 0.5f);
            cardR = keel::max(cardR, cx + spanW * 0.5f);
        }

        if (ax.polar) {
            cardL = keel::min(cardL, box.plotRect.x - 20.0f);
            cardR = keel::max(cardR, box.plotRect.Right() + 20.0f);
            cardT = keel::min(cardT, box.plotRect.y - 20.0f);
            cardB = keel::max(cardB, box.plotRect.Bottom() + 20.0f);
        } else if (ax.is3D) {
            cardL = keel::min(cardL, box.plotRect.x - 32.0f);
            cardR = keel::max(cardR, box.plotRect.Right() + 28.0f);
            cardT = keel::min(cardT, box.plotRect.y - keel::max(topExtra, 12.0f));
            cardB = keel::max(cardB, box.plotRect.Bottom() + 26.0f);
        } else if (ax.visible) {
            const keel::f32 leftNeed = ax.yLabel.empty() ? 34.0f : 52.0f;
            const keel::f32 rightNeed = ax.yyEnabled ? (ax.yLabel2.empty() ? 34.0f : 52.0f) : 4.0f;
            const keel::f32 botNeed = ax.xLabel.empty()
                ? (baseFs + 10.0f)
                : (baseFs + 10.0f + lblFs * 1.45f);
            cardL = keel::min(cardL, box.plotRect.x - leftNeed);
            cardR = keel::max(cardR, box.plotRect.Right() + rightNeed);
            cardB = keel::max(cardB, box.plotRect.Bottom() + botNeed);
        }

        if (box.hasColorbar) {
            keel::f32 cbL = box.colorbarRect.x;
            keel::f32 cbT = box.colorbarRect.y;
            keel::f32 cbR = box.colorbarRect.Right();
            keel::f32 cbB = box.colorbarRect.Bottom();
            if (box.colorbarHorizontal) {
                if (ax.colorbarLocation == "northoutside") {
                    cbT -= cbLabelExtra;
                } else {
                    cbB += cbLabelExtra;
                }
            } else if (ax.colorbarLocation == "westoutside") {
                cbL -= cbLabelExtra;
            } else {
                cbR += cbLabelExtra;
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

        const keel::f32 cardPad = 6.0f;
        const keel::f32 minCardX = canvasBounds.x + 2.0f;
        const keel::f32 maxCardX = canvasBounds.Right() - 2.0f;
        const keel::f32 minCardY = (!singleFocus && fig.superTitleVisible && !fig.superTitle.empty())
            ? keel::max(canvasBounds.y + 2.0f, outSuperTitleRect.y + outSuperTitleRect.h * 0.72f)
            : (canvasBounds.y + 2.0f);
        const keel::f32 maxCardY = canvasBounds.Bottom() - 2.0f;
        cardL = keel::round(keel::clamp(cardL - cardPad, minCardX, maxCardX));
        cardT = keel::round(keel::clamp(cardT - cardPad, minCardY, maxCardY));
        cardR = keel::round(keel::clamp(cardR + cardPad, cardL, maxCardX));
        cardB = keel::round(keel::clamp(cardB + cardPad, cardT, maxCardY));
        box.cardRect = Rect(cardL, cardT, keel::max(4.0f, cardR - cardL), keel::max(4.0f, cardB - cardT));

        outBoxes.push_back(box);
    }

    // De-collide neighboring subplot cardRects so hover frames never overlap.
    if (nAxes > 1u && !singleFocus) {
        for (keel::usize i = 0u; i < outBoxes.size(); ++i) {
            for (keel::usize j = i + 1u; j < outBoxes.size(); ++j) {
                ResolvedAxesBox& a = outBoxes[i];
                ResolvedAxesBox& b = outBoxes[j];
                if (a.cardRect.w < 4.0f || a.cardRect.h < 4.0f ||
                    b.cardRect.w < 4.0f || b.cardRect.h < 4.0f) {
                    continue;
                }
                if (a.plotRect.Intersects(b.plotRect)) {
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
                        if (leftBox.cardRect.Right() > rightBox.cardRect.x - 2.0f) {
                            const keel::f32 lo = leftBox.plotRect.Right() + 1.0f;
                            const keel::f32 hi = rightBox.plotRect.x - 1.0f;
                            const keel::f32 rawMid = 0.5f * (leftBox.cardRect.Right() + rightBox.cardRect.x);
                            const keel::f32 midX = keel::round((lo <= hi) ? keel::clamp(rawMid, lo, hi) : (0.5f * (lo + hi)));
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
                        if (topBox.cardRect.Bottom() > botBox.cardRect.y - 2.0f) {
                            const keel::f32 lo = topBox.plotRect.Bottom() + 1.0f;
                            const keel::f32 hi = botBox.plotRect.y - 1.0f;
                            const keel::f32 rawMid = 0.5f * (topBox.cardRect.Bottom() + botBox.cardRect.y);
                            const keel::f32 midY = keel::round((lo <= hi) ? keel::clamp(rawMid, lo, hi) : (0.5f * (lo + hi)));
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
    }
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

#include "guikit/plot/axes_layout.hpp"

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
    if (!singleFocus && !fig.superTitle.empty()) {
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
        const keel::f32 minLeftPad = !ax.visible ? 8.0f : (ax.yLabel.empty() ? 46.0f : 62.0f);
        const keel::f32 minRightPad = !ax.visible ? 8.0f : (ax.yyEnabled ? (ax.yLabel2.empty() ? 46.0f : 62.0f) : 20.0f);
        const keel::f32 minTopPad = (!ax.title.empty() || !ax.subtitle.empty())
            ? (!ax.visible ? 30.0f : 34.0f)
            : (!ax.visible ? 8.0f : 16.0f);
        const keel::f32 minBotPad = !ax.visible ? 8.0f : (ax.xLabel.empty() ? 32.0f : 48.0f);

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

        if (ax.colorbarVisible) {
            box.hasColorbar = true;
            const keel::StringRef loc = ax.colorbarLocation;
            const keel::f32 barThick = 16.0f;
            const keel::f32 labelExtra = ax.colorbarLabel.empty() ? 38.0f : 54.0f;
            if (loc == "northoutside" || loc == "southoutside") {
                box.colorbarHorizontal = true;
                const keel::f32 reserve = barThick + 28.0f;
                if (plotR.h > reserve + 48.0f) {
                    if (loc == "northoutside") {
                        box.colorbarRect = Rect(plotR.x, plotR.y + 4.0f, plotR.w, barThick);
                        plotR.y += reserve;
                        plotR.h -= reserve;
                    } else {
                        plotR.h -= reserve;
                        box.colorbarRect = Rect(plotR.x, plotR.Bottom() + 22.0f, plotR.w, barThick);
                    }
                } else {
                    box.hasColorbar = false;
                }
            } else {
                box.colorbarHorizontal = false;
                const keel::f32 reserve = barThick + labelExtra;
                if (plotR.w > reserve + 48.0f) {
                    if (loc == "westoutside") {
                        box.colorbarRect = Rect(plotR.x + 6.0f, plotR.y, barThick, plotR.h);
                        plotR.x += reserve;
                        plotR.w -= reserve;
                    } else {
                        plotR.w -= reserve;
                        box.colorbarRect = Rect(plotR.Right() + 12.0f, plotR.y, barThick, plotR.h);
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
            box.hasLegend = true;
            box.legendRect = Rect(keel::round(lx), keel::round(ly), keel::round(legW), keel::round(legH));
        }

        outBoxes.push_back(box);
    }
}

void AxesLayout::CollectVisualSubplotOrder(
    keel::ArrayRef<AxesSceneView> axes,
    keel::Array<keel::usize>& outOrder
) {
    outOrder.clear();
    outOrder.reserve(axes.size());
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        if (axes[i].visible) {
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

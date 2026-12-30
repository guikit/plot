#include "guikit/plot/figure_painter.hpp"

#include "guikit/plot/axes_layout.hpp"
#include "guikit/plot/cartesian_2d_renderer.hpp"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/matrix_contour_renderer.hpp"
#include "guikit/plot/polar_renderer.hpp"
#include "guikit/plot/scene_finalizer.hpp"
#include "guikit/plot/statistical_renderer.hpp"
#include "guikit/plot/surface_3d_renderer.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "guikit/plot/ui_figure_presenter.hpp"
#include "guikit/text/text_util.hpp"
#include "keel/arena.h"
#include "keel/math.h"
#include "keel/static_array.h"

namespace guikit::plot {

namespace {

void DrawBasicLegend(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const ResolvedAxesBox& box,
    Color figBg
) {
    if (!box.hasLegend || ax.legendEntries.empty()) return;
    const Rect lr = box.legendRect;
    const bool dark = IsDarkFigureSurface(figBg);
    const Color bg = dark ? Color(28u, 34u, 45u, 238u) : Color::DefaultLightInk().WithAlpha(240u);
    const Color border = ax.legendBoxOn
        ? (dark ? Color(90u, 102u, 122u, 220u) : Color(60u, 60u, 60u, 200u))
        : Color(0u, 0u, 0u, 0u);
    const Color fg = ResolveFigureInk(figBg);
    const Color fgMuted = fg.WithAlpha(140u);

    canvas.DrawRoundRect(lr, 3.0f, bg, border, ax.legendBoxOn ? 1.0f : 0.0f);
    canvas.PushClip(lr);

    const keel::f32 fs = box.legendFontSize;
    const keel::f32 rowH = keel::ceil(fs * 1.55f);
    const keel::f32 availTextW = keel::max(10.0f, lr.w - 38.0f);
    for (keel::usize i = 0u; i < ax.legendEntries.size(); ++i) {
        const LegendEntryView& le = ax.legendEntries[i];
        const keel::f32 ry = lr.y + 5.0f + keel::as<keel::f32>(i) * rowH;
        if (ry + rowH > lr.Bottom() + 1.0f) break;
        const keel::f32 cy = ry + rowH * 0.5f;
        const keel::u8 alpha = le.seriesVisible ? 255u : 90u;
        const Color sc = AdaptNeutralInkForSurface(le.color, bg).WithAlpha(alpha);

        if (le.isPatch) {
            const Color fc = (le.faceMode == ColorMode::None)
                ? Color(0u, 0u, 0u, 0u)
                : le.faceColor.WithAlpha(le.seriesVisible ? 210u : 70u);
            canvas.DrawRoundRect(Rect(lr.x + 8.0f, cy - 5.0f, 20.0f, 10.0f), 1.5f, fc, sc, 1.0f);
        } else {
            if (le.lineStyle != LineStyle::None) {
                MarkerPainter::DrawStyledSegment(
                    canvas,
                    Vec2(lr.x + 7.0f, cy),
                    Vec2(lr.x + 29.0f, cy),
                    le.lineStyle,
                    sc,
                    keel::max(1.2f, le.lineWidth)
                );
            }
            if (!le.marker.empty()) {
                const bool fillMk = (le.faceMode != ColorMode::None);
                const bool drawEdge = !(le.lineStyle == LineStyle::None && le.lineWidth <= 0.0f && fillMk);
                const Color mkFill = fillMk
                    ? le.faceColor.WithAlpha(alpha)
                    : ((le.lineStyle != LineStyle::None) ? bg : Color(0u, 0u, 0u, 0u));
                const bool paintFill = fillMk || (le.lineStyle != LineStyle::None);
                MarkerPainter::DrawMarker(
                    canvas,
                    Vec2(lr.x + 18.0f, cy),
                    le.marker,
                    3.8f,
                    sc,
                    drawEdge,
                    mkFill,
                    paintFill,
                    1.2f
                );
            }
        }

        const auto truncLbl = TextUtil::TruncateWithEllipsis(le.label, availTextW, fs, &canvas);
        canvas.DrawTextBox(
            truncLbl.as_ref(),
            Rect(lr.x + 34.0f, ry, availTextW + 2.0f, rowH),
            fs,
            le.seriesVisible ? fg : fgMuted,
            0.0f,
            0.5f
        );
    }

    canvas.PopClip();
}

void DrawBasicColorbar(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const ResolvedAxesBox& box,
    Color figBg
) {
    if (!box.hasColorbar || ax.colormapLut.empty()) return;
    const Rect cr = box.colorbarRect;
    const Color fg = ResolveFigureInk(figBg);

    const keel::usize nSteps = 64u;
    if (box.colorbarHorizontal) {
        const keel::f32 sw = cr.w / keel::as<keel::f32>(nSteps);
        for (keel::usize i = 0u; i < nSteps; ++i) {
            const keel::f64 t = keel::as<keel::f64>(i) / keel::as<keel::f64>(nSteps - 1u);
            const Color c = SampleColormapLut(ax.colormapLut, t, 0.0, 1.0);
            canvas.DrawRect(Rect(cr.x + keel::as<keel::f32>(i) * sw, cr.y, sw + 1.0f, cr.h), c);
        }
    } else {
        const keel::f32 sh = cr.h / keel::as<keel::f32>(nSteps);
        for (keel::usize i = 0u; i < nSteps; ++i) {
            const keel::f64 t = 1.0 - keel::as<keel::f64>(i) / keel::as<keel::f64>(nSteps - 1u);
            const Color c = SampleColormapLut(ax.colormapLut, t, 0.0, 1.0);
            canvas.DrawRect(Rect(cr.x, cr.y + keel::as<keel::f32>(i) * sh, cr.w, sh + 1.0f), c);
        }
    }
    canvas.DrawRoundRect(cr, 0.0f, Color(0u, 0u, 0u, 0u), fg, 1.0f);

    const keel::f32 fs = box.colorbarFontSize;
    const ComputedAxisTicks ct = TickEngine::ComputeLinear(
        ax.cLo, ax.cHi,
        box.colorbarHorizontal ? cr.w : cr.h,
        box.colorbarHorizontal
    );
    const bool isWest = (ax.colorbarLocation == "westoutside");
    const bool isNorth = (ax.colorbarLocation == "northoutside");
    const bool hasCell = (box.cellBoundRect.w > 8.0f && box.cellBoundRect.h > 8.0f);
    const Rect cell = box.cellBoundRect;
    keel::f32 maxCbTickW = 0.0f;
    keel::StaticArray<keel::f32, 32> drawnPos{};
    keel::usize drawnN = 0u;
    keel::f32 lastHorizRight = -1.0e9f;

    if (box.showColorbarTicks && box.showTickLabels) {
        for (keel::usize i = 0u; i < ct.majorValues.size() && i < ct.majorLabels.size(); ++i) {
            const keel::StringRef rawLbl = ct.majorLabels[i].as_ref();
            if (rawLbl.empty()) continue;
            if (box.colorbarHorizontal) {
                const keel::f32 sx = TickEngine::DataToScreenX(ct.majorValues[i], ax.cLo, ax.cHi, false, false, cr);
                canvas.DrawLine(Vec2(sx, cr.y), Vec2(sx, cr.y + 3.0f), fg, 1.0f);
                canvas.DrawLine(Vec2(sx, cr.Bottom()), Vec2(sx, cr.Bottom() - 3.0f), fg, 1.0f);
                const keel::f32 tw = canvas.MeasureText(rawLbl, fs).x;
                const keel::f32 ty = isNorth ? (cr.y - fs - 4.0f) : (cr.Bottom() + 2.0f);
                if (hasCell && (ty < cell.y + 0.5f || ty + fs * 1.15f > cell.Bottom() - 0.5f)) continue;
                keel::f32 lx = sx - tw * 0.5f;
                if (hasCell) {
                    lx = keel::clamp(lx, cell.x + 1.0f, keel::max(cell.x + 1.0f, cell.Right() - 1.0f - tw));
                }
                if (lx < lastHorizRight + 4.0f) continue;
                canvas.DrawTextBox(rawLbl, Rect(lx, ty, tw + 2.0f, fs * 1.25f), fs, fg, 0.0f, 0.5f);
                lastHorizRight = lx + tw;
                maxCbTickW = keel::max(maxCbTickW, tw);
            } else {
                const keel::f32 sy = TickEngine::DataToScreenY(ct.majorValues[i], ax.cLo, ax.cHi, false, false, cr);
                canvas.DrawLine(Vec2(cr.x, sy), Vec2(cr.x + 3.0f, sy), fg, 1.0f);
                canvas.DrawLine(Vec2(cr.Right(), sy), Vec2(cr.Right() - 3.0f, sy), fg, 1.0f);
                if (hasCell && (sy - fs * 0.55f < cell.y + 0.5f || sy + fs * 0.55f > cell.Bottom() - 0.5f)) continue;
                bool collides = false;
                for (keel::usize di = 0u; di < drawnN; ++di) {
                    if (keel::abs(sy - drawnPos[di]) < fs * 1.12f) { collides = true; break; }
                }
                if (collides) continue;
                const keel::f32 maxAvail = hasCell
                    ? keel::max(8.0f, isWest ? (cr.x - 5.0f - cell.x) : (cell.Right() - 5.0f - cr.Right()))
                    : 64.0f;
                const auto truncLbl = TextUtil::TruncateWithEllipsis(rawLbl, maxAvail, fs, &canvas);
                if (truncLbl.empty()) continue;
                const keel::f32 tw = canvas.MeasureText(truncLbl.as_ref(), fs).x;
                const keel::f32 bw = tw + 2.0f;
                if (isWest) {
                    canvas.DrawTextBox(truncLbl.as_ref(), Rect(cr.x - 5.0f - bw, sy - fs * 0.65f, bw, fs * 1.3f), fs, fg, 1.0f, 0.5f);
                } else {
                    canvas.DrawTextBox(truncLbl.as_ref(), Rect(cr.Right() + 5.0f, sy - fs * 0.65f, bw, fs * 1.3f), fs, fg, 0.0f, 0.5f);
                }
                if (drawnN < drawnPos.size()) drawnPos[drawnN++] = sy;
                maxCbTickW = keel::max(maxCbTickW, tw);
            }
        }
    }
    if (box.showColorbarLabel && box.showAxisLabels && !ax.colorbarLabel.empty()) {
        const keel::f32 lblFs = fs * 1.05f;
        if (box.colorbarHorizontal) {
            const auto truncCl = TextUtil::TruncateWithEllipsis(ax.colorbarLabel, keel::max(16.0f, cr.w), lblFs, &canvas);
            if (!truncCl.empty()) {
                const keel::f32 ly = isNorth ? (cr.y - fs - lblFs - 8.0f) : (cr.Bottom() + fs + 5.0f);
                canvas.DrawTextBox(truncCl.as_ref(), Rect(cr.x, ly, cr.w, lblFs * 1.3f), lblFs, fg, 0.5f, 0.5f);
            }
        } else {
            const auto truncCl = TextUtil::TruncateWithEllipsis(ax.colorbarLabel, keel::max(16.0f, cr.h), lblFs, &canvas);
            if (!truncCl.empty()) {
                Vec2 clSz = canvas.MeasureTextStyled(truncCl.as_ref(), lblFs, FontStyle::Regular);
                clSz.y = keel::max(clSz.y, canvas.GetLineHeight(lblFs));
                const keel::f32 tw = clSz.x;
                const keel::f32 lineH = clSz.y;
                const keel::f32 labelGap = 4.0f;
                keel::f32 cy = cr.Center().y;
                if (hasCell) {
                    cy = keel::clamp(cy, cell.y + 2.0f + tw * 0.5f, keel::max(cell.y + 2.0f + tw * 0.5f, cell.Bottom() - 2.0f - tw * 0.5f));
                }
                if (isWest) {
                    const keel::f32 cbTickLeft = (box.showColorbarTicks && box.showTickLabels) ? (cr.x - 5.0f - maxCbTickW) : (cr.x - 2.0f);
                    const keel::f32 minRightX = (hasCell ? (cell.x + 1.0f) : 1.0f) + lineH;
                    const keel::f32 rightEdgeX = keel::max(minRightX, cbTickLeft - labelGap);
                    if (rightEdgeX <= cbTickLeft - 1.5f) {
                        keel::discard(TextUtil::DrawRotatedText(
                            canvas, truncCl.as_ref(), Vec2(rightEdgeX, cy),
                            lblFs, fg, FontStyle::Regular, -90.0f, 0.5f, 1.0f
                        ));
                    }
                } else {
                    const keel::f32 cbTickRight = (box.showColorbarTicks && box.showTickLabels) ? (cr.Right() + 5.0f + maxCbTickW) : (cr.Right() + 2.0f);
                    const keel::f32 idealLeftX = cbTickRight + labelGap;
                    const keel::f32 maxLeftX = hasCell ? (cell.Right() - 1.0f - lineH) : idealLeftX;
                    const keel::f32 leftEdgeX = keel::min(maxLeftX, idealLeftX);
                    if (leftEdgeX >= cbTickRight + 1.5f) {
                        keel::discard(TextUtil::DrawRotatedText(
                            canvas, truncCl.as_ref(), Vec2(leftEdgeX, cy),
                            lblFs, fg, FontStyle::Regular, -90.0f, 0.5f, 0.0f
                        ));
                    }
                }
            }
        }
    }
}

void DrawAnnotations(
    ICanvas& canvas,
    Rect bounds,
    const FigureSceneView& figData
) {
    for (keel::usize i = 0u; i < figData.annotations.size(); ++i) {
        const AnnotationSceneView& an = figData.annotations[i];
        const keel::f32 x1 = bounds.x + keel::as<keel::f32>(an.x1) * bounds.w;
        const keel::f32 y1 = bounds.y + (1.0f - keel::as<keel::f32>(an.y1)) * bounds.h;
        const keel::f32 x2 = bounds.x + keel::as<keel::f32>(an.x2) * bounds.w;
        const keel::f32 y2 = bounds.y + (1.0f - keel::as<keel::f32>(an.y2)) * bounds.h;
        const Color col = an.color;
        const Color strokeCol = an.hasEdge ? col : Color(0u, 0u, 0u, 0u);
        const keel::f32 alignX = (an.halign == 1u) ? 0.5f : ((an.halign == 2u) ? 1.0f : 0.0f);
        const keel::f32 alignY = (an.valign == 0u) ? 0.0f : ((an.valign == 2u) ? 1.0f : 0.5f);

        if (an.shapeType == "textbox") {
            const keel::f32 rx = keel::min(x1, x2);
            const keel::f32 ry = keel::min(y1, y2);
            const keel::f32 rw = keel::max(24.0f, keel::abs(x2 - x1));
            const keel::f32 rh = keel::max(18.0f, keel::abs(y2 - y1));
            const Color fc = an.hasFaceColor ? an.faceColor.WithAlpha(220u) : Color(0u, 0u, 0u, 0u);
            if (fc.a > 0u || an.hasEdge) {
                canvas.DrawRoundRect(Rect(rx, ry, rw, rh), 2.0f, fc, strokeCol, an.hasEdge ? 1.0f : 0.0f);
            }
            const FontStyle fstyle = (an.fontBold && an.fontItalic) ? FontStyle::BoldItalic
                : (an.fontBold ? FontStyle::Bold : (an.fontItalic ? FontStyle::Italic : FontStyle::Regular));
            canvas.DrawTextBoxStyled(an.text, Rect(rx + 4.0f, ry + 2.0f, rw - 8.0f, rh - 4.0f), keel::max(9.0f, an.fontSize), col, fstyle, alignX, alignY);
        } else if (an.shapeType == "rectangle") {
            const keel::f32 rx = keel::min(x1, x2);
            const keel::f32 ry = keel::min(y1, y2);
            const keel::f32 rw = keel::max(4.0f, keel::abs(x2 - x1));
            const keel::f32 rh = keel::max(4.0f, keel::abs(y2 - y1));
            const Color fc = an.hasFaceColor ? an.faceColor.WithAlpha(80u) : Color(0u, 0u, 0u, 0u);
            if (fc.a > 0u || an.hasEdge) {
                canvas.DrawRoundRect(Rect(rx, ry, rw, rh), 0.0f, fc, strokeCol, an.hasEdge ? 1.2f : 0.0f);
            }
        } else if (an.shapeType == "ellipse") {
            const keel::f32 rx = keel::min(x1, x2);
            const keel::f32 ry = keel::min(y1, y2);
            const keel::f32 rw = keel::max(4.0f, keel::abs(x2 - x1));
            const keel::f32 rh = keel::max(4.0f, keel::abs(y2 - y1));
            const Vec2 cc{rx + rw * 0.5f, ry + rh * 0.5f};
            const keel::f32 hx = rw * 0.5f;
            const keel::f32 hy = rh * 0.5f;
            VectorPath ep;
            constexpr keel::usize kSegs = 40u;
            ep.Reserve(kSegs + 2u, kSegs + 1u);
            for (keel::usize k = 0u; k < kSegs; ++k) {
                const keel::f32 ang = keel::kTauF * keel::as<keel::f32>(k) / keel::as<keel::f32>(kSegs);
                const Vec2 pt{cc.x + hx * keel::cos(ang), cc.y + hy * keel::sin(ang)};
                if (k == 0u) ep.MoveTo(pt);
                else ep.LineTo(pt);
            }
            ep.Close();
            const Color fc = an.hasFaceColor ? an.faceColor.WithAlpha(80u) : Color(0u, 0u, 0u, 0u);
            canvas.DrawPath(ep, PathPaint{
                .fillColor = fc,
                .strokeColor = strokeCol,
                .strokeWidthPx = an.hasEdge ? 1.2f : 0.0f,
                .renderFill = (fc.a > 0u),
                .renderStroke = an.hasEdge
            });
        } else if (an.shapeType == "line" || an.shapeType == "arrow" || an.shapeType == "textarrow") {
            canvas.DrawLine(Vec2(x1, y1), Vec2(x2, y2), col, 1.4f);
            if (an.shapeType == "arrow" || an.shapeType == "textarrow") {
                const keel::f32 dx = x2 - x1;
                const keel::f32 dy = y2 - y1;
                const keel::f32 len = keel::sqrt(dx * dx + dy * dy);
                if (len > 2.0f) {
                    const keel::f32 ux = dx / len;
                    const keel::f32 uy = dy / len;
                    const keel::f32 hs = 8.0f;
                    const keel::f32 hw = 4.0f;
                    canvas.DrawTriangle(
                        Vec2(x2, y2),
                        Vec2(x2 - ux * hs - uy * hw, y2 - uy * hs + ux * hw),
                        Vec2(x2 - ux * hs + uy * hw, y2 - uy * hs - ux * hw),
                        col
                    );
                }
            }
            if (an.shapeType == "textarrow" && !an.text.empty()) {
                const keel::f32 tfs = keel::max(9.0f, an.fontSize);
                const Vec2 tsz = canvas.MeasureText(an.text, tfs);
                canvas.DrawTextBox(an.text, Rect(x1 - tsz.x * 0.5f, y1 - tsz.y * 0.5f, tsz.x + 4.0f, tsz.y + 2.0f), tfs, col, 0.5f, 0.5f);
            }
        }
    }
}

} // namespace

void FigurePainter::PaintFigureBackdropAndSuperTitle(
    ICanvas& canvas,
    Rect bounds,
    const FigureSceneView& figData,
    Rect superTitleRect
) {
    const Color figBg = figData.bgColor;
    const Color figInk = ResolveFigureInk(figBg);
    canvas.DrawRect(bounds, figBg);

    if (figData.superTitleVisible && !figData.superTitle.empty() && superTitleRect.h > 4.0f) {
        const keel::f32 effStFs = keel::clamp(superTitleRect.h / 1.45f, 8.5f, keel::max(11.0f, figData.superTitleFontSize));
        const auto truncSt = TextUtil::TruncateWithEllipsis(figData.superTitle, keel::max(16.0f, superTitleRect.w), effStFs, &canvas);
        if (!truncSt.empty()) {
            canvas.DrawTextBoxStyled(
                truncSt.as_ref(),
                superTitleRect,
                effStFs,
                figInk,
                figData.superTitleBold ? FontStyle::Bold : FontStyle::Regular,
                0.5f,
                0.5f
            );
        }
    }
}

void FigurePainter::PaintSingleAxes(
    ICanvas& canvas,
    const FigureSceneView& figData,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    Color figBg,
    bool isActive,
    Color activeAccent,
    keel::Optional<PlotSurfaceCache&> surfaceCache
) {
    if (box.plotRect.w < 4.0f || box.plotRect.h < 4.0f) return;

    if (ax.polar) {
        PolarRenderer::DrawPolarAxes(canvas, ax, st, box, isActive, figBg, activeAccent);
    } else if (ax.is3D) {
        Surface3DRenderer::DrawAxes3D(canvas, ax, st, box, isActive, figBg, activeAccent);
    } else {
        Cartesian2DRenderer::DrawBackdropAndGrids(canvas, ax, st, box, figBg);
        MatrixContourRenderer::DrawMatrixAndContourSeries(canvas, ax, st, box, figBg, surfaceCache, figData.sceneGeneration);
        StatisticalRenderer::DrawStatisticalSeries(canvas, ax, st, box, figBg, surfaceCache, figData.sceneGeneration);
        Cartesian2DRenderer::DrawSignalSeries(canvas, ax, st, box, figBg, surfaceCache, figData.sceneGeneration);
        MatrixContourRenderer::DrawScatterAndQuiverSeries(canvas, ax, st, box, surfaceCache, figData.sceneGeneration);
        Cartesian2DRenderer::DrawTextSeries(canvas, ax, st, box, figBg);
        Cartesian2DRenderer::DrawAxesBorderAndTitles(canvas, ax, st, box, isActive, figBg, activeAccent);
    }

    DrawBasicColorbar(canvas, ax, box, figBg);
    DrawBasicLegend(canvas, ax, box, figBg);
}

void FigurePainter::PaintFigureAnnotations(
    ICanvas& canvas,
    Rect bounds,
    const FigureSceneView& figData
) {
    DrawAnnotations(canvas, bounds, figData);
}

void FigurePainter::PaintBaseScene(
    ICanvas& canvas,
    Rect bounds,
    const FigureSceneView& figData,
    keel::ArrayRef<AxesInteractiveState> states,
    keel::ArrayRef<ResolvedAxesBox> boxes,
    Rect superTitleRect,
    keel::i32 activeAxesId,
    Color activeAccent,
    keel::Optional<PlotSurfaceCache&> surfaceCache
) {
    const Color figBg = figData.bgColor;

    canvas.PushClip(bounds);
    PaintFigureBackdropAndSuperTitle(canvas, bounds, figData, superTitleRect);

    for (keel::usize i = 0u; i < figData.axes.size() && i < boxes.size(); ++i) {
        const AxesSceneView& ax = figData.axes[i];
        const ResolvedAxesBox& box = boxes[i];
        if (box.plotRect.w < 4.0f || box.plotRect.h < 4.0f) continue;

        AxesInteractiveState fallback{};
        fallback.axesNodeId = ax.nodeId;
        fallback.SyncFromSceneIfIdle(ax);
        const AxesInteractiveState* stPtr = &fallback;
        for (keel::usize s = 0u; s < states.size(); ++s) {
            if (states[s].axesNodeId == ax.nodeId) {
                stPtr = &states[s];
                break;
            }
        }
        keel::discard(activeAxesId);
        PaintSingleAxes(canvas, figData, ax, *stPtr, box, figBg, false, activeAccent, surfaceCache);
    }

    PaintFigureAnnotations(canvas, bounds, figData);
    canvas.PopClip();
}

void FigurePainter::PaintFinalizedPreview(
    ICanvas& canvas,
    Rect bounds,
    const FigureSceneView& figData,
    keel::Optional<PlotSurfaceCache&> surfaceCache
) {
    if (bounds.w < 4.0f || bounds.h < 4.0f) return;
    if (figData.isUiFigure || !figData.uiNodes.empty()) {
        UiFigurePresenter::PaintOffscreen(canvas, bounds, figData);
        return;
    }

    keel::Array<AxesInteractiveState> states;
    states.reserve(figData.axes.size());
    for (keel::usize i = 0u; i < figData.axes.size(); ++i) {
        AxesInteractiveState st;
        st.axesNodeId = figData.axes[i].nodeId;
        st.SyncFromSceneIfIdle(figData.axes[i]);
        states.push_back(keel::move(st));
    }

    Rect superTitleRect{};
    keel::Array<ResolvedAxesBox> layoutBoxes{};
    AxesLayout::ComputeFigureLayout(
        figData,
        states.as_ref(),
        bounds,
        &canvas,
        superTitleRect,
        layoutBoxes
    );

    PaintBaseScene(
        canvas,
        bounds,
        figData,
        states.as_ref(),
        layoutBoxes.as_ref(),
        superTitleRect,
        -1,
        Color(0u, 122u, 204u, 220u),
        surfaceCache
    );
}

void FigurePainter::PaintPreview(
    ICanvas& canvas,
    Rect bounds,
    const FigureSceneView& rawScene,
    keel::Optional<PlotSurfaceCache&> surfaceCache
) {
    if (bounds.w < 4.0f || bounds.h < 4.0f) return;

    keel::Arena arena(2u * 1024u * 1024u);
    const FigureSceneView figData = SceneFinalizer::FinalizeFigure(
        rawScene,
        arena,
        keel::max<keel::u32>(64u, keel::as<keel::u32>(bounds.w)),
        true,
        {},
        false
    );
    PaintFinalizedPreview(canvas, bounds, figData, surfaceCache);
}

} // namespace guikit::plot

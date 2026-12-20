#include "guikit/plot/cartesian_2d_renderer.hpp"

#include "keel/format.h"
#include "keel/math.h"
#include "keel/small_array.h"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/tick_engine.hpp"

namespace guikit::plot {

namespace {

void resolveMarkerColors(
    const SeriesSceneView& s,
    Color fig_bg,
    Color& out_edge,
    bool& out_draw_edge,
    Color& out_face,
    bool& out_draw_face
) noexcept {
    out_edge = WithPlotAlpha(s.color);
    out_draw_edge = (s.markerEdgeMode != ColorMode::None);
    if (s.markerEdgeMode == ColorMode::Fixed) {
        out_edge = WithPlotAlpha(s.markerEdgeColor);
    }

    out_face = fig_bg;
    out_draw_face = false;
    if (s.markerFaceMode == ColorMode::Fixed) {
        out_face = WithPlotAlpha(s.markerFaceColor);
        out_draw_face = true;
    } else if (s.markerFaceMode == ColorMode::Auto) {
        out_face = WithPlotAlpha(s.color);
        out_draw_face = true;
    }
}

} // namespace

void Cartesian2DRenderer::DrawBackdropAndGrids(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    Color fig_bg
) {
    if (!ax.visible) return;
    const Rect pr = box.plotRect;
    const bool dark = IsDarkFigureSurface(fig_bg);
    const Color plot_bg = dark ? Color(22u, 27u, 36u, 255u) : Color::DefaultLightInk();
    const Color fg = ResolveFigureInk(fig_bg);
    const Color grid_major_col = ResolveFigureSubtleStroke(plot_bg, ResolveGridMajorAlphaByte(ax.gridAlpha, dark));
    const Color grid_minor_col = ResolveFigureSubtleStroke(plot_bg, ResolveGridMinorAlphaByte(ax.gridAlpha, dark));

    canvas.DrawRect(pr, plot_bg);

    const ComputedAxisTicks xt = ax.xLog
        ? TickEngine::ComputeLog10(st.xLo, st.xHi, pr.w, ax.xTicks, ax.xTickLabels)
        : TickEngine::ComputeLinear(st.xLo, st.xHi, pr.w, true, ax.xTicks, ax.xTickLabels);
    const ComputedAxisTicks yt = ax.yLog
        ? TickEngine::ComputeLog10(st.yLo, st.yHi, pr.h, ax.yTicks, ax.yTickLabels)
        : TickEngine::ComputeLinear(st.yLo, st.yHi, pr.h, false, ax.yTicks, ax.yTickLabels);

    // Minor Grid (per-axis)
    const LineStyle minor_ls = (ax.minorGridLineStyle == LineStyle::None) ? LineStyle::Dotted : ax.minorGridLineStyle;
    if (ax.xMinorGrid) {
        for (keel::usize i = 0u; i < xt.minorValues.size(); ++i) {
            const keel::f32 sx = keel::round(TickEngine::DataToScreenX(xt.minorValues[i], st.xLo, st.xHi, ax.xLog, ax.xReverse, pr));
            if (sx > pr.x + 0.5f && sx < pr.Right() - 0.5f) {
                MarkerPainter::DrawStyledSegment(canvas, Vec2(sx, pr.y), Vec2(sx, pr.Bottom()), minor_ls, grid_minor_col, 1.0f);
            }
        }
    }
    if (ax.yMinorGrid) {
        for (keel::usize i = 0u; i < yt.minorValues.size(); ++i) {
            const keel::f32 sy = keel::round(TickEngine::DataToScreenY(yt.minorValues[i], st.yLo, st.yHi, ax.yLog, ax.yReverse, pr));
            if (sy > pr.y + 0.5f && sy < pr.Bottom() - 0.5f) {
                MarkerPainter::DrawStyledSegment(canvas, Vec2(pr.x, sy), Vec2(pr.Right(), sy), minor_ls, grid_minor_col, 1.0f);
            }
        }
    }

    // Major Grid (respects gridLineStyle & gridAlpha)
    auto drawMajorSeg = [&](Vec2 a, Vec2 b) {
        if (ax.gridLineStyle == LineStyle::Solid) {
            canvas.DrawLine(a, b, grid_major_col, 1.0f);
        } else if (ax.gridLineStyle != LineStyle::None) {
            MarkerPainter::DrawStyledSegment(canvas, a, b, ax.gridLineStyle, grid_major_col, 1.0f);
        }
    };
    if (ax.xGrid) {
        for (keel::usize i = 0u; i < xt.majorValues.size(); ++i) {
            const keel::f32 sx = keel::round(TickEngine::DataToScreenX(xt.majorValues[i], st.xLo, st.xHi, ax.xLog, ax.xReverse, pr));
            if (sx > pr.x + 0.5f && sx < pr.Right() - 0.5f) {
                drawMajorSeg(Vec2(sx, pr.y), Vec2(sx, pr.Bottom()));
            }
        }
    }
    if (ax.yGrid) {
        for (keel::usize i = 0u; i < yt.majorValues.size(); ++i) {
            const keel::f32 sy = keel::round(TickEngine::DataToScreenY(yt.majorValues[i], st.yLo, st.yHi, ax.yLog, ax.yReverse, pr));
            if (sy > pr.y + 0.5f && sy < pr.Bottom() - 0.5f) {
                drawMajorSeg(Vec2(pr.x, sy), Vec2(pr.Right(), sy));
            }
        }
    }

    // Tick marks & tick labels
    const keel::f32 fs = keel::clamp(ax.fontSize * 1.05f, 9.5f, 15.0f);
    const keel::f32 tick_len = keel::clamp(keel::min(pr.w, pr.h) * 0.015f, 4.0f, 6.5f);
    const Color y_left_col = (ax.yyEnabled && ax.hasYLeftColor) ? WithPlotAlpha(ax.yLeftColor) : fg;

    // X ticks
    for (keel::usize i = 0u; i < xt.majorValues.size(); ++i) {
        const keel::f32 sx = keel::round(TickEngine::DataToScreenX(xt.majorValues[i], st.xLo, st.xHi, ax.xLog, ax.xReverse, pr));
        if (sx < pr.x - 0.5f || sx > pr.Right() + 0.5f) continue;
        canvas.DrawLine(Vec2(sx, pr.Bottom()), Vec2(sx, pr.Bottom() - tick_len), fg, 1.0f);
        if (ax.boxOn) {
            canvas.DrawLine(Vec2(sx, pr.y), Vec2(sx, pr.y + tick_len), fg, 1.0f);
        }
        if (i < xt.majorLabels.size()) {
            const keel::StringRef lbl = xt.majorLabels[i];
            if (keel::abs(ax.xTickRot) > 1.0f) {
                canvas.DrawTextStyled(lbl, Vec2(sx - 6.0f, pr.Bottom() + fs + 4.0f), fs, fg, FontStyle::Regular, -ax.xTickRot);
            } else {
                const keel::f32 xbw = keel::max(72.0f, canvas.MeasureText(lbl, fs).x + 8.0f);
                canvas.DrawTextBox(lbl, Rect(sx - xbw * 0.5f, pr.Bottom() + 3.0f, xbw, fs + 6.0f), fs, fg, 0.5f, 0.5f);
            }
        }
    }
    if (xt.sciExponent != 0) {
        const keel::String exp_str = keel::format("×10^{}", xt.sciExponent);
        const keel::f32 ebw = keel::max(72.0f, canvas.MeasureText(exp_str, fs * 0.92f).x + 8.0f);
        canvas.DrawTextBox(exp_str, Rect(pr.Right() - ebw, pr.Bottom() + fs + 6.0f, ebw, fs + 4.0f), fs * 0.92f, fg, 1.0f, 0.5f);
    }

    // Left Y ticks
    for (keel::usize i = 0u; i < yt.majorValues.size(); ++i) {
        const keel::f32 sy = keel::round(TickEngine::DataToScreenY(yt.majorValues[i], st.yLo, st.yHi, ax.yLog, ax.yReverse, pr));
        if (sy < pr.y - 0.5f || sy > pr.Bottom() + 0.5f) continue;
        canvas.DrawLine(Vec2(pr.x, sy), Vec2(pr.x + tick_len, sy), y_left_col, 1.0f);
        if (ax.boxOn && !ax.yyEnabled) {
            canvas.DrawLine(Vec2(pr.Right(), sy), Vec2(pr.Right() - tick_len, sy), fg, 1.0f);
        }
        if (i < yt.majorLabels.size()) {
            const keel::StringRef lbl = yt.majorLabels[i];
            const keel::f32 ybw = keel::max(61.0f, canvas.MeasureText(lbl, fs).x + 6.0f);
            canvas.DrawTextBox(lbl, Rect(pr.x - ybw - 5.0f, sy - (fs * 0.7f), ybw, fs * 1.4f), fs, y_left_col, 1.0f, 0.5f);
        }
    }
    if (yt.sciExponent != 0) {
        const keel::String exp_str = keel::format("×10^{}", yt.sciExponent);
        const keel::f32 ebw = keel::max(76.0f, canvas.MeasureText(exp_str, fs * 0.92f).x + 8.0f);
        canvas.DrawTextBox(exp_str, Rect(pr.x, pr.y - fs - 5.0f, ebw, fs + 4.0f), fs * 0.92f, y_left_col, 0.0f, 0.5f);
    }

    // Right Y ticks (`yyaxis right`)
    if (ax.yyEnabled) {
        const Color y_right_col = ax.hasYRightColor ? WithPlotAlpha(ax.yRightColor) : Color(217u, 83u, 25u, 255u);
        const ComputedAxisTicks y2t = ax.y2Log
            ? TickEngine::ComputeLog10(st.y2Lo, st.y2Hi, pr.h)
            : TickEngine::ComputeLinear(st.y2Lo, st.y2Hi, pr.h, false);
        for (keel::usize i = 0u; i < y2t.majorValues.size(); ++i) {
            const keel::f32 sy = keel::round(TickEngine::DataToScreenY(y2t.majorValues[i], st.y2Lo, st.y2Hi, ax.y2Log, false, pr));
            if (sy < pr.y - 0.5f || sy > pr.Bottom() + 0.5f) continue;
            canvas.DrawLine(Vec2(pr.Right(), sy), Vec2(pr.Right() - tick_len, sy), y_right_col, 1.0f);
            if (i < y2t.majorLabels.size()) {
                const keel::StringRef lbl = y2t.majorLabels[i];
                const keel::f32 y2bw = keel::max(64.0f, canvas.MeasureText(lbl, fs).x + 6.0f);
                canvas.DrawTextBox(lbl, Rect(pr.Right() + 5.0f, sy - (fs * 0.7f), y2bw, fs * 1.4f), fs, y_right_col, 0.0f, 0.5f);
            }
        }
    }
}

void Cartesian2DRenderer::DrawSignalSeries(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    Color fig_bg
) {
    const Rect pr = box.plotRect;
    if (pr.w <= 1.0f || pr.h <= 1.0f) return;
    canvas.PushClip(pr);

    keel::Array<Vec2> seg_pts;
    seg_pts.reserve(4096u);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible) continue;

        const keel::f64 yLo = s.rightYAxis ? st.y2Lo : st.yLo;
        const keel::f64 yHi = s.rightYAxis ? st.y2Hi : st.yHi;
        const bool yLog = s.rightYAxis ? ax.y2Log : ax.yLog;
        const bool y_rev = s.rightYAxis ? false : ax.yReverse;
        const Color line_col = AdaptNeutralInkForSurface(WithPlotAlpha(s.color), fig_bg);
        const keel::f32 lw = keel::max(0.8f, s.lineWidth);

        auto mapPt = [&](keel::f64 x, keel::f64 y) -> Vec2 {
            return Vec2(
                TickEngine::DataToScreenX(x, st.xLo, st.xHi, ax.xLog, ax.xReverse, pr),
                TickEngine::DataToScreenY(y, yLo, yHi, yLog, y_rev, pr)
            );
        };

        switch (s.kind) {
        case ChartKind::ConstantLine: {
            const bool useYSlice = s.x.empty() && !s.y.empty();
            if (s.x.empty() && !useYSlice) break;
            const bool is_y = useYSlice || (!s.aux1.empty() && (s.aux1[0u] > 0.5));
            const keel::f64 val = useYSlice ? s.y[0u] : s.x[0u];
            const Color raw_lbl_col = (s.faceMode == ColorMode::Fixed)
                ? WithPlotAlpha(s.faceColor)
                : WithPlotAlpha(s.color);
            const Color lbl_col = AdaptNeutralInkForSurface(raw_lbl_col, fig_bg);
            const keel::f32 cl_fs = keel::clamp(s.fontSize > 0.0f ? s.fontSize * 1.05f : 10.5f, 9.0f, 15.0f);
            const FontStyle cl_style = (s.fontBold && s.fontItalic)
                ? FontStyle::BoldItalic
                : (s.fontBold ? FontStyle::Bold : (s.fontItalic ? FontStyle::Italic : FontStyle::Regular));
            const keel::f32 box_h = cl_fs * 1.3f;
            if (is_y) {
                const keel::f32 sy = TickEngine::DataToScreenY(val, yLo, yHi, yLog, y_rev, pr);
                MarkerPainter::DrawStyledSegment(canvas, Vec2(pr.x, sy), Vec2(pr.Right(), sy), s.lineStyle, line_col, lw);
                if (!s.label.empty()) {
                    keel::f32 box_x = pr.x + 6.0f;
                    keel::f32 box_w = keel::max(12.0f, pr.w - 12.0f);
                    keel::f32 align_x = 1.0f;
                    if (s.halign == 0u) {
                        align_x = 0.0f;
                    } else if (s.halign == 1u) {
                        box_x = pr.x;
                        box_w = pr.w;
                        align_x = 0.5f;
                    } else {
                        box_x = pr.x;
                        box_w = keel::max(12.0f, pr.w - 6.0f);
                        align_x = 1.0f;
                    }
                    keel::f32 ly = sy - box_h - 1.0f;
                    if (s.valign == 1u) {
                        ly = sy - box_h * 0.5f;
                    } else if (s.valign == 2u) {
                        ly = sy + 2.0f;
                    } else if (ly < pr.y + 1.0f) {
                        ly = sy + 2.0f;
                    }
                    canvas.DrawTextBoxStyled(s.label, Rect(box_x, ly, box_w, box_h), cl_fs, lbl_col, cl_style, align_x, 0.5f);
                }
            } else {
                const keel::f32 sx = TickEngine::DataToScreenX(val, st.xLo, st.xHi, ax.xLog, ax.xReverse, pr);
                MarkerPainter::DrawStyledSegment(canvas, Vec2(sx, pr.y), Vec2(sx, pr.Bottom()), s.lineStyle, line_col, lw);
                if (!s.label.empty()) {
                    const keel::f32 tw = canvas.MeasureTextStyled(s.label, cl_fs, cl_style).x;
                    keel::f32 ly = pr.y + 4.0f;
                    if (s.valign == 1u) ly = pr.Center().y - box_h * 0.5f;
                    else if (s.valign == 2u) ly = pr.Bottom() - box_h - 4.0f;
                    keel::f32 lx = sx + 5.0f;
                    if (s.halign == 0u) lx = sx - tw - 6.0f;
                    else if (s.halign == 1u) lx = sx - tw * 0.5f;
                    canvas.DrawTextBoxStyled(s.label, Rect(lx, ly, tw + 4.0f, box_h), cl_fs, lbl_col, cl_style, 0.0f, 0.5f);
                }
            }
            break;
        }
        case ChartKind::Line: {
            if (s.is3D) break;
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;

            if (s.lineStyle != LineStyle::None && n >= 2u) {
                seg_pts.clear();
                for (keel::usize i = 0u; i < n; ++i) {
                    const keel::f64 xv = s.x[i];
                    const keel::f64 yv = s.y[i];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv) ||
                        (ax.xLog && xv <= 0.0) || (yLog && yv <= 0.0)) {
                        if (seg_pts.size() >= 2u) {
                            MarkerPainter::DrawStyledPolyline(canvas, seg_pts, s.lineStyle, line_col, lw);
                        }
                        seg_pts.clear();
                        continue;
                    }
                    seg_pts.push_back(mapPt(xv, yv));
                }
                if (seg_pts.size() >= 2u) {
                    MarkerPainter::DrawStyledPolyline(canvas, seg_pts, s.lineStyle, line_col, lw);
                }
            } else if (n == 1u && s.marker.empty() && keel::is_finite(s.x[0u]) && keel::is_finite(s.y[0u])) {
                const Vec2 p = mapPt(s.x[0u], s.y[0u]);
                canvas.DrawRoundRect(Rect(p.x - 2.0f, p.y - 2.0f, 4.0f, 4.0f), 2.0f, line_col);
            }

            if (!s.marker.empty()) {
                Color me{}, mf{};
                bool de = false, df = false;
                resolveMarkerColors(s, fig_bg, me, de, mf, df);
                const keel::f32 mr = keel::clamp(s.markerSize * 0.55f, 0.8f, 64.0f);
                const keel::usize stride = (s.isPreDecimated && n > 1200u) ? (n / 600u) : 1u;
                for (keel::usize i = 0u; i < n; i += stride) {
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) continue;
                    MarkerPainter::DrawMarker(canvas, mapPt(s.x[i], s.y[i]), s.marker, mr, me, de, mf, df, lw);
                }
            }
            break;
        }
        case ChartKind::Stairs: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            seg_pts.clear();
            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) {
                    if (seg_pts.size() >= 2u) {
                        MarkerPainter::DrawStyledPolyline(canvas, seg_pts, s.lineStyle, line_col, lw);
                    }
                    seg_pts.clear();
                    continue;
                }
                const Vec2 cur = mapPt(s.x[i], s.y[i]);
                if (!seg_pts.empty()) {
                    const Vec2 prev = seg_pts.back();
                    seg_pts.push_back(Vec2(cur.x, prev.y));
                }
                seg_pts.push_back(cur);
            }
            if (seg_pts.size() >= 2u) {
                MarkerPainter::DrawStyledPolyline(canvas, seg_pts, s.lineStyle, line_col, lw);
            }
            if (!s.marker.empty()) {
                Color me{}, mf{};
                bool de = false, df = false;
                resolveMarkerColors(s, fig_bg, me, de, mf, df);
                const keel::f32 mr = keel::clamp(s.markerSize * 0.55f, 0.8f, 64.0f);
                for (keel::usize i = 0u; i < n; ++i) {
                    if (keel::is_finite(s.x[i]) && keel::is_finite(s.y[i])) {
                        MarkerPainter::DrawMarker(canvas, mapPt(s.x[i], s.y[i]), s.marker, mr, me, de, mf, df, lw);
                    }
                }
            }
            break;
        }
        case ChartKind::Stem: {
            if (s.is3D) break;
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            const keel::f32 base_y = TickEngine::DataToScreenY(
                yLog ? keel::max(yLo, s.baseValue > 0.0 ? s.baseValue : yLo) : s.baseValue,
                yLo, yHi, yLog, y_rev, pr
            );
            canvas.DrawLine(Vec2(pr.x, base_y), Vec2(pr.Right(), base_y), ResolveFigureInk(fig_bg).WithAlpha(165u), 1.0f);

            Color me{}, mf{};
            bool de = false, df = false;
            resolveMarkerColors(s, fig_bg, me, de, mf, df);
            const keel::f32 mr = keel::clamp(s.markerSize * 0.55f, 0.8f, 64.0f);

            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) continue;
                const Vec2 pt = mapPt(s.x[i], s.y[i]);
                MarkerPainter::DrawStyledSegment(canvas, Vec2(pt.x, base_y), pt, s.lineStyle, line_col, lw);
                if (!s.marker.empty()) {
                    MarkerPainter::DrawMarker(canvas, pt, s.marker, mr, me, de, mf, df, lw);
                }
            }
            break;
        }
        case ChartKind::Area: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n < 2u) break;
            const keel::f32 base_y = TickEngine::DataToScreenY(
                yLog ? keel::max(yLo, s.baseValue > 0.0 ? s.baseValue : yLo) : s.baseValue,
                yLo, yHi, yLog, y_rev, pr
            );
            const keel::u8 alpha = keel::as<keel::u8>(keel::clamp(s.faceAlpha, 0.0f, 1.0f) * 210.0f);
            const Color fill_col = WithPlotAlpha(s.faceColor, alpha);

            VectorPath poly;
            seg_pts.clear();
            auto flushArea = [&]() {
                if (seg_pts.size() < 2u) { seg_pts.clear(); return; }
                poly.Clear();
                poly.MoveTo(Vec2(seg_pts[0u].x, base_y));
                for (keel::usize k = 0u; k < seg_pts.size(); ++k) {
                    poly.LineTo(seg_pts[k]);
                }
                poly.LineTo(Vec2(seg_pts.back().x, base_y));
                poly.Close();
                PathPaint pp{};
                pp.fillColor = fill_col;
                pp.renderFill = (s.faceMode != ColorMode::None);
                canvas.DrawPath(poly, pp);
                if (s.edgeMode != ColorMode::None && s.lineStyle != LineStyle::None) {
                    MarkerPainter::DrawStyledPolyline(canvas, seg_pts, s.lineStyle, WithPlotAlpha(s.edgeColor), lw);
                }
                seg_pts.clear();
            };

            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) {
                    flushArea();
                    continue;
                }
                seg_pts.push_back(mapPt(s.x[i], s.y[i]));
            }
            flushArea();
            break;
        }
        case ChartKind::ErrorBar: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            const keel::f32 cap_half = 4.0f;
            seg_pts.clear();
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 xv = s.x[i];
                const keel::f64 yv = s.y[i];
                if (!keel::is_finite(xv) || !keel::is_finite(yv)) {
                    if (seg_pts.size() >= 2u && s.lineStyle != LineStyle::None) {
                        MarkerPainter::DrawStyledPolyline(canvas, seg_pts, s.lineStyle, line_col, lw);
                    }
                    seg_pts.clear();
                    continue;
                }
                const Vec2 pc = mapPt(xv, yv);
                seg_pts.push_back(pc);

                const keel::f64 en = (i < s.aux1.size() && keel::is_finite(s.aux1[i])) ? s.aux1[i] : 0.0;
                const keel::f64 ep = (i < s.aux2.size() && keel::is_finite(s.aux2[i])) ? s.aux2[i] : 0.0;
                const keel::f32 y_bot = TickEngine::DataToScreenY(yv - en, yLo, yHi, yLog, y_rev, pr);
                const keel::f32 y_top = TickEngine::DataToScreenY(yv + ep, yLo, yHi, yLog, y_rev, pr);
                canvas.DrawLine(Vec2(pc.x, y_bot), Vec2(pc.x, y_top), line_col, lw);
                canvas.DrawLine(Vec2(pc.x - cap_half, y_bot), Vec2(pc.x + cap_half, y_bot), line_col, lw);
                canvas.DrawLine(Vec2(pc.x - cap_half, y_top), Vec2(pc.x + cap_half, y_top), line_col, lw);
            }
            if (seg_pts.size() >= 2u && s.lineStyle != LineStyle::None) {
                MarkerPainter::DrawStyledPolyline(canvas, seg_pts, s.lineStyle, line_col, lw);
            }
            if (!s.marker.empty()) {
                Color me{}, mf{};
                bool de = false, df = false;
                resolveMarkerColors(s, fig_bg, me, de, mf, df);
                const keel::f32 mr = keel::clamp(s.markerSize * 0.55f, 0.8f, 64.0f);
                for (keel::usize i = 0u; i < n; ++i) {
                    if (keel::is_finite(s.x[i]) && keel::is_finite(s.y[i])) {
                        MarkerPainter::DrawMarker(canvas, mapPt(s.x[i], s.y[i]), s.marker, mr, me, de, mf, df, lw);
                    }
                }
            }
            break;
        }
        default:
            break;
        }
    }

    canvas.PopClip();
}

void Cartesian2DRenderer::DrawTextAtScreenPoint(
    ICanvas& canvas,
    const SeriesSceneView& s,
    Vec2 pt,
    Rect clipRect
) {
    if (s.label.empty() || !keel::is_finite(pt.x) || !keel::is_finite(pt.y)) return;

    keel::SmallArray<keel::StringRef, 8> lines;
    keel::usize line_start = 0u;
    for (keel::usize k = 0u; k <= s.label.size(); ++k) {
        if (k == s.label.size() || s.label[k] == '\n') {
            keel::usize line_end = k;
            if (line_end > line_start && s.label[line_end - 1u] == '\r') {
                --line_end;
            }
            lines.push_back(s.label.substr(line_start, line_end - line_start));
            line_start = k + 1u;
        }
    }
    if (lines.empty()) return;

    const keel::f32 tfs = keel::clamp(s.fontSize * 1.1f, 7.0f, 48.0f);
    const FontStyle fstyle = (s.fontBold && s.fontItalic)
        ? FontStyle::BoldItalic
        : (s.fontBold ? FontStyle::Bold : (s.fontItalic ? FontStyle::Italic : FontStyle::Regular));
    const keel::f32 line_h = keel::max(tfs * 1.2f, canvas.GetLineHeight(tfs));
    keel::f32 max_w = 0.0f;
    for (keel::usize k = 0u; k < lines.size(); ++k) {
        max_w = keel::max(max_w, canvas.MeasureTextStyled(lines[k], tfs, fstyle).x);
    }
    const keel::f32 text_w = keel::max(max_w, 1.0f);
    const keel::f32 total_h = line_h * keel::as<keel::f32>(lines.size());

    keel::f32 align_x = 0.0f;
    keel::f32 tx = pt.x;
    if (s.halign == 1u) {
        tx -= text_w * 0.5f;
        align_x = 0.5f;
    } else if (s.halign == 2u) {
        tx -= text_w;
        align_x = 1.0f;
    }

    keel::f32 ty = pt.y - total_h * 0.5f;
    if (s.valign == 0u || s.valign == 1u) {
        ty = pt.y;
    } else if (s.valign == 3u) {
        ty = pt.y - total_h + line_h * 0.2f;
    } else if (s.valign == 4u) {
        ty = pt.y - total_h;
    }

    if (s.textClip) {
        canvas.PushClip(clipRect);
    }

    const bool is_rot = keel::abs(s.textRotation) > 0.5f;
    const keel::f32 rad = keel::deg_to_rad(-s.textRotation);
    const keel::f32 ca = keel::cos(rad);
    const keel::f32 sa = keel::sin(rad);

    if (s.textBox) {
        const keel::f32 pad = keel::clamp(s.textMargin, 0.0f, 24.0f);
        const Color bg_fill = (s.faceMode != ColorMode::None)
            ? WithPlotAlpha(s.faceColor, keel::as<keel::u8>(keel::clamp(s.faceAlpha, 0.0f, 1.0f) * 255.0f))
            : Color(0u, 0u, 0u, 0u);
        const Color bg_edge = (s.edgeMode != ColorMode::None && s.lineStyle != LineStyle::None)
            ? WithPlotAlpha(s.edgeColor)
            : Color(0u, 0u, 0u, 0u);
        const keel::f32 bg_sw = (bg_edge.a > 0u) ? keel::max(0.75f, s.lineWidth) : 0.0f;
        if (bg_fill.a > 0u || bg_edge.a > 0u) {
            if (!is_rot) {
                canvas.DrawRoundRect(
                    Rect(tx - pad, ty - pad, text_w + pad * 2.0f, total_h + pad * 2.0f),
                    0.0f,
                    bg_fill,
                    bg_edge,
                    bg_sw
                );
            } else {
                const keel::f32 lx0 = (tx - pad) - pt.x;
                const keel::f32 lx1 = (tx + text_w + pad) - pt.x;
                const keel::f32 ly0 = (ty - pad) - pt.y;
                const keel::f32 ly1 = (ty + total_h + pad) - pt.y;
                auto rotPt = [&](keel::f32 lx, keel::f32 ly) noexcept {
                    return Vec2(pt.x + lx * ca - ly * sa, pt.y + lx * sa + ly * ca);
                };
                VectorPath bg_poly;
                bg_poly.MoveTo(rotPt(lx0, ly0));
                bg_poly.LineTo(rotPt(lx1, ly0));
                bg_poly.LineTo(rotPt(lx1, ly1));
                bg_poly.LineTo(rotPt(lx0, ly1));
                bg_poly.Close();
                PathPaint pp{};
                pp.fillColor = bg_fill;
                pp.strokeColor = bg_edge;
                pp.strokeWidthPx = bg_sw;
                pp.renderFill = (bg_fill.a > 0u);
                pp.renderStroke = (bg_edge.a > 0u);
                canvas.DrawPath(bg_poly, pp);
            }
        }
    }

    const Color tcol = WithPlotAlpha(s.color);
    if (is_rot) {
        for (keel::usize k = 0u; k < lines.size(); ++k) {
            const keel::f32 lw_px = canvas.MeasureTextStyled(lines[k], tfs, fstyle).x;
            keel::f32 lx = 0.0f;
            if (s.halign == 1u) lx = -lw_px * 0.5f;
            else if (s.halign == 2u) lx = -lw_px;
            const keel::f32 ly = (ty - pt.y) + (keel::as<keel::f32>(k) + 0.8f) * line_h;
            const Vec2 rpos(pt.x + lx * ca - ly * sa, pt.y + lx * sa + ly * ca);
            canvas.DrawTextStyled(lines[k], rpos, tfs, tcol, fstyle, -s.textRotation);
        }
    } else {
        for (keel::usize k = 0u; k < lines.size(); ++k) {
            canvas.DrawTextBoxStyled(
                lines[k],
                Rect(tx - align_x * 2.0f, ty + keel::as<keel::f32>(k) * line_h, text_w + 2.0f, line_h),
                tfs,
                tcol,
                fstyle,
                align_x,
                0.5f
            );
        }
    }

    if (s.textClip) {
        canvas.PopClip();
    }
}

void Cartesian2DRenderer::DrawTextSeries(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    Color figBg
) {
    const Rect pr = box.plotRect;
    if (pr.w <= 1.0f || pr.h <= 1.0f || ax.is3D) return;

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible || s.kind != ChartKind::Text) continue;
        if (s.x.empty() || s.y.empty() || s.label.empty()) continue;

        const keel::f64 yLo = s.rightYAxis ? st.y2Lo : st.yLo;
        const keel::f64 yHi = s.rightYAxis ? st.y2Hi : st.yHi;
        const bool yLog = s.rightYAxis ? ax.y2Log : ax.yLog;
        const bool y_rev = s.rightYAxis ? false : ax.yReverse;
        const Vec2 pt(
            TickEngine::DataToScreenX(s.x[0u], st.xLo, st.xHi, ax.xLog, ax.xReverse, pr),
            TickEngine::DataToScreenY(s.y[0u], yLo, yHi, yLog, y_rev, pr)
        );
        SeriesSceneView adapted = s;
        adapted.color = AdaptNeutralInkForSurface(s.color, figBg);
        DrawTextAtScreenPoint(canvas, adapted, pt, pr);
    }
}

void Cartesian2DRenderer::DrawAxesBorderAndTitles(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    bool is_active_axes,
    Color fig_bg,
    Color active_accent
) {
    const Rect pr = box.plotRect;
    const Color fg = ResolveFigureInk(fig_bg);
    const keel::f32 base_fs = keel::clamp(ax.fontSize * 1.05f, 9.5f, 15.0f);
    const keel::f32 lbl_fs = base_fs * 1.1f;
    const keel::f32 title_fs = base_fs * 1.2f;

    const keel::f32 title_span_w = keel::max(pr.w + 40.0f, box.outerRect.w + 24.0f);
    const keel::f32 title_x = pr.Center().x - title_span_w * 0.5f;

    if (!ax.visible) {
        if (ax.titleVisible && !ax.title.empty() && !ax.subtitle.empty()) {
            canvas.DrawTextBoxStyled(
                ax.title,
                Rect(title_x, pr.y - title_fs * 2.35f, title_span_w, title_fs * 1.25f),
                title_fs, fg, FontStyle::Bold, 0.5f, 0.5f
            );
            canvas.DrawTextBox(
                ax.subtitle,
                Rect(title_x, pr.y - title_fs * 1.15f, title_span_w, base_fs * 1.2f),
                base_fs, fg, 0.5f, 0.5f
            );
        } else if (ax.titleVisible && !ax.title.empty()) {
            canvas.DrawTextBoxStyled(
                ax.title,
                Rect(title_x, pr.y - title_fs * 1.45f, title_span_w, title_fs * 1.3f),
                title_fs, fg, FontStyle::Bold, 0.5f, 0.5f
            );
        }
        return;
    }

    const Color border_col = is_active_axes
        ? active_accent.WithAlpha(220u)
        : fg;
    const keel::f32 bw = keel::max(1.0f, ax.lineWidth);

    // Bottom & Left axis spines (always drawn) + Top & Right if boxOn or yyaxis
    canvas.DrawLine(Vec2(pr.x, pr.Bottom()), Vec2(pr.Right(), pr.Bottom()), fg, bw);
    const Color y_left_col = (ax.yyEnabled && ax.hasYLeftColor) ? WithPlotAlpha(ax.yLeftColor) : fg;
    canvas.DrawLine(Vec2(pr.x, pr.y), Vec2(pr.x, pr.Bottom()), y_left_col, bw);
    if (ax.boxOn) {
        canvas.DrawLine(Vec2(pr.x, pr.y), Vec2(pr.Right(), pr.y), border_col, bw);
    }
    if (ax.yyEnabled) {
        const Color y_right_col = ax.hasYRightColor ? WithPlotAlpha(ax.yRightColor) : Color(217u, 83u, 25u, 255u);
        canvas.DrawLine(Vec2(pr.Right(), pr.y), Vec2(pr.Right(), pr.Bottom()), y_right_col, bw);
    } else if (ax.boxOn) {
        canvas.DrawLine(Vec2(pr.Right(), pr.y), Vec2(pr.Right(), pr.Bottom()), border_col, bw);
    }

    // Title & Subtitle
    if (ax.titleVisible && !ax.title.empty() && !ax.subtitle.empty()) {
        canvas.DrawTextBoxStyled(
            ax.title,
            Rect(title_x, pr.y - title_fs * 2.35f, title_span_w, title_fs * 1.25f),
            title_fs, fg, FontStyle::Bold, 0.5f, 0.5f
        );
        canvas.DrawTextBox(
            ax.subtitle,
            Rect(title_x, pr.y - title_fs * 1.15f, title_span_w, base_fs * 1.2f),
            base_fs, fg, 0.5f, 0.5f
        );
    } else if (ax.titleVisible && !ax.title.empty()) {
        canvas.DrawTextBoxStyled(
            ax.title,
            Rect(title_x, pr.y - title_fs * 1.45f, title_span_w, title_fs * 1.3f),
            title_fs, fg, FontStyle::Bold, 0.5f, 0.5f
        );
    }

    // XLabel
    if (ax.xLabelVisible && !ax.xLabel.empty()) {
        canvas.DrawTextBox(
            ax.xLabel,
            Rect(pr.x, pr.Bottom() + base_fs + 8.0f, pr.w, lbl_fs * 1.35f),
            lbl_fs, fg, 0.5f, 0.5f
        );
    }

    // YLabel (rotated -90 deg), offset dynamically past measured Y tick labels
    if (ax.yLabelVisible && !ax.yLabel.empty()) {
        const ComputedAxisTicks yt = ax.yLog
            ? TickEngine::ComputeLog10(st.yLo, st.yHi, pr.h, ax.yTicks, ax.yTickLabels)
            : TickEngine::ComputeLinear(st.yLo, st.yHi, pr.h, false, ax.yTicks, ax.yTickLabels);
        keel::f32 max_ytick_w = 24.0f;
        for (keel::usize i = 0u; i < yt.majorLabels.size(); ++i) {
            max_ytick_w = keel::max(max_ytick_w, canvas.MeasureText(yt.majorLabels[i], base_fs).x);
        }
        const keel::f32 tw = canvas.MeasureText(ax.yLabel, lbl_fs).x;
        canvas.DrawTextStyled(
            ax.yLabel,
            Vec2(keel::max(10.0f, pr.x - max_ytick_w - 16.0f), pr.Center().y + tw * 0.5f),
            lbl_fs, y_left_col, FontStyle::Regular, -90.0f
        );
    }

    // Right YLabel (`yyaxis right`)
    if (ax.yyEnabled && ax.y2LabelVisible && !ax.yLabel2.empty()) {
        const ComputedAxisTicks y2t = ax.y2Log
            ? TickEngine::ComputeLog10(st.y2Lo, st.y2Hi, pr.h)
            : TickEngine::ComputeLinear(st.y2Lo, st.y2Hi, pr.h, false);
        keel::f32 max_y2tick_w = 24.0f;
        for (keel::usize i = 0u; i < y2t.majorLabels.size(); ++i) {
            max_y2tick_w = keel::max(max_y2tick_w, canvas.MeasureText(y2t.majorLabels[i], base_fs).x);
        }
        const Color y_right_col = ax.hasYRightColor ? WithPlotAlpha(ax.yRightColor) : Color(217u, 83u, 25u, 255u);
        const keel::f32 tw = canvas.MeasureText(ax.yLabel2, lbl_fs).x;
        canvas.DrawTextStyled(
            ax.yLabel2,
            Vec2(pr.Right() + max_y2tick_w + 16.0f, pr.Center().y - tw * 0.5f),
            lbl_fs, y_right_col, FontStyle::Regular, 90.0f
        );
    }
}

} // namespace guikit::plot

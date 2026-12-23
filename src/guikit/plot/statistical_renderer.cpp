#include "guikit/plot/statistical_renderer.hpp"

#include "keel/math.h"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/tick_engine.hpp"

namespace guikit::plot {

namespace {

[[nodiscard]] Color resolveBarFill(const SeriesSceneView& s, keel::u8 default_alpha = 235u) noexcept {
    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    if (s.faceMode == ColorMode::None || alpha == 0u) {
        return Color(0u, 0u, 0u, 0u);
    }
    const Color rgb = (s.faceMode == ColorMode::Fixed) ? s.faceColor : s.color;
    return WithPlotAlpha(rgb, (s.faceAlpha < 0.999f) ? alpha : default_alpha);
}

[[nodiscard]] Color resolveBarStroke(const SeriesSceneView& s, Color fig_bg) noexcept {
    if (s.edgeMode == ColorMode::None || s.lineStyle == LineStyle::None) {
        return Color(0u, 0u, 0u, 0u);
    }
    if (s.edgeMode == ColorMode::Fixed) {
        return WithPlotAlpha(s.edgeColor, 235u);
    }
    return ResolveFigureInk(fig_bg).WithAlpha(225u);
}

[[nodiscard]] keel::f64 computeMinAdjacentSpacing(keel::ArrayRef<keel::f64> xs) noexcept {
    if (xs.size() < 2u) return 1.0;
    keel::f64 min_dx = keel::Limits<keel::f64>::infinity();
    for (keel::usize i = 1u; i < xs.size(); ++i) {
        const keel::f64 d = keel::abs(xs[i] - xs[i - 1u]);
        if (keel::is_finite(d) && d > 1e-12) {
            min_dx = keel::min(min_dx, d);
        }
    }
    return keel::is_finite(min_dx) ? min_dx : 1.0;
}

} // namespace

void StatisticalRenderer::DrawStatisticalSeries(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    Color fig_bg
) {
    const Rect pr = box.plotRect;
    if (pr.w <= 2.0f || pr.h <= 2.0f) return;
    const Color baseline_col = ResolveFigureInk(fig_bg).WithAlpha(180u);

    canvas.PushClip(pr);

    // Count unstacked vertical & horizontal Bar peers so grouped `bar(Y)` auto-clusters cleanly
    keel::usize grouped_v_count = 0u;
    keel::usize grouped_h_count = 0u;
    for (keel::usize i = 0u; i < ax.series.size(); ++i) {
        const SeriesSceneView& s = ax.series[i];
        if (!s.visible || s.kind != ChartKind::Bar || s.barStacked) continue;
        if (s.barHorizontal) ++grouped_h_count;
        else ++grouped_v_count;
    }

    keel::usize grouped_v_idx = 0u;
    keel::usize grouped_h_idx = 0u;
    bool drew_v_baseline = false;
    bool drew_h_baseline = false;
    keel::Array<keel::f64> stacked_pos_accum;
    keel::Array<keel::f64> stacked_neg_accum;

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible) continue;

        const bool ry = s.rightYAxis && ax.yyEnabled;
        const keel::f64 yLo = ry ? state.y2Lo : state.yLo;
        const keel::f64 yHi = ry ? state.y2Hi : state.yHi;
        const bool yLog = ry ? ax.y2Log : ax.yLog;

        switch (s.kind) {
        case ChartKind::Bar: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;

            const Color fill_col = resolveBarFill(s, 240u);
            const Color stroke_col = resolveBarStroke(s, fig_bg);
            const keel::f32 sw = (stroke_col.a > 0u) ? keel::max(0.75f, s.lineWidth) : 0.0f;

            const keel::f64 min_step = computeMinAdjacentSpacing(s.x);
            const keel::f64 bw_frac = keel::clamp(s.barWidth, 0.05, 1.0);

            if (!s.barHorizontal) {
                keel::usize peer_cnt = 1u;
                keel::usize peer_idx = 0u;
                if (!s.barStacked) {
                    peer_cnt = keel::max<keel::usize>(1u, grouped_v_count);
                    peer_idx = grouped_v_idx++;
                }

                const keel::f64 group_span = min_step * (peer_cnt > 1u ? 0.82 : bw_frac);
                const keel::f64 slot_step = group_span / keel::as<keel::f64>(peer_cnt);
                const keel::f64 bar_w_data = (peer_cnt > 1u) ? (slot_step * bw_frac) : group_span;

                if (s.barStacked && stacked_pos_accum.size() < n) {
                    stacked_pos_accum.resize(n, s.baseValue);
                    stacked_neg_accum.resize(n, s.baseValue);
                }

                for (keel::usize k = 0u; k < n; ++k) {
                    const keel::f64 xv = s.x[k];
                    const keel::f64 yv = s.y[k];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;

                    keel::f64 cx_data = xv;
                    if (k < s.aux2.size() && keel::is_finite(s.aux2[k])) {
                        cx_data += s.aux2[k];
                    } else if (peer_cnt > 1u) {
                        cx_data += (keel::as<keel::f64>(peer_idx) - 0.5 * keel::as<keel::f64>(peer_cnt - 1u)) * slot_step;
                    }

                    keel::f64 y0_data = s.baseValue;
                    keel::f64 y1_data = yv;
                    if (s.barStacked) {
                        if (k < s.aux1.size() && keel::is_finite(s.aux1[k])) {
                            y0_data = s.aux1[k];
                            y1_data = y0_data + yv;
                        } else if (yv >= 0.0) {
                            y0_data = stacked_pos_accum[k];
                            y1_data = y0_data + yv;
                            stacked_pos_accum[k] = y1_data;
                        } else {
                            y0_data = stacked_neg_accum[k];
                            y1_data = y0_data + yv;
                            stacked_neg_accum[k] = y1_data;
                        }
                    }

                    if (yLog && y0_data <= 0.0) {
                        y0_data = keel::max(1e-12, yLo);
                    }
                    const keel::f32 sx0 = TickEngine::DataToScreenX(cx_data - 0.5 * bar_w_data, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                    const keel::f32 sx1 = TickEngine::DataToScreenX(cx_data + 0.5 * bar_w_data, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                    const keel::f32 sy0 = TickEngine::DataToScreenY(y0_data, yLo, yHi, yLog, ax.yReverse, pr);
                    const keel::f32 sy1 = TickEngine::DataToScreenY(y1_data, yLo, yHi, yLog, ax.yReverse, pr);
                    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) {
                        continue;
                    }
                    const keel::f32 rx = keel::min(sx0, sx1);
                    const keel::f32 ry_px = keel::min(sy0, sy1);
                    const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                    const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));
                    canvas.DrawRoundRect(Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
                }

                if (!drew_v_baseline && !yLog) {
                    const keel::f32 by = TickEngine::DataToScreenY(s.baseValue, yLo, yHi, false, ax.yReverse, pr);
                    if (keel::is_finite(by) && by >= pr.y && by <= pr.Bottom()) {
                        canvas.DrawLine({pr.x, by}, {pr.Right(), by}, baseline_col, 1.0f);
                        drew_v_baseline = true;
                    }
                }
            } else {
                // Horizontal bar (`barh`)
                keel::usize peer_cnt = 1u;
                keel::usize peer_idx = 0u;
                if (!s.barStacked) {
                    peer_cnt = keel::max<keel::usize>(1u, grouped_h_count);
                    peer_idx = grouped_h_idx++;
                }

                const keel::f64 group_span = min_step * (peer_cnt > 1u ? 0.82 : bw_frac);
                const keel::f64 slot_step = group_span / keel::as<keel::f64>(peer_cnt);
                const keel::f64 bar_h_data = (peer_cnt > 1u) ? (slot_step * bw_frac) : group_span;

                if (s.barStacked && stacked_pos_accum.size() < n) {
                    stacked_pos_accum.resize(n, s.baseValue);
                    stacked_neg_accum.resize(n, s.baseValue);
                }

                for (keel::usize k = 0u; k < n; ++k) {
                    const keel::f64 y_cat = s.x[k];
                    const keel::f64 x_len = s.y[k];
                    if (!keel::is_finite(y_cat) || !keel::is_finite(x_len)) continue;

                    keel::f64 cy_data = y_cat;
                    if (peer_cnt > 1u) {
                        cy_data += (keel::as<keel::f64>(peer_idx) - 0.5 * keel::as<keel::f64>(peer_cnt - 1u)) * slot_step;
                    }

                    keel::f64 x0_data = s.baseValue;
                    keel::f64 x1_data = x_len;
                    if (s.barStacked) {
                        if (k < s.aux1.size() && keel::is_finite(s.aux1[k])) {
                            x0_data = s.aux1[k];
                            x1_data = x0_data + x_len;
                        } else if (x_len >= 0.0) {
                            x0_data = stacked_pos_accum[k];
                            x1_data = x0_data + x_len;
                            stacked_pos_accum[k] = x1_data;
                        } else {
                            x0_data = stacked_neg_accum[k];
                            x1_data = x0_data + x_len;
                            stacked_neg_accum[k] = x1_data;
                        }
                    }

                    if (ax.xLog && x0_data <= 0.0) {
                        x0_data = keel::max(1e-12, state.xLo);
                    }
                    const keel::f32 sx0 = TickEngine::DataToScreenX(x0_data, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                    const keel::f32 sx1 = TickEngine::DataToScreenX(x1_data, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                    const keel::f32 sy0 = TickEngine::DataToScreenY(cy_data - 0.5 * bar_h_data, yLo, yHi, yLog, ax.yReverse, pr);
                    const keel::f32 sy1 = TickEngine::DataToScreenY(cy_data + 0.5 * bar_h_data, yLo, yHi, yLog, ax.yReverse, pr);
                    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) {
                        continue;
                    }
                    const keel::f32 rx = keel::min(sx0, sx1);
                    const keel::f32 ry_px = keel::min(sy0, sy1);
                    const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                    const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));
                    canvas.DrawRoundRect(Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
                }

                if (!drew_h_baseline && !ax.xLog) {
                    const keel::f32 bx = TickEngine::DataToScreenX(s.baseValue, state.xLo, state.xHi, false, ax.xReverse, pr);
                    if (keel::is_finite(bx) && bx >= pr.x && bx <= pr.Right()) {
                        canvas.DrawLine({bx, pr.y}, {bx, pr.Bottom()}, baseline_col, 1.0f);
                        drew_h_baseline = true;
                    }
                }
            }
            break;
        }

        case ChartKind::Histogram: {
            const keel::usize nbins = s.y.size();
            const keel::ArrayRef<keel::f64> edges = !s.aux1.empty() ? s.aux1 : s.x;
            if (nbins == 0u || edges.size() < nbins + 1u) break;

            const keel::u8 def_alpha = (s.faceAlpha < 0.999f)
                ? keel::as<keel::u8>(keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255)))
                : 165u;
            const Color fill_col = (s.faceMode == ColorMode::None)
                ? Color(0u, 0u, 0u, 0u)
                : WithPlotAlpha((s.faceMode == ColorMode::Fixed) ? s.faceColor : s.color, def_alpha);
            const Color stroke_col = resolveBarStroke(s, fig_bg);
            const keel::f32 sw = (stroke_col.a > 0u) ? keel::max(0.75f, s.lineWidth) : 0.0f;

            const keel::f64 base_y = yLog ? keel::max(1e-12, yLo) : 0.0;
            const keel::f32 sy_base = TickEngine::DataToScreenY(base_y, yLo, yHi, yLog, ax.yReverse, pr);

            for (keel::usize b = 0u; b < nbins; ++b) {
                const keel::f64 e0 = edges[b];
                const keel::f64 e1 = edges[b + 1u];
                const keel::f64 cnt = s.y[b];
                if (!keel::is_finite(e0) || !keel::is_finite(e1) || !keel::is_finite(cnt)) continue;
                if (yLog && cnt <= 0.0) continue;

                const keel::f32 sx0 = TickEngine::DataToScreenX(e0, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sx1 = TickEngine::DataToScreenX(e1, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sy1 = TickEngine::DataToScreenY(cnt, yLo, yHi, yLog, ax.yReverse, pr);
                if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy1)) continue;

                const keel::f32 rx = keel::min(sx0, sx1);
                const keel::f32 ry_px = keel::min(sy_base, sy1);
                const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                const keel::f32 rh = keel::max(0.5f, keel::abs(sy1 - sy_base));
                canvas.DrawRoundRect(Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
            }
            break;
        }

        case ChartKind::Histogram2: {
            if (s.is3D) break; // 3D `bar3` mode handled in Surface3DRenderer
            const keel::usize nbx = keel::as<keel::usize>(s.gridRows);
            const keel::usize nby = keel::as<keel::usize>(s.gridCols);
            if (nbx == 0u || nby == 0u || s.aux1.size() < nbx + 1u || s.aux2.size() < nby + 1u || s.z.size() < nbx * nby) {
                break;
            }

            const keel::f64 clo = ax.cLo;
            const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (s.cMax > s.cMin ? s.cMax : (clo + 1.0));
            const Color stroke_col = (s.edgeMode == ColorMode::None)
                ? Color(0u, 0u, 0u, 0u)
                : ResolveFigureSubtleStroke(fig_bg, 70u);

            for (keel::usize r = 0u; r < nbx; ++r) {
                const keel::f64 xe0 = s.aux1[r];
                const keel::f64 xe1 = s.aux1[r + 1u];
                const keel::f32 sx0 = TickEngine::DataToScreenX(xe0, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sx1 = TickEngine::DataToScreenX(xe1, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                if (!keel::is_finite(sx0) || !keel::is_finite(sx1)) continue;
                const keel::f32 rx = keel::min(sx0, sx1);
                const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));

                for (keel::usize c = 0u; c < nby; ++c) {
                    const keel::f64 val = s.z[r * nby + c];
                    if (!keel::is_finite(val) || val <= 0.0) continue;
                    const keel::f64 ye0 = s.aux2[c];
                    const keel::f64 ye1 = s.aux2[c + 1u];
                    const keel::f32 sy0 = TickEngine::DataToScreenY(ye0, yLo, yHi, yLog, ax.yReverse, pr);
                    const keel::f32 sy1 = TickEngine::DataToScreenY(ye1, yLo, yHi, yLog, ax.yReverse, pr);
                    if (!keel::is_finite(sy0) || !keel::is_finite(sy1)) continue;
                    const keel::f32 ry_px = keel::min(sy0, sy1);
                    const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));

                    const Color fc = SampleColormapLut(ax.colormapLut, val, clo, chi, 235u);
                    canvas.DrawRoundRect(Rect(rx, ry_px, rw, rh), 0.0f, fc, stroke_col, stroke_col.a > 0u ? 0.5f : 0.0f);
                }
            }
            break;
        }

        case ChartKind::BoxChart: {
            if (s.boxes.empty()) break;
            const Color base_rgb = (s.faceMode == ColorMode::Fixed) ? s.faceColor : s.color;
            const Color box_fill = WithPlotAlpha(base_rgb, 75u);
            const Color box_stroke = WithPlotAlpha(base_rgb, 245u);
            const Color whisker_col = ResolveFigureInk(fig_bg).WithAlpha(225u);
            const keel::f32 lw = keel::max(1.1f, s.lineWidth);

            for (keel::usize bi = 0u; bi < s.boxes.size(); ++bi) {
                const BoxSummaryView& b = s.boxes[bi];
                const keel::f64 hw = keel::max(0.05, b.boxWidth * 0.5);
                const keel::f32 sx_mid = TickEngine::DataToScreenX(b.xPos, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sx0 = TickEngine::DataToScreenX(b.xPos - hw, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sx1 = TickEngine::DataToScreenX(b.xPos + hw, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sy_q1 = TickEngine::DataToScreenY(b.q1, yLo, yHi, yLog, ax.yReverse, pr);
                const keel::f32 sy_med = TickEngine::DataToScreenY(b.median, yLo, yHi, yLog, ax.yReverse, pr);
                const keel::f32 sy_q3 = TickEngine::DataToScreenY(b.q3, yLo, yHi, yLog, ax.yReverse, pr);
                const keel::f32 sy_wlo = TickEngine::DataToScreenY(b.whiskerLo, yLo, yHi, yLog, ax.yReverse, pr);
                const keel::f32 sy_whi = TickEngine::DataToScreenY(b.whiskerHi, yLo, yHi, yLog, ax.yReverse, pr);
                if (!keel::is_finite(sx_mid) || !keel::is_finite(sy_q1) || !keel::is_finite(sy_q3)) continue;

                const keel::f32 rx = keel::min(sx0, sx1);
                const keel::f32 rw = keel::max(4.0f, keel::abs(sx1 - sx0));
                const keel::f32 cap_hw = keel::max(3.0f, rw * 0.28f);

                // Whiskers + end caps
                if (keel::is_finite(sy_whi)) {
                    MarkerPainter::DrawStyledSegment(canvas, {sx_mid, sy_q3}, {sx_mid, sy_whi}, LineStyle::Dashed, whisker_col, 1.1f);
                    canvas.DrawLine({sx_mid - cap_hw, sy_whi}, {sx_mid + cap_hw, sy_whi}, whisker_col, 1.25f);
                }
                if (keel::is_finite(sy_wlo)) {
                    MarkerPainter::DrawStyledSegment(canvas, {sx_mid, sy_q1}, {sx_mid, sy_wlo}, LineStyle::Dashed, whisker_col, 1.1f);
                    canvas.DrawLine({sx_mid - cap_hw, sy_wlo}, {sx_mid + cap_hw, sy_wlo}, whisker_col, 1.25f);
                }

                // Interquartile box [Q1, Q3]
                const keel::f32 box_top = keel::min(sy_q1, sy_q3);
                const keel::f32 box_h = keel::max(2.0f, keel::abs(sy_q3 - sy_q1));
                canvas.DrawRoundRect(Rect(rx, box_top, rw, box_h), 1.0f, box_fill, box_stroke, lw);

                // Median bar
                if (keel::is_finite(sy_med)) {
                    canvas.DrawLine({rx, sy_med}, {rx + rw, sy_med}, Color(217u, 83u, 25u, 255u), lw + 0.8f);
                }

                // Outliers
                for (keel::usize oi = 0u; oi < b.outliers.size(); ++oi) {
                    const keel::f32 sy_out = TickEngine::DataToScreenY(b.outliers[oi], yLo, yHi, yLog, ax.yReverse, pr);
                    if (keel::is_finite(sy_out)) {
                        MarkerPainter::DrawMarker(
                            canvas,
                            {sx_mid, sy_out},
                            s.marker.empty() ? keel::StringRef("o") : s.marker,
                            2.8f,
                            box_stroke,
                            true,
                            Color(0u, 0u, 0u, 0u),
                            false,
                            1.15f
                        );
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

} // namespace guikit::plot

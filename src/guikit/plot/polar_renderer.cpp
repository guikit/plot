#include "guikit/plot/polar_renderer.hpp"

#include "keel/format.h"
#include "keel/math.h"
#include "guikit/plot/cartesian_2d_renderer.hpp"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "guikit/text/text_util.hpp"

namespace guikit::plot {

namespace {

// Maps polar data angle `theta_rad` into screen radians (`0` = +X right, clockwise positive on screen Y-down).
[[nodiscard]] keel::f64 polarThetaToScreenRad(const AxesSceneView& ax, keel::f64 theta_rad) noexcept {
    keel::f64 zero_screen = 0.0; // 'right' (East)
    if (ax.thetaZeroLoc == "top") {
        zero_screen = -0.5 * keel::kPi;
    } else if (ax.thetaZeroLoc == "left") {
        zero_screen = keel::kPi;
    } else if (ax.thetaZeroLoc == "bottom") {
        zero_screen = 0.5 * keel::kPi;
    }
    return ax.thetaClockwise ? (zero_screen + theta_rad) : (zero_screen - theta_rad);
}

[[nodiscard]] Vec2 polarToScreen(
    const AxesSceneView& ax,
    keel::f64 theta_rad,
    keel::f64 r_val,
    keel::f64 rLo,
    keel::f64 rHi,
    Vec2 center,
    keel::f32 radius_px
) noexcept {
    const keel::f64 span = keel::max(1e-12, rHi - rLo);
    keel::f64 norm_r = keel::clamp((r_val - rLo) / span, 0.0, 1.35);
    if (ax.yReverse) {
        norm_r = keel::clamp(1.0 - (r_val - rLo) / span, 0.0, 1.35);
    }
    const keel::f64 scr_ang = polarThetaToScreenRad(ax, theta_rad);
    const keel::f32 rr = keel::as<keel::f32>(norm_r) * radius_px;
    return {
        center.x + rr * keel::as<keel::f32>(keel::cos(scr_ang)),
        center.y + rr * keel::as<keel::f32>(keel::sin(scr_ang))
    };
}

void drawCirclePoly(
    ICanvas& canvas,
    Vec2 center,
    keel::f32 radius,
    Color fill,
    Color stroke,
    keel::f32 sw
) {
    if (radius <= 0.5f) return;
    constexpr keel::usize kSegs = 72u;
    VectorPath path;
    path.Reserve(kSegs + 2u, kSegs);
    for (keel::usize i = 0u; i < kSegs; ++i) {
        const keel::f32 a = keel::as<keel::f32>(i) * (6.2831853f / keel::as<keel::f32>(kSegs));
        const Vec2 p{center.x + radius * keel::cos(a), center.y + radius * keel::sin(a)};
        if (i == 0u) path.MoveTo(p);
        else path.LineTo(p);
    }
    path.Close();
    canvas.DrawPath(path, PathPaint{
        .fillColor = fill,
        .strokeColor = stroke,
        .strokeWidthPx = sw,
        .renderFill = (fill.a > 0u),
        .renderStroke = (stroke.a > 0u)
    });
}

[[nodiscard]] keel::f32 computePolarRadiusPx(const ResolvedAxesBox& box) noexcept {
    return PolarRenderer::ComputeRadiusPx(box.plotRect, box.showTickLabels);
}

} // namespace

keel::f32 PolarRenderer::ComputeRadiusPx(Rect plotRect, bool showTickLabels) noexcept {
    const keel::f32 minSide = keel::min(plotRect.w, plotRect.h);
    const keel::f32 pad = showTickLabels
        ? keel::min(18.0f, 0.22f * minSide)
        : 3.0f;
    return 0.5f * minSide - pad;
}

Vec2 PolarRenderer::PolarToScreen(
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    Rect plotRect,
    bool showTickLabels,
    keel::f64 thetaRad,
    keel::f64 rVal
) noexcept {
    const Vec2 center{plotRect.x + plotRect.w * 0.5f, plotRect.y + plotRect.h * 0.5f};
    const keel::f32 rad_px = ComputeRadiusPx(plotRect, showTickLabels);
    if (rad_px <= 0.0f) return center;
    return polarToScreen(ax, thetaRad, rVal, state.rLo, state.rHi, center, rad_px);
}

bool PolarRenderer::ScreenToPolar(
    Vec2 pt,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    keel::f64& out_theta_deg,
    keel::f64& out_r
) noexcept {
    const Rect pr = box.plotRect;
    const keel::f32 rad_px = computePolarRadiusPx(box);
    if (rad_px <= 4.0f) return false;
    const Vec2 center{pr.x + pr.w * 0.5f, pr.y + pr.h * 0.5f};
    const keel::f64 dx = keel::as<keel::f64>(pt.x - center.x);
    const keel::f64 dy = keel::as<keel::f64>(pt.y - center.y);
    const keel::f64 dist = keel::sqrt(dx * dx + dy * dy);
    if (dist > keel::as<keel::f64>(rad_px)) return false;

    const keel::f64 scr_ang = keel::atan2(dy, dx);
    keel::f64 zero_screen = 0.0;
    if (ax.thetaZeroLoc == "top") zero_screen = -0.5 * keel::kPi;
    else if (ax.thetaZeroLoc == "left") zero_screen = keel::kPi;
    else if (ax.thetaZeroLoc == "bottom") zero_screen = 0.5 * keel::kPi;

    keel::f64 theta_rad = ax.thetaClockwise ? (scr_ang - zero_screen) : (zero_screen - scr_ang);
    while (theta_rad < 0.0) theta_rad += 2.0 * keel::kPi;
    while (theta_rad >= 2.0 * keel::kPi) theta_rad -= 2.0 * keel::kPi;
    out_theta_deg = keel::rad_to_deg(theta_rad);
    const keel::f64 norm_r = dist / keel::as<keel::f64>(rad_px);
    const keel::f64 eff_norm = ax.yReverse ? (1.0 - norm_r) : norm_r;
    out_r = state.rLo + eff_norm * keel::max(1e-12, state.rHi - state.rLo);
    return true;
}

void PolarRenderer::DrawPolarAxes(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    bool is_active_axes,
    Color fig_bg,
    Color active_accent
) {
    const Rect pr = box.plotRect;
    const keel::f32 rad_px = computePolarRadiusPx(box);
    if (rad_px <= 4.0f) return;

    const Vec2 center{pr.x + pr.w * 0.5f, pr.y + pr.h * 0.5f};
    const bool dark = IsDarkFigureSurface(fig_bg);
    const Color disc_bg = dark ? Color(22u, 26u, 33u, 255u) : Color::DefaultLightInk();
    const Color grid_col = ResolveFigureSubtleStroke(disc_bg, ResolveGridMajorAlphaByte(ax.gridAlpha, dark));
    const Color grid_minor_col = ResolveFigureSubtleStroke(disc_bg, ResolveGridMinorAlphaByte(ax.gridAlpha, dark));
    const Color rim_col = dark ? Color(185u, 194u, 208u, 235u) : Color(38u, 38u, 38u, 235u);
    const Color txt_col = ResolveFigureInk(fig_bg);
    const keel::f32 fs = box.tickFontSize;

    // 1. Disc backdrop
    if (ax.visible) {
        drawCirclePoly(canvas, center, rad_px, disc_bg, Color(0u, 0u, 0u, 0u), 0.0f);
    }

    // 2. Radial rings (`RGrid`) & angular spokes (`ThetaGrid`)
    const ComputedPolarTicks pticks = TickEngine::ComputePolar(
        state.rLo,
        state.rHi,
        rad_px,
        ax.rTicks,
        ax.thetaTicks,
        ax.thetaTickLabels
    );
    const keel::f64 r_span = keel::max(1e-12, state.rHi - state.rLo);

    if (ax.visible && ax.yMinorGrid && pticks.rValues.size() >= 2u) {
        for (keel::usize i = 0u; i + 1u < pticks.rValues.size(); ++i) {
            const keel::f64 rv = 0.5 * (pticks.rValues[i] + pticks.rValues[i + 1u]);
            const keel::f32 nr = ax.yReverse
                ? keel::as<keel::f32>(1.0 - (rv - state.rLo) / r_span)
                : keel::as<keel::f32>((rv - state.rLo) / r_span);
            const keel::f32 rr = nr * rad_px;
            if (rr > 1.5f && rr < rad_px - 1.0f) {
                drawCirclePoly(canvas, center, rr, Color(0u, 0u, 0u, 0u), grid_minor_col, 0.7f);
            }
        }
    }
    if (ax.visible && ax.xMinorGrid && !pticks.thetaDeg.empty()) {
        for (keel::usize i = 0u; i < pticks.thetaDeg.size(); ++i) {
            const keel::f64 a0 = pticks.thetaDeg[i];
            const keel::f64 a1 = (i + 1u < pticks.thetaDeg.size()) ? pticks.thetaDeg[i + 1u] : (pticks.thetaDeg[0u] + 360.0);
            const Vec2 rim_pt = polarToScreen(ax, keel::deg_to_rad(0.5 * (a0 + a1)), ax.yReverse ? state.rLo : state.rHi, state.rLo, state.rHi, center, rad_px);
            MarkerPainter::DrawStyledSegment(canvas, center, rim_pt, LineStyle::Dotted, grid_minor_col, 0.7f);
        }
    }

    if (ax.visible && ax.yGrid) {
        for (keel::usize i = 0u; i < pticks.rValues.size(); ++i) {
            const keel::f64 rv = pticks.rValues[i];
            const keel::f32 nr = ax.yReverse
                ? keel::as<keel::f32>(1.0 - (rv - state.rLo) / r_span)
                : keel::as<keel::f32>((rv - state.rLo) / r_span);
            const keel::f32 rr = nr * rad_px;
            if (rr > 1.5f && rr < rad_px - 1.0f) {
                drawCirclePoly(canvas, center, rr, Color(0u, 0u, 0u, 0u), grid_col, 0.85f);
            }
        }
    }

    if (ax.visible && ax.xGrid) {
        for (keel::usize i = 0u; i < pticks.thetaDeg.size(); ++i) {
            const Vec2 rim_pt = polarToScreen(ax, keel::deg_to_rad(pticks.thetaDeg[i]), ax.yReverse ? state.rLo : state.rHi, state.rLo, state.rHi, center, rad_px);
            if (ax.gridLineStyle == LineStyle::Solid) {
                canvas.DrawLine(center, rim_pt, grid_col, 0.85f);
            } else if (ax.gridLineStyle != LineStyle::None) {
                MarkerPainter::DrawStyledSegment(canvas, center, rim_pt, ax.gridLineStyle, grid_col, 0.85f);
            }
        }
    }

    // 3. Polar Data Series (`polarplot`, `polarscatter`, `polarhistogram`, `stem`, `text`)
    const keel::f64 clo = ax.cLo;
    const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (clo + 1.0);
    keel::Array<Vec2> pts;

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible) continue;

        if (s.kind == ChartKind::Line || s.kind == ChartKind::Stairs) {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) continue;
            const Color lcol = WithPlotAlpha(s.color, 245u);
            const keel::f32 lw = keel::max(1.0f, s.lineWidth);
            pts.clear();
            pts.reserve(n);

            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 th = s.x[i];
                const keel::f64 rv = s.y[i];
                if (!keel::is_finite(th) || !keel::is_finite(rv)) {
                    if (pts.size() >= 2u && s.lineStyle != LineStyle::None) {
                        MarkerPainter::DrawStyledPolyline(canvas, pts, s.lineStyle, lcol, lw);
                    }
                    pts.clear();
                    continue;
                }
                if (rv < state.rLo) continue;
                pts.push_back(polarToScreen(ax, th, keel::min(rv, state.rHi), state.rLo, state.rHi, center, rad_px));
            }
            if (pts.size() >= 2u && s.lineStyle != LineStyle::None) {
                MarkerPainter::DrawStyledPolyline(canvas, pts, s.lineStyle, lcol, lw);
            }
            if (!s.marker.empty()) {
                const bool fill_mk = (s.markerFaceMode == ColorMode::Fixed || s.markerFaceMode == ColorMode::Auto);
                const Color mf = (s.markerFaceMode == ColorMode::Fixed) ? WithPlotAlpha(s.markerFaceColor) : lcol;
                const keel::usize stride = (s.isPreDecimated && n > 256u) ? (n / 128u) : 1u;
                for (keel::usize i = 0u; i < n; i += stride) {
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || s.y[i] < state.rLo || s.y[i] > state.rHi) continue;
                    const Vec2 mp = polarToScreen(ax, s.x[i], s.y[i], state.rLo, state.rHi, center, rad_px);
                    MarkerPainter::DrawMarker(canvas, mp, s.marker, 0.5f * s.markerSize, lcol, true, mf, fill_mk, lw);
                }
            }
        } else if (s.kind == ChartKind::Scatter) {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            const keel::StringRef mk = s.marker.empty() ? keel::StringRef("o") : s.marker;
            const keel::u8 alpha = keel::as<keel::u8>(
                keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(30), keel::i64(255))
            );
            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || s.y[i] < state.rLo || s.y[i] > state.rHi) continue;
                const Vec2 mp = polarToScreen(ax, s.x[i], s.y[i], state.rLo, state.rHi, center, rad_px);
                keel::f32 diam = keel::clamp(s.markerSize, 3.0f, 36.0f);
                if (i < s.sizes.size() && keel::is_finite(s.sizes[i]) && s.sizes[i] > 0.0) {
                    diam = keel::clamp(keel::as<keel::f32>(keel::sqrt(s.sizes[i])) * 1.15f, 2.0f, 52.0f);
                }
                Color pc = WithPlotAlpha(s.color, alpha);
                if (s.cdataCols == 3u && (i * 3u + 2u) < s.cdata.size()) {
                    const keel::u8 r8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 0u] * 255.0), keel::i64(0), keel::i64(255)));
                    const keel::u8 g8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 1u] * 255.0), keel::i64(0), keel::i64(255)));
                    const keel::u8 b8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 2u] * 255.0), keel::i64(0), keel::i64(255)));
                    pc = Color(r8, g8, b8, alpha);
                } else if (s.cdataCols == 1u && i < s.cdata.size()) {
                    pc = SampleColormapLut(ax.colormapLut, s.cdata[i], clo, chi, alpha);
                }
                const Color edge_col = (s.markerEdgeMode == ColorMode::Fixed)
                    ? WithPlotAlpha(s.markerEdgeColor, alpha)
                    : pc;
                const Color face_col = (s.markerFaceMode == ColorMode::Fixed)
                    ? WithPlotAlpha(s.markerFaceColor, alpha)
                    : Color(pc.r, pc.g, pc.b, keel::as<keel::u8>((keel::as<keel::u32>(alpha) * 185u) / 255u));
                MarkerPainter::DrawMarker(
                    canvas,
                    mp,
                    mk,
                    0.5f * diam,
                    edge_col,
                    s.markerEdgeMode != ColorMode::None,
                    face_col,
                    s.markerFaceMode != ColorMode::None,
                    keel::max(1.0f, s.lineWidth)
                );
            }
        } else if (s.kind == ChartKind::Histogram) {
            const keel::usize nbins = s.y.size();
            const keel::ArrayRef<keel::f64> edges = !s.aux1.empty() ? s.aux1 : s.x;
            if (nbins == 0u || edges.size() < nbins + 1u) continue;
            const keel::u8 alpha = keel::as<keel::u8>(
                keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(40), keel::i64(235))
            );
            const Color fc = WithPlotAlpha((s.faceMode == ColorMode::Fixed) ? s.faceColor : s.color, alpha);
            const Color ec = (s.edgeMode == ColorMode::None) ? Color(0u, 0u, 0u, 0u) : WithPlotAlpha(s.edgeColor, 230u);

            VectorPath wedge;
            for (keel::usize b = 0u; b < nbins; ++b) {
                const keel::f64 th0 = edges[b];
                const keel::f64 th1 = edges[b + 1u];
                const keel::f64 cnt = s.y[b];
                if (!keel::is_finite(th0) || !keel::is_finite(th1) || !keel::is_finite(cnt) || cnt <= state.rLo) continue;

                const keel::f64 r_top = keel::min(cnt, state.rHi);
                const keel::usize arc_steps = keel::max<keel::usize>(4u, keel::as<keel::usize>(keel::ceil(keel::abs(th1 - th0) * 18.0)));
                wedge.Clear();
                wedge.MoveTo(center);
                for (keel::usize k = 0u; k <= arc_steps; ++k) {
                    const keel::f64 t = keel::as<keel::f64>(k) / keel::as<keel::f64>(arc_steps);
                    wedge.LineTo(polarToScreen(ax, th0 + (th1 - th0) * t, r_top, state.rLo, state.rHi, center, rad_px));
                }
                wedge.Close();
                canvas.DrawPath(wedge, PathPaint{
                    .fillColor = fc,
                    .strokeColor = ec,
                    .strokeWidthPx = keel::max(0.75f, s.lineWidth),
                    .renderFill = true,
                    .renderStroke = (ec.a > 0u)
                });
            }
        } else if (s.kind == ChartKind::Stem) {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            const Color col = WithPlotAlpha(s.color, 240u);
            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || s.y[i] < state.rLo) continue;
                const Vec2 tip = polarToScreen(ax, s.x[i], keel::min(s.y[i], state.rHi), state.rLo, state.rHi, center, rad_px);
                canvas.DrawLine(center, tip, col, keel::max(1.0f, s.lineWidth));
                MarkerPainter::DrawMarker(canvas, tip, s.marker.empty() ? keel::StringRef("o") : s.marker, 0.5f * s.markerSize, col, true, col, false, 1.2f);
            }
        } else if (s.kind == ChartKind::Text) {
            if (s.x.empty() || s.y.empty() || s.label.empty()) continue;
            if (!keel::is_finite(s.x[0u]) || !keel::is_finite(s.y[0u])) continue;
            const Vec2 tp = polarToScreen(ax, s.x[0u], s.y[0u], state.rLo, state.rHi, center, rad_px);
            Cartesian2DRenderer::DrawTextAtScreenPoint(
                canvas,
                s,
                tp,
                Rect(center.x - rad_px, center.y - rad_px, rad_px * 2.0f, rad_px * 2.0f)
            );
        }
    }

    // 4. Outer rim, angular degree labels & radial tick labels
    if (ax.visible) {
        drawCirclePoly(canvas, center, rad_px, Color(0u, 0u, 0u, 0u), rim_col, keel::max(1.0f, ax.lineWidth));
        if (is_active_axes) {
            drawCirclePoly(canvas, center, rad_px + 2.0f, Color(0u, 0u, 0u, 0u), active_accent.WithAlpha(150u), 1.2f);
        }

        if (box.showTickLabels) {
            for (keel::usize i = 0u; i < pticks.thetaDeg.size(); ++i) {
                const keel::f64 deg = pticks.thetaDeg[i];
                const Vec2 lp = polarToScreen(ax, keel::deg_to_rad(deg), ax.yReverse ? state.rLo : state.rHi, state.rLo, state.rHi, center, rad_px + 12.0f);
                const keel::StringRef lbl = (i < pticks.thetaLabels.size())
                    ? pticks.thetaLabels[i]
                    : keel::StringRef{};
                if (!lbl.empty()) {
                    const keel::f32 tfs = fs * 0.90f;
                    const keel::f32 tw = canvas.MeasureText(lbl, tfs).x;
                    const keel::f32 tbh = keel::max(12.0f, tfs * 1.25f);
                    canvas.DrawTextBox(lbl, Rect(lp.x - tw * 0.5f - 1.0f, lp.y - tbh * 0.5f, tw + 2.0f, tbh), tfs, txt_col, 0.5f, 0.5f);
                }
            }

            const keel::f64 r_lbl_rad = keel::deg_to_rad(ax.rAxisDeg);
            for (keel::usize i = 0u; i < pticks.rValues.size() && i < pticks.rLabels.size(); ++i) {
                const keel::f64 rv = pticks.rValues[i];
                if (!ax.yReverse && rv <= state.rLo + r_span * 0.04) continue;
                const Vec2 rp = polarToScreen(ax, r_lbl_rad, rv, state.rLo, state.rHi, center, rad_px);
                const keel::StringRef rlbl = pticks.rLabels[i];
                const keel::f32 rfs = fs * 0.85f;
                const keel::f32 rtw = canvas.MeasureText(rlbl, rfs).x;
                const keel::f32 rbh = keel::max(12.0f, rfs * 1.25f);
                canvas.DrawTextBox(rlbl, Rect(rp.x + 3.0f, rp.y - rbh * 0.5f, rtw + 2.0f, rbh), rfs, txt_col, 0.0f, 0.5f);
            }
        }
    }

    // 5. Polar Title
    if (box.showTitle && ax.titleVisible && !ax.title.empty()) {
        const bool has_cell = (box.cellBoundRect.w > 8.0f && box.cellBoundRect.h > 8.0f);
        const keel::f32 max_w = (box.maxTitleWidth > 4.0f) ? box.maxTitleWidth : keel::max(pr.w, box.outerRect.w);
        const keel::f32 tfs = box.titleFontSize;
        auto trunc = TextUtil::TruncateWithEllipsis(ax.title, max_w, tfs, &canvas);
        if (!trunc.empty()) {
            keel::f32 tw = canvas.MeasureTextStyled(trunc.as_ref(), tfs, FontStyle::Bold).x;
            if (tw > max_w && max_w > 12.0f) {
                trunc = TextUtil::TruncateWithEllipsis(ax.title, max_w * (max_w / tw) * 0.98f, tfs, &canvas);
                tw = canvas.MeasureTextStyled(trunc.as_ref(), tfs, FontStyle::Bold).x;
            }
            const keel::f32 th = tfs * 1.25f;
            keel::f32 tx = pr.Center().x - tw * 0.5f;
            keel::f32 ty = pr.y - th - 3.0f;
            if (has_cell) {
                tx = keel::clamp(tx, box.cellBoundRect.x + 3.0f, keel::max(box.cellBoundRect.x + 3.0f, box.cellBoundRect.Right() - 3.0f - tw));
                ty = keel::max(box.cellBoundRect.y + 1.0f, ty);
            }
            canvas.DrawTextBoxStyled(
                trunc.as_ref(),
                Rect(tx, ty, tw + 2.0f, th),
                tfs,
                txt_col,
                FontStyle::Bold,
                0.0f,
                0.5f
            );
        }
    }
}

} // namespace guikit::plot

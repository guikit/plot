#include "guikit/plot/cartesian_2d_renderer.hpp"
#include "guikit/plot/plot_simd.hpp"

#include "keel/arena.h"
#include "keel/format.h"
#include "keel/hash.h"
#include "keel/math.h"
#include "keel/memory.h"
#include "keel/small_array.h"
#include "keel/static_array.h"
#include "guikit/graphics/draw_list.hpp"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "guikit/text/text_util.hpp"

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

[[nodiscard]] keel::u64 hashDoubleBits(keel::f64 v) noexcept {
    keel::u64 bits = 0u;
    keel::mem_copy(&bits, &v, sizeof(bits));
    return bits;
}

[[nodiscard]] bool isMonotonicNonDecreasingExact(keel::ArrayRef<keel::f64> x, keel::usize n) noexcept {
    if (n < 2u || x.size() < n) return false;
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
    return detail::IsMonotonicNonDecreasingF64Hwy(x.data(), n);
#else
    keel::f64 prev = x[0u];
    if (!keel::is_finite(prev)) return false;
    for (keel::usize i = 1u; i < n; ++i) {
        const keel::f64 v = x[i];
        if (!keel::is_finite(v) || v < prev) return false;
        prev = v;
    }
    return true;
#endif
}

void computeMonotonicXSlice(
    keel::ArrayRef<keel::f64> x,
    keel::usize n,
    keel::f64 xLo,
    keel::f64 xHi,
    bool xIsMonotonic,
    keel::usize& outStart,
    keel::usize& outEnd
) noexcept {
    outStart = 0u;
    outEnd = n;
    if (!xIsMonotonic || n < 64u || x.size() < n || !keel::is_finite(xLo) || !keel::is_finite(xHi)) return;
    const keel::f64 loVal = keel::min(xLo, xHi);
    const keel::f64 hiVal = keel::max(xLo, xHi);

    keel::usize lo = 0u;
    keel::usize hi = n;
    while (lo < hi) {
        const keel::usize mid = lo + (hi - lo) / 2u;
        if (x[mid] < loVal) lo = mid + 1u;
        else hi = mid;
    }
    outStart = (lo > 0u) ? (lo - 1u) : 0u;

    lo = outStart;
    hi = n;
    while (lo < hi) {
        const keel::usize mid = lo + (hi - lo) / 2u;
        if (x[mid] <= hiVal) lo = mid + 1u;
        else hi = mid;
    }
    outEnd = keel::min(n, lo + 1u);
}

[[nodiscard]] bool resolveSignalTransformedBBox(
    const SeriesSceneView& s,
    keel::usize n,
    bool xLog,
    bool yLog,
    keel::f64 effBaseVal,
    keel::f64 axisUSpan,
    keel::f64 axisVSpan,
    PlotSurfaceCacheEntry* entry,
    keel::i32 axesId,
    keel::i32 seriesId,
    keel::u64 sceneGeneration,
    keel::f64& outUMin,
    keel::f64& outUMax,
    keel::f64& outVMin,
    keel::f64& outVMax,
    bool& outXMonotonic,
    keel::u64& outXDigest,
    keel::u64& outYDigest
) noexcept {
    keel::unused(sceneGeneration);
    auto computeDigest = [&](keel::ArrayRef<keel::f64> arr, keel::usize memoSlot) noexcept -> keel::u64 {
        const keel::usize len = arr.size();
        if (len == 0u) return 0u;
        if (entry != nullptr && entry->activeMemoEpoch != 0u && memoSlot < 4u) {
            if (entry->memoEpochs[memoSlot] == entry->activeMemoEpoch &&
                entry->memoPtrs[memoSlot] == arr.data() &&
                entry->memoLens[memoSlot] == len) {
                return entry->memoHashes[memoSlot];
            }
            const keel::u64 digest = HashBytesExact64(arr.data(), len * sizeof(keel::f64));
            entry->memoEpochs[memoSlot] = entry->activeMemoEpoch;
            entry->memoPtrs[memoSlot] = arr.data();
            entry->memoLens[memoSlot] = len;
            entry->memoHashes[memoSlot] = digest;
            return digest;
        }
        return HashBytesExact64(arr.data(), len * sizeof(keel::f64));
    };
    outXDigest = computeDigest(s.x, 0u);
    outYDigest = computeDigest(s.y, 1u);

    keel::Fnv1aHasher bh;
    bh.add_int(0x53494742424F5831ULL);
    bh.add_int(axesId);
    bh.add_int(seriesId);
    bh.add_int(keel::to_underlying(s.kind));
    bh.add_int(xLog ? 1 : 0);
    bh.add_int(yLog ? 1 : 0);
    bh.add_int(hashDoubleBits(effBaseVal));
    bh.add_int(s.x.size());
    if (!s.x.empty()) bh.add_int(outXDigest);
    bh.add_int(s.y.size());
    if (!s.y.empty()) bh.add_int(outYDigest);
    const keel::u64 bboxHash = bh.state;

    if (entry != nullptr && entry->bboxHash == bboxHash && entry->xMonotonicKnown) {
        outUMin = entry->uMin;
        outUMax = entry->uMax;
        outVMin = entry->vMin;
        outVMax = entry->vMax;
        outXMonotonic = entry->xMonotonic;
        return entry->bboxValid;
    }

    keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
    bool uHas = false, vHas = false;
    bool xMono = false;
    bool xMonoDone = false;
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
    if (!xLog && !yLog && n > 0u) {
        bool linValid = false;
        detail::ScanSignalLinearBBoxAndMonoF64Hwy(s.x.data(), s.y.data(), n, linValid, uMin, uMax, vMin, vMax, xMono);
        uHas = linValid;
        vHas = linValid;
        xMonoDone = true;
    } else
#endif
    {
        for (keel::usize i = 0u; i < n; ++i) {
            const keel::f64 xv = s.x[i];
            const keel::f64 yv = s.y[i];
            if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
            if ((xLog && xv <= 0.0) || (yLog && yv <= 0.0)) continue;
            const keel::f64 u = xLog ? keel::log10(xv) : xv;
            const keel::f64 v = yLog ? keel::log10(yv) : yv;
            if (!keel::is_finite(u) || !keel::is_finite(v)) continue;
            if (!uHas) { uMin = uMax = u; uHas = true; }
            else { uMin = keel::min(uMin, u); uMax = keel::max(uMax, u); }
            if (!vHas) { vMin = vMax = v; vHas = true; }
            else { vMin = keel::min(vMin, v); vMax = keel::max(vMax, v); }
        }
    }
    if ((s.kind == ChartKind::Area || s.kind == ChartKind::Stem) && keel::is_finite(effBaseVal)) {
        if (!yLog || effBaseVal > 0.0) {
            const keel::f64 vb = yLog ? keel::log10(effBaseVal) : effBaseVal;
            if (keel::is_finite(vb)) {
                if (!vHas) { vMin = vMax = vb; vHas = true; }
                else { vMin = keel::min(vMin, vb); vMax = keel::max(vMax, vb); }
            }
        }
    }

    const bool valid = uHas && vHas;
    if (valid) {
        if ((uMax - uMin) < 1e-12) {
            const keel::f64 pad = 0.5 * keel::max(1e-9, axisUSpan * 0.01);
            uMin -= pad;
            uMax += pad;
        }
        if ((vMax - vMin) < 1e-12) {
            const keel::f64 pad = 0.5 * keel::max(1e-9, axisVSpan * 0.01);
            vMin -= pad;
            vMax += pad;
        }
    }
    if (!xMonoDone) {
        xMono = isMonotonicNonDecreasingExact(s.x, n);
    }
    if (entry != nullptr) {
        entry->bboxHash = bboxHash;
        entry->uMin = uMin;
        entry->uMax = uMax;
        entry->vMin = vMin;
        entry->vMax = vMax;
        entry->bboxValid = valid;
        entry->xMonotonic = xMono;
        entry->xMonotonicKnown = true;
    }
    outUMin = uMin;
    outUMax = uMax;
    outVMin = vMin;
    outVMax = vMax;
    outXMonotonic = xMono;
    return valid;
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

    // Tick marks & tick labels (authoritative sizing & LOD from `ResolvedAxesBox`)
    const keel::f32 fs = box.tickFontSize;
    const keel::f32 tick_len = keel::clamp(keel::min(pr.w, pr.h) * 0.018f, 3.0f, 6.5f);
    const Color y_left_col = (ax.yyEnabled && ax.hasYLeftColor) ? WithPlotAlpha(ax.yLeftColor) : fg;
    const bool draw_tick_marks = (pr.w >= 24.0f && pr.h >= 24.0f);
    const bool has_cell = (box.cellBoundRect.w > 8.0f && box.cellBoundRect.h > 8.0f);
    const Rect cell = box.cellBoundRect;

    // X ticks
    keel::f32 last_x_right = -1.0e9f;
    keel::f32 last_rot_sx = -1.0e9f;
    for (keel::usize i = 0u; i < xt.majorValues.size(); ++i) {
        const keel::f32 sx = keel::round(TickEngine::DataToScreenX(xt.majorValues[i], st.xLo, st.xHi, ax.xLog, ax.xReverse, pr));
        if (sx < pr.x - 0.5f || sx > pr.Right() + 0.5f) continue;
        if (draw_tick_marks) {
            canvas.DrawLine(Vec2(sx, pr.Bottom()), Vec2(sx, pr.Bottom() - tick_len), fg, 1.0f);
            if (ax.boxOn) {
                canvas.DrawLine(Vec2(sx, pr.y), Vec2(sx, pr.y + tick_len), fg, 1.0f);
            }
        }
        if (box.showTickLabels && i < xt.majorLabels.size()) {
            const keel::StringRef lbl = xt.majorLabels[i];
            if (lbl.empty()) continue;
            if (keel::abs(ax.xTickRot) > 1.0f) {
                const keel::f32 angle = -ax.xTickRot;
                const keel::f32 rad = keel::deg_to_rad(angle);
                const keel::f32 sin_abs = keel::abs(keel::sin(rad));
                const keel::f32 cos_abs = keel::abs(keel::cos(rad));
                const keel::f32 max_rot_w = (sin_abs > 0.25f)
                    ? keel::max(18.0f, (box.xTickBandHeight + 4.0f) / sin_abs)
                    : 72.0f;
                const auto trunc_lbl = TextUtil::TruncateWithEllipsis(lbl, max_rot_w, fs, &canvas);
                if (trunc_lbl.empty()) continue;
                Vec2 sz = canvas.MeasureTextStyled(trunc_lbl.as_ref(), fs, FontStyle::Regular);
                sz.y = keel::max(sz.y, canvas.GetLineHeight(fs));
                const keel::f32 min_dx = (sz.y * 1.05f) / keel::max(0.25f, sin_abs);
                if (sx < last_rot_sx + min_dx) continue;
                const keel::f32 align_x = (ax.xTickRot >= 0.0f) ? 1.0f : 0.0f;
                const keel::f32 corner_pad = 0.55f * fs;
                const Vec2 anchor(sx, pr.Bottom() + 3.0f + corner_pad + 0.5f * sz.y * cos_abs);
                const Vec2 pivot = TextUtil::ResolveRotatedPivot(anchor, sz, align_x, 0.5f, angle);
                const Rect rb = TextUtil::ComputeRotatedBounds(pivot, sz, angle);
                if (has_cell && (rb.x < cell.x + 0.5f || rb.Right() > cell.Right() - 0.5f ||
                                 rb.y < pr.Bottom() + 0.5f || rb.Bottom() > cell.Bottom() - 0.5f)) {
                    continue;
                }
                canvas.DrawTextStyled(trunc_lbl.as_ref(), pivot, fs, fg, FontStyle::Regular, angle);
                last_rot_sx = sx;
            } else {
                const keel::f32 tw = canvas.MeasureText(lbl, fs).x;
                const keel::f32 ty = pr.Bottom() + 2.0f;
                if (has_cell && ty + fs * 1.15f > cell.Bottom() - 0.5f) continue;
                keel::f32 lx = sx - tw * 0.5f;
                if (has_cell) {
                    if (lx < cell.x + 1.0f) {
                        if ((cell.x + 1.0f) - lx > 8.0f) continue;
                        lx = cell.x + 1.0f;
                    }
                    if (lx + tw > cell.Right() - 1.0f) {
                        if ((lx + tw) - (cell.Right() - 1.0f) > 8.0f) continue;
                        lx = cell.Right() - 1.0f - tw;
                    }
                }
                if (lx < last_x_right + 4.0f) continue;
                canvas.DrawTextBox(lbl, Rect(lx, ty, tw + 2.0f, fs * 1.25f), fs, fg, 0.0f, 0.5f);
                last_x_right = lx + tw;
            }
        }
    }
    if (box.showTickLabels && xt.sciExponent != 0) {
        const keel::String exp_str = keel::format("×10^{}", xt.sciExponent);
        const keel::f32 efs = fs * 0.90f;
        const keel::f32 etw = canvas.MeasureText(exp_str, efs).x;
        const keel::f32 tick_band_h = box.xTickBandHeight;
        const keel::f32 ey = pr.Bottom() + tick_band_h + 3.0f;
        const bool has_vis_xl = box.showAxisLabels && ax.xLabelVisible && !ax.xLabel.empty();
        const keel::f32 xl_min_x = has_cell ? keel::max(cell.x + 2.0f, pr.x - 12.0f) : (pr.x - 12.0f);
        const bool room_for_xl = !has_vis_xl || ((pr.Right() - etw - 8.0f) - xl_min_x >= 24.0f);
        if (room_for_xl && (!has_cell || (ey + efs + 1.5f <= cell.Bottom() - 0.5f && pr.Right() - etw - 2.0f >= cell.x + 1.0f))) {
            canvas.DrawTextBox(exp_str, Rect(pr.Right() - etw - 2.0f, ey, etw + 2.0f, efs + 3.0f), efs, fg, 1.0f, 0.5f);
        }
    }

    // Left Y ticks (with vertical 1D anti-collision)
    keel::StaticArray<keel::f32, 32> drawn_y_sy{};
    keel::usize drawn_y_n = 0u;
    const keel::f32 max_ytick_avail = has_cell ? keel::max(8.0f, pr.x - 6.0f - cell.x) : 80.0f;
    for (keel::usize i = 0u; i < yt.majorValues.size(); ++i) {
        const keel::f32 sy = keel::round(TickEngine::DataToScreenY(yt.majorValues[i], st.yLo, st.yHi, ax.yLog, ax.yReverse, pr));
        if (sy < pr.y - 0.5f || sy > pr.Bottom() + 0.5f) continue;
        if (draw_tick_marks) {
            canvas.DrawLine(Vec2(pr.x, sy), Vec2(pr.x + tick_len, sy), y_left_col, 1.0f);
            if (ax.boxOn && !ax.yyEnabled) {
                canvas.DrawLine(Vec2(pr.Right(), sy), Vec2(pr.Right() - tick_len, sy), fg, 1.0f);
            }
        }
        if (box.showTickLabels && i < yt.majorLabels.size()) {
            const keel::StringRef raw_lbl = yt.majorLabels[i];
            if (raw_lbl.empty()) continue;
            if (has_cell && (sy - fs * 0.55f < cell.y + 0.5f || sy + fs * 0.55f > cell.Bottom() - 0.5f)) continue;
            bool collides = false;
            for (keel::usize di = 0u; di < drawn_y_n; ++di) {
                if (keel::abs(sy - drawn_y_sy[di]) < fs * 1.12f) { collides = true; break; }
            }
            if (collides) continue;
            const auto trunc_lbl = TextUtil::TruncateWithEllipsis(raw_lbl, max_ytick_avail, fs, &canvas);
            if (trunc_lbl.empty()) continue;
            const keel::f32 ytw = canvas.MeasureText(trunc_lbl.as_ref(), fs).x;
            const keel::f32 ybw = ytw + 2.0f;
            canvas.DrawTextBox(trunc_lbl.as_ref(), Rect(pr.x - ybw - 5.0f, sy - fs * 0.65f, ybw, fs * 1.3f), fs, y_left_col, 1.0f, 0.5f);
            if (drawn_y_n < drawn_y_sy.size()) drawn_y_sy[drawn_y_n++] = sy;
        }
    }
    if (box.showTickLabels && yt.sciExponent != 0) {
        const keel::String exp_str = keel::format("×10^{}", yt.sciExponent);
        const keel::f32 efs = fs * 0.90f;
        const keel::f32 etw = canvas.MeasureText(exp_str, efs).x;
        const keel::f32 ey = pr.y - efs - 4.0f;
        const bool draw_title = box.showTitle && ax.titleVisible && !ax.title.empty();
        const bool draw_sub = draw_title && box.showSubtitle && !ax.subtitle.empty();
        const keel::f32 title_need = draw_title
            ? (box.titleFontSize * 1.25f + (draw_sub ? (box.subtitleFontSize * 1.15f + 2.0f) : 0.0f) + 2.0f)
            : 0.0f;
        const keel::f32 min_top = has_cell ? (cell.y + 1.0f) : 0.0f;
        if (ey >= min_top + title_need && (!has_cell || pr.x + etw <= cell.Right() - 1.0f)) {
            canvas.DrawTextBox(exp_str, Rect(pr.x, ey, etw + 2.0f, efs + 3.0f), efs, y_left_col, 0.0f, 0.5f);
        }
    }

    // Right Y ticks (`yyaxis right`)
    if (ax.yyEnabled) {
        const Color y_right_col = ax.hasYRightColor ? WithPlotAlpha(ax.yRightColor) : Color(217u, 83u, 25u, 255u);
        const ComputedAxisTicks y2t = ax.y2Log
            ? TickEngine::ComputeLog10(st.y2Lo, st.y2Hi, pr.h)
            : TickEngine::ComputeLinear(st.y2Lo, st.y2Hi, pr.h, false);
        keel::StaticArray<keel::f32, 32> drawn_y2_sy{};
        keel::usize drawn_y2_n = 0u;
        const keel::f32 max_y2tick_avail = has_cell ? keel::max(8.0f, cell.Right() - 6.0f - pr.Right()) : 80.0f;
        for (keel::usize i = 0u; i < y2t.majorValues.size(); ++i) {
            const keel::f32 sy = keel::round(TickEngine::DataToScreenY(y2t.majorValues[i], st.y2Lo, st.y2Hi, ax.y2Log, false, pr));
            if (sy < pr.y - 0.5f || sy > pr.Bottom() + 0.5f) continue;
            if (draw_tick_marks) {
                canvas.DrawLine(Vec2(pr.Right(), sy), Vec2(pr.Right() - tick_len, sy), y_right_col, 1.0f);
            }
            if (box.showTickLabels && i < y2t.majorLabels.size()) {
                const keel::StringRef raw_lbl = y2t.majorLabels[i];
                if (raw_lbl.empty()) continue;
                if (has_cell && (sy - fs * 0.55f < cell.y + 0.5f || sy + fs * 0.55f > cell.Bottom() - 0.5f)) continue;
                bool collides = false;
                for (keel::usize di = 0u; di < drawn_y2_n; ++di) {
                    if (keel::abs(sy - drawn_y2_sy[di]) < fs * 1.12f) { collides = true; break; }
                }
                if (collides) continue;
                const auto trunc_lbl = TextUtil::TruncateWithEllipsis(raw_lbl, max_y2tick_avail, fs, &canvas);
                if (trunc_lbl.empty()) continue;
                const keel::f32 y2tw = canvas.MeasureText(trunc_lbl.as_ref(), fs).x;
                canvas.DrawTextBox(trunc_lbl.as_ref(), Rect(pr.Right() + 5.0f, sy - fs * 0.65f, y2tw + 2.0f, fs * 1.3f), fs, y_right_col, 0.0f, 0.5f);
                if (drawn_y2_n < drawn_y2_sy.size()) drawn_y2_sy[drawn_y2_n++] = sy;
            }
        }
    }
}

void Cartesian2DRenderer::DrawSignalSeries(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    Color fig_bg,
    keel::Optional<PlotSurfaceCache&> surfaceCacheOpt,
    keel::u64 sceneGeneration
) {
    PlotSurfaceCache* surfaceCache = surfaceCacheOpt ? &*surfaceCacheOpt : nullptr;
    const Rect pr = box.plotRect;
    if (pr.w <= 1.0f || pr.h <= 1.0f) return;
    canvas.PushClip(pr);

    keel::ArenaTemp scratch = keel::get_scratch();
    keel::Array<Vec2> seg_pts(scratch.allocator());
    seg_pts.reserve(4096u);
    auto* gpuLayer = (!canvas.UsesCpuFramebuffer() && surfaceCache != nullptr)
        ? canvas.QueryRetainedLayerCanvas()
        : nullptr;

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible) continue;

        const keel::f64 yLo = s.rightYAxis ? st.y2Lo : st.yLo;
        const keel::f64 yHi = s.rightYAxis ? st.y2Hi : st.yHi;
        const bool yLog = s.rightYAxis ? ax.y2Log : ax.yLog;
        const bool y_rev = s.rightYAxis ? false : ax.yReverse;
        const keel::f64 effBaseVal = (s.kind == ChartKind::Area || s.kind == ChartKind::Stem)
            ? (yLog ? ((s.baseValue > 0.0) ? s.baseValue : keel::max(1e-300, yLo)) : s.baseValue)
            : s.baseValue;
        const Color line_col = AdaptNeutralInkForSurface(WithPlotAlpha(s.color), fig_bg);
        const keel::f32 lw = keel::max(0.8f, s.lineWidth);

        auto mapPt = [&](keel::f64 x, keel::f64 y) -> Vec2 {
            return Vec2(
                TickEngine::DataToScreenX(x, st.xLo, st.xHi, ax.xLog, ax.xReverse, pr),
                TickEngine::DataToScreenY(y, yLo, yHi, yLog, y_rev, pr)
            );
        };

        auto renderSignalCachedOrDirect = [&](keel::usize n, auto&& emitFn) {
            bool drewGpu = false;
            bool xMonoResolved = false;
            bool xMono = false;
            if (gpuLayer != nullptr && surfaceCache != nullptr && n >= 512u &&
                keel::is_finite(st.xLo) && keel::is_finite(st.xHi) && (st.xHi > st.xLo) &&
                keel::is_finite(yLo) && keel::is_finite(yHi) && (yHi > yLo)) {
                const keel::f64 uLo = ax.xLog ? keel::log10(keel::max(1e-300, st.xLo)) : st.xLo;
                const keel::f64 uHi = ax.xLog ? keel::log10(keel::max(1e-300, st.xHi)) : st.xHi;
                const keel::f64 vLo = yLog ? keel::log10(keel::max(1e-300, yLo)) : yLo;
                const keel::f64 vHi = yLog ? keel::log10(keel::max(1e-300, yHi)) : yHi;
                const keel::f64 uAxisSpan = uHi - uLo;
                const keel::f64 vAxisSpan = vHi - vLo;
                if (uAxisSpan > 0.0 && vAxisSpan > 0.0 &&
                    keel::is_finite(uLo) && keel::is_finite(uHi) &&
                    keel::is_finite(vLo) && keel::is_finite(vHi)) {
                    surfaceCache->EnsureLayerInstanceId();
                    const keel::i32 cacheSeriesId = (s.nodeId >= 0)
                        ? s.nodeId
                        : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(si) + 2);
                    PlotSurfaceCacheEntry* ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, si);
                    if (ce != nullptr) ce->lastUsedTick = ++surfaceCache->tick;

                    keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
                    keel::u64 xDigest = 0u, yDigest = 0u;
                    const bool bboxOk = resolveSignalTransformedBBox(
                        s, n, ax.xLog, yLog, effBaseVal, uAxisSpan, vAxisSpan, ce, ax.nodeId, cacheSeriesId,
                        sceneGeneration, uMin, uMax, vMin, vMax, xMono, xDigest, yDigest
                    );
                    xMonoResolved = true;
                    if (bboxOk) {
                        const keel::f32 effScale = keel::max(0.25f, canvas.GetScale());
                        const keel::f32 markerPad = s.marker.empty()
                            ? 0.0f
                            : (keel::clamp(s.markerSize * 0.55f, 0.8f, 64.0f) + lw);
                        const keel::i64 padPx = keel::as<keel::i64>(keel::ceil(
                            keel::as<keel::f64>((keel::max(lw, markerPad) + 2.5f) * effScale)
                        ));
                        const BakedAxisSubWindow winX = ComputeBakedAxisSubWindow(
                            uMin, uMax, uLo, uHi, keel::as<keel::f64>(pr.w * effScale), padPx
                        );
                        const BakedAxisSubWindow winY = ComputeBakedAxisSubWindow(
                            vMin, vMax, vLo, vHi, keel::as<keel::f64>(pr.h * effScale), padPx
                        );
                        if (!winX.visible || !winY.visible) {
                            return;
                        }
                        if (winX.canBake && winY.canBake) {
                            keel::i64 spanPxW = winX.spanPx;
                            keel::i64 spanPxH = winY.spanPx;
                            const keel::u64 domainKey = keel::hash_args(
                                hashDoubleBits(winX.bakeLo),
                                hashDoubleBits(winX.bakeHi),
                                hashDoubleBits(winY.bakeLo),
                                hashDoubleBits(winY.bakeHi),
                                ax.xLog ? 1 : 0,
                                yLog ? 1 : 0,
                                keel::round_i64(keel::as<keel::f64>(effScale) * 100.0)
                            );
                            if (ce != nullptr) {
                                if (ce->layerDomainKey == domainKey) {
                                    if (ce->lastSpanPxW >= 2 && keel::abs(spanPxW - ce->lastSpanPxW) <= 1) {
                                        spanPxW = ce->lastSpanPxW;
                                    }
                                    if (ce->lastSpanPxH >= 2 && keel::abs(spanPxH - ce->lastSpanPxH) <= 1) {
                                        spanPxH = ce->lastSpanPxH;
                                    }
                                }
                                ce->layerDomainKey = domainKey;
                                ce->lastSpanPxW = spanPxW;
                                ce->lastSpanPxH = spanPxH;
                            }
                            const keel::i64 totalPxW = spanPxW + 2 * padPx;
                            const keel::i64 totalPxH = spanPxH + 2 * padPx;
                            if (spanPxW >= 2 && spanPxH >= 2 && totalPxW <= 4096 && totalPxH <= 4096) {
                                const keel::f32 padLogical = keel::as<keel::f32>(padPx) / effScale;
                                const keel::f32 innerW = keel::as<keel::f32>(spanPxW) / effScale;
                                const keel::f32 innerH = keel::as<keel::f32>(spanPxH) / effScale;
                                const keel::f32 bakedW = keel::as<keel::f32>(totalPxW) / effScale;
                                const keel::f32 bakedH = keel::as<keel::f32>(totalPxH) / effScale;
                                const keel::f64 fx = ax.xReverse ? ((uHi - winX.bakeHi) / uAxisSpan) : ((winX.bakeLo - uLo) / uAxisSpan);
                                const keel::f64 fy = y_rev ? ((winY.bakeLo - vLo) / vAxisSpan) : ((vHi - winY.bakeHi) / vAxisSpan);
                                const Rect destRect(
                                    pr.x + keel::as<keel::f32>(fx) * pr.w - padLogical,
                                    pr.y + keel::as<keel::f32>(fy) * pr.h - padLogical,
                                    bakedW,
                                    bakedH
                                );

                                keel::Fnv1aHasher lh;
                                lh.add_int(0x53494732445F4C59ULL);
                                lh.add_int(ax.nodeId);
                                lh.add_int(s.nodeId);
                                lh.add_int(keel::to_underlying(s.kind));
                                lh.add_int(line_col.r); lh.add_int(line_col.g); lh.add_int(line_col.b); lh.add_int(line_col.a);
                                lh.add_int(fig_bg.r); lh.add_int(fig_bg.g); lh.add_int(fig_bg.b); lh.add_int(fig_bg.a);
                                lh.add_int(keel::to_underlying(s.lineStyle));
                                lh.add_int(keel::round_i64(keel::as<keel::f64>(lw) * 100.0));
                                lh.add_bytes(s.marker.data(), s.marker.size());
                                lh.add_int(keel::round_i64(keel::as<keel::f64>(s.markerSize) * 100.0));
                                lh.add_int(keel::to_underlying(s.markerEdgeMode));
                                lh.add_int(s.markerEdgeColor.r); lh.add_int(s.markerEdgeColor.g); lh.add_int(s.markerEdgeColor.b);
                                lh.add_int(keel::to_underlying(s.markerFaceMode));
                                lh.add_int(s.markerFaceColor.r); lh.add_int(s.markerFaceColor.g); lh.add_int(s.markerFaceColor.b);
                                lh.add_int(keel::to_underlying(s.faceMode));
                                lh.add_int(s.faceColor.r); lh.add_int(s.faceColor.g); lh.add_int(s.faceColor.b);
                                lh.add_int(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 1000.0));
                                lh.add_int(keel::to_underlying(s.edgeMode));
                                lh.add_int(s.edgeColor.r); lh.add_int(s.edgeColor.g); lh.add_int(s.edgeColor.b);
                                lh.add_int(hashDoubleBits(effBaseVal));
                                lh.add_int(ax.xLog ? 1 : 0);
                                lh.add_int(yLog ? 1 : 0);
                                lh.add_int(ax.xReverse ? 1 : 0);
                                lh.add_int(y_rev ? 1 : 0);
                                lh.add_int(s.isPreDecimated ? 1 : 0);
                                lh.add_int(s.x.size());
                                if (!s.x.empty()) lh.add_int(xDigest);
                                lh.add_int(s.y.size());
                                if (!s.y.empty()) lh.add_int(yDigest);
                                const keel::u64 baseLayerHash = lh.state;
                                if (winX.subWindowed || winY.subWindowed) {
                                    lh.add_int(1);
                                    lh.add_int(hashDoubleBits(winX.bakeLo));
                                    lh.add_int(hashDoubleBits(winX.bakeHi));
                                    lh.add_int(hashDoubleBits(winY.bakeLo));
                                    lh.add_int(hashDoubleBits(winY.bakeHi));
                                }
                                const keel::u64 layerKey = keel::hash_args(
                                    0x53494732445F4C59ULL,
                                    surfaceCache->layerInstanceId,
                                    surfaceCache->layerEpoch,
                                    ax.nodeId,
                                    s.nodeId,
                                    si
                                );
                                const keel::u64 layerHash = lh.state;
                                if (gpuLayer->DrawCachedLayer(layerKey, layerHash, destRect)) {
                                    drewGpu = true;
                                } else if (surfaceCache->allowScaledLayerReuse && ce != nullptr &&
                                           ce->hasBakedWindow && ce->bakedBaseHash == baseLayerHash &&
                                           ce->bakedInnerPxW > 0 && ce->bakedInnerPxH > 0) {
                                    const keel::f64 visLoU = keel::max(uMin, uLo);
                                    const keel::f64 visHiU = keel::min(uMax, uHi);
                                    const keel::f64 visLoV = keel::max(vMin, vLo);
                                    const keel::f64 visHiV = keel::min(vMax, vHi);
                                    const keel::f64 epsU = uAxisSpan * 1e-6;
                                    const keel::f64 epsV = vAxisSpan * 1e-6;
                                    const bool bakedCoversView =
                                        (visHiU < visLoU || (ce->bakedLoU <= visLoU + epsU && ce->bakedHiU >= visHiU - epsU)) &&
                                        (visHiV < visLoV || (ce->bakedLoV <= visLoV + epsV && ce->bakedHiV >= visHiV - epsV));
                                    if (bakedCoversView) {
                                        const keel::f32 bInnerW = keel::as<keel::f32>((ce->bakedHiU - ce->bakedLoU) / uAxisSpan) * pr.w;
                                        const keel::f32 bInnerH = keel::as<keel::f32>((ce->bakedHiV - ce->bakedLoV) / vAxisSpan) * pr.h;
                                        const keel::f64 bFx = ax.xReverse ? ((uHi - ce->bakedHiU) / uAxisSpan) : ((ce->bakedLoU - uLo) / uAxisSpan);
                                        const keel::f64 bFy = y_rev ? ((ce->bakedLoV - vLo) / vAxisSpan) : ((vHi - ce->bakedHiV) / vAxisSpan);
                                        const keel::f32 sPadW = (keel::as<keel::f32>(ce->bakedPadPx) / keel::as<keel::f32>(ce->bakedInnerPxW)) * bInnerW;
                                        const keel::f32 sPadH = (keel::as<keel::f32>(ce->bakedPadPx) / keel::as<keel::f32>(ce->bakedInnerPxH)) * bInnerH;
                                        const Rect scaledDest(
                                            pr.x + keel::as<keel::f32>(bFx) * pr.w - sPadW,
                                            pr.y + keel::as<keel::f32>(bFy) * pr.h - sPadH,
                                            bInnerW + 2.0f * sPadW,
                                            bInnerH + 2.0f * sPadH
                                        );
                                        if (gpuLayer->DrawCachedLayerScaled(layerKey, ce->bakedLayerHash, scaledDest, 2.25f)) {
                                            drewGpu = true;
                                        }
                                    }
                                }
                                if (!drewGpu) {
                                    const keel::f64 bakeXLo = ax.xLog ? keel::pow(10.0, winX.bakeLo) : winX.bakeLo;
                                    const keel::f64 bakeXHi = ax.xLog ? keel::pow(10.0, winX.bakeHi) : winX.bakeHi;
                                    const keel::f64 bakeYLo = yLog ? keel::pow(10.0, winY.bakeLo) : winY.bakeLo;
                                    const keel::f64 bakeYHi = yLog ? keel::pow(10.0, winY.bakeHi) : winY.bakeHi;
                                    DrawList localList;
                                    DrawListRecorder localRec(localList, &canvas);
                                    localRec.Begin(keel::as<keel::u32>(totalPxW), keel::as<keel::u32>(totalPxH), effScale);
                                    emitFn(
                                        localRec,
                                        Rect(padLogical, padLogical, innerW, innerH),
                                        bakeXLo, bakeXHi, bakeYLo, bakeYHi,
                                        winX.subWindowed && xMono
                                    );
                                    if (gpuLayer->BakeCachedLayer(layerKey, layerHash, Vec2{bakedW, bakedH}, localList)) {
                                        if (ce != nullptr) {
                                            ce->bakedInnerPxW = spanPxW;
                                            ce->bakedInnerPxH = spanPxH;
                                            ce->bakedPadPx = padPx;
                                            ce->bakedBaseHash = baseLayerHash;
                                            ce->bakedLayerHash = layerHash;
                                            ce->bakedLoU = winX.bakeLo;
                                            ce->bakedHiU = winX.bakeHi;
                                            ce->bakedLoV = winY.bakeLo;
                                            ce->bakedHiV = winY.bakeHi;
                                            ce->hasBakedWindow = true;
                                        }
                                        drewGpu = gpuLayer->DrawCachedLayer(layerKey, layerHash, destRect);
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if (!drewGpu) {
                if (!xMonoResolved) {
                    xMono = (n >= 64u) ? isMonotonicNonDecreasingExact(s.x, n) : false;
                }
                emitFn(canvas, pr, st.xLo, st.xHi, yLo, yHi, xMono);
            }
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

            auto emitLine = [&](ICanvas& target, Rect mapRect,
                                keel::f64 mapXLo, keel::f64 mapXHi,
                                keel::f64 mapYLo, keel::f64 mapYHi,
                                bool cullMonotonicX) {
                keel::usize iStart = 0u;
                keel::usize iEnd = n;
                const bool hasPatternedStroke = (s.lineStyle != LineStyle::Solid && s.lineStyle != LineStyle::None);
                if (cullMonotonicX && !hasPatternedStroke) {
                    computeMonotonicXSlice(s.x, n, mapXLo, mapXHi, true, iStart, iEnd);
                }
                if (iEnd <= iStart) return;

                auto mapLocal = [&](keel::f64 x, keel::f64 y) -> Vec2 {
                    return Vec2(
                        TickEngine::DataToScreenX(x, mapXLo, mapXHi, ax.xLog, ax.xReverse, mapRect),
                        TickEngine::DataToScreenY(y, mapYLo, mapYHi, yLog, y_rev, mapRect)
                    );
                };

                if (s.lineStyle != LineStyle::None && n >= 2u) {
                    seg_pts.clear();
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
                    const keel::usize visCount = iEnd - iStart;
                    if (!ax.xLog && !yLog && (mapXHi > mapXLo) && (mapYHi > mapYLo) && visCount >= 32u) {
                        keel::ArenaTemp pScratch = keel::get_scratch();
                        keel::Array<Vec2> projPts(pScratch.allocator());
                        keel::Array<keel::u8> projValid(pScratch.allocator());
                        projPts.resize(visCount);
                        projValid.resize(visCount);
                        detail::ProjectLinearSeriesToScreenHwy(
                            s.x.data(), s.y.data(), iStart, visCount,
                            mapXLo, 1.0 / (mapXHi - mapXLo),
                            mapYLo, 1.0 / (mapYHi - mapYLo),
                            ax.xReverse, y_rev,
                            mapRect.x, mapRect.y, mapRect.w, mapRect.h,
                            projPts.data(), projValid.data()
                        );
                        for (keel::usize k = 0u; k < visCount; ++k) {
                            if (!projValid[k]) {
                                if (seg_pts.size() >= 2u) {
                                    MarkerPainter::DrawStyledPolyline(target, seg_pts, s.lineStyle, line_col, lw);
                                }
                                seg_pts.clear();
                                continue;
                            }
                            seg_pts.push_back(projPts[k]);
                        }
                    } else
#endif
                    {
                        for (keel::usize i = iStart; i < iEnd; ++i) {
                            const keel::f64 xv = s.x[i];
                            const keel::f64 yv = s.y[i];
                            if (!keel::is_finite(xv) || !keel::is_finite(yv) ||
                                (ax.xLog && xv <= 0.0) || (yLog && yv <= 0.0)) {
                                if (seg_pts.size() >= 2u) {
                                    MarkerPainter::DrawStyledPolyline(target, seg_pts, s.lineStyle, line_col, lw);
                                }
                                seg_pts.clear();
                                continue;
                            }
                            seg_pts.push_back(mapLocal(xv, yv));
                        }
                    }
                    if (seg_pts.size() >= 2u) {
                        MarkerPainter::DrawStyledPolyline(target, seg_pts, s.lineStyle, line_col, lw);
                    }
                } else if (n == 1u && s.marker.empty() && keel::is_finite(s.x[0u]) && keel::is_finite(s.y[0u])) {
                    const Vec2 p = mapLocal(s.x[0u], s.y[0u]);
                    target.DrawRoundRect(Rect(p.x - 2.0f, p.y - 2.0f, 4.0f, 4.0f), 2.0f, line_col);
                }

                if (!s.marker.empty()) {
                    Color me{}, mf{};
                    bool de = false, df = false;
                    resolveMarkerColors(s, fig_bg, me, de, mf, df);
                    const keel::f32 mr = keel::clamp(s.markerSize * 0.55f, 0.8f, 64.0f);
                    const keel::usize stride = (s.isPreDecimated && n > 1200u) ? (n / 600u) : 1u;
                    const keel::usize mStart = ((iStart + stride - 1u) / stride) * stride;
                    for (keel::usize i = mStart; i < iEnd; i += stride) {
                        if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) continue;
                        MarkerPainter::DrawMarker(target, mapLocal(s.x[i], s.y[i]), s.marker, mr, me, de, mf, df, lw);
                    }
                }
            };
            renderSignalCachedOrDirect(n, emitLine);
            break;
        }
        case ChartKind::Stairs: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;

            auto emitStairs = [&](ICanvas& target, Rect mapRect,
                                  keel::f64 mapXLo, keel::f64 mapXHi,
                                  keel::f64 mapYLo, keel::f64 mapYHi,
                                  bool cullMonotonicX) {
                keel::usize iStart = 0u;
                keel::usize iEnd = n;
                const bool hasPatternedStroke = (s.lineStyle != LineStyle::Solid && s.lineStyle != LineStyle::None);
                if (cullMonotonicX && !hasPatternedStroke) {
                    computeMonotonicXSlice(s.x, n, mapXLo, mapXHi, true, iStart, iEnd);
                }
                if (iEnd <= iStart) return;

                auto mapLocal = [&](keel::f64 x, keel::f64 y) -> Vec2 {
                    return Vec2(
                        TickEngine::DataToScreenX(x, mapXLo, mapXHi, ax.xLog, ax.xReverse, mapRect),
                        TickEngine::DataToScreenY(y, mapYLo, mapYHi, yLog, y_rev, mapRect)
                    );
                };

                seg_pts.clear();
                for (keel::usize i = iStart; i < iEnd; ++i) {
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) {
                        if (seg_pts.size() >= 2u) {
                            MarkerPainter::DrawStyledPolyline(target, seg_pts, s.lineStyle, line_col, lw);
                        }
                        seg_pts.clear();
                        continue;
                    }
                    const Vec2 cur = mapLocal(s.x[i], s.y[i]);
                    if (!seg_pts.empty()) {
                        const Vec2 prev = seg_pts.back();
                        seg_pts.push_back(Vec2(cur.x, prev.y));
                    }
                    seg_pts.push_back(cur);
                }
                if (seg_pts.size() >= 2u) {
                    MarkerPainter::DrawStyledPolyline(target, seg_pts, s.lineStyle, line_col, lw);
                }
                if (!s.marker.empty()) {
                    Color me{}, mf{};
                    bool de = false, df = false;
                    resolveMarkerColors(s, fig_bg, me, de, mf, df);
                    const keel::f32 mr = keel::clamp(s.markerSize * 0.55f, 0.8f, 64.0f);
                    const keel::usize stride = (s.isPreDecimated && n > 1200u) ? (n / 600u) : 1u;
                    const keel::usize mStart = ((iStart + stride - 1u) / stride) * stride;
                    for (keel::usize i = mStart; i < iEnd; i += stride) {
                        if (keel::is_finite(s.x[i]) && keel::is_finite(s.y[i])) {
                            MarkerPainter::DrawMarker(target, mapLocal(s.x[i], s.y[i]), s.marker, mr, me, de, mf, df, lw);
                        }
                    }
                }
            };
            renderSignalCachedOrDirect(n, emitStairs);
            break;
        }
        case ChartKind::Stem: {
            if (s.is3D) break;
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            const keel::f32 base_y = TickEngine::DataToScreenY(effBaseVal, yLo, yHi, yLog, y_rev, pr);
            canvas.DrawLine(Vec2(pr.x, base_y), Vec2(pr.Right(), base_y), ResolveFigureInk(fig_bg).WithAlpha(165u), 1.0f);

            auto emitStem = [&](ICanvas& target, Rect mapRect,
                                keel::f64 mapXLo, keel::f64 mapXHi,
                                keel::f64 mapYLo, keel::f64 mapYHi,
                                bool cullMonotonicX) {
                keel::usize iStart = 0u;
                keel::usize iEnd = n;
                if (cullMonotonicX) {
                    computeMonotonicXSlice(s.x, n, mapXLo, mapXHi, true, iStart, iEnd);
                }
                if (iEnd <= iStart) return;

                const keel::f32 localBaseY = TickEngine::DataToScreenY(effBaseVal, mapYLo, mapYHi, yLog, y_rev, mapRect);
                Color me{}, mf{};
                bool de = false, df = false;
                resolveMarkerColors(s, fig_bg, me, de, mf, df);
                const keel::f32 mr = keel::clamp(s.markerSize * 0.55f, 0.8f, 64.0f);

                for (keel::usize i = iStart; i < iEnd; ++i) {
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) continue;
                    const Vec2 pt(
                        TickEngine::DataToScreenX(s.x[i], mapXLo, mapXHi, ax.xLog, ax.xReverse, mapRect),
                        TickEngine::DataToScreenY(s.y[i], mapYLo, mapYHi, yLog, y_rev, mapRect)
                    );
                    MarkerPainter::DrawStyledSegment(target, Vec2(pt.x, localBaseY), pt, s.lineStyle, line_col, lw);
                    if (!s.marker.empty()) {
                        MarkerPainter::DrawMarker(target, pt, s.marker, mr, me, de, mf, df, lw);
                    }
                }
            };
            renderSignalCachedOrDirect(n, emitStem);
            break;
        }
        case ChartKind::Area: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n < 2u) break;
            const keel::u8 alpha = keel::as<keel::u8>(keel::clamp(s.faceAlpha, 0.0f, 1.0f) * 210.0f);
            const Color fill_col = WithPlotAlpha(s.faceColor, alpha);

            auto emitArea = [&](ICanvas& target, Rect mapRect,
                                keel::f64 mapXLo, keel::f64 mapXHi,
                                keel::f64 mapYLo, keel::f64 mapYHi,
                                bool cullMonotonicX) {
                keel::usize iStart = 0u;
                keel::usize iEnd = n;
                const bool hasPatternedEdge = (s.edgeMode != ColorMode::None &&
                                               s.lineStyle != LineStyle::Solid &&
                                               s.lineStyle != LineStyle::None);
                if (cullMonotonicX && !hasPatternedEdge) {
                    computeMonotonicXSlice(s.x, n, mapXLo, mapXHi, true, iStart, iEnd);
                }
                if (iEnd <= iStart + 1u) return;

                const keel::f32 localBaseY = TickEngine::DataToScreenY(effBaseVal, mapYLo, mapYHi, yLog, y_rev, mapRect);

                VectorPath poly;
                seg_pts.clear();
                auto flushArea = [&]() {
                    if (seg_pts.size() < 2u) { seg_pts.clear(); return; }
                    poly.Clear();
                    poly.MoveTo(Vec2(seg_pts[0u].x, localBaseY));
                    for (keel::usize k = 0u; k < seg_pts.size(); ++k) {
                        poly.LineTo(seg_pts[k]);
                    }
                    poly.LineTo(Vec2(seg_pts.back().x, localBaseY));
                    poly.Close();
                    PathPaint pp{};
                    pp.fillColor = fill_col;
                    pp.renderFill = (s.faceMode != ColorMode::None);
                    target.DrawPath(poly, pp);
                    if (s.edgeMode != ColorMode::None && s.lineStyle != LineStyle::None) {
                        MarkerPainter::DrawStyledPolyline(target, seg_pts, s.lineStyle, WithPlotAlpha(s.edgeColor), lw);
                    }
                    seg_pts.clear();
                };

                for (keel::usize i = iStart; i < iEnd; ++i) {
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i])) {
                        flushArea();
                        continue;
                    }
                    seg_pts.push_back(Vec2(
                        TickEngine::DataToScreenX(s.x[i], mapXLo, mapXHi, ax.xLog, ax.xReverse, mapRect),
                        TickEngine::DataToScreenY(s.y[i], mapYLo, mapYHi, yLog, y_rev, mapRect)
                    ));
                }
                flushArea();
            };
            renderSignalCachedOrDirect(n, emitArea);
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
            const keel::f32 lx = (tx - pt.x) + align_x * (text_w - lw_px);
            const keel::f32 ly = (ty - pt.y) + keel::as<keel::f32>(k) * line_h;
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
    const keel::f32 base_fs = box.tickFontSize;
    const keel::f32 lbl_fs = box.labelFontSize;
    const keel::f32 title_fs = box.titleFontSize;
    const keel::f32 sub_fs = box.subtitleFontSize;
    const bool has_cell = (box.cellBoundRect.w > 8.0f && box.cellBoundRect.h > 8.0f);
    const Rect cell = box.cellBoundRect;

    auto drawClippedTitleAndSubtitle = [&]() {
        const bool draw_title = box.showTitle && ax.titleVisible && !ax.title.empty();
        const bool draw_sub = draw_title && box.showSubtitle && !ax.subtitle.empty();
        if (!draw_title) return;

        const keel::f32 max_w = (box.maxTitleWidth > 4.0f)
            ? box.maxTitleWidth
            : (has_cell ? keel::max(8.0f, cell.w - 6.0f) : keel::max(pr.w, box.outerRect.w));
        const keel::f32 title_h = title_fs * 1.25f;
        const keel::f32 sub_h = sub_fs * 1.15f;
        const keel::f32 min_y = has_cell ? (cell.y + 1.0f) : 0.0f;

        auto drawCenteredBounded = [&](keel::StringRef text, keel::f32 y, keel::f32 h, keel::f32 fs, FontStyle style) {
            auto trunc = TextUtil::TruncateWithEllipsis(text, max_w, fs, &canvas);
            if (trunc.empty()) return;
            keel::f32 tw = canvas.MeasureTextStyled(trunc.as_ref(), fs, style).x;
            if (style != FontStyle::Regular && tw > max_w && max_w > 12.0f) {
                keel::f32 fit_w = max_w * (max_w / tw) * 0.98f;
                trunc = TextUtil::TruncateWithEllipsis(text, fit_w, fs, &canvas);
                tw = canvas.MeasureTextStyled(trunc.as_ref(), fs, style).x;
            }
            if (trunc.empty()) return;
            keel::f32 tx = pr.Center().x - tw * 0.5f;
            if (has_cell) {
                tx = keel::clamp(tx, cell.x + 3.0f, keel::max(cell.x + 3.0f, cell.Right() - 3.0f - tw));
            }
            canvas.DrawTextBoxStyled(trunc.as_ref(), Rect(tx, y, tw + 2.0f, h), fs, fg, style, 0.0f, 0.5f);
        };

        bool has_y_sci = false;
        if (ax.visible && box.showTickLabels) {
            const ComputedAxisTicks yt = ax.yLog
                ? TickEngine::ComputeLog10(st.yLo, st.yHi, pr.h, ax.yTicks, ax.yTickLabels)
                : TickEngine::ComputeLinear(st.yLo, st.yHi, pr.h, false, ax.yTicks, ax.yTickLabels);
            has_y_sci = (yt.sciExponent != 0);
        }
        const keel::f32 tick_top_clear = (ax.visible && box.showTickLabels)
            ? (has_y_sci ? (base_fs * 0.90f + 6.0f) : (base_fs * 0.65f + 3.0f))
            : 3.0f;
        if (draw_sub) {
            const keel::f32 ty = keel::max(min_y, pr.y - title_h - sub_h - tick_top_clear - 2.0f);
            const keel::f32 sy = ty + title_h + 1.0f;
            drawCenteredBounded(ax.title, ty, title_h, title_fs, FontStyle::Bold);
            drawCenteredBounded(ax.subtitle, sy, sub_h, sub_fs, FontStyle::Regular);
        } else {
            const keel::f32 ty = keel::max(min_y, pr.y - title_h - tick_top_clear);
            drawCenteredBounded(ax.title, ty, title_h, title_fs, FontStyle::Bold);
        }
    };

    if (!ax.visible) {
        drawClippedTitleAndSubtitle();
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
    drawClippedTitleAndSubtitle();

    // XLabel
    if (box.showAxisLabels && ax.xLabelVisible && !ax.xLabel.empty()) {
        const keel::f32 tick_band_h = box.xTickBandHeight;
        keel::f32 xl_min_x = has_cell ? keel::max(cell.x + 2.0f, pr.x - 12.0f) : (pr.x - 12.0f);
        keel::f32 xl_max_x = has_cell ? keel::min(cell.Right() - 2.0f, pr.Right() + 12.0f) : (pr.Right() + 12.0f);
        if (ax.visible && box.showTickLabels) {
            const ComputedAxisTicks xt = ax.xLog
                ? TickEngine::ComputeLog10(st.xLo, st.xHi, pr.w, ax.xTicks, ax.xTickLabels)
                : TickEngine::ComputeLinear(st.xLo, st.xHi, pr.w, true, ax.xTicks, ax.xTickLabels);
            if (xt.sciExponent != 0) {
                const keel::String exp_str = keel::format("×10^{}", xt.sciExponent);
                const keel::f32 etw = canvas.MeasureText(exp_str, base_fs * 0.90f).x;
                if ((pr.Right() - etw - 8.0f) - xl_min_x >= 24.0f) {
                    xl_max_x = keel::min(xl_max_x, pr.Right() - etw - 8.0f);
                }
            }
        }
        const keel::f32 max_xw = keel::max(16.0f, xl_max_x - xl_min_x);
        const auto trunc_xl = TextUtil::TruncateWithEllipsis(ax.xLabel, max_xw, lbl_fs, &canvas);
        if (!trunc_xl.empty()) {
            const keel::f32 xlh = lbl_fs * 1.25f;
            keel::f32 ly = pr.Bottom() + (box.showTickLabels ? (tick_band_h + 3.0f) : 4.0f);
            if (has_cell) {
                ly = keel::min(ly, cell.Bottom() - 1.0f - xlh);
            }
            const keel::f32 tw = canvas.MeasureText(trunc_xl.as_ref(), lbl_fs).x;
            const keel::f32 lx = keel::clamp(pr.Center().x - tw * 0.5f, xl_min_x, keel::max(xl_min_x, xl_max_x - tw));
            canvas.DrawTextBox(trunc_xl.as_ref(), Rect(lx, ly, tw + 2.0f, xlh), lbl_fs, fg, 0.0f, 0.5f);
        }
    }

    // YLabel (rotated -90 deg: ink spans x in [lx, lx + line_h], y in [pos.y - tw, pos.y])
    if (box.showAxisLabels && ax.yLabelVisible && !ax.yLabel.empty()) {
        const keel::f32 max_ytick_avail = has_cell ? keel::max(8.0f, pr.x - 6.0f - cell.x) : 80.0f;
        keel::f32 max_ytick_w = 0.0f;
        if (box.showTickLabels) {
            const ComputedAxisTicks yt = ax.yLog
                ? TickEngine::ComputeLog10(st.yLo, st.yHi, pr.h, ax.yTicks, ax.yTickLabels)
                : TickEngine::ComputeLinear(st.yLo, st.yHi, pr.h, false, ax.yTicks, ax.yTickLabels);
            for (keel::usize i = 0u; i < yt.majorValues.size() && i < yt.majorLabels.size(); ++i) {
                const keel::f32 sy = keel::round(TickEngine::DataToScreenY(yt.majorValues[i], st.yLo, st.yHi, ax.yLog, ax.yReverse, pr));
                if (sy < pr.y - 0.5f || sy > pr.Bottom() + 0.5f) continue;
                const keel::StringRef raw_lbl = yt.majorLabels[i];
                if (raw_lbl.empty()) continue;
                const auto trunc_tk = TextUtil::TruncateWithEllipsis(raw_lbl, max_ytick_avail, base_fs, &canvas);
                if (!trunc_tk.empty()) {
                    max_ytick_w = keel::max(max_ytick_w, canvas.MeasureText(trunc_tk.as_ref(), base_fs).x);
                }
            }
        }
        const keel::f32 max_yh = has_cell ? keel::min(keel::max(16.0f, pr.h + 4.0f), cell.h - 4.0f) : keel::max(16.0f, pr.h + 4.0f);
        const auto trunc_yl = TextUtil::TruncateWithEllipsis(ax.yLabel, max_yh, lbl_fs, &canvas);
        if (!trunc_yl.empty()) {
            Vec2 ysz = canvas.MeasureTextStyled(trunc_yl.as_ref(), lbl_fs, FontStyle::Regular);
            ysz.y = keel::max(ysz.y, canvas.GetLineHeight(lbl_fs));
            const keel::f32 tw = ysz.x;
            const keel::f32 ytick_left = box.showTickLabels ? (pr.x - 5.0f - max_ytick_w) : (pr.x - 2.0f);
            const keel::f32 label_gap = keel::round(keel::clamp(4.5f * (base_fs / 10.5f), 3.0f, 6.0f));
            const keel::f32 min_right_x = (has_cell ? (cell.x + 1.0f) : 1.0f) + ysz.y;
            const keel::f32 right_edge_x = keel::max(min_right_x, ytick_left - label_gap);
            keel::f32 cy = pr.Center().y;
            if (has_cell) {
                cy = keel::clamp(cy, cell.y + 2.0f + tw * 0.5f, keel::max(cell.y + 2.0f + tw * 0.5f, cell.Bottom() - 2.0f - tw * 0.5f));
            }
            if (right_edge_x <= ytick_left - 1.5f) {
                keel::discard(TextUtil::DrawRotatedText(
                    canvas, trunc_yl.as_ref(), Vec2(right_edge_x, cy),
                    lbl_fs, y_left_col, FontStyle::Regular, -90.0f, 0.5f, 1.0f
                ));
            }
        }
    }

    // Right YLabel (`yyaxis right`, rotated +90 deg: ink spans x in [rx - line_h, rx], y in [pos.y, pos.y + tw])
    if (ax.yyEnabled && box.showAxisLabels && ax.y2LabelVisible && !ax.yLabel2.empty()) {
        const keel::f32 max_y2tick_avail = has_cell ? keel::max(8.0f, cell.Right() - 6.0f - pr.Right()) : 80.0f;
        keel::f32 max_y2tick_w = 0.0f;
        if (box.showTickLabels) {
            const ComputedAxisTicks y2t = ax.y2Log
                ? TickEngine::ComputeLog10(st.y2Lo, st.y2Hi, pr.h)
                : TickEngine::ComputeLinear(st.y2Lo, st.y2Hi, pr.h, false);
            for (keel::usize i = 0u; i < y2t.majorValues.size() && i < y2t.majorLabels.size(); ++i) {
                const keel::f32 sy = keel::round(TickEngine::DataToScreenY(y2t.majorValues[i], st.y2Lo, st.y2Hi, ax.y2Log, false, pr));
                if (sy < pr.y - 0.5f || sy > pr.Bottom() + 0.5f) continue;
                const keel::StringRef raw_lbl = y2t.majorLabels[i];
                if (raw_lbl.empty()) continue;
                const auto trunc_tk = TextUtil::TruncateWithEllipsis(raw_lbl, max_y2tick_avail, base_fs, &canvas);
                if (!trunc_tk.empty()) {
                    max_y2tick_w = keel::max(max_y2tick_w, canvas.MeasureText(trunc_tk.as_ref(), base_fs).x);
                }
            }
        }
        const keel::f32 max_y2h = has_cell ? keel::min(keel::max(16.0f, pr.h + 4.0f), cell.h - 4.0f) : keel::max(16.0f, pr.h + 4.0f);
        const auto trunc_y2l = TextUtil::TruncateWithEllipsis(ax.yLabel2, max_y2h, lbl_fs, &canvas);
        if (!trunc_y2l.empty()) {
            const Color y_right_col = ax.hasYRightColor ? WithPlotAlpha(ax.yRightColor) : Color(217u, 83u, 25u, 255u);
            Vec2 y2sz = canvas.MeasureTextStyled(trunc_y2l.as_ref(), lbl_fs, FontStyle::Regular);
            y2sz.y = keel::max(y2sz.y, canvas.GetLineHeight(lbl_fs));
            const keel::f32 tw = y2sz.x;
            const keel::f32 y2tick_right = box.showTickLabels ? (pr.Right() + 5.0f + max_y2tick_w) : (pr.Right() + 2.0f);
            const keel::f32 label_gap = keel::round(keel::clamp(4.5f * (base_fs / 10.5f), 3.0f, 6.0f));
            const keel::f32 ideal_left_x = y2tick_right + label_gap;
            const keel::f32 max_left_x = has_cell ? (cell.Right() - 1.0f - y2sz.y) : ideal_left_x;
            const keel::f32 left_edge_x = keel::min(max_left_x, ideal_left_x);
            keel::f32 cy = pr.Center().y;
            if (has_cell) {
                cy = keel::clamp(cy, cell.y + 2.0f + tw * 0.5f, keel::max(cell.y + 2.0f + tw * 0.5f, cell.Bottom() - 2.0f - tw * 0.5f));
            }
            if (left_edge_x >= y2tick_right + 1.5f) {
                keel::discard(TextUtil::DrawRotatedText(
                    canvas, trunc_y2l.as_ref(), Vec2(left_edge_x, cy),
                    lbl_fs, y_right_col, FontStyle::Regular, 90.0f, 0.5f, 1.0f
                ));
            }
        }
    }
}

} // namespace guikit::plot

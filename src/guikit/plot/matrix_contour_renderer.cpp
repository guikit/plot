#include "guikit/plot/matrix_contour_renderer.hpp"

#include "keel/hash.h"
#include "keel/math.h"
#include "keel/memory.h"
#include "keel/number.h"
#include "keel/static_array.h"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/tick_engine.hpp"

namespace guikit::plot {

namespace {

[[nodiscard]] keel::u32 packAbgr(keel::u8 r, keel::u8 g, keel::u8 b, keel::u8 a = 255u) noexcept {
    return (keel::as<keel::u32>(a) << 24u) |
           (keel::as<keel::u32>(b) << 16u) |
           (keel::as<keel::u32>(g) << 8u)  |
           keel::as<keel::u32>(r);
}

[[nodiscard]] keel::f64 gridCoordX(const SeriesSceneView& s, keel::usize r, keel::usize c, keel::usize cols) noexcept {
    const keel::usize rows = keel::as<keel::usize>(s.gridRows);
    if (rows >= 2u && r < rows && s.x.size() >= rows * cols) {
        return s.x[r * cols + c];
    }
    if (c < s.x.size()) {
        return s.x[c];
    }
    return keel::as<keel::f64>(c + 1u);
}

[[nodiscard]] keel::f64 gridCoordY(const SeriesSceneView& s, keel::usize r, keel::usize c, keel::usize cols) noexcept {
    const keel::usize rows = keel::as<keel::usize>(s.gridRows);
    if (rows >= 2u && r < rows && s.y.size() >= rows * cols) {
        return s.y[r * cols + c];
    }
    if (r < s.y.size()) {
        return s.y[r];
    }
    return keel::as<keel::f64>(r + 1u);
}

struct ValVertex {
    keel::f32 sx = 0.0f;
    keel::f32 sy = 0.0f;
    keel::f64 val = 0.0;
};

// Clips polygon `in_pts[0..in_n-1]` against `val >= thresh` (if `keep_ge`) or `val <= thresh` (if `!keep_ge`).
[[nodiscard]] keel::usize clipValPoly(
    const ValVertex* in_pts,
    keel::usize in_n,
    keel::f64 thresh,
    bool keep_ge,
    ValVertex* out_pts
) noexcept {
    if (in_n == 0u) return 0u;
    auto inside = [&](const ValVertex& v) noexcept -> bool {
        return keep_ge ? (v.val >= thresh) : (v.val <= thresh);
    };
    keel::usize out_n = 0u;
    ValVertex prev = in_pts[in_n - 1u];
    bool prev_in = inside(prev);
    for (keel::usize i = 0u; i < in_n; ++i) {
        const ValVertex cur = in_pts[i];
        const bool cur_in = inside(cur);
        if (cur_in != prev_in) {
            const keel::f64 dv = cur.val - prev.val;
            const keel::f32 t = (keel::abs(dv) > 1e-15)
                ? keel::as<keel::f32>(keel::clamp((thresh - prev.val) / dv, 0.0, 1.0))
                : 0.5f;
            out_pts[out_n++] = ValVertex{
                prev.sx + (cur.sx - prev.sx) * t,
                prev.sy + (cur.sy - prev.sy) * t,
                thresh
            };
        }
        if (cur_in) {
            out_pts[out_n++] = cur;
        }
        prev = cur;
        prev_in = cur_in;
    }
    return out_n;
}

void drawImageOrHeatmap(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const SeriesSceneView& s,
    Color fig_bg
) {
    const Rect pr = box.plotRect;
    const keel::usize img_r = keel::as<keel::usize>(s.imageRows);
    const keel::usize img_c = keel::as<keel::usize>(s.imageCols);
    if (img_r == 0u || img_c == 0u || s.imagePixels.empty()) return;

    const bool ry = s.rightYAxis && ax.yyEnabled;
    const keel::f64 yLo = ry ? state.y2Lo : state.yLo;
    const keel::f64 yHi = ry ? state.y2Hi : state.yHi;
    const bool yLog = ry ? ax.y2Log : ax.yLog;

    // Determine data-space pixel center bounds (preserve true source grid resolution when LOD-downsampled)
    const keel::usize orig_r = (s.gridRows > 0u) ? keel::as<keel::usize>(s.gridRows) : img_r;
    const keel::usize orig_c = (s.gridCols > 0u) ? keel::as<keel::usize>(s.gridCols) : img_c;
    keel::f64 x_first = 1.0;
    keel::f64 x_last = keel::as<keel::f64>(orig_c);
    if (!s.x.empty()) {
        x_first = s.x[0u];
        x_last = (s.x.size() >= 2u) ? s.x[s.x.size() - 1u] : x_first;
    }
    keel::f64 y_first = 1.0;
    keel::f64 y_last = keel::as<keel::f64>(orig_r);
    if (!s.y.empty()) {
        y_first = s.y[0u];
        y_last = (s.y.size() >= 2u) ? s.y[s.y.size() - 1u] : y_first;
    }

    const keel::f64 hx = (orig_c > 1u) ? (0.5 * (x_last - x_first) / keel::as<keel::f64>(orig_c - 1u)) : 0.5;
    const keel::f64 hy = (orig_r > 1u) ? (0.5 * (y_last - y_first) / keel::as<keel::f64>(orig_r - 1u)) : 0.5;

    const keel::f32 sx0 = TickEngine::DataToScreenX(x_first - hx, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
    const keel::f32 sx1 = TickEngine::DataToScreenX(x_last + hx, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
    const keel::f32 sy0 = TickEngine::DataToScreenY(y_first - hy, yLo, yHi, yLog, ax.yReverse, pr);
    const keel::f32 sy1 = TickEngine::DataToScreenY(y_last + hy, yLo, yHi, yLog, ax.yReverse, pr);
    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) {
        return;
    }

    const bool flip_x = (sx1 < sx0);
    // Row 0 of `imagePixels` corresponds to `y_first - hy`; if `sy0 > sy1` (normal YDir='normal' where Y increases upward),
    // row 0 is at the bottom of `dest_rect` so we flip rows vertically into screen top-to-bottom order!
    const bool flip_y = (sy0 > sy1);

    const Rect dest_rect(
        keel::min(sx0, sx1),
        keel::min(sy0, sy1),
        keel::max(1.0f, keel::abs(sx1 - sx0)),
        keel::max(1.0f, keel::abs(sy1 - sy0))
    );

    const keel::u8 opacity = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    if (opacity == 0u) return;

    keel::Array<keel::u32> abgr;
    abgr.resize(img_r * img_c, 0u);

    if (s.kind == ChartKind::ImageRgb) {
        if (s.imagePixels.size() < img_r * img_c * 4u) return;
        for (keel::usize dr = 0u; dr < img_r; ++dr) {
            const keel::usize sr = flip_y ? (img_r - 1u - dr) : dr;
            for (keel::usize dc = 0u; dc < img_c; ++dc) {
                const keel::usize sc = flip_x ? (img_c - 1u - dc) : dc;
                const keel::usize base = (sr * img_c + sc) * 4u;
                abgr[dr * img_c + dc] = packAbgr(
                    s.imagePixels[base + 0u],
                    s.imagePixels[base + 1u],
                    s.imagePixels[base + 2u],
                    s.imagePixels[base + 3u]
                );
            }
        }
    } else {
        if (s.imagePixels.size() < img_r * img_c) return;
        for (keel::usize dr = 0u; dr < img_r; ++dr) {
            const keel::usize sr = flip_y ? (img_r - 1u - dr) : dr;
            for (keel::usize dc = 0u; dc < img_c; ++dc) {
                const keel::usize sc = flip_x ? (img_c - 1u - dc) : dc;
                const keel::u8 idx = s.imagePixels[sr * img_c + sc];
                if (idx == 255u) {
                    // NaN / missing cell
                    abgr[dr * img_c + dc] = packAbgr(240u, 240u, 240u, 0u);
                } else if (!ax.colormapLut.empty()) {
                    const keel::usize li = keel::min<keel::usize>(
                        ax.colormapLut.size() - 1u,
                        (keel::as<keel::usize>(idx) * (ax.colormapLut.size() - 1u)) / 254u
                    );
                    const Color c = ax.colormapLut[li];
                    abgr[dr * img_c + dc] = packAbgr(c.r, c.g, c.b, 255u);
                } else {
                    abgr[dr * img_c + dc] = packAbgr(idx, idx, idx, 255u);
                }
            }
        }
    }

    const PixelRef pref(abgr, keel::as<keel::u32>(img_c), keel::as<keel::u32>(img_r));
    keel::discard(canvas.DrawPixels(pref, dest_rect, 0.0f, opacity));

    // Heatmap cell borders + numeric cell value labels
    if (s.kind == ChartKind::Heatmap) {
        const keel::f32 cw = dest_rect.w / keel::as<keel::f32>(img_c);
        const keel::f32 ch = dest_rect.h / keel::as<keel::f32>(img_r);

        if (cw >= 8.0f && ch >= 8.0f) {
            const Color grid_c = ResolveFigureSubtleStroke(fig_bg, 65u);
            for (keel::usize c = 1u; c < img_c; ++c) {
                const keel::f32 gx = dest_rect.x + keel::as<keel::f32>(c) * cw;
                canvas.DrawLine({gx, dest_rect.y}, {gx, dest_rect.Bottom()}, grid_c, 0.75f);
            }
            for (keel::usize r = 1u; r < img_r; ++r) {
                const keel::f32 gy = dest_rect.y + keel::as<keel::f32>(r) * ch;
                canvas.DrawLine({dest_rect.x, gy}, {dest_rect.Right(), gy}, grid_c, 0.75f);
            }
        }

        if (ax.cellLabelVisible && cw >= 28.0f && ch >= 14.0f && s.z.size() >= img_r * img_c) {
            const keel::f32 fs = keel::clamp(keel::min(ax.fontSize, ch * 0.45f), 8.0f, 13.0f);
            char num_buf[32];
            for (keel::usize dr = 0u; dr < img_r; ++dr) {
                const keel::usize sr = flip_y ? (img_r - 1u - dr) : dr;
                const keel::f32 ry_px = dest_rect.y + keel::as<keel::f32>(dr) * ch;
                if (ry_px > pr.Bottom() || ry_px + ch < pr.y) continue;
                for (keel::usize dc = 0u; dc < img_c; ++dc) {
                    const keel::usize sc = flip_x ? (img_c - 1u - dc) : dc;
                    const keel::f32 rx_px = dest_rect.x + keel::as<keel::f32>(dc) * cw;
                    if (rx_px > pr.Right() || rx_px + cw < pr.x) continue;

                    const keel::f64 val = s.z[sr * img_c + sc];
                    keel::StringRef txt = "NaN";
                    if (keel::is_finite(val)) {
                        txt = keel::format_f64_general_to(val, 4, num_buf);
                    }
                    const keel::u32 px = abgr[dr * img_c + dc];
                    const Color cell_col(
                        keel::as<keel::u8>(px & 0xFFu),
                        keel::as<keel::u8>((px >> 8u) & 0xFFu),
                        keel::as<keel::u8>((px >> 16u) & 0xFFu),
                        255u
                    );
                    const Color fg = Color::BestTextColor(
                        cell_col,
                        Color(22u, 24u, 28u, 255u),
                        Color(248u, 250u, 252u, 255u)
                    ).WithAlpha(245u);
                    canvas.DrawTextBox(
                        txt,
                        Rect(rx_px + 2.0f, ry_px, cw - 4.0f, ch),
                        fs,
                        fg,
                        0.5f,
                        0.5f
                    );
                }
            }
        }
    }
}

[[nodiscard]] keel::u64 hashDoubleBits(keel::f64 v) noexcept {
    keel::u64 bits = 0u;
    keel::mem_copy(&bits, &v, sizeof(bits));
    return bits;
}

void hashArrayExact(keel::Fnv1aHasher& h, keel::ArrayRef<keel::f64> arr) noexcept {
    const keel::usize n = arr.size();
    h.add_int(n);
    if (n == 0u) return;
    keel::u64 acc = 0xCBF29CE484222325ULL;
    for (keel::usize i = 0u; i < n; ++i) {
        const keel::u64 bits = hashDoubleBits(arr[i]);
        acc = (acc ^ bits) * 0x9E3779B97F4A7C15ULL;
        acc ^= (acc >> 32u);
    }
    h.add_int(acc);
}

struct SurfaceVert {
    keel::f32 rx = 0.0f;
    keel::f32 ry = 0.0f;
    keel::f32 normC = 0.0f;
    keel::u8 posOk = 0u;
    keel::u8 cOk = 0u;
};

[[nodiscard]] bool isTopLeftEdgeI64(keel::i64 dx, keel::i64 dy) noexcept {
    return (dy == 0 && dx > 0) || (dy < 0);
}

void rasterizeSurfaceTri(
    keel::Array<keel::u32>& pixels,
    keel::u32 rw,
    keel::u32 rh,
    const keel::StaticArray<keel::u32, 256>& lut256,
    SurfaceVert v0,
    SurfaceVert v1,
    SurfaceVert v2,
    bool isInterp,
    keel::u32 flatAbgr
) noexcept {
    const keel::f32 maxCoord = 5.0e7f;
    if (keel::abs(v0.rx) > maxCoord || keel::abs(v0.ry) > maxCoord ||
        keel::abs(v1.rx) > maxCoord || keel::abs(v1.ry) > maxCoord ||
        keel::abs(v2.rx) > maxCoord || keel::abs(v2.ry) > maxCoord) {
        return;
    }

    const keel::f32 minFx = keel::min(v0.rx, keel::min(v1.rx, v2.rx));
    const keel::f32 maxFx = keel::max(v0.rx, keel::max(v1.rx, v2.rx));
    const keel::f32 minFy = keel::min(v0.ry, keel::min(v1.ry, v2.ry));
    const keel::f32 maxFy = keel::max(v0.ry, keel::max(v1.ry, v2.ry));
    if (maxFx < 0.0f || minFx >= keel::as<keel::f32>(rw) ||
        maxFy < 0.0f || minFy >= keel::as<keel::f32>(rh)) {
        return;
    }

    keel::i64 x0 = keel::round_i64(keel::as<keel::f64>(v0.rx) * 16.0);
    keel::i64 y0 = keel::round_i64(keel::as<keel::f64>(v0.ry) * 16.0);
    keel::i64 x1 = keel::round_i64(keel::as<keel::f64>(v1.rx) * 16.0);
    keel::i64 y1 = keel::round_i64(keel::as<keel::f64>(v1.ry) * 16.0);
    keel::i64 x2 = keel::round_i64(keel::as<keel::f64>(v2.rx) * 16.0);
    keel::i64 y2 = keel::round_i64(keel::as<keel::f64>(v2.ry) * 16.0);
    keel::f32 c0 = v0.normC;
    keel::f32 c1 = v1.normC;
    keel::f32 c2 = v2.normC;

    keel::i64 area2 = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (area2 == 0) {
        return;
    }
    if (area2 < 0) {
        keel::i64 tx = x1; x1 = x2; x2 = tx;
        keel::i64 ty = y1; y1 = y2; y2 = ty;
        keel::f32 tc = c1; c1 = c2; c2 = tc;
        area2 = -area2;
    }

    const keel::i32 minX = keel::max<keel::i32>(0, keel::as<keel::i32>(keel::floor(keel::as<keel::f64>(minFx))));
    const keel::i32 maxX = keel::min<keel::i32>(keel::as<keel::i32>(rw) - 1, keel::as<keel::i32>(keel::ceil(keel::as<keel::f64>(maxFx))));
    const keel::i32 minY = keel::max<keel::i32>(0, keel::as<keel::i32>(keel::floor(keel::as<keel::f64>(minFy))));
    const keel::i32 maxY = keel::min<keel::i32>(keel::as<keel::i32>(rh) - 1, keel::as<keel::i32>(keel::ceil(keel::as<keel::f64>(maxFy))));
    if (minX > maxX || minY > maxY) {
        return;
    }

    // Edge coefficients for E(a, b, P) = (b.x - a.x)*(P.y - a.y) - (b.y - a.y)*(P.x - a.x)
    const keel::i64 dx0 = x1 - x0, dy0 = y1 - y0;
    const keel::i64 dx1 = x2 - x1, dy1 = y2 - y1;
    const keel::i64 dx2 = x0 - x2, dy2 = y0 - y2;

    const keel::i64 bias0 = isTopLeftEdgeI64(dx0, dy0) ? 0 : -1;
    const keel::i64 bias1 = isTopLeftEdgeI64(dx1, dy1) ? 0 : -1;
    const keel::i64 bias2 = isTopLeftEdgeI64(dx2, dy2) ? 0 : -1;

    // Step in X by +1 pixel (+16 subpixels) and in Y by +1 pixel (+16 subpixels)
    const keel::i64 stepX0 = -dy0 * 16, stepY0 = dx0 * 16;
    const keel::i64 stepX1 = -dy1 * 16, stepY1 = dx1 * 16;
    const keel::i64 stepX2 = -dy2 * 16, stepY2 = dx2 * 16;

    const keel::i64 px0Fixed = keel::as<keel::i64>(minX) * 16 + 8;
    const keel::i64 py0Fixed = keel::as<keel::i64>(minY) * 16 + 8;

    keel::i64 eRow0 = dx0 * (py0Fixed - y0) - dy0 * (px0Fixed - x0) + bias0;
    keel::i64 eRow1 = dx1 * (py0Fixed - y1) - dy1 * (px0Fixed - x1) + bias1;
    keel::i64 eRow2 = dx2 * (py0Fixed - y2) - dy2 * (px0Fixed - x2) + bias2;

    const keel::f64 invArea2 = 1.0 / keel::as<keel::f64>(area2);
    // Exact barycentric weights for pixel P from unbiased edge functions:
    // w0 = E(v1,v2,P)/area2, w1 = E(v2,v0,P)/area2, w2 = E(v0,v1,P)/area2.
    // c(P) = c0 + (c1 - c0)*w1 + (c2 - c0)*w2.
    const keel::f32 cStepX = isInterp
        ? keel::as<keel::f32>((keel::as<keel::f64>(c1 - c0) * keel::as<keel::f64>(stepX2) +
                               keel::as<keel::f64>(c2 - c0) * keel::as<keel::f64>(stepX0)) * invArea2)
        : 0.0f;
    const keel::f32 cStepY = isInterp
        ? keel::as<keel::f32>((keel::as<keel::f64>(c1 - c0) * keel::as<keel::f64>(stepY2) +
                               keel::as<keel::f64>(c2 - c0) * keel::as<keel::f64>(stepY0)) * invArea2)
        : 0.0f;
    keel::f32 cRow = isInterp
        ? keel::as<keel::f32>(keel::as<keel::f64>(c0) +
                              (keel::as<keel::f64>(c1 - c0) * keel::as<keel::f64>(eRow2 - bias2) +
                               keel::as<keel::f64>(c2 - c0) * keel::as<keel::f64>(eRow0 - bias0)) * invArea2)
        : 0.0f;

    for (keel::i32 py = minY; py <= maxY; ++py) {
        keel::i64 e0 = eRow0;
        keel::i64 e1 = eRow1;
        keel::i64 e2 = eRow2;
        keel::f32 cVal = cRow;
        keel::u32* rowPtr = pixels.data() + keel::as<keel::usize>(py) * keel::as<keel::usize>(rw);
        for (keel::i32 px = minX; px <= maxX; ++px) {
            if ((e0 | e1 | e2) >= 0) {
                if (isInterp) {
                    const keel::f32 tc = (cVal <= 0.0f) ? 0.0f : ((cVal >= 1.0f) ? 1.0f : cVal);
                    const keel::usize li = keel::as<keel::usize>(tc * 255.0f + 0.5f);
                    rowPtr[keel::as<keel::usize>(px)] = lut256[li < 256u ? li : 255u];
                } else {
                    rowPtr[keel::as<keel::usize>(px)] = flatAbgr;
                }
            }
            e0 += stepX0;
            e1 += stepX1;
            e2 += stepX2;
            cVal += cStepX;
        }
        eRow0 += stepY0;
        eRow1 += stepY1;
        eRow2 += stepY2;
        cRow += cStepY;
    }
}

void antiAliasSurfaceBoundaryEdge(
    keel::Array<keel::u32>& pixels,
    keel::u32 rw,
    keel::u32 rh,
    const keel::StaticArray<keel::u32, 256>& lut256,
    SurfaceVert a,
    SurfaceVert b,
    keel::f32 inX,
    keel::f32 inY,
    bool isInterp,
    keel::f32 flatNormC,
    keel::u8 baseAlpha
) noexcept {
    if (baseAlpha == 0u) return;
    const keel::f32 dx = b.rx - a.rx;
    const keel::f32 dy = b.ry - a.ry;
    const keel::f32 lenSq = dx * dx + dy * dy;
    if (!(lenSq > 1e-6f)) return;
    const keel::f32 len = keel::sqrt(lenSq);
    const keel::f32 ux = dx / len;
    const keel::f32 uy = dy / len;
    keel::f32 nx = -uy;
    keel::f32 ny = ux;
    // Ensure (nx, ny) points outward away from the cell interior point (inX, inY).
    if (nx * (inX - a.rx) + ny * (inY - a.ry) > 0.0f) {
        nx = -nx;
        ny = -ny;
    }

    const keel::f32 pad = 1.25f;
    const keel::i32 minX = keel::max<keel::i32>(0, keel::as<keel::i32>(keel::floor(keel::min(a.rx, b.rx) - pad)));
    const keel::i32 maxX = keel::min<keel::i32>(keel::as<keel::i32>(rw) - 1, keel::as<keel::i32>(keel::ceil(keel::max(a.rx, b.rx) + pad)));
    const keel::i32 minY = keel::max<keel::i32>(0, keel::as<keel::i32>(keel::floor(keel::min(a.ry, b.ry) - pad)));
    const keel::i32 maxY = keel::min<keel::i32>(keel::as<keel::i32>(rh) - 1, keel::as<keel::i32>(keel::ceil(keel::max(a.ry, b.ry) + pad)));
    if (minX > maxX || minY > maxY) return;

    const keel::f32 invLen = 1.0f / len;
    for (keel::i32 py = minY; py <= maxY; ++py) {
        const keel::f32 cy = keel::as<keel::f32>(py) + 0.5f;
        keel::i32 rowMinX = minX;
        keel::i32 rowMaxX = maxX;
        if (keel::abs(dy) > 0.25f) {
            const keel::f32 xAtY = a.rx + (cy - a.ry) * (dx / dy);
            const keel::f32 halfSpanX = (0.95f * len) / keel::abs(dy) + 1.5f;
            rowMinX = keel::max<keel::i32>(minX, keel::as<keel::i32>(keel::floor(xAtY - halfSpanX)));
            rowMaxX = keel::min<keel::i32>(maxX, keel::as<keel::i32>(keel::ceil(xAtY + halfSpanX)));
        }
        keel::u32* rowPtr = pixels.data() + keel::as<keel::usize>(py) * keel::as<keel::usize>(rw);
        for (keel::i32 px = rowMinX; px <= rowMaxX; ++px) {
            const keel::u32 curPx = rowPtr[keel::as<keel::usize>(px)];
            const keel::u8 curA = keel::as<keel::u8>((curPx >> 24u) & 0xFFu);
            if (curA >= baseAlpha) continue;

            const keel::f32 cx = keel::as<keel::f32>(px) + 0.5f;
            const keel::f32 vx = cx - a.rx;
            const keel::f32 vy = cy - a.ry;
            const keel::f32 sProj = vx * ux + vy * uy;
            if (sProj < -0.75f || sProj > len + 0.75f) continue;

            const keel::f32 dOut = vx * nx + vy * ny;
            if (dOut <= -0.5f || dOut >= 0.85f) continue;

            keel::f32 cov = keel::clamp(0.85f - dOut, 0.0f, 1.0f);
            if (sProj < 0.0f) {
                cov *= keel::clamp(1.0f + sProj / 0.75f, 0.0f, 1.0f);
            } else if (sProj > len) {
                cov *= keel::clamp(1.0f - (sProj - len) / 0.75f, 0.0f, 1.0f);
            }
            const keel::u8 fringeA = keel::as<keel::u8>(
                keel::clamp<keel::i64>(keel::round_i64(keel::as<keel::f64>(baseAlpha) * keel::as<keel::f64>(cov)), 0, 255)
            );
            if (fringeA <= curA) continue;

            const keel::f32 tc = isInterp
                ? keel::clamp(a.normC + keel::clamp(sProj * invLen, 0.0f, 1.0f) * (b.normC - a.normC), 0.0f, 1.0f)
                : flatNormC;
            const keel::usize li = keel::as<keel::usize>(tc * 255.0f + 0.5f);
            const keel::u32 rgb = lut256[li < 256u ? li : 255u] & 0x00FFFFFFu;
            rowPtr[keel::as<keel::usize>(px)] = rgb | (keel::as<keel::u32>(fringeA) << 24u);
        }
    }
}

void drawSurface2D(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const SeriesSceneView& s,
    PlotSurfaceCache* surfaceCache,
    keel::u64 sceneGeneration
) {
    const Rect pr = box.plotRect;
    const keel::usize rows = keel::as<keel::usize>(s.gridRows);
    const keel::usize cols = keel::as<keel::usize>(s.gridCols);
    if (rows < 2u || cols < 2u || s.z.size() < rows * cols) return;

    const bool ry = s.rightYAxis && ax.yyEnabled;
    const keel::f64 yLo = ry ? state.y2Lo : state.yLo;
    const keel::f64 yHi = ry ? state.y2Hi : state.yHi;
    const bool yLog = ry ? ax.y2Log : ax.yLog;

    const keel::f64 clo = ax.cLo;
    const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (s.cMax > s.cMin ? s.cMax : (clo + 1.0));
    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    const bool draw_fill = (s.faceMode != ColorMode::None) && (alpha > 0u);
    const bool draw_edge = (s.edgeMode != ColorMode::None) && (s.lineStyle != LineStyle::None);
    if (!draw_fill && !draw_edge) return;

    const bool isInterp = (s.faceMode == ColorMode::Interp);
    const bool isFixed = (s.faceMode == ColorMode::Fixed);

    if (draw_fill) {
        const keel::f32 effScale = keel::clamp(canvas.GetScale(), 0.5f, 4.0f);
        const keel::u32 rw = keel::clamp<keel::u32>(
            keel::as<keel::u32>(keel::round_i64(keel::as<keel::f64>(pr.w * effScale))),
            1u, 2400u
        );
        const keel::u32 rh = keel::clamp<keel::u32>(
            keel::as<keel::u32>(keel::round_i64(keel::as<keel::f64>(pr.h * effScale))),
            1u, 2400u
        );

        keel::Fnv1aHasher h;
        h.add_int(sceneGeneration);
        h.add_int(s.nodeId);
        h.add_int(rows);
        h.add_int(cols);
        h.add_int(rw);
        h.add_int(rh);
        h.add_int(keel::to_underlying(s.faceMode));
        h.add_int(s.faceColor.r);
        h.add_int(s.faceColor.g);
        h.add_int(s.faceColor.b);
        h.add_int(alpha);
        h.add_int(hashDoubleBits(clo));
        h.add_int(hashDoubleBits(chi));
        h.add_int(hashDoubleBits(state.xLo));
        h.add_int(hashDoubleBits(state.xHi));
        h.add_int(hashDoubleBits(yLo));
        h.add_int(hashDoubleBits(yHi));
        h.add_int(ax.xLog ? 1 : 0);
        h.add_int(yLog ? 1 : 0);
        h.add_int(ax.xReverse ? 1 : 0);
        h.add_int(ax.yReverse ? 1 : 0);
        hashArrayExact(h, s.x);
        hashArrayExact(h, s.y);
        hashArrayExact(h, s.z);
        hashArrayExact(h, s.cdata);
        h.add_int(ax.colormapLut.size());
        if (!ax.colormapLut.empty()) {
            const keel::usize nLut = ax.colormapLut.size();
            const keel::usize samples[5] = {0u, nLut / 4u, nLut / 2u, (nLut * 3u) / 4u, nLut - 1u};
            for (keel::usize k = 0u; k < 5u; ++k) {
                const Color c = ax.colormapLut[samples[k]];
                h.add_int((keel::as<keel::u32>(c.r) << 24u) | (keel::as<keel::u32>(c.g) << 16u) |
                          (keel::as<keel::u32>(c.b) << 8u) | keel::as<keel::u32>(c.a));
            }
        }
        const keel::u64 stateHash = h.state;

        PlotSurfaceCacheEntry* cacheEntry = nullptr;
        keel::Array<keel::u32> localPixels;
        keel::Array<keel::u32>* dstPixels = &localPixels;
        bool cacheHit = false;

        if (surfaceCache != nullptr) {
            for (keel::usize i = 0u; i < surfaceCache->entries.size(); ++i) {
                if (surfaceCache->entries[i].seriesNodeId == s.nodeId) {
                    cacheEntry = &surfaceCache->entries[i];
                    break;
                }
            }
            if (cacheEntry != nullptr &&
                cacheEntry->stateHash == stateHash &&
                cacheEntry->width == rw &&
                cacheEntry->height == rh &&
                cacheEntry->pixels.size() == keel::as<keel::usize>(rw) * keel::as<keel::usize>(rh)) {
                cacheEntry->lastUsedTick = ++surfaceCache->tick;
                cacheHit = true;
            } else {
                if (cacheEntry == nullptr) {
                    if (surfaceCache->entries.size() < PlotSurfaceCache::kMaxEntries) {
                        surfaceCache->entries.push_back(PlotSurfaceCacheEntry{});
                        cacheEntry = &surfaceCache->entries.back();
                    } else {
                        keel::usize lruIdx = 0u;
                        for (keel::usize i = 1u; i < surfaceCache->entries.size(); ++i) {
                            if (surfaceCache->entries[i].lastUsedTick < surfaceCache->entries[lruIdx].lastUsedTick) {
                                lruIdx = i;
                            }
                        }
                        cacheEntry = &surfaceCache->entries[lruIdx];
                    }
                }
                cacheEntry->seriesNodeId = s.nodeId;
                cacheEntry->stateHash = stateHash;
                cacheEntry->lastUsedTick = ++surfaceCache->tick;
                cacheEntry->width = rw;
                cacheEntry->height = rh;
                dstPixels = &cacheEntry->pixels;
            }
        }

        if (!cacheHit) {
            keel::StaticArray<keel::u32, 256> lut256{};
            if (isFixed) {
                const keel::u32 fixedAbgr = packAbgr(s.faceColor.r, s.faceColor.g, s.faceColor.b, alpha);
                for (keel::usize i = 0u; i < 256u; ++i) lut256[i] = fixedAbgr;
            } else {
                for (keel::usize i = 0u; i < 256u; ++i) {
                    const Color c = SampleColormapLut(ax.colormapLut, keel::as<keel::f64>(i) / 255.0, 0.0, 1.0, alpha);
                    lut256[i] = packAbgr(c.r, c.g, c.b, c.a);
                }
            }

            const keel::f32 sxScale = keel::as<keel::f32>(rw) / keel::max(1.0f, pr.w);
            const keel::f32 syScale = keel::as<keel::f32>(rh) / keel::max(1.0f, pr.h);
            const keel::f64 invCSpan = (chi > clo) ? (1.0 / (chi - clo)) : 0.0;
            const bool hasCdata = !s.cdata.empty();

            keel::Array<SurfaceVert> verts;
            verts.resize(rows * cols);
            for (keel::usize r = 0u; r < rows; ++r) {
                for (keel::usize c = 0u; c < cols; ++c) {
                    const keel::usize idx = r * cols + c;
                    const keel::f64 xv = gridCoordX(s, r, c, cols);
                    const keel::f64 yv = gridCoordY(s, r, c, cols);
                    const keel::f64 zv = s.z[idx];
                    SurfaceVert v{};
                    if (keel::is_finite(xv) && keel::is_finite(yv) && keel::is_finite(zv) &&
                        (!ax.xLog || xv > 0.0) && (!yLog || yv > 0.0)) {
                        const keel::f32 sx = TickEngine::DataToScreenX(xv, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                        const keel::f32 sy = TickEngine::DataToScreenY(yv, yLo, yHi, yLog, ax.yReverse, pr);
                        if (keel::is_finite(sx) && keel::is_finite(sy)) {
                            v.rx = (sx - pr.x) * sxScale;
                            v.ry = (sy - pr.y) * syScale;
                            v.posOk = 1u;
                        }
                    }
                    if (isFixed) {
                        v.cOk = 1u;
                    } else {
                        const keel::f64 cv = (hasCdata && idx < s.cdata.size()) ? s.cdata[idx] : zv;
                        if (keel::is_finite(cv)) {
                            v.normC = keel::as<keel::f32>(keel::clamp((cv - clo) * invCSpan, 0.0, 1.0));
                            v.cOk = 1u;
                        }
                    }
                    verts[idx] = v;
                }
            }

            const keel::usize cellRows = rows - 1u;
            const keel::usize cellCols = cols - 1u;
            keel::Array<keel::u8> cellValid;
            cellValid.resize(cellRows * cellCols, 0u);
            for (keel::usize r = 0u; r < cellRows; ++r) {
                for (keel::usize c = 0u; c < cellCols; ++c) {
                    const SurfaceVert& v00 = verts[r * cols + c];
                    const SurfaceVert& v01 = verts[r * cols + (c + 1u)];
                    const SurfaceVert& v11 = verts[(r + 1u) * cols + (c + 1u)];
                    const SurfaceVert& v10 = verts[(r + 1u) * cols + c];
                    if (!v00.posOk || !v01.posOk || !v11.posOk || !v10.posOk) continue;
                    const bool cValid = isFixed
                        ? true
                        : (isInterp
                            ? (v00.cOk && v01.cOk && v11.cOk && v10.cOk)
                            : (v00.cOk != 0u));
                    if (cValid) {
                        cellValid[r * cellCols + c] = 1u;
                    }
                }
            }

            dstPixels->resize(keel::as<keel::usize>(rw) * keel::as<keel::usize>(rh), 0u);
            keel::mem_zero(dstPixels->data(), dstPixels->size() * sizeof(keel::u32));

            // Watertight interior triangle rasterization (top-left fill rule).
            for (keel::usize r = 0u; r < cellRows; ++r) {
                for (keel::usize c = 0u; c < cellCols; ++c) {
                    if (!cellValid[r * cellCols + c]) continue;
                    const SurfaceVert& v00 = verts[r * cols + c];
                    const SurfaceVert& v01 = verts[r * cols + (c + 1u)];
                    const SurfaceVert& v11 = verts[(r + 1u) * cols + (c + 1u)];
                    const SurfaceVert& v10 = verts[(r + 1u) * cols + c];
                    const keel::usize flatLi = keel::as<keel::usize>(keel::clamp(v00.normC, 0.0f, 1.0f) * 255.0f + 0.5f);
                    const keel::u32 flatAbgr = lut256[flatLi < 256u ? flatLi : 255u];
                    rasterizeSurfaceTri(*dstPixels, rw, rh, lut256, v00, v01, v11, isInterp, flatAbgr);
                    rasterizeSurfaceTri(*dstPixels, rw, rh, lut256, v00, v11, v10, isInterp, flatAbgr);
                }
            }

            // Analytical 1px anti-aliasing along outer silhouette and NaN-hole edges.
            for (keel::usize r = 0u; r < cellRows; ++r) {
                for (keel::usize c = 0u; c < cellCols; ++c) {
                    if (!cellValid[r * cellCols + c]) continue;
                    const bool topB = (r == 0u) || !cellValid[(r - 1u) * cellCols + c];
                    const bool botB = (r + 1u == cellRows) || !cellValid[(r + 1u) * cellCols + c];
                    const bool leftB = (c == 0u) || !cellValid[r * cellCols + (c - 1u)];
                    const bool rightB = (c + 1u == cellCols) || !cellValid[r * cellCols + (c + 1u)];
                    if (!topB && !botB && !leftB && !rightB) continue;

                    const SurfaceVert& v00 = verts[r * cols + c];
                    const SurfaceVert& v01 = verts[r * cols + (c + 1u)];
                    const SurfaceVert& v11 = verts[(r + 1u) * cols + (c + 1u)];
                    const SurfaceVert& v10 = verts[(r + 1u) * cols + c];
                    const keel::f32 inX = 0.25f * (v00.rx + v01.rx + v11.rx + v10.rx);
                    const keel::f32 inY = 0.25f * (v00.ry + v01.ry + v11.ry + v10.ry);
                    const keel::f32 flatNormC = keel::clamp(v00.normC, 0.0f, 1.0f);
                    if (topB) antiAliasSurfaceBoundaryEdge(*dstPixels, rw, rh, lut256, v00, v01, inX, inY, isInterp, flatNormC, alpha);
                    if (botB) antiAliasSurfaceBoundaryEdge(*dstPixels, rw, rh, lut256, v10, v11, inX, inY, isInterp, flatNormC, alpha);
                    if (leftB) antiAliasSurfaceBoundaryEdge(*dstPixels, rw, rh, lut256, v00, v10, inX, inY, isInterp, flatNormC, alpha);
                    if (rightB) antiAliasSurfaceBoundaryEdge(*dstPixels, rw, rh, lut256, v01, v11, inX, inY, isInterp, flatNormC, alpha);
                }
            }
        }

        const keel::Array<keel::u32>& finalPixels = (cacheEntry != nullptr) ? cacheEntry->pixels : localPixels;
        const PixelRef pref(finalPixels.as_ref(), rw, rh);
        keel::discard(canvas.DrawPixels(pref, pr, 0.0f, 255u));
    }

    if (draw_edge) {
        const keel::f32 lw = keel::max(0.5f, s.lineWidth);
        if (s.edgeMode == ColorMode::Fixed) {
            VectorPath gridPath;
            gridPath.Reserve(rows * cols * 2u, rows * cols * 2u);
            for (keel::usize r = 0u; r < rows; ++r) {
                bool open = false;
                for (keel::usize c = 0u; c < cols; ++c) {
                    const keel::usize idx = r * cols + c;
                    const keel::f64 xv = gridCoordX(s, r, c, cols);
                    const keel::f64 yv = gridCoordY(s, r, c, cols);
                    const keel::f64 zv = s.z[idx];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv) || !keel::is_finite(zv)) {
                        open = false;
                        continue;
                    }
                    const Vec2 pt(
                        TickEngine::DataToScreenX(xv, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                        TickEngine::DataToScreenY(yv, yLo, yHi, yLog, ax.yReverse, pr)
                    );
                    if (!open) {
                        gridPath.MoveTo(pt);
                        open = true;
                    } else {
                        gridPath.LineTo(pt);
                    }
                }
            }
            for (keel::usize c = 0u; c < cols; ++c) {
                bool open = false;
                for (keel::usize r = 0u; r < rows; ++r) {
                    const keel::usize idx = r * cols + c;
                    const keel::f64 xv = gridCoordX(s, r, c, cols);
                    const keel::f64 yv = gridCoordY(s, r, c, cols);
                    const keel::f64 zv = s.z[idx];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv) || !keel::is_finite(zv)) {
                        open = false;
                        continue;
                    }
                    const Vec2 pt(
                        TickEngine::DataToScreenX(xv, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                        TickEngine::DataToScreenY(yv, yLo, yHi, yLog, ax.yReverse, pr)
                    );
                    if (!open) {
                        gridPath.MoveTo(pt);
                        open = true;
                    } else {
                        gridPath.LineTo(pt);
                    }
                }
            }
            canvas.DrawPath(gridPath, PathPaint{
                .strokeColor = WithPlotAlpha(s.edgeColor, 210u),
                .strokeWidthPx = lw,
                .renderFill = false,
                .renderStroke = true
            });
        } else {
            const bool hasCdata = !s.cdata.empty();
            for (keel::usize r = 0u; r < rows; ++r) {
                for (keel::usize c = 0u; c + 1u < cols; ++c) {
                    const keel::usize i0 = r * cols + c;
                    const keel::usize i1 = r * cols + (c + 1u);
                    if (!keel::is_finite(s.z[i0]) || !keel::is_finite(s.z[i1])) continue;
                    const keel::f64 cv = (hasCdata && i0 < s.cdata.size()) ? s.cdata[i0] : s.z[i0];
                    if (!keel::is_finite(cv)) continue;
                    const Color ec = SampleColormapLut(ax.colormapLut, cv, clo, chi, 235u);
                    const Vec2 p0(
                        TickEngine::DataToScreenX(gridCoordX(s, r, c, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                        TickEngine::DataToScreenY(gridCoordY(s, r, c, cols), yLo, yHi, yLog, ax.yReverse, pr)
                    );
                    const Vec2 p1(
                        TickEngine::DataToScreenX(gridCoordX(s, r, c + 1u, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                        TickEngine::DataToScreenY(gridCoordY(s, r, c + 1u, cols), yLo, yHi, yLog, ax.yReverse, pr)
                    );
                    MarkerPainter::DrawStyledSegment(canvas, p0, p1, s.lineStyle, ec, lw);
                }
            }
            for (keel::usize c = 0u; c < cols; ++c) {
                for (keel::usize r = 0u; r + 1u < rows; ++r) {
                    const keel::usize i0 = r * cols + c;
                    const keel::usize i1 = (r + 1u) * cols + c;
                    if (!keel::is_finite(s.z[i0]) || !keel::is_finite(s.z[i1])) continue;
                    const keel::f64 cv = (hasCdata && i0 < s.cdata.size()) ? s.cdata[i0] : s.z[i0];
                    if (!keel::is_finite(cv)) continue;
                    const Color ec = SampleColormapLut(ax.colormapLut, cv, clo, chi, 235u);
                    const Vec2 p0(
                        TickEngine::DataToScreenX(gridCoordX(s, r, c, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                        TickEngine::DataToScreenY(gridCoordY(s, r, c, cols), yLo, yHi, yLog, ax.yReverse, pr)
                    );
                    const Vec2 p1(
                        TickEngine::DataToScreenX(gridCoordX(s, r + 1u, c, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                        TickEngine::DataToScreenY(gridCoordY(s, r + 1u, c, cols), yLo, yHi, yLog, ax.yReverse, pr)
                    );
                    MarkerPainter::DrawStyledSegment(canvas, p0, p1, s.lineStyle, ec, lw);
                }
            }
        }
    }
}

void drawContour2D(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const SeriesSceneView& s
) {
    const Rect pr = box.plotRect;
    const keel::usize rows = keel::as<keel::usize>(s.gridRows);
    const keel::usize cols = keel::as<keel::usize>(s.gridCols);
    if (rows < 2u || cols < 2u || s.z.size() < rows * cols) return;

    const bool ry = s.rightYAxis && ax.yyEnabled;
    const keel::f64 yLo = ry ? state.y2Lo : state.yLo;
    const keel::f64 yHi = ry ? state.y2Hi : state.yHi;
    const bool yLog = ry ? ax.y2Log : ax.yLog;

    keel::f64 zmin = s.cMin;
    keel::f64 zmax = s.cMax;
    if (!(zmax > zmin)) {
        zmin = ax.cLo;
        zmax = (ax.cHi > ax.cLo) ? ax.cHi : (zmin + 1.0);
    }

    keel::Array<keel::f64> levels;
    if (!s.aux1.empty()) {
        for (keel::usize i = 0u; i < s.aux1.size(); ++i) {
            if (keel::is_finite(s.aux1[i])) levels.push_back(s.aux1[i]);
        }
    } else {
        constexpr keel::usize kAutoLevels = 9u;
        for (keel::usize i = 1u; i <= kAutoLevels; ++i) {
            levels.push_back(zmin + (zmax - zmin) * keel::as<keel::f64>(i) / keel::as<keel::f64>(kAutoLevels + 1u));
        }
    }
    if (levels.empty()) return;

    const keel::f64 clo = (ax.cHi > ax.cLo) ? ax.cLo : zmin;
    const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : zmax;
    const keel::u8 fill_alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );

    // Precompute screen coordinates of grid vertices once
    keel::Array<keel::f32> sxs;
    keel::Array<keel::f32> sys;
    sxs.resize(rows * cols);
    sys.resize(rows * cols);
    for (keel::usize r = 0u; r < rows; ++r) {
        for (keel::usize c = 0u; c < cols; ++c) {
            sxs[r * cols + c] = TickEngine::DataToScreenX(gridCoordX(s, r, c, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
            sys[r * cols + c] = TickEngine::DataToScreenY(gridCoordY(s, r, c, cols), yLo, yHi, yLog, ax.yReverse, pr);
        }
    }

    // 1. Filled contour bands (`contourf`) via exact half-plane polygon clipping per cell
    if (s.contourFilled && fill_alpha > 0u) {
        keel::f64 dataZMin = zmin;
        keel::f64 dataZMax = zmax;
        for (keel::usize idx = 0u; idx < rows * cols; ++idx) {
            const keel::f64 zv = s.z[idx];
            if (!keel::is_finite(zv)) continue;
            if (zv < dataZMin) dataZMin = zv;
            if (zv > dataZMax) dataZMax = zv;
        }
        keel::Array<keel::f64> band_bounds;
        band_bounds.reserve(levels.size() + 2u);
        band_bounds.push_back(keel::min(dataZMin, levels[0u]) - 1.0);
        for (keel::usize i = 0u; i < levels.size(); ++i) {
            if (levels[i] > band_bounds[band_bounds.size() - 1u]) {
                band_bounds.push_back(levels[i]);
            }
        }
        const keel::f64 top_bound = keel::max(dataZMax, band_bounds[band_bounds.size() - 1u]) + 1.0;
        if (top_bound > band_bounds[band_bounds.size() - 1u]) {
            band_bounds.push_back(top_bound);
        }

        keel::Array<ColoredVertex2D> band_tris;
        band_tris.reserve((rows - 1u) * (cols - 1u) * 6u);
        keel::StaticArray<ValVertex, 12> buf_a{};
        keel::StaticArray<ValVertex, 12> buf_b{};

        for (keel::usize r = 0u; r + 1u < rows; ++r) {
            for (keel::usize c = 0u; c + 1u < cols; ++c) {
                const keel::usize i00 = r * cols + c;
                const keel::usize i01 = r * cols + (c + 1u);
                const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                const keel::usize i10 = (r + 1u) * cols + c;
                const keel::f64 z00 = s.z[i00];
                const keel::f64 z01 = s.z[i01];
                const keel::f64 z11 = s.z[i11];
                const keel::f64 z10 = s.z[i10];
                if (!keel::is_finite(z00) || !keel::is_finite(z01) || !keel::is_finite(z11) || !keel::is_finite(z10)) {
                    continue;
                }
                const keel::f64 cell_min = keel::min(keel::min(z00, z01), keel::min(z11, z10));
                const keel::f64 cell_max = keel::max(keel::max(z00, z01), keel::max(z11, z10));

                const ValVertex quad[4] = {
                    {sxs[i00], sys[i00], z00},
                    {sxs[i01], sys[i01], z01},
                    {sxs[i11], sys[i11], z11},
                    {sxs[i10], sys[i10], z10}
                };

                for (keel::usize b = 0u; b + 1u < band_bounds.size(); ++b) {
                    const keel::f64 blo = band_bounds[b];
                    const keel::f64 bhi = band_bounds[b + 1u];
                    if (cell_max < blo || cell_min > bhi) continue;

                    const keel::f64 rep_c = (b == 0u) ? levels[0u] : blo;
                    const Color band_col = SampleColormapLut(ax.colormapLut, rep_c, clo, chi, fill_alpha);

                    keel::usize np = 0u;
                    if (cell_min >= blo && cell_max <= bhi) {
                        for (keel::usize q = 0u; q < 4u; ++q) buf_b[q] = quad[q];
                        np = 4u;
                    } else {
                        const keel::usize n1 = clipValPoly(quad, 4u, blo, true, buf_a.data());
                        np = clipValPoly(buf_a.data(), n1, bhi, false, buf_b.data());
                    }

                    if (np >= 3u) {
                        const Vec2 v0{buf_b[0u].sx, buf_b[0u].sy};
                        for (keel::usize k = 1u; k + 1u < np; ++k) {
                            band_tris.push_back(ColoredVertex2D{v0, band_col});
                            band_tris.push_back(ColoredVertex2D{{buf_b[k].sx, buf_b[k].sy}, band_col});
                            band_tris.push_back(ColoredVertex2D{{buf_b[k + 1u].sx, buf_b[k + 1u].sy}, band_col});
                        }
                    }
                }
            }
        }
        if (!band_tris.empty()) {
            canvas.DrawTriangles(band_tris.as_ref());
        }
    }

    // 2. Contour isolines (marching squares)
    if (s.lineStyle == LineStyle::None) return;
    const keel::f32 lw = keel::max(0.75f, s.lineWidth);

    for (keel::usize li = 0u; li < levels.size(); ++li) {
        const keel::f64 lv = levels[li];
        const Color line_col = s.contourFilled
            ? ((s.edgeMode == ColorMode::Fixed)
                ? WithPlotAlpha(s.edgeColor, 210u)
                : Color(30u, 33u, 38u, 210u))
            : ((s.edgeMode == ColorMode::Fixed && s.faceMode == ColorMode::None)
                ? WithPlotAlpha(s.edgeColor, 255u)
                : SampleColormapLut(ax.colormapLut, lv, clo, chi, 255u));

        for (keel::usize r = 0u; r + 1u < rows; ++r) {
            for (keel::usize c = 0u; c + 1u < cols; ++c) {
                const keel::usize i00 = r * cols + c;
                const keel::usize i01 = r * cols + (c + 1u);
                const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                const keel::usize i10 = (r + 1u) * cols + c;
                const keel::f64 z0 = s.z[i00];
                const keel::f64 z1 = s.z[i01];
                const keel::f64 z2 = s.z[i11];
                const keel::f64 z3 = s.z[i10];
                if (!keel::is_finite(z0) || !keel::is_finite(z1) || !keel::is_finite(z2) || !keel::is_finite(z3)) {
                    continue;
                }

                keel::u32 mask = 0u;
                if (z0 >= lv) mask |= 1u;
                if (z1 >= lv) mask |= 2u;
                if (z2 >= lv) mask |= 4u;
                if (z3 >= lv) mask |= 8u;
                if (mask == 0u || mask == 15u) continue;

                auto interpEdge = [&](keel::usize ia, keel::usize ib, keel::f64 za, keel::f64 zb) -> Vec2 {
                    const keel::f64 dz = zb - za;
                    const keel::f32 t = (keel::abs(dz) > 1e-15)
                        ? keel::as<keel::f32>(keel::clamp((lv - za) / dz, 0.0, 1.0))
                        : 0.5f;
                    return {
                        sxs[ia] + (sxs[ib] - sxs[ia]) * t,
                        sys[ia] + (sys[ib] - sys[ia]) * t
                    };
                };

                const Vec2 e_bot = interpEdge(i00, i01, z0, z1);
                const Vec2 e_rgt = interpEdge(i01, i11, z1, z2);
                const Vec2 e_top = interpEdge(i10, i11, z3, z2);
                const Vec2 e_lft = interpEdge(i00, i10, z0, z3);

                auto seg = [&](Vec2 a, Vec2 b) {
                    MarkerPainter::DrawStyledSegment(canvas, a, b, s.lineStyle, line_col, lw);
                };

                switch (mask) {
                case 1u:
                case 14u: seg(e_lft, e_bot); break;
                case 2u:
                case 13u: seg(e_bot, e_rgt); break;
                case 3u:
                case 12u: seg(e_lft, e_rgt); break;
                case 4u:
                case 11u: seg(e_rgt, e_top); break;
                case 6u:
                case 9u:  seg(e_bot, e_top); break;
                case 7u:
                case 8u:  seg(e_lft, e_top); break;
                case 5u: {
                    const keel::f64 center = 0.25 * (z0 + z1 + z2 + z3);
                    if (center >= lv) { seg(e_lft, e_top); seg(e_bot, e_rgt); }
                    else              { seg(e_lft, e_bot); seg(e_rgt, e_top); }
                    break;
                }
                case 10u: {
                    const keel::f64 center = 0.25 * (z0 + z1 + z2 + z3);
                    if (center >= lv) { seg(e_lft, e_bot); seg(e_rgt, e_top); }
                    else              { seg(e_lft, e_top); seg(e_bot, e_rgt); }
                    break;
                }
                default: break;
                }
            }
        }
    }
}

void drawPatch2D(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const SeriesSceneView& s
) {
    const Rect pr = box.plotRect;
    const keel::usize vpf = keel::max<keel::usize>(1u, keel::as<keel::usize>(s.gridRows));
    const keel::usize nf = (s.gridCols > 0u) ? keel::as<keel::usize>(s.gridCols) : (s.x.size() / vpf);
    if (nf == 0u || s.x.size() < vpf || s.y.size() < vpf) return;

    const bool ry = s.rightYAxis && ax.yyEnabled;
    const keel::f64 yLo = ry ? state.y2Lo : state.yLo;
    const keel::f64 yHi = ry ? state.y2Hi : state.yHi;
    const bool yLog = ry ? ax.y2Log : ax.yLog;

    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    const bool render_fill = (s.faceMode != ColorMode::None) && (alpha > 0u);
    const bool render_stroke = (s.edgeMode != ColorMode::None) && (s.lineStyle != LineStyle::None);
    const Color stroke_col = render_stroke ? WithPlotAlpha(s.edgeColor, 235u) : Color(0u, 0u, 0u, 0u);
    const keel::f64 clo = ax.cLo;
    const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (clo + 1.0);

    VectorPath path;
    keel::Array<Vec2> ring;
    ring.reserve(vpf);

    for (keel::usize f = 0u; f < nf; ++f) {
        ring.clear();
        const keel::usize base = f * vpf;
        for (keel::usize k = 0u; k < vpf && (base + k) < s.x.size() && (base + k) < s.y.size(); ++k) {
            const keel::f64 xv = s.x[base + k];
            const keel::f64 yv = s.y[base + k];
            if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
            const keel::f32 sx = TickEngine::DataToScreenX(xv, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
            const keel::f32 sy = TickEngine::DataToScreenY(yv, yLo, yHi, yLog, ax.yReverse, pr);
            if (keel::is_finite(sx) && keel::is_finite(sy)) {
                ring.push_back({sx, sy});
            }
        }
        if (ring.size() < 2u) continue;

        Color fc(0u, 0u, 0u, 0u);
        if (render_fill) {
            if (s.faceMode == ColorMode::Fixed || s.cdata.empty()) {
                fc = WithPlotAlpha(s.faceColor, alpha);
            } else {
                const keel::f64 cv = (f < s.cdata.size()) ? s.cdata[f] : s.cdata[0u];
                fc = SampleColormapLut(ax.colormapLut, cv, clo, chi, alpha);
            }
        }

        if (ring.size() == 2u) {
            if (render_stroke) {
                MarkerPainter::DrawStyledSegment(canvas, ring[0u], ring[1u], s.lineStyle, stroke_col, keel::max(0.75f, s.lineWidth));
            }
            continue;
        }

        path.Clear();
        path.AddClosedRing(ring);
        canvas.DrawPath(path, PathPaint{
            .fillColor = fc,
            .strokeColor = stroke_col,
            .strokeWidthPx = keel::max(0.75f, s.lineWidth),
            .renderFill = render_fill,
            .renderStroke = render_stroke,
            .dashed = (s.lineStyle == LineStyle::Dashed || s.lineStyle == LineStyle::Dotted || s.lineStyle == LineStyle::DashDot),
            .dashOnPx = (s.lineStyle == LineStyle::Dotted) ? 2.0f : 5.5f,
            .dashOffPx = 3.5f
        });
    }
}

void drawRectangle2D(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const SeriesSceneView& s
) {
    if (s.x.size() < 4u) return;
    const Rect pr = box.plotRect;
    const bool ry = s.rightYAxis && ax.yyEnabled;
    const keel::f64 yLo = ry ? state.y2Lo : state.yLo;
    const keel::f64 yHi = ry ? state.y2Hi : state.yHi;
    const bool yLog = ry ? ax.y2Log : ax.yLog;

    const keel::f64 rx_d = s.x[0u];
    const keel::f64 ry_d = s.x[1u];
    const keel::f64 rw_d = s.x[2u];
    const keel::f64 rh_d = s.x[3u];

    const keel::f32 sx0 = TickEngine::DataToScreenX(rx_d, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
    const keel::f32 sx1 = TickEngine::DataToScreenX(rx_d + rw_d, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
    const keel::f32 sy0 = TickEngine::DataToScreenY(ry_d, yLo, yHi, yLog, ax.yReverse, pr);
    const keel::f32 sy1 = TickEngine::DataToScreenY(ry_d + rh_d, yLo, yHi, yLog, ax.yReverse, pr);
    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) return;

    const keel::f32 px = keel::min(sx0, sx1);
    const keel::f32 py = keel::min(sy0, sy1);
    const keel::f32 pw = keel::max(1.0f, keel::abs(sx1 - sx0));
    const keel::f32 ph = keel::max(1.0f, keel::abs(sy1 - sy0));

    const keel::f64 curv_x = (!s.aux1.empty()) ? keel::clamp(s.aux1[0u], 0.0, 1.0) : 0.0;
    const keel::f64 curv_y = (s.aux1.size() >= 2u) ? keel::clamp(s.aux1[1u], 0.0, 1.0) : curv_x;

    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    const Color fc = (s.faceMode == ColorMode::None)
        ? Color(0u, 0u, 0u, 0u)
        : WithPlotAlpha(s.faceColor, alpha);
    const Color ec = (s.edgeMode == ColorMode::None || s.lineStyle == LineStyle::None)
        ? Color(0u, 0u, 0u, 0u)
        : WithPlotAlpha(s.edgeColor, 245u);
    const keel::f32 sw = (ec.a > 0u) ? keel::max(0.75f, s.lineWidth) : 0.0f;

    // Full ellipse (`Curvature = [1, 1]`)
    if (curv_x > 0.96 && curv_y > 0.96) {
        constexpr keel::usize kSegs = 48u;
        VectorPath path;
        path.Reserve(kSegs + 2u, kSegs);
        const keel::f32 cx = px + pw * 0.5f;
        const keel::f32 cy = py + ph * 0.5f;
        for (keel::usize i = 0u; i < kSegs; ++i) {
            const keel::f32 ang = keel::as<keel::f32>(i) * (6.2831853f / keel::as<keel::f32>(kSegs));
            const Vec2 pt{cx + 0.5f * pw * keel::cos(ang), cy + 0.5f * ph * keel::sin(ang)};
            if (i == 0u) path.MoveTo(pt);
            else path.LineTo(pt);
        }
        path.Close();
        canvas.DrawPath(path, PathPaint{
            .fillColor = fc,
            .strokeColor = ec,
            .strokeWidthPx = sw,
            .renderFill = (fc.a > 0u),
            .renderStroke = (ec.a > 0u)
        });
        return;
    }

    const keel::f32 rad = 0.5f * keel::min(pw * keel::as<keel::f32>(curv_x), ph * keel::as<keel::f32>(curv_y));
    canvas.DrawRoundRect(Rect(px, py, pw, ph), rad, fc, ec, sw);
}

} // namespace

void MatrixContourRenderer::DrawMatrixAndContourSeries(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    Color fig_bg,
    PlotSurfaceCache* surfaceCache,
    keel::u64 sceneGeneration
) {
    if (box.plotRect.w <= 2.0f || box.plotRect.h <= 2.0f) return;
    canvas.PushClip(box.plotRect);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible) continue;

        switch (s.kind) {
        case ChartKind::ImageIndexed:
        case ChartKind::ImageRgb:
        case ChartKind::Heatmap:
            drawImageOrHeatmap(canvas, ax, state, box, s, fig_bg);
            break;
        case ChartKind::Surface:
            if (!ax.is3D) {
                drawSurface2D(canvas, ax, state, box, s, surfaceCache, sceneGeneration);
            }
            break;
        case ChartKind::Contour:
            if (!ax.is3D) {
                drawContour2D(canvas, ax, state, box, s);
            }
            break;
        case ChartKind::Patch:
            if (!s.is3D && !ax.is3D) {
                drawPatch2D(canvas, ax, state, box, s);
            }
            break;
        case ChartKind::Rectangle:
            drawRectangle2D(canvas, ax, state, box, s);
            break;
        default:
            break;
        }
    }

    canvas.PopClip();
}

void MatrixContourRenderer::DrawScatterAndQuiverSeries(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box
) {
    const Rect pr = box.plotRect;
    if (pr.w <= 2.0f || pr.h <= 2.0f) return;

    canvas.PushClip(pr);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible || s.is3D) continue;

        const bool ry = s.rightYAxis && ax.yyEnabled;
        const keel::f64 yLo = ry ? state.y2Lo : state.yLo;
        const keel::f64 yHi = ry ? state.y2Hi : state.yHi;
        const bool yLog = ry ? ax.y2Log : ax.yLog;

        if (s.kind == ChartKind::Scatter) {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) continue;

            const keel::StringRef mk = s.marker.empty() ? keel::StringRef("o") : s.marker;
            const keel::u8 alpha = keel::as<keel::u8>(
                keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(20), keel::i64(255))
            );
            const bool fill_marker = (s.markerFaceMode != ColorMode::None) && (s.faceMode != ColorMode::None || s.markerFaceMode == ColorMode::Fixed || s.markerFaceMode == ColorMode::Flat || s.markerFaceMode == ColorMode::Auto);
            const keel::f64 clo = ax.cLo;
            const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (clo + 1.0);
            const keel::f32 base_diam = keel::clamp(s.markerSize, 2.5f, 40.0f);

            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f32 sx = TickEngine::DataToScreenX(s.x[i], state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sy = TickEngine::DataToScreenY(s.y[i], yLo, yHi, yLog, ax.yReverse, pr);
                if (!keel::is_finite(sx) || !keel::is_finite(sy)) continue;
                if (sx < pr.x - 24.0f || sx > pr.Right() + 24.0f || sy < pr.y - 24.0f || sy > pr.Bottom() + 24.0f) {
                    continue;
                }

                // MATLAB `SizeData` is marker area in points^2 (default 36 -> sqrt(36) = 6 px diameter)
                keel::f32 diam = base_diam;
                if (i < s.sizes.size() && keel::is_finite(s.sizes[i]) && s.sizes[i] > 0.0) {
                    diam = keel::clamp(keel::as<keel::f32>(keel::sqrt(s.sizes[i])) * 1.15f, 2.0f, 64.0f);
                }

                Color pt_col = WithPlotAlpha(s.color, alpha);
                if (s.cdataCols == 3u && (i * 3u + 2u) < s.cdata.size()) {
                    const keel::u8 r8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 0u] * 255.0), keel::i64(0), keel::i64(255)));
                    const keel::u8 g8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 1u] * 255.0), keel::i64(0), keel::i64(255)));
                    const keel::u8 b8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 2u] * 255.0), keel::i64(0), keel::i64(255)));
                    pt_col = Color(r8, g8, b8, alpha);
                } else if (s.cdataCols == 1u && i < s.cdata.size()) {
                    pt_col = SampleColormapLut(ax.colormapLut, s.cdata[i], clo, chi, alpha);
                } else if (s.markerEdgeMode == ColorMode::Fixed) {
                    pt_col = WithPlotAlpha(s.markerEdgeColor, alpha);
                }

                const Color edge_col = (s.markerEdgeMode == ColorMode::Fixed)
                    ? WithPlotAlpha(s.markerEdgeColor, alpha)
                    : pt_col;
                const Color face_col = (s.markerFaceMode == ColorMode::Fixed)
                    ? WithPlotAlpha(s.markerFaceColor, alpha)
                    : Color(pt_col.r, pt_col.g, pt_col.b, keel::as<keel::u8>((keel::as<keel::u32>(alpha) * 190u) / 255u));

                MarkerPainter::DrawMarker(
                    canvas,
                    {sx, sy},
                    mk,
                    0.5f * diam,
                    edge_col,
                    s.markerEdgeMode != ColorMode::None,
                    face_col,
                    fill_marker,
                    keel::max(1.0f, s.lineWidth)
                );
            }
        } else if (s.kind == ChartKind::Quiver) {
            const keel::usize n = keel::min(keel::min(s.x.size(), s.y.size()), keel::min(s.aux1.size(), s.aux2.size()));
            if (n == 0u) continue;

            // Compute MATLAB-style auto-scale so arrows fit ~90% of average neighbor spacing
            keel::f64 scale = 1.0;
            if (s.quiverAutoscale) {
                keel::f64 xmin = keel::Limits<keel::f64>::infinity();
                keel::f64 xmax = -keel::Limits<keel::f64>::infinity();
                keel::f64 ymin = keel::Limits<keel::f64>::infinity();
                keel::f64 ymax = -keel::Limits<keel::f64>::infinity();
                keel::f64 len_sq_sum = 0.0;
                keel::usize valid_n = 0u;
                for (keel::usize i = 0u; i < n; ++i) {
                    const keel::f64 xv = s.x[i], yv = s.y[i], uv = s.aux1[i], vv = s.aux2[i];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv) || !keel::is_finite(uv) || !keel::is_finite(vv)) continue;
                    xmin = keel::min(xmin, xv); xmax = keel::max(xmax, xv);
                    ymin = keel::min(ymin, yv); ymax = keel::max(ymax, yv);
                    len_sq_sum += uv * uv + vv * vv;
                    ++valid_n;
                }
                if (valid_n > 0u && len_sq_sum > 1e-24) {
                    const keel::f64 side = keel::max(1.0, keel::sqrt(keel::as<keel::f64>(valid_n)) - 1.0);
                    const keel::f64 dx = (xmax > xmin) ? ((xmax - xmin) / side) : 1.0;
                    const keel::f64 dy = (ymax > ymin) ? ((ymax - ymin) / side) : 1.0;
                    keel::f64 norm_sq = 0.0;
                    for (keel::usize i = 0u; i < n; ++i) {
                        const keel::f64 uv = s.aux1[i], vv = s.aux2[i];
                        if (!keel::is_finite(uv) || !keel::is_finite(vv)) continue;
                        const keel::f64 nu = uv / keel::max(1e-12, dx);
                        const keel::f64 nv = vv / keel::max(1e-12, dy);
                        norm_sq += nu * nu + nv * nv;
                    }
                    const keel::f64 rms = keel::sqrt(norm_sq / keel::as<keel::f64>(valid_n));
                    if (rms > 1e-12) {
                        scale = s.quiverScale / rms;
                    }
                }
            }

            const Color col = WithPlotAlpha(s.color, 240u);
            const keel::f32 lw = keel::max(1.0f, s.lineWidth);

            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 x0 = s.x[i];
                const keel::f64 y0 = s.y[i];
                const keel::f64 u = s.aux1[i] * scale;
                const keel::f64 v = s.aux2[i] * scale;
                if (!keel::is_finite(x0) || !keel::is_finite(y0) || !keel::is_finite(u) || !keel::is_finite(v)) continue;

                const keel::f32 sx0 = TickEngine::DataToScreenX(x0, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sy0 = TickEngine::DataToScreenY(y0, yLo, yHi, yLog, ax.yReverse, pr);
                const keel::f32 sx1 = TickEngine::DataToScreenX(x0 + u, state.xLo, state.xHi, ax.xLog, ax.xReverse, pr);
                const keel::f32 sy1 = TickEngine::DataToScreenY(y0 + v, yLo, yHi, yLog, ax.yReverse, pr);
                if (!keel::is_finite(sx0) || !keel::is_finite(sy0) || !keel::is_finite(sx1) || !keel::is_finite(sy1)) continue;

                const keel::f32 dx_px = sx1 - sx0;
                const keel::f32 dy_px = sy1 - sy0;
                const keel::f32 len_px = keel::sqrt(dx_px * dx_px + dy_px * dy_px);
                if (len_px < 0.75f) continue;

                canvas.DrawLine({sx0, sy0}, {sx1, sy1}, col, lw);

                const keel::f32 head_len = keel::clamp(len_px * 0.28f, 3.0f, 9.0f);
                const keel::f32 ux = dx_px / len_px;
                const keel::f32 uy = dy_px / len_px;
                const keel::f32 px_n = -uy;
                const keel::f32 py_n = ux;
                const Vec2 w1{sx1 - ux * head_len + px_n * (head_len * 0.45f), sy1 - uy * head_len + py_n * (head_len * 0.45f)};
                const Vec2 w2{sx1 - ux * head_len - px_n * (head_len * 0.45f), sy1 - uy * head_len - py_n * (head_len * 0.45f)};
                canvas.DrawLine({sx1, sy1}, w1, col, lw);
                canvas.DrawLine({sx1, sy1}, w2, col, lw);
            }
        }
    }

    canvas.PopClip();
}

} // namespace guikit::plot

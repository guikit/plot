#include "guikit/plot/matrix_contour_renderer.hpp"
#include "guikit/plot/plot_simd.hpp"

#include "keel/arena.h"
#include "keel/atomic.h"
#include "keel/hash.h"
#include "keel/math.h"
#include "keel/memory.h"
#include "keel/number.h"
#include "keel/static_array.h"
#include "guikit/graphics/draw_list.hpp"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/tick_engine.hpp"

namespace guikit::plot {

namespace {

[[nodiscard]] keel::u64 hashDoubleBits(keel::f64 v) noexcept {
    keel::u64 bits = 0u;
    keel::mem_copy(&bits, &v, sizeof(bits));
    return bits;
}

void hashColormapLutDigest(keel::Fnv1aHasher& h, keel::ArrayRef<Color> lut) noexcept {
    h.add_int(lut.size());
    if (lut.empty()) return;
    const keel::usize nLut = lut.size();
    const keel::usize samples[5] = {0u, nLut / 4u, nLut / 2u, (nLut * 3u) / 4u, nLut - 1u};
    for (keel::usize k = 0u; k < 5u; ++k) {
        const Color c = lut[samples[k]];
        h.add_int((keel::as<keel::u32>(c.r) << 24u) | (keel::as<keel::u32>(c.g) << 16u) |
                  (keel::as<keel::u32>(c.b) << 8u) | keel::as<keel::u32>(c.a));
    }
}

[[nodiscard]] PlotSurfaceCacheEntry* acquireSurfaceCacheEntry(
    PlotSurfaceCache& cache,
    keel::i32 axesNodeId,
    keel::i32 seriesNodeId,
    keel::usize seriesSlot,
    keel::u64 stateHash,
    keel::u32 w,
    keel::u32 h,
    bool& outHit
) {
    outHit = false;
    PlotSurfaceCacheEntry* entry = cache.FindOrAllocEntry(axesNodeId, seriesNodeId, seriesSlot);
    if (entry->stateHash == stateHash &&
        entry->width == w &&
        entry->height == h &&
        entry->pixels.size() == keel::as<keel::usize>(w) * keel::as<keel::usize>(h)) {
        entry->lastUsedTick = ++cache.tick;
        outHit = true;
        return entry;
    }
    entry->stateHash = stateHash;
    entry->lastUsedTick = ++cache.tick;
    entry->width = w;
    entry->height = h;
    return entry;
}

[[nodiscard]] bool resolveGridTransformedBBox(
    const SeriesSceneView& s,
    keel::usize rows,
    keel::usize cols,
    bool xLog,
    bool yLog,
    PlotSurfaceCache* surfaceCache,
    keel::i32 cacheAxesId,
    keel::i32 cacheSeriesId,
    keel::usize cacheSeriesSlot,
    keel::u64 sceneGeneration,
    keel::f64& outUMin,
    keel::f64& outUMax,
    keel::f64& outVMin,
    keel::f64& outVMax,
    keel::u64* outXDigest = nullptr,
    keel::u64* outYDigest = nullptr
) {
    keel::unused(sceneGeneration);
    PlotSurfaceCacheEntry* entry = (surfaceCache != nullptr)
        ? surfaceCache->FindOrAllocEntry(cacheAxesId, cacheSeriesId, cacheSeriesSlot)
        : nullptr;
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
    const keel::u64 xDigest = computeDigest(s.x, 0u);
    const keel::u64 yDigest = computeDigest(s.y, 1u);
    if (outXDigest != nullptr) *outXDigest = xDigest;
    if (outYDigest != nullptr) *outYDigest = yDigest;

    keel::Fnv1aHasher bh;
    bh.add_int(0x47524442424F5831ULL);
    bh.add_int(cacheAxesId);
    bh.add_int(cacheSeriesId);
    bh.add_int(rows);
    bh.add_int(cols);
    bh.add_int(xLog ? 1 : 0);
    bh.add_int(yLog ? 1 : 0);
    bh.add_int(s.x.size());
    if (!s.x.empty()) bh.add_int(xDigest);
    bh.add_int(s.y.size());
    if (!s.y.empty()) bh.add_int(yDigest);
    const keel::u64 bboxHash = bh.state;

    if (entry != nullptr && entry->bboxHash == bboxHash) {
        entry->lastUsedTick = ++surfaceCache->tick;
        outUMin = entry->uMin;
        outUMax = entry->uMax;
        outVMin = entry->vMin;
        outVMax = entry->vMax;
        return entry->bboxValid;
    }

    const bool xIs1D = (s.x.size() < rows * cols);
    const bool yIs1D = (s.y.size() < rows * cols);
    keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
    bool uHas = false, vHas = false;

    if (xIs1D) {
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
        if (!xLog && s.x.size() >= cols && cols > 0u) {
            detail::ScanFiniteMinMaxF64Hwy(s.x.data(), cols, uHas, uMin, uMax);
        } else
#endif
        {
            for (keel::usize c = 0u; c < cols; ++c) {
                const keel::f64 xv = (c < s.x.size()) ? s.x[c] : keel::as<keel::f64>(c + 1u);
                if (keel::is_finite(xv) && (!xLog || xv > 0.0)) {
                    const keel::f64 u = xLog ? keel::log10(xv) : xv;
                    if (keel::is_finite(u)) {
                        if (!uHas) { uMin = uMax = u; uHas = true; }
                        else { uMin = keel::min(uMin, u); uMax = keel::max(uMax, u); }
                    }
                }
            }
        }
    } else {
        const keel::usize total = rows * cols;
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
        if (!xLog && total > 0u) {
            detail::ScanFiniteMinMaxF64Hwy(s.x.data(), total, uHas, uMin, uMax);
        } else
#endif
        {
            for (keel::usize i = 0u; i < total; ++i) {
                const keel::f64 xv = s.x[i];
                if (keel::is_finite(xv) && (!xLog || xv > 0.0)) {
                    const keel::f64 u = xLog ? keel::log10(xv) : xv;
                    if (keel::is_finite(u)) {
                        if (!uHas) { uMin = uMax = u; uHas = true; }
                        else { uMin = keel::min(uMin, u); uMax = keel::max(uMax, u); }
                    }
                }
            }
        }
    }

    if (yIs1D) {
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
        if (!yLog && s.y.size() >= rows && rows > 0u) {
            detail::ScanFiniteMinMaxF64Hwy(s.y.data(), rows, vHas, vMin, vMax);
        } else
#endif
        {
            for (keel::usize r = 0u; r < rows; ++r) {
                const keel::f64 yv = (r < s.y.size()) ? s.y[r] : keel::as<keel::f64>(r + 1u);
                if (keel::is_finite(yv) && (!yLog || yv > 0.0)) {
                    const keel::f64 v = yLog ? keel::log10(yv) : yv;
                    if (keel::is_finite(v)) {
                        if (!vHas) { vMin = vMax = v; vHas = true; }
                        else { vMin = keel::min(vMin, v); vMax = keel::max(vMax, v); }
                    }
                }
            }
        }
    } else {
        const keel::usize total = rows * cols;
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
        if (!yLog && total > 0u) {
            detail::ScanFiniteMinMaxF64Hwy(s.y.data(), total, vHas, vMin, vMax);
        } else
#endif
        {
            for (keel::usize i = 0u; i < total; ++i) {
                const keel::f64 yv = s.y[i];
                if (keel::is_finite(yv) && (!yLog || yv > 0.0)) {
                    const keel::f64 v = yLog ? keel::log10(yv) : yv;
                    if (keel::is_finite(v)) {
                        if (!vHas) { vMin = vMax = v; vHas = true; }
                        else { vMin = keel::min(vMin, v); vMax = keel::max(vMax, v); }
                    }
                }
            }
        }
    }

    const bool valid = uHas && vHas && (uMax > uMin) && (vMax > vMin);
    if (entry != nullptr) {
        entry->bboxHash = bboxHash;
        entry->uMin = uMin;
        entry->uMax = uMax;
        entry->vMin = vMin;
        entry->vMax = vMax;
        entry->bboxValid = valid;
        entry->lastUsedTick = ++surfaceCache->tick;
    }
    outUMin = uMin;
    outUMax = uMax;
    outVMin = vMin;
    outVMax = vMax;
    return valid;
}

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
    Color fig_bg,
    PlotSurfaceCache* surfaceCache,
    keel::u64 sceneGeneration,
    keel::usize seriesSlot
) {
    const Rect pr = box.plotRect;
    const keel::usize img_r = keel::as<keel::usize>(s.imageRows);
    const keel::usize img_c = keel::as<keel::usize>(s.imageCols);
    if (img_r == 0u || img_c == 0u || s.imagePixels.empty()) return;
    const keel::i32 cacheSeriesId = (s.nodeId >= 0)
        ? s.nodeId
        : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(seriesSlot) + 2);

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

    if (dest_rect.Right() < pr.x - 1.0f || dest_rect.x > pr.Right() + 1.0f ||
        dest_rect.Bottom() < pr.y - 1.0f || dest_rect.y > pr.Bottom() + 1.0f) {
        return;
    }

    const keel::u8 opacity = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    if (opacity == 0u) return;

    if (s.kind == ChartKind::ImageRgb) {
        if (s.imagePixels.size() < img_r * img_c * 4u) return;
    } else {
        if (s.imagePixels.size() < img_r * img_c) return;
    }

    PlotSurfaceCacheEntry* preCacheEntry = (surfaceCache != nullptr)
        ? surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, seriesSlot)
        : nullptr;
    keel::Fnv1aHasher ph;
    ph.add_int(0x494D475049583031ULL);
    ph.add_int(s.nodeId);
    ph.add_int(keel::to_underlying(s.kind));
    ph.add_int(img_r);
    ph.add_int(img_c);
    ph.add_int(flip_x ? 1 : 0);
    ph.add_int(flip_y ? 1 : 0);
    HashArrayExactMemoized(ph, s.imagePixels, sceneGeneration, preCacheEntry, 2u);
    if (s.kind != ChartKind::ImageRgb) {
        hashColormapLutDigest(ph, ax.colormapLut);
    }
    const keel::u64 pixelDecodeHash = ph.state;

    if (surfaceCache != nullptr) surfaceCache->EnsureLayerInstanceId();
    PlotSurfaceCacheEntry* cacheEntry = nullptr;
    keel::Array<keel::u32> localAbgr;
    keel::Array<keel::u32>* dstAbgr = &localAbgr;
    bool cacheHit = false;
    if (surfaceCache != nullptr) {
        cacheEntry = acquireSurfaceCacheEntry(
            *surfaceCache, ax.nodeId, cacheSeriesId, seriesSlot, pixelDecodeHash,
            keel::as<keel::u32>(img_c), keel::as<keel::u32>(img_r), cacheHit
        );
        dstAbgr = &cacheEntry->pixels;
    }

    if (!cacheHit) {
        dstAbgr->resize(img_r * img_c, 0u);
        keel::Array<keel::u32>& abgr = *dstAbgr;
        if (s.kind == ChartKind::ImageRgb) {
            for (keel::usize dr = 0u; dr < img_r; ++dr) {
                const keel::usize sr = flip_y ? (img_r - 1u - dr) : dr;
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
                detail::DecodeImageRgbRowHwy(
                    s.imagePixels.data() + sr * img_c * 4u,
                    abgr.data() + dr * img_c,
                    img_c, flip_x
                );
#else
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
#endif
            }
        } else {
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
            keel::StaticArray<keel::u32, 256> lutAbgr256{};
            for (keel::usize idx = 0u; idx < 255u; ++idx) {
                if (!ax.colormapLut.empty()) {
                    const keel::usize li = keel::min<keel::usize>(
                        ax.colormapLut.size() - 1u,
                        (idx * (ax.colormapLut.size() - 1u)) / 254u
                    );
                    const Color c = ax.colormapLut[li];
                    lutAbgr256[idx] = packAbgr(c.r, c.g, c.b, 255u);
                } else {
                    lutAbgr256[idx] = packAbgr(keel::as<keel::u8>(idx), keel::as<keel::u8>(idx), keel::as<keel::u8>(idx), 255u);
                }
            }
            lutAbgr256[255u] = packAbgr(240u, 240u, 240u, 0u);
            for (keel::usize dr = 0u; dr < img_r; ++dr) {
                const keel::usize sr = flip_y ? (img_r - 1u - dr) : dr;
                detail::DecodeImageIndexedRowHwy(
                    s.imagePixels.data() + sr * img_c,
                    abgr.data() + dr * img_c,
                    img_c, flip_x, lutAbgr256.data()
                );
            }
#else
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
#endif
        }
    }

    const keel::Array<keel::u32>& finalAbgr = (cacheEntry != nullptr) ? cacheEntry->pixels : localAbgr;
    const PixelRef pref(finalAbgr.as_ref(), keel::as<keel::u32>(img_c), keel::as<keel::u32>(img_r));

    bool drewImage = false;
    if (!canvas.UsesCpuFramebuffer() && surfaceCache != nullptr) {
        if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
            const keel::f32 effScale = keel::clamp(canvas.GetScale(), 0.5f, 4.0f);
            const keel::f64 u0 = ax.xLog ? keel::log10(keel::max(1e-300, x_first - hx)) : (x_first - hx);
            const keel::f64 u1 = ax.xLog ? keel::log10(keel::max(1e-300, x_last + hx)) : (x_last + hx);
            const keel::f64 v0 = yLog ? keel::log10(keel::max(1e-300, y_first - hy)) : (y_first - hy);
            const keel::f64 v1 = yLog ? keel::log10(keel::max(1e-300, y_last + hy)) : (y_last + hy);
            const keel::f64 uLo = ax.xLog ? keel::log10(keel::max(1e-300, state.xLo)) : state.xLo;
            const keel::f64 uHi = ax.xLog ? keel::log10(keel::max(1e-300, state.xHi)) : state.xHi;
            const keel::f64 vLo = yLog ? keel::log10(keel::max(1e-300, yLo)) : yLo;
            const keel::f64 vHi = yLog ? keel::log10(keel::max(1e-300, yHi)) : yHi;
            const keel::f64 uSpan = keel::abs(uHi - uLo);
            const keel::f64 vSpan = keel::abs(vHi - vLo);
            if (uSpan > 0.0 && vSpan > 0.0 && keel::is_finite(u0) && keel::is_finite(u1) &&
                keel::is_finite(v0) && keel::is_finite(v1)) {
                keel::i64 spanPxW = keel::round_i64((keel::abs(u1 - u0) / uSpan) * keel::as<keel::f64>(pr.w * effScale));
                keel::i64 spanPxH = keel::round_i64((keel::abs(v1 - v0) / vSpan) * keel::as<keel::f64>(pr.h * effScale));
                if (cacheEntry != nullptr && spanPxW >= 2 && spanPxH >= 2) {
                    const keel::u64 domainKey = keel::hash_args(
                        0x494D4732445F444BULL,
                        hashDoubleBits(u0),
                        hashDoubleBits(u1),
                        hashDoubleBits(v0),
                        hashDoubleBits(v1),
                        ax.xLog ? 1 : 0,
                        yLog ? 1 : 0,
                        keel::round_i64(keel::as<keel::f64>(effScale) * 100.0)
                    );
                    if (cacheEntry->layerDomainKey == domainKey) {
                        if (cacheEntry->lastSpanPxW >= 2 && keel::abs(spanPxW - cacheEntry->lastSpanPxW) <= 1) {
                            spanPxW = cacheEntry->lastSpanPxW;
                        }
                        if (cacheEntry->lastSpanPxH >= 2 && keel::abs(spanPxH - cacheEntry->lastSpanPxH) <= 1) {
                            spanPxH = cacheEntry->lastSpanPxH;
                        }
                    }
                    cacheEntry->layerDomainKey = domainKey;
                    cacheEntry->lastSpanPxW = spanPxW;
                    cacheEntry->lastSpanPxH = spanPxH;
                }
                if (spanPxW >= 2 && spanPxH >= 2 && spanPxW <= 4096 && spanPxH <= 4096) {
                    const keel::f32 bakedW = keel::as<keel::f32>(spanPxW) / effScale;
                    const keel::f32 bakedH = keel::as<keel::f32>(spanPxH) / effScale;
                    const keel::u64 layerKey = keel::hash_args(
                        0x494D4732445F4C59ULL,
                        surfaceCache->layerInstanceId,
                        surfaceCache->layerEpoch,
                        ax.nodeId,
                        s.nodeId,
                        seriesSlot
                    );
                    const keel::u64 layerHash = keel::hash_args(pixelDecodeHash, opacity);
                    const Rect bakedDest(dest_rect.x, dest_rect.y, bakedW, bakedH);
                    if (gpuLayer->DrawCachedLayer(layerKey, layerHash, bakedDest)) {
                        drewImage = true;
                    } else if (surfaceCache->allowScaledLayerReuse &&
                               gpuLayer->DrawCachedLayerScaled(layerKey, layerHash, dest_rect, 1.75f)) {
                        drewImage = true;
                    } else {
                        DrawList localList;
                        DrawListRecorder localRec(localList, &canvas);
                        localRec.Begin(keel::as<keel::u32>(spanPxW), keel::as<keel::u32>(spanPxH), effScale);
                        keel::discard(localRec.DrawPixels(pref, Rect(0.0f, 0.0f, bakedW, bakedH), 0.0f, opacity));
                        if (gpuLayer->BakeCachedLayer(layerKey, layerHash, Vec2{bakedW, bakedH}, localList)) {
                            drewImage = gpuLayer->DrawCachedLayer(layerKey, layerHash, bakedDest);
                        }
                    }
                }
            }
        }
    }
    if (!drewImage) {
        if (surfaceCache != nullptr && canvas.QueryRetainedLayerCanvas() != nullptr) {
            surfaceCache->EnsureLayerInstanceId();
            const keel::u64 imgPxKey = keel::hash_args(
                0x494D475049583031ULL,
                surfaceCache->layerInstanceId,
                surfaceCache->layerEpoch,
                ax.nodeId,
                cacheSeriesId,
                seriesSlot
            );
            keel::discard(canvas.DrawCachedPixels(imgPxKey, pixelDecodeHash, pref, dest_rect, 0.0f, opacity));
        } else {
            keel::discard(canvas.DrawPixels(pref, dest_rect, 0.0f, opacity));
        }
    }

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
                    const keel::u32 px = finalAbgr[dr * img_c + dc];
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
        keel::u32* rowPtr = pixels.data() + keel::as<keel::usize>(py) * keel::as<keel::usize>(rw);
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
        detail::RasterizeSurfaceTriRowHwy(
            rowPtr, minX, maxX,
            eRow0, eRow1, eRow2,
            stepX0, stepX1, stepX2,
            isInterp, cRow, cStepX,
            lut256.data(), flatAbgr
        );
#else
        keel::i64 e0 = eRow0;
        keel::i64 e1 = eRow1;
        keel::i64 e2 = eRow2;
        keel::f32 cVal = cRow;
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
#endif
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
    keel::u64 sceneGeneration,
    keel::usize seriesSlot
) {
    const Rect pr = box.plotRect;
    const keel::usize rows = keel::as<keel::usize>(s.gridRows);
    const keel::usize cols = keel::as<keel::usize>(s.gridCols);
    const keel::usize totalGrid = rows * cols;
    const bool hasZ = (s.z.size() >= totalGrid);
    const bool hasFullC = (s.cdata.size() >= totalGrid);
    if (rows < 2u || cols < 2u || (!hasZ && !hasFullC)) return;
    auto zValAt = [&](keel::usize idx) noexcept -> keel::f64 {
        return hasZ ? s.z[idx] : 0.0;
    };
    const keel::i32 cacheSeriesId = (s.nodeId >= 0)
        ? s.nodeId
        : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(seriesSlot) + 2);

    const bool ry = s.rightYAxis && ax.yyEnabled;
    const keel::f64 yLo = ry ? state.y2Lo : state.yLo;
    const keel::f64 yHi = ry ? state.y2Hi : state.yHi;
    const bool yLog = ry ? ax.y2Log : ax.yLog;

    const keel::f64 clo = ax.cLo;
    const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (s.cMax > s.cMin ? s.cMax : (clo + 1.0));
    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    bool draw_fill = (s.faceMode != ColorMode::None) && (alpha > 0u);
    bool draw_edge = (s.edgeMode != ColorMode::None) && (s.lineStyle != LineStyle::None);
    if (!draw_fill && !draw_edge) return;

    const bool isInterp = (s.faceMode == ColorMode::Interp);
    const bool isFixed = (s.faceMode == ColorMode::Fixed);
    const keel::f32 lw = keel::max(0.5f, s.lineWidth);

    keel::ArenaTemp scratch = keel::get_scratch();
    keel::Allocator* scratchAlloc = scratch.allocator();

    if ((draw_fill || draw_edge) && canvas.QueryRetainedLayerCanvas() != nullptr) {
        const keel::f32 effScale = keel::clamp(canvas.GetScale(), 0.5f, 4.0f);
        keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
        keel::u64 xDigest = 0u, yDigest = 0u;
        const bool bboxOk = resolveGridTransformedBBox(
            s, rows, cols, ax.xLog, yLog, surfaceCache, ax.nodeId, cacheSeriesId, seriesSlot,
            sceneGeneration, uMin, uMax, vMin, vMax, &xDigest, &yDigest
        );
        const keel::f64 uLo = ax.xLog ? keel::log10(keel::max(1e-300, state.xLo)) : state.xLo;
        const keel::f64 uHi = ax.xLog ? keel::log10(keel::max(1e-300, state.xHi)) : state.xHi;
        const keel::f64 vLo = yLog ? keel::log10(keel::max(1e-300, yLo)) : yLo;
        const keel::f64 vHi = yLog ? keel::log10(keel::max(1e-300, yHi)) : yHi;
        const keel::f64 uAxisSpan = uHi - uLo;
        const keel::f64 vAxisSpan = vHi - vLo;
        const keel::f64 uDataSpan = uMax - uMin;
        const keel::f64 vDataSpan = vMax - vMin;

        auto emitSurfaceGpu = [&](ICanvas& target,
                                  keel::f32 mapXOff, keel::f32 mapYOff,
                                  keel::f32 mapW, keel::f32 mapH,
                                  keel::f64 mapUMin, keel::f64 mapUSpan,
                                  keel::f64 mapVMin, keel::f64 mapVSpan,
                                  bool cullToPlot) {
            const keel::usize total = rows * cols;
            const bool xIs1D = (s.x.size() < total);
            const bool yIs1D = (s.y.size() < total);
            const bool hasCdata = !s.cdata.empty();
            const keel::f64 invCSpan = (chi > clo) ? (1.0 / (chi - clo)) : 0.0;
            const keel::f64 invU = 1.0 / mapUSpan;
            const keel::f64 invV = 1.0 / mapVSpan;
            const keel::f64 mapUMax = mapUMin + mapUSpan;
            const keel::f64 mapVMax = mapVMin + mapVSpan;

            auto mapU = [&](keel::f64 u) noexcept -> keel::f32 {
                const keel::f64 t = ax.xReverse ? ((mapUMax - u) * invU) : ((u - mapUMin) * invU);
                return mapXOff + keel::as<keel::f32>(t) * mapW;
            };
            auto mapV = [&](keel::f64 v) noexcept -> keel::f32 {
                const keel::f64 tv = ax.yReverse ? ((v - mapVMin) * invV) : ((mapVMax - v) * invV);
                return mapYOff + keel::as<keel::f32>(tv) * mapH;
            };

            keel::Array<keel::f32> sx1D(scratchAlloc);
            keel::Array<keel::u8> x1DOk(scratchAlloc);
            keel::Array<keel::f32> sy1D(scratchAlloc);
            keel::Array<keel::u8> y1DOk(scratchAlloc);
            if (xIs1D) {
                sx1D.resize(cols, 0.0f);
                x1DOk.resize(cols, 0u);
                for (keel::usize c = 0u; c < cols; ++c) {
                    const keel::f64 xv = (c < s.x.size()) ? s.x[c] : keel::as<keel::f64>(c + 1u);
                    if (keel::is_finite(xv) && (!ax.xLog || xv > 0.0)) {
                        const keel::f64 u = ax.xLog ? keel::log10(xv) : xv;
                        if (keel::is_finite(u)) {
                            sx1D[c] = mapU(u);
                            x1DOk[c] = 1u;
                        }
                    }
                }
            }
            if (yIs1D) {
                sy1D.resize(rows, 0.0f);
                y1DOk.resize(rows, 0u);
                for (keel::usize r = 0u; r < rows; ++r) {
                    const keel::f64 yv = (r < s.y.size()) ? s.y[r] : keel::as<keel::f64>(r + 1u);
                    if (keel::is_finite(yv) && (!yLog || yv > 0.0)) {
                        const keel::f64 v = yLog ? keel::log10(yv) : yv;
                        if (keel::is_finite(v)) {
                            sy1D[r] = mapV(v);
                            y1DOk[r] = 1u;
                        }
                    }
                }
            }

            const bool needLut = (!isFixed && draw_fill) || (draw_edge && s.edgeMode != ColorMode::Fixed);
            keel::StaticArray<Color, 256> lut256{};
            const Color fixedCol = WithPlotAlpha(s.faceColor, alpha);
            if (needLut) {
                for (keel::usize i = 0u; i < 256u; ++i) {
                    lut256[i] = SampleColormapLut(ax.colormapLut, keel::as<keel::f64>(i) / 255.0, 0.0, 1.0, alpha);
                }
            }

            keel::Array<Color> vColor(scratchAlloc);
            keel::Array<keel::u8> vColOk(scratchAlloc);
            keel::Array<keel::f32> vx(scratchAlloc);
            keel::Array<keel::f32> vy(scratchAlloc);
            keel::Array<keel::u8> vPosOk(scratchAlloc);
            if (needLut) {
                vColor.resize(total);
                vColOk.resize(total, 0u);
            }
            if (!xIs1D) vx.resize(total, 0.0f);
            if (!yIs1D) vy.resize(total, 0.0f);
            vPosOk.resize(total, 0u);

            for (keel::usize r = 0u; r < rows; ++r) {
                for (keel::usize c = 0u; c < cols; ++c) {
                    const keel::usize idx = r * cols + c;
                    const keel::f64 zv = zValAt(idx);
                    if (keel::is_finite(zv)) {
                        bool ok = true;
                        if (xIs1D) {
                            ok = (x1DOk[c] != 0u);
                        } else {
                            const keel::f64 xv = s.x[idx];
                            if (keel::is_finite(xv) && (!ax.xLog || xv > 0.0)) {
                                const keel::f64 u = ax.xLog ? keel::log10(xv) : xv;
                                if (keel::is_finite(u)) vx[idx] = mapU(u);
                                else ok = false;
                            } else {
                                ok = false;
                            }
                        }
                        if (ok) {
                            if (yIs1D) {
                                ok = (y1DOk[r] != 0u);
                            } else {
                                const keel::f64 yv = s.y[idx];
                                if (keel::is_finite(yv) && (!yLog || yv > 0.0)) {
                                    const keel::f64 v = yLog ? keel::log10(yv) : yv;
                                    if (keel::is_finite(v)) vy[idx] = mapV(v);
                                    else ok = false;
                                } else {
                                    ok = false;
                                }
                            }
                        }
                        vPosOk[idx] = ok ? 1u : 0u;
                    }
                    if (needLut) {
                        const keel::f64 cv = (hasCdata && idx < s.cdata.size()) ? s.cdata[idx] : zv;
                        if (keel::is_finite(cv)) {
                            const keel::f64 nc = keel::clamp((cv - clo) * invCSpan, 0.0, 1.0);
                            const keel::usize li = keel::as<keel::usize>(nc * 255.0 + 0.5);
                            vColor[idx] = lut256[li < 256u ? li : 255u];
                            vColOk[idx] = 1u;
                        }
                    }
                }
            }

            const keel::f32 pL = mapXOff - lw;
            const keel::f32 pR = mapXOff + mapW + lw;
            const keel::f32 pT = mapYOff - lw;
            const keel::f32 pB = mapYOff + mapH + lw;

            if (draw_fill) {
                const keel::usize cellRows = rows - 1u;
                const keel::usize cellCols = cols - 1u;
                keel::Array<ColoredVertex2D> tris(scratchAlloc);
                tris.reserve(cullToPlot ? (cellRows * cellCols) : (cellRows * cellCols * 6u));

                for (keel::usize r = 0u; r < cellRows; ++r) {
                    const keel::f32 py0 = yIs1D ? sy1D[r] : 0.0f;
                    const keel::f32 py1 = yIs1D ? sy1D[r + 1u] : 0.0f;
                    if (cullToPlot && yIs1D) {
                        if (keel::max(py0, py1) < pT || keel::min(py0, py1) > pB) continue;
                    }
                    for (keel::usize c = 0u; c < cellCols; ++c) {
                        const keel::usize i00 = r * cols + c;
                        const keel::usize i01 = r * cols + (c + 1u);
                        const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                        const keel::usize i10 = (r + 1u) * cols + c;
                        if (!vPosOk[i00] || !vPosOk[i01] || !vPosOk[i11] || !vPosOk[i10]) continue;
                        if (!isFixed) {
                            if (isInterp) {
                                if (!vColOk[i00] || !vColOk[i01] || !vColOk[i11] || !vColOk[i10]) continue;
                            } else if (!vColOk[i00]) {
                                continue;
                            }
                        }

                        const Vec2 p00{xIs1D ? sx1D[c] : vx[i00], yIs1D ? py0 : vy[i00]};
                        const Vec2 p01{xIs1D ? sx1D[c + 1u] : vx[i01], yIs1D ? py0 : vy[i01]};
                        const Vec2 p11{xIs1D ? sx1D[c + 1u] : vx[i11], yIs1D ? py1 : vy[i11]};
                        const Vec2 p10{xIs1D ? sx1D[c] : vx[i10], yIs1D ? py1 : vy[i10]};

                        if (cullToPlot) {
                            const keel::f32 minX = keel::min(keel::min(p00.x, p01.x), keel::min(p11.x, p10.x));
                            const keel::f32 maxX = keel::max(keel::max(p00.x, p01.x), keel::max(p11.x, p10.x));
                            if (maxX < pL || minX > pR) continue;
                            if (!yIs1D) {
                                const keel::f32 minY = keel::min(keel::min(p00.y, p01.y), keel::min(p11.y, p10.y));
                                const keel::f32 maxY = keel::max(keel::max(p00.y, p01.y), keel::max(p11.y, p10.y));
                                if (maxY < pT || minY > pB) continue;
                            }
                        }

                        if (isInterp) {
                            const Color c00 = vColor[i00];
                            const Color c01 = vColor[i01];
                            const Color c11 = vColor[i11];
                            const Color c10 = vColor[i10];
                            tris.push_back(ColoredVertex2D{p00, c00});
                            tris.push_back(ColoredVertex2D{p01, c01});
                            tris.push_back(ColoredVertex2D{p11, c11});
                            tris.push_back(ColoredVertex2D{p00, c00});
                            tris.push_back(ColoredVertex2D{p11, c11});
                            tris.push_back(ColoredVertex2D{p10, c10});
                        } else {
                            const Color fc = isFixed ? fixedCol : vColor[i00];
                            tris.push_back(ColoredVertex2D{p00, fc});
                            tris.push_back(ColoredVertex2D{p01, fc});
                            tris.push_back(ColoredVertex2D{p11, fc});
                            tris.push_back(ColoredVertex2D{p00, fc});
                            tris.push_back(ColoredVertex2D{p11, fc});
                            tris.push_back(ColoredVertex2D{p10, fc});
                        }
                    }
                }
                if (!tris.empty()) {
                    target.DrawTriangles(tris.as_ref());
                }
            }

            if (draw_edge) {
                const bool fixedEdge = (s.edgeMode == ColorMode::Fixed);
                const Color fixedEdgeCol = WithPlotAlpha(s.edgeColor, 210u);
                const bool solidEdge = (s.lineStyle == LineStyle::Solid);
                auto emitEdgeSeg = [&](Vec2 a, Vec2 b, Color ec) {
                    if (cullToPlot) {
                        if (keel::max(a.x, b.x) < pL || keel::min(a.x, b.x) > pR ||
                            keel::max(a.y, b.y) < pT || keel::min(a.y, b.y) > pB) {
                            return;
                        }
                    }
                    if (solidEdge) target.DrawLine(a, b, ec, lw);
                    else MarkerPainter::DrawStyledSegment(target, a, b, s.lineStyle, ec, lw);
                };

                for (keel::usize r = 0u; r < rows; ++r) {
                    const keel::f32 py = yIs1D ? sy1D[r] : 0.0f;
                    if (cullToPlot && yIs1D && (py < pT || py > pB)) continue;
                    for (keel::usize c = 0u; c + 1u < cols; ++c) {
                        const keel::usize i0 = r * cols + c;
                        const keel::usize i1 = r * cols + (c + 1u);
                        if (!vPosOk[i0] || !vPosOk[i1]) continue;
                        if (!fixedEdge && !vColOk[i0]) continue;
                        const Color ec = fixedEdge ? fixedEdgeCol : WithPlotAlpha(vColor[i0], 235u);
                        const Vec2 p0{xIs1D ? sx1D[c] : vx[i0], yIs1D ? py : vy[i0]};
                        const Vec2 p1{xIs1D ? sx1D[c + 1u] : vx[i1], yIs1D ? py : vy[i1]};
                        emitEdgeSeg(p0, p1, ec);
                    }
                }
                for (keel::usize c = 0u; c < cols; ++c) {
                    const keel::f32 px = xIs1D ? sx1D[c] : 0.0f;
                    if (cullToPlot && xIs1D && (px < pL || px > pR)) continue;
                    for (keel::usize r = 0u; r + 1u < rows; ++r) {
                        const keel::usize i0 = r * cols + c;
                        const keel::usize i1 = (r + 1u) * cols + c;
                        if (!vPosOk[i0] || !vPosOk[i1]) continue;
                        if (!fixedEdge && !vColOk[i0]) continue;
                        const Color ec = fixedEdge ? fixedEdgeCol : WithPlotAlpha(vColor[i0], 235u);
                        const Vec2 p0{xIs1D ? px : vx[i0], yIs1D ? sy1D[r] : vy[i0]};
                        const Vec2 p1{xIs1D ? px : vx[i1], yIs1D ? sy1D[r + 1u] : vy[i1]};
                        emitEdgeSeg(p0, p1, ec);
                    }
                }
            }
        };

        bool drewGpu = false;
        if (bboxOk && uDataSpan > 0.0 && vDataSpan > 0.0 &&
            uAxisSpan > 0.0 && vAxisSpan > 0.0 &&
            keel::is_finite(uLo) && keel::is_finite(uHi) &&
            keel::is_finite(vLo) && keel::is_finite(vHi)) {
            const keel::i64 padPx = draw_edge ? keel::as<keel::i64>(keel::ceil(keel::as<keel::f64>((lw + 1.5f) * effScale))) : 0;
            const keel::f64 padU = uAxisSpan * (keel::as<keel::f64>(padPx + 2) / keel::max(1.0, keel::as<keel::f64>(pr.w * effScale)));
            const keel::f64 padV = vAxisSpan * (keel::as<keel::f64>(padPx + 2) / keel::max(1.0, keel::as<keel::f64>(pr.h * effScale)));
            if (uMax < uLo - padU || uMin > uHi + padU || vMax < vLo - padV || vMin > vHi + padV) {
                return;
            }

            const keel::usize totalCells = rows * cols;
            const bool isRectilinearFillOnly =
                (surfaceCache != nullptr) && draw_fill && !draw_edge &&
                (s.x.size() < totalCells) && (s.y.size() < totalCells);

            if (isRectilinearFillOnly) {
                keel::Array<keel::f64> u1D(scratchAlloc);
                keel::Array<keel::f64> v1D(scratchAlloc);
                u1D.resize(cols, 0.0);
                v1D.resize(rows, 0.0);
                bool rectMonoOk = true;
                bool uAsc = true;
                bool vAsc = true;
                bool uDirSet = false;
                bool vDirSet = false;

                for (keel::usize c = 0u; c < cols; ++c) {
                    const keel::f64 xv = (c < s.x.size()) ? s.x[c] : keel::as<keel::f64>(c + 1u);
                    if (!keel::is_finite(xv) || (ax.xLog && xv <= 0.0)) {
                        rectMonoOk = false;
                        break;
                    }
                    const keel::f64 u = ax.xLog ? keel::log10(xv) : xv;
                    if (!keel::is_finite(u)) {
                        rectMonoOk = false;
                        break;
                    }
                    u1D[c] = u;
                    if (c > 0u) {
                        const keel::f64 du = u - u1D[c - 1u];
                        if (!uDirSet) {
                            if (du > 0.0) { uAsc = true; uDirSet = true; }
                            else if (du < 0.0) { uAsc = false; uDirSet = true; }
                        } else if ((uAsc && du < 0.0) || (!uAsc && du > 0.0)) {
                            rectMonoOk = false;
                            break;
                        }
                    }
                }
                if (rectMonoOk && uDirSet) {
                    for (keel::usize r = 0u; r < rows; ++r) {
                        const keel::f64 yv = (r < s.y.size()) ? s.y[r] : keel::as<keel::f64>(r + 1u);
                        if (!keel::is_finite(yv) || (yLog && yv <= 0.0)) {
                            rectMonoOk = false;
                            break;
                        }
                        const keel::f64 v = yLog ? keel::log10(yv) : yv;
                        if (!keel::is_finite(v)) {
                            rectMonoOk = false;
                            break;
                        }
                        v1D[r] = v;
                        if (r > 0u) {
                            const keel::f64 dv = v - v1D[r - 1u];
                            if (!vDirSet) {
                                if (dv > 0.0) { vAsc = true; vDirSet = true; }
                                else if (dv < 0.0) { vAsc = false; vDirSet = true; }
                            } else if ((vAsc && dv < 0.0) || (!vAsc && dv > 0.0)) {
                                rectMonoOk = false;
                                break;
                            }
                        }
                    }
                }
                rectMonoOk = rectMonoOk && uDirSet && vDirSet;

                if (rectMonoOk) {
                    constexpr keel::i64 kMaxRectTexPx = 3200;
                    constexpr keel::f32 kMaxRectViewportPx = 1600.0f;
                    const keel::f32 maxPlotDim = keel::max(pr.w, pr.h);
                    const keel::f32 rasterScale = (maxPlotDim * effScale > kMaxRectViewportPx)
                        ? (kMaxRectViewportPx / keel::max(1.0f, maxPlotDim))
                        : effScale;
                    const BakedAxisSubWindow winX = ComputeBakedAxisSubWindow(
                        uMin, uMax, uLo, uHi, keel::as<keel::f64>(pr.w * rasterScale), 0, kMaxRectTexPx
                    );
                    const BakedAxisSubWindow winY = ComputeBakedAxisSubWindow(
                        vMin, vMax, vLo, vHi, keel::as<keel::f64>(pr.h * rasterScale), 0, kMaxRectTexPx
                    );
                    if (!winX.visible || !winY.visible) {
                        return;
                    }
                    if (winX.canBake && winY.canBake) {
                        surfaceCache->EnsureLayerInstanceId();
                        PlotSurfaceCacheEntry* ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, seriesSlot);
                        keel::i64 spanPxW = winX.spanPx;
                        keel::i64 spanPxH = winY.spanPx;
                        const keel::u64 domainKey = keel::hash_args(
                            0x53524632445F5044ULL,
                            hashDoubleBits(winX.bakeLo),
                            hashDoubleBits(winX.bakeHi),
                            hashDoubleBits(winY.bakeLo),
                            hashDoubleBits(winY.bakeHi),
                            ax.xLog ? 1 : 0,
                            yLog ? 1 : 0,
                            keel::round_i64(keel::as<keel::f64>(rasterScale) * 100.0)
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
                            ce->lastUsedTick = ++surfaceCache->tick;
                        }

                        if (spanPxW >= 2 && spanPxH >= 2 && spanPxW <= kMaxRectTexPx && spanPxH <= kMaxRectTexPx) {
                            const keel::u32 rw = keel::as<keel::u32>(spanPxW);
                            const keel::u32 rh = keel::as<keel::u32>(spanPxH);
                            const keel::f32 innerW = keel::as<keel::f32>(spanPxW) / rasterScale;
                            const keel::f32 innerH = keel::as<keel::f32>(spanPxH) / rasterScale;
                            const keel::f64 fx = ax.xReverse ? ((uHi - winX.bakeHi) / uAxisSpan) : ((winX.bakeLo - uLo) / uAxisSpan);
                            const keel::f64 fy = ax.yReverse ? ((winY.bakeLo - vLo) / vAxisSpan) : ((vHi - winY.bakeHi) / vAxisSpan);
                            const Rect destRect(
                                pr.x + keel::as<keel::f32>(fx) * pr.w,
                                pr.y + keel::as<keel::f32>(fy) * pr.h,
                                innerW,
                                innerH
                            );

                            keel::Fnv1aHasher lh;
                            lh.add_int(0x53524632445F5058ULL);
                            lh.add_int(s.nodeId);
                            lh.add_int(rows);
                            lh.add_int(cols);
                            lh.add_int(keel::to_underlying(s.faceMode));
                            lh.add_int(s.faceColor.r); lh.add_int(s.faceColor.g); lh.add_int(s.faceColor.b);
                            lh.add_int(alpha);
                            lh.add_int(hashDoubleBits(clo));
                            lh.add_int(hashDoubleBits(chi));
                            lh.add_int(ax.xLog ? 1 : 0);
                            lh.add_int(yLog ? 1 : 0);
                            lh.add_int(ax.xReverse ? 1 : 0);
                            lh.add_int(ax.yReverse ? 1 : 0);
                            lh.add_int(s.x.size());
                            if (!s.x.empty()) lh.add_int(xDigest);
                            lh.add_int(s.y.size());
                            if (!s.y.empty()) lh.add_int(yDigest);
                            HashArrayExactMemoized(lh, s.z, sceneGeneration, ce, 2u);
                            HashArrayExactMemoized(lh, s.cdata, sceneGeneration, ce, 3u);
                            hashColormapLutDigest(lh, ax.colormapLut);
                            const keel::u64 baseLayerHash = lh.state;
                            lh.add_int(spanPxW);
                            lh.add_int(spanPxH);
                            if (winX.subWindowed || winY.subWindowed) {
                                lh.add_int(1);
                                lh.add_int(hashDoubleBits(winX.bakeLo));
                                lh.add_int(hashDoubleBits(winX.bakeHi));
                                lh.add_int(hashDoubleBits(winY.bakeLo));
                                lh.add_int(hashDoubleBits(winY.bakeHi));
                            }
                            const keel::u64 layerHash = lh.state;
                            const keel::u64 pixelCacheKey = keel::hash_args(
                                0x53524632445F5058ULL,
                                surfaceCache->layerInstanceId,
                                surfaceCache->layerEpoch,
                                ax.nodeId,
                                cacheSeriesId,
                                seriesSlot
                            );

                            if (canvas.IsCachedPixelsValid(pixelCacheKey, layerHash, rw, rh)) {
                                drewGpu = canvas.DrawCachedPixels(pixelCacheKey, layerHash, PixelRef{}, destRect);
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
                                    const keel::f32 scaleX = (bInnerW * rasterScale) / keel::as<keel::f32>(ce->bakedInnerPxW);
                                    const keel::f32 scaleY = (bInnerH * rasterScale) / keel::as<keel::f32>(ce->bakedInnerPxH);
                                    constexpr keel::f32 kMaxScale = 2.25f;
                                    constexpr keel::f32 kInvMaxScale = 1.0f / kMaxScale;
                                    if (scaleX >= kInvMaxScale && scaleX <= kMaxScale &&
                                        scaleY >= kInvMaxScale && scaleY <= kMaxScale &&
                                        canvas.IsCachedPixelsValid(
                                            pixelCacheKey,
                                            ce->bakedLayerHash,
                                            keel::as<keel::u32>(ce->bakedInnerPxW),
                                            keel::as<keel::u32>(ce->bakedInnerPxH)
                                        )) {
                                        const keel::f64 bFx = ax.xReverse ? ((uHi - ce->bakedHiU) / uAxisSpan) : ((ce->bakedLoU - uLo) / uAxisSpan);
                                        const keel::f64 bFy = ax.yReverse ? ((ce->bakedLoV - vLo) / vAxisSpan) : ((vHi - ce->bakedHiV) / vAxisSpan);
                                        const Rect scaledDest(
                                            pr.x + keel::as<keel::f32>(bFx) * pr.w,
                                            pr.y + keel::as<keel::f32>(bFy) * pr.h,
                                            bInnerW,
                                            bInnerH
                                        );
                                        drewGpu = canvas.DrawCachedPixels(pixelCacheKey, ce->bakedLayerHash, PixelRef{}, scaledDest);
                                    }
                                }
                            }

                            if (!drewGpu) {
                                auto findAxisCellRange = [](
                                    const keel::Array<keel::f64>& coords,
                                    bool asc,
                                    keel::f64 winLo,
                                    keel::f64 winHi,
                                    keel::usize& outStart,
                                    keel::usize& outEnd
                                ) noexcept {
                                    const keel::usize n = coords.size();
                                    const keel::usize maxCells = n - 1u;
                                    if (asc) {
                                        keel::usize lo = 0u, hi = n;
                                        while (lo < hi) {
                                            const keel::usize mid = lo + (hi - lo) / 2u;
                                            if (coords[mid] < winLo) lo = mid + 1u;
                                            else hi = mid;
                                        }
                                        outStart = (lo > 0u) ? (lo - 1u) : 0u;
                                        lo = outStart;
                                        hi = n;
                                        while (lo < hi) {
                                            const keel::usize mid = lo + (hi - lo) / 2u;
                                            if (coords[mid] <= winHi) lo = mid + 1u;
                                            else hi = mid;
                                        }
                                        outEnd = keel::min(maxCells, lo);
                                    } else {
                                        keel::usize lo = 0u, hi = n;
                                        while (lo < hi) {
                                            const keel::usize mid = lo + (hi - lo) / 2u;
                                            if (coords[mid] > winHi) lo = mid + 1u;
                                            else hi = mid;
                                        }
                                        outStart = (lo > 0u) ? (lo - 1u) : 0u;
                                        lo = outStart;
                                        hi = n;
                                        while (lo < hi) {
                                            const keel::usize mid = lo + (hi - lo) / 2u;
                                            if (coords[mid] >= winLo) lo = mid + 1u;
                                            else hi = mid;
                                        }
                                        outEnd = keel::min(maxCells, lo);
                                    }
                                    if (outEnd <= outStart) {
                                        outStart = 0u;
                                        outEnd = 0u;
                                    }
                                };

                                auto mapPixelAxis = [&](
                                    const keel::Array<keel::f64>& coords,
                                    bool asc,
                                    keel::usize sIdx,
                                    keel::usize eIdx,
                                    keel::f64 bakeLo,
                                    keel::f64 bakeHi,
                                    bool revScreen,
                                    keel::u32 pxCount,
                                    keel::Array<keel::i32>& outCell,
                                    keel::Array<keel::i32>& outCellHi,
                                    keel::Array<keel::f32>& outFrac
                                ) {
                                    outCell.resize(pxCount, -1);
                                    if (isInterp) {
                                        outFrac.resize(pxCount, 0.0f);
                                    } else {
                                        outCellHi.resize(pxCount, -1);
                                    }
                                    if (eIdx <= sIdx || pxCount == 0u) return;
                                    const keel::f64 bakeSpan = bakeHi - bakeLo;
                                    const keel::f64 invPx = 1.0 / keel::as<keel::f64>(pxCount);
                                    const bool scanUp = (asc != revScreen);
                                    keel::usize ci = scanUp ? sIdx : (eIdx - 1u);
                                    for (keel::u32 p = 0u; p < pxCount; ++p) {
                                        const keel::f64 t = (keel::as<keel::f64>(p) + 0.5) * invPx;
                                        const keel::f64 val = revScreen ? (bakeHi - t * bakeSpan) : (bakeLo + t * bakeSpan);
                                        if (scanUp) {
                                            while (ci < eIdx) {
                                                const keel::f64 a = coords[ci];
                                                const keel::f64 b = coords[ci + 1u];
                                                const bool passed = asc ? (val > b) : (val < b);
                                                if (!passed && a != b) break;
                                                ++ci;
                                            }
                                            if (ci >= eIdx) break;
                                            const keel::f64 a = coords[ci];
                                            const keel::f64 b = coords[ci + 1u];
                                            const bool before = asc ? (val < a) : (val > a);
                                            if (before) continue;
                                            outCell[p] = keel::as<keel::i32>(ci);
                                            if (isInterp) {
                                                const keel::f64 d = b - a;
                                                outFrac[p] = (d != 0.0) ? keel::as<keel::f32>(keel::clamp((val - a) / d, 0.0, 1.0)) : 0.0f;
                                            }
                                        } else {
                                            while (true) {
                                                const keel::f64 a = coords[ci];
                                                const keel::f64 b = coords[ci + 1u];
                                                const bool passed = asc ? (val < a) : (val > a);
                                                if (!passed && a != b) break;
                                                if (ci == sIdx) { ci = eIdx; break; }
                                                --ci;
                                            }
                                            if (ci >= eIdx) break;
                                            const keel::f64 a = coords[ci];
                                            const keel::f64 b = coords[ci + 1u];
                                            const bool before = asc ? (val > b) : (val < b);
                                            if (before) continue;
                                            outCell[p] = keel::as<keel::i32>(ci);
                                            if (isInterp) {
                                                const keel::f64 d = b - a;
                                                outFrac[p] = (d != 0.0) ? keel::as<keel::f32>(keel::clamp((val - a) / d, 0.0, 1.0)) : 0.0f;
                                            }
                                        }
                                        if (!isInterp && outCell[p] >= 0) {
                                            const keel::f64 t0 = keel::as<keel::f64>(p) * invPx;
                                            const keel::f64 t1 = keel::as<keel::f64>(p + 1u) * invPx;
                                            const keel::f64 v0 = revScreen ? (bakeHi - t0 * bakeSpan) : (bakeLo + t0 * bakeSpan);
                                            const keel::f64 v1 = revScreen ? (bakeHi - t1 * bakeSpan) : (bakeLo + t1 * bakeSpan);
                                            const keel::f64 pMin = keel::min(v0, v1);
                                            const keel::f64 pMax = keel::max(v0, v1);
                                            keel::usize loC = keel::as<keel::usize>(outCell[p]);
                                            keel::usize hiC = loC;
                                            while (loC > sIdx) {
                                                const keel::f64 cMid = 0.5 * (coords[loC - 1u] + coords[loC]);
                                                if (cMid >= pMin && cMid <= pMax) --loC;
                                                else break;
                                            }
                                            while (hiC + 1u < eIdx) {
                                                const keel::f64 cMid = 0.5 * (coords[hiC + 1u] + coords[hiC + 2u]);
                                                if (cMid >= pMin && cMid <= pMax) ++hiC;
                                                else break;
                                            }
                                            outCell[p] = keel::as<keel::i32>(loC);
                                            outCellHi[p] = keel::as<keel::i32>(hiC);
                                        }
                                    }
                                };

                                keel::usize cStart = 0u, cEnd = 0u;
                                keel::usize rStart = 0u, rEnd = 0u;
                                findAxisCellRange(u1D, uAsc, winX.bakeLo, winX.bakeHi, cStart, cEnd);
                                findAxisCellRange(v1D, vAsc, winY.bakeLo, winY.bakeHi, rStart, rEnd);

                                keel::Array<keel::i32> colCell(scratchAlloc);
                                keel::Array<keel::i32> colCellHi(scratchAlloc);
                                keel::Array<keel::f32> colFrac(scratchAlloc);
                                keel::Array<keel::i32> rowCell(scratchAlloc);
                                keel::Array<keel::i32> rowCellHi(scratchAlloc);
                                keel::Array<keel::f32> rowFrac(scratchAlloc);
                                mapPixelAxis(u1D, uAsc, cStart, cEnd, winX.bakeLo, winX.bakeHi, ax.xReverse, rw, colCell, colCellHi, colFrac);
                                mapPixelAxis(v1D, vAsc, rStart, rEnd, winY.bakeLo, winY.bakeHi, !ax.yReverse, rh, rowCell, rowCellHi, rowFrac);

                                keel::StaticArray<keel::u32, 256> lutAbgr256{};
                                keel::StaticArray<Color, 256> lutColor256{};
                                const keel::u32 fixedAbgr = packAbgr(s.faceColor.r, s.faceColor.g, s.faceColor.b, alpha);
                                if (!isFixed) {
                                    for (keel::usize i = 0u; i < 256u; ++i) {
                                        const Color c = SampleColormapLut(ax.colormapLut, keel::as<keel::f64>(i) / 255.0, 0.0, 1.0, alpha);
                                        lutColor256[i] = c;
                                        lutAbgr256[i] = packAbgr(c.r, c.g, c.b, c.a);
                                    }
                                }

                                const bool hasCdata = !s.cdata.empty();
                                const keel::f64 invCSpan = (chi > clo) ? (1.0 / (chi - clo)) : 0.0;
                                keel::Array<keel::u32> pixBuf(scratchAlloc);
                                pixBuf.resize(keel::as<keel::usize>(rw) * rh, 0u);

                                keel::usize lastRowCell = keel::kInvalidIndex;
                                keel::Array<keel::u8> rowCellValid(scratchAlloc);
                                keel::Array<Color> rowC00(scratchAlloc);
                                keel::Array<Color> rowC01(scratchAlloc);
                                keel::Array<Color> rowC11(scratchAlloc);
                                keel::Array<Color> rowC10(scratchAlloc);
                                const keel::usize visCellCols = (cEnd > cStart) ? (cEnd - cStart) : 0u;
                                const keel::usize visCellRows = (rEnd > rStart) ? (rEnd - rStart) : 0u;
                                keel::Array<keel::u32> visCellAbgr(scratchAlloc);
                                if (visCellCols > 0u) {
                                    if (isInterp) {
                                        rowCellValid.resize(visCellCols, 0u);
                                        rowC00.resize(visCellCols);
                                        rowC01.resize(visCellCols);
                                        rowC11.resize(visCellCols);
                                        rowC10.resize(visCellCols);
                                    } else if (visCellRows > 0u) {
                                        visCellAbgr.resize(visCellRows * visCellCols, 0u);
                                        for (keel::usize rr = 0u; rr < visCellRows; ++rr) {
                                            const keel::usize rAbs = rStart + rr;
                                            const keel::usize rOff0 = rAbs * cols;
                                            const keel::usize rOff1 = (rAbs + 1u) * cols;
                                            keel::u32* outCellRow = visCellAbgr.data() + rr * visCellCols;
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
                                            if (!isFixed && (!hasCdata || s.cdata.size() >= totalGrid)) {
                                                const keel::f64* cRowPtr = hasCdata ? (s.cdata.data() + rOff0) : (s.z.data() + rOff0);
                                                detail::MapGridCellsFlatAbgrF64Hwy(
                                                    cRowPtr,
                                                    hasZ ? (s.z.data() + rOff0) : nullptr,
                                                    hasZ ? (s.z.data() + rOff1) : nullptr,
                                                    cStart, visCellCols, clo, invCSpan,
                                                    lutAbgr256.data(), outCellRow
                                                );
                                                continue;
                                            }
#endif
                                            for (keel::usize k = 0u; k < visCellCols; ++k) {
                                                const keel::usize cAbs = cStart + k;
                                                const keel::usize i00 = rOff0 + cAbs;
                                                const keel::usize i01 = i00 + 1u;
                                                const keel::usize i10 = rOff1 + cAbs;
                                                const keel::usize i11 = i10 + 1u;
                                                if (hasZ && (!keel::is_finite(s.z[i00]) || !keel::is_finite(s.z[i01]) ||
                                                    !keel::is_finite(s.z[i11]) || !keel::is_finite(s.z[i10]))) {
                                                    outCellRow[k] = 0u;
                                                } else if (isFixed) {
                                                    outCellRow[k] = fixedAbgr;
                                                } else {
                                                    const keel::f64 cv = (hasCdata && i00 < s.cdata.size()) ? s.cdata[i00] : zValAt(i00);
                                                    if (!keel::is_finite(cv)) {
                                                        outCellRow[k] = 0u;
                                                    } else {
                                                        const keel::f64 nc = keel::clamp((cv - clo) * invCSpan, 0.0, 1.0);
                                                        const keel::usize li = keel::as<keel::usize>(nc * 255.0 + 0.5);
                                                        outCellRow[k] = lutAbgr256[li < 256u ? li : 255u];
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }

                                auto sampleLutColor = [&](keel::usize idx, Color& outCol) noexcept -> bool {
                                    const keel::f64 cv = (hasCdata && idx < s.cdata.size()) ? s.cdata[idx] : zValAt(idx);
                                    if (!keel::is_finite(cv)) return false;
                                    const keel::f64 nc = keel::clamp((cv - clo) * invCSpan, 0.0, 1.0);
                                    const keel::usize li = keel::as<keel::usize>(nc * 255.0 + 0.5);
                                    outCol = lutColor256[li < 256u ? li : 255u];
                                    return true;
                                };

                                for (keel::u32 py = 0u; py < rh; ++py) {
                                    const keel::i32 rcSigned = rowCell[py];
                                    if (rcSigned < 0 || visCellCols == 0u || visCellRows == 0u) continue;
                                    keel::u32* dstRow = pixBuf.data() + keel::as<keel::usize>(py) * rw;

                                    if (!isInterp) {
                                        const keel::usize rLo = keel::as<keel::usize>(rcSigned);
                                        const keel::usize rHi = keel::as<keel::usize>(rowCellHi[py]);
                                        if (rHi > rLo) {
                                            const keel::usize rStep = keel::max<keel::usize>(1u, (rHi - rLo + 16u) / 16u);
                                            for (keel::u32 px = 0u; px < rw; ++px) {
                                                const keel::i32 ccSigned = colCell[px];
                                                if (ccSigned < 0) continue;
                                                const keel::usize cLo = keel::as<keel::usize>(ccSigned);
                                                const keel::usize cHi = keel::as<keel::usize>(colCellHi[px]);
                                                const keel::usize cStep = keel::max<keel::usize>(1u, (cHi - cLo + 16u) / 16u);
                                                keel::u32 sumR = 0u;
                                                keel::u32 sumG = 0u;
                                                keel::u32 sumB = 0u;
                                                keel::u32 maxR = 0u;
                                                keel::u32 maxG = 0u;
                                                keel::u32 maxB = 0u;
                                                keel::u32 validCnt = 0u;
                                                keel::u32 totalCnt = 0u;
                                                for (keel::usize rr = rLo; rr <= rHi; rr += rStep) {
                                                    const keel::u32* srcRow = visCellAbgr.data() + (rr - rStart) * visCellCols;
                                                    for (keel::usize cc = cLo; cc <= cHi; cc += cStep) {
                                                        ++totalCnt;
                                                        const keel::u32 abgr = srcRow[cc - cStart];
                                                        if ((abgr >> 24u) == 0u) continue;
                                                        const keel::u32 cr = abgr & 0xFFu;
                                                        const keel::u32 cg = (abgr >> 8u) & 0xFFu;
                                                        const keel::u32 cb = (abgr >> 16u) & 0xFFu;
                                                        sumR += cr;
                                                        sumG += cg;
                                                        sumB += cb;
                                                        if (cr > maxR) maxR = cr;
                                                        if (cg > maxG) maxG = cg;
                                                        if (cb > maxB) maxB = cb;
                                                        ++validCnt;
                                                    }
                                                }
                                                if (validCnt > 0u) {
                                                    const keel::u32 avgR = (sumR + validCnt / 2u) / validCnt;
                                                    const keel::u32 avgG = (sumG + validCnt / 2u) / validCnt;
                                                    const keel::u32 avgB = (sumB + validCnt / 2u) / validCnt;
                                                    const keel::u8 outR = keel::as<keel::u8>((avgR + maxR + 1u) >> 1u);
                                                    const keel::u8 outG = keel::as<keel::u8>((avgG + maxG + 1u) >> 1u);
                                                    const keel::u8 outB = keel::as<keel::u8>((avgB + maxB + 1u) >> 1u);
                                                    const keel::u8 outA = (validCnt == totalCnt)
                                                        ? alpha
                                                        : keel::as<keel::u8>((keel::as<keel::u32>(alpha) * validCnt + totalCnt / 2u) / totalCnt);
                                                    dstRow[px] = packAbgr(outR, outG, outB, outA);
                                                }
                                            }
                                        } else {
                                            const keel::u32* srcRow = visCellAbgr.data() + (rLo - rStart) * visCellCols;
                                            for (keel::u32 px = 0u; px < rw; ++px) {
                                                const keel::i32 ccSigned = colCell[px];
                                                if (ccSigned < 0) continue;
                                                const keel::usize cLo = keel::as<keel::usize>(ccSigned);
                                                const keel::usize cHi = keel::as<keel::usize>(colCellHi[px]);
                                                if (cHi == cLo) {
                                                    dstRow[px] = srcRow[cLo - cStart];
                                                } else {
                                                    const keel::usize cStep = keel::max<keel::usize>(1u, (cHi - cLo + 16u) / 16u);
                                                    keel::u32 sumR = 0u;
                                                    keel::u32 sumG = 0u;
                                                    keel::u32 sumB = 0u;
                                                    keel::u32 maxR = 0u;
                                                    keel::u32 maxG = 0u;
                                                    keel::u32 maxB = 0u;
                                                    keel::u32 validCnt = 0u;
                                                    keel::u32 totalCnt = 0u;
                                                    for (keel::usize cc = cLo; cc <= cHi; cc += cStep) {
                                                        ++totalCnt;
                                                        const keel::u32 abgr = srcRow[cc - cStart];
                                                        if ((abgr >> 24u) == 0u) continue;
                                                        const keel::u32 cr = abgr & 0xFFu;
                                                        const keel::u32 cg = (abgr >> 8u) & 0xFFu;
                                                        const keel::u32 cb = (abgr >> 16u) & 0xFFu;
                                                        sumR += cr;
                                                        sumG += cg;
                                                        sumB += cb;
                                                        if (cr > maxR) maxR = cr;
                                                        if (cg > maxG) maxG = cg;
                                                        if (cb > maxB) maxB = cb;
                                                        ++validCnt;
                                                    }
                                                    if (validCnt > 0u) {
                                                        const keel::u32 avgR = (sumR + validCnt / 2u) / validCnt;
                                                        const keel::u32 avgG = (sumG + validCnt / 2u) / validCnt;
                                                        const keel::u32 avgB = (sumB + validCnt / 2u) / validCnt;
                                                        const keel::u8 outR = keel::as<keel::u8>((avgR + maxR + 1u) >> 1u);
                                                        const keel::u8 outG = keel::as<keel::u8>((avgG + maxG + 1u) >> 1u);
                                                        const keel::u8 outB = keel::as<keel::u8>((avgB + maxB + 1u) >> 1u);
                                                        const keel::u8 outA = (validCnt == totalCnt)
                                                            ? alpha
                                                            : keel::as<keel::u8>((keel::as<keel::u32>(alpha) * validCnt + totalCnt / 2u) / totalCnt);
                                                        dstRow[px] = packAbgr(outR, outG, outB, outA);
                                                    }
                                                }
                                            }
                                        }
                                        continue;
                                    }

                                    const keel::usize r = keel::as<keel::usize>(rcSigned);
                                    if (r != lastRowCell) {
                                        lastRowCell = r;
                                        const keel::usize rOff0 = r * cols;
                                        const keel::usize rOff1 = (r + 1u) * cols;
                                        for (keel::usize k = 0u; k < visCellCols; ++k) {
                                            const keel::usize c = cStart + k;
                                            const keel::usize i00 = rOff0 + c;
                                            const keel::usize i01 = i00 + 1u;
                                            const keel::usize i10 = rOff1 + c;
                                            const keel::usize i11 = i10 + 1u;
                                            bool ok = !hasZ || (keel::is_finite(s.z[i00]) && keel::is_finite(s.z[i01]) &&
                                                      keel::is_finite(s.z[i11]) && keel::is_finite(s.z[i10]));
                                            if (ok) {
                                                ok = sampleLutColor(i00, rowC00[k]) &&
                                                     sampleLutColor(i01, rowC01[k]) &&
                                                     sampleLutColor(i11, rowC11[k]) &&
                                                     sampleLutColor(i10, rowC10[k]);
                                            }
                                            rowCellValid[k] = ok ? 1u : 0u;
                                        }
                                    }

                                    const keel::f32 ty = rowFrac[py];
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
                                    detail::RasterizeRectilinearInterpRowHwy(
                                        colCell.data(), colFrac.data(), rw, cStart,
                                        rowCellValid.data(), rowC00.data(), rowC01.data(),
                                        rowC11.data(), rowC10.data(), ty, alpha, dstRow
                                    );
#else
                                    for (keel::u32 px = 0u; px < rw; ++px) {
                                        const keel::i32 ccSigned = colCell[px];
                                        if (ccSigned < 0) continue;
                                        const keel::usize k = keel::as<keel::usize>(ccSigned) - cStart;
                                        if (!rowCellValid[k]) continue;
                                        const keel::f32 tx = colFrac[px];
                                        const Color& c00 = rowC00[k];
                                        const Color& c11 = rowC11[k];
                                        keel::f32 cr = 0.0f, cg = 0.0f, cb = 0.0f;
                                        if (tx >= ty) {
                                            const Color& c01 = rowC01[k];
                                            const keel::f32 w0 = 1.0f - tx;
                                            const keel::f32 w1 = tx - ty;
                                            const keel::f32 w2 = ty;
                                            cr = w0 * c00.r + w1 * c01.r + w2 * c11.r;
                                            cg = w0 * c00.g + w1 * c01.g + w2 * c11.g;
                                            cb = w0 * c00.b + w1 * c01.b + w2 * c11.b;
                                        } else {
                                            const Color& c10 = rowC10[k];
                                            const keel::f32 w0 = 1.0f - ty;
                                            const keel::f32 w1 = ty - tx;
                                            const keel::f32 w2 = tx;
                                            cr = w0 * c00.r + w1 * c10.r + w2 * c11.r;
                                            cg = w0 * c00.g + w1 * c10.g + w2 * c11.g;
                                            cb = w0 * c00.b + w1 * c10.b + w2 * c11.b;
                                        }
                                        dstRow[px] = packAbgr(
                                            keel::as<keel::u8>(keel::clamp(keel::round_i32(cr), 0, 255)),
                                            keel::as<keel::u8>(keel::clamp(keel::round_i32(cg), 0, 255)),
                                            keel::as<keel::u8>(keel::clamp(keel::round_i32(cb), 0, 255)),
                                            alpha
                                        );
                                    }
#endif
                                }

                                drewGpu = canvas.DrawCachedPixels(
                                    pixelCacheKey,
                                    layerHash,
                                    PixelRef(pixBuf.as_ref(), rw, rh),
                                    destRect
                                );
                                if (drewGpu && ce != nullptr) {
                                    ce->bakedInnerPxW = spanPxW;
                                    ce->bakedInnerPxH = spanPxH;
                                    ce->bakedPadPx = 0;
                                    ce->bakedBaseHash = baseLayerHash;
                                    ce->bakedLayerHash = layerHash;
                                    ce->bakedLoU = winX.bakeLo;
                                    ce->bakedHiU = winX.bakeHi;
                                    ce->bakedLoV = winY.bakeLo;
                                    ce->bakedHiV = winY.bakeHi;
                                    ce->hasBakedWindow = true;
                                }
                            }
                        }
                    }
                }
            }

            if (!drewGpu && !canvas.UsesCpuFramebuffer()) {
                if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
                    if (surfaceCache != nullptr) {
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
                            PlotSurfaceCacheEntry* ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, seriesSlot);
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
                                ce->lastUsedTick = ++surfaceCache->tick;
                            }
                            const keel::i64 totalPxW = spanPxW + 2 * padPx;
                            const keel::i64 totalPxH = spanPxH + 2 * padPx;
                            const bool inFboCap = (totalPxW <= 4096 && totalPxH <= 4096);
                            if (spanPxW >= 2 && spanPxH >= 2 && (inFboCap || surfaceCache->allowScaledLayerReuse)) {
                                surfaceCache->EnsureLayerInstanceId();
                                const keel::f32 padLogical = keel::as<keel::f32>(padPx) / effScale;
                                const keel::f32 innerW = keel::as<keel::f32>(spanPxW) / effScale;
                                const keel::f32 innerH = keel::as<keel::f32>(spanPxH) / effScale;
                                const keel::f32 bakedW = keel::as<keel::f32>(totalPxW) / effScale;
                                const keel::f32 bakedH = keel::as<keel::f32>(totalPxH) / effScale;
                                const keel::f64 fx = ax.xReverse ? ((uHi - winX.bakeHi) / uAxisSpan) : ((winX.bakeLo - uLo) / uAxisSpan);
                                const keel::f64 fy = ax.yReverse ? ((winY.bakeLo - vLo) / vAxisSpan) : ((vHi - winY.bakeHi) / vAxisSpan);
                                const Rect destRect(
                                    pr.x + keel::as<keel::f32>(fx) * pr.w - padLogical,
                                    pr.y + keel::as<keel::f32>(fy) * pr.h - padLogical,
                                    bakedW,
                                    bakedH
                                );

                                keel::Fnv1aHasher lh;
                                lh.add_int(0x53524632445F4C59ULL);
                                lh.add_int(s.nodeId);
                                lh.add_int(rows);
                                lh.add_int(cols);
                                lh.add_int(draw_fill ? 1 : 0);
                                lh.add_int(draw_edge ? 1 : 0);
                                lh.add_int(keel::to_underlying(s.faceMode));
                                lh.add_int(s.faceColor.r); lh.add_int(s.faceColor.g); lh.add_int(s.faceColor.b);
                                lh.add_int(alpha);
                                lh.add_int(keel::to_underlying(s.edgeMode));
                                lh.add_int(s.edgeColor.r); lh.add_int(s.edgeColor.g); lh.add_int(s.edgeColor.b);
                                lh.add_int(keel::to_underlying(s.lineStyle));
                                lh.add_int(keel::round_i64(keel::as<keel::f64>(lw) * 100.0));
                                lh.add_int(hashDoubleBits(clo));
                                lh.add_int(hashDoubleBits(chi));
                                lh.add_int(ax.xLog ? 1 : 0);
                                lh.add_int(yLog ? 1 : 0);
                                lh.add_int(ax.xReverse ? 1 : 0);
                                lh.add_int(ax.yReverse ? 1 : 0);
                                lh.add_int(s.x.size());
                                if (!s.x.empty()) lh.add_int(xDigest);
                                lh.add_int(s.y.size());
                                if (!s.y.empty()) lh.add_int(yDigest);
                                HashArrayExactMemoized(lh, s.z, sceneGeneration, ce, 2u);
                                HashArrayExactMemoized(lh, s.cdata, sceneGeneration, ce, 3u);
                                hashColormapLutDigest(lh, ax.colormapLut);
                                const keel::u64 baseLayerHash = lh.state;
                                if (winX.subWindowed || winY.subWindowed) {
                                    lh.add_int(1);
                                    lh.add_int(hashDoubleBits(winX.bakeLo));
                                    lh.add_int(hashDoubleBits(winX.bakeHi));
                                    lh.add_int(hashDoubleBits(winY.bakeLo));
                                    lh.add_int(hashDoubleBits(winY.bakeHi));
                                }
                                const keel::u64 layerKey = keel::hash_args(
                                    0x53524632445F4C59ULL,
                                    surfaceCache->layerInstanceId,
                                    surfaceCache->layerEpoch,
                                    ax.nodeId,
                                    s.nodeId,
                                    seriesSlot
                                );
                                const keel::u64 layerHash = lh.state;
                                if (inFboCap && gpuLayer->DrawCachedLayer(layerKey, layerHash, destRect)) {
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
                                        const keel::f64 bFy = ax.yReverse ? ((ce->bakedLoV - vLo) / vAxisSpan) : ((vHi - ce->bakedHiV) / vAxisSpan);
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
                                if (!drewGpu && inFboCap) {
                                    const keel::f64 bakeUSpan = winX.bakeHi - winX.bakeLo;
                                    const keel::f64 bakeVSpan = winY.bakeHi - winY.bakeLo;
                                    DrawList localList;
                                    DrawListRecorder localRec(localList, &canvas);
                                    localRec.Begin(keel::as<keel::u32>(totalPxW), keel::as<keel::u32>(totalPxH), effScale);
                                    emitSurfaceGpu(
                                        localRec,
                                        padLogical, padLogical, innerW, innerH,
                                        winX.bakeLo, bakeUSpan, winY.bakeLo, bakeVSpan,
                                        winX.subWindowed || winY.subWindowed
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
            if (!drewGpu && !canvas.UsesCpuFramebuffer()) {
                emitSurfaceGpu(canvas, pr.x, pr.y, pr.w, pr.h, uLo, uAxisSpan, vLo, vAxisSpan, true);
                drewGpu = true;
            }
        }
        if (drewGpu) {
            draw_fill = false;
            draw_edge = false;
        }
    }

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

        PlotSurfaceCacheEntry* preCacheEntry = (surfaceCache != nullptr)
            ? surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, seriesSlot)
            : nullptr;
        keel::Fnv1aHasher h;
        h.add_int(0x5352463244435055ULL);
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
        HashArrayExactMemoized(h, s.x, sceneGeneration, preCacheEntry, 0u);
        HashArrayExactMemoized(h, s.y, sceneGeneration, preCacheEntry, 1u);
        HashArrayExactMemoized(h, s.z, sceneGeneration, preCacheEntry, 2u);
        HashArrayExactMemoized(h, s.cdata, sceneGeneration, preCacheEntry, 3u);
        hashColormapLutDigest(h, ax.colormapLut);
        const keel::u64 stateHash = h.state;

        PlotSurfaceCacheEntry* cacheEntry = nullptr;
        keel::Array<keel::u32> localPixels;
        keel::Array<keel::u32>* dstPixels = &localPixels;
        bool cacheHit = false;

        if (surfaceCache != nullptr) {
            cacheEntry = acquireSurfaceCacheEntry(*surfaceCache, ax.nodeId, cacheSeriesId, seriesSlot, stateHash, rw, rh, cacheHit);
            dstPixels = &cacheEntry->pixels;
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

            keel::Array<SurfaceVert> verts(scratchAlloc);
            verts.resize(rows * cols);
            for (keel::usize r = 0u; r < rows; ++r) {
                for (keel::usize c = 0u; c < cols; ++c) {
                    const keel::usize idx = r * cols + c;
                    const keel::f64 xv = gridCoordX(s, r, c, cols);
                    const keel::f64 yv = gridCoordY(s, r, c, cols);
                    const keel::f64 zv = zValAt(idx);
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
            keel::Array<keel::u8> cellValid(scratchAlloc);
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
        if (surfaceCache != nullptr && canvas.QueryRetainedLayerCanvas() != nullptr) {
            surfaceCache->EnsureLayerInstanceId();
            const keel::u64 cpuSurfPxKey = keel::hash_args(
                0x5352463244435055ULL,
                surfaceCache->layerInstanceId,
                surfaceCache->layerEpoch,
                ax.nodeId,
                cacheSeriesId,
                seriesSlot
            );
            keel::discard(canvas.DrawCachedPixels(cpuSurfPxKey, stateHash, pref, pr, 0.0f, 255u));
        } else {
            keel::discard(canvas.DrawPixels(pref, pr, 0.0f, 255u));
        }
    }

    if (draw_edge) {
        const keel::f32 pL = pr.x - lw;
        const keel::f32 pR = pr.Right() + lw;
        const keel::f32 pT = pr.y - lw;
        const keel::f32 pB = pr.Bottom() + lw;
        const bool fixedEdge = (s.edgeMode == ColorMode::Fixed);
        const Color fixedEdgeCol = WithPlotAlpha(s.edgeColor, 210u);
        const bool solidEdge = (s.lineStyle == LineStyle::Solid);
        const bool hasCdata = !s.cdata.empty();
        auto emitEdgeCpu = [&](Vec2 p0, Vec2 p1, Color ec) {
            if (!keel::is_finite(p0.x) || !keel::is_finite(p0.y) || !keel::is_finite(p1.x) || !keel::is_finite(p1.y)) return;
            if (keel::max(p0.x, p1.x) < pL || keel::min(p0.x, p1.x) > pR ||
                keel::max(p0.y, p1.y) < pT || keel::min(p0.y, p1.y) > pB) {
                return;
            }
            if (solidEdge) canvas.DrawLine(p0, p1, ec, lw);
            else MarkerPainter::DrawStyledSegment(canvas, p0, p1, s.lineStyle, ec, lw);
        };
        for (keel::usize r = 0u; r < rows; ++r) {
            for (keel::usize c = 0u; c + 1u < cols; ++c) {
                const keel::usize i0 = r * cols + c;
                const keel::usize i1 = r * cols + (c + 1u);
                if (hasZ && (!keel::is_finite(s.z[i0]) || !keel::is_finite(s.z[i1]))) continue;
                Color ec = fixedEdgeCol;
                if (!fixedEdge) {
                    const keel::f64 cv = (hasCdata && i0 < s.cdata.size()) ? s.cdata[i0] : zValAt(i0);
                    if (!keel::is_finite(cv)) continue;
                    ec = SampleColormapLut(ax.colormapLut, cv, clo, chi, 235u);
                }
                const Vec2 p0(
                    TickEngine::DataToScreenX(gridCoordX(s, r, c, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                    TickEngine::DataToScreenY(gridCoordY(s, r, c, cols), yLo, yHi, yLog, ax.yReverse, pr)
                );
                const Vec2 p1(
                    TickEngine::DataToScreenX(gridCoordX(s, r, c + 1u, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                    TickEngine::DataToScreenY(gridCoordY(s, r, c + 1u, cols), yLo, yHi, yLog, ax.yReverse, pr)
                );
                emitEdgeCpu(p0, p1, ec);
            }
        }
        for (keel::usize c = 0u; c < cols; ++c) {
            for (keel::usize r = 0u; r + 1u < rows; ++r) {
                const keel::usize i0 = r * cols + c;
                const keel::usize i1 = (r + 1u) * cols + c;
                if (hasZ && (!keel::is_finite(s.z[i0]) || !keel::is_finite(s.z[i1]))) continue;
                Color ec = fixedEdgeCol;
                if (!fixedEdge) {
                    const keel::f64 cv = (hasCdata && i0 < s.cdata.size()) ? s.cdata[i0] : zValAt(i0);
                    if (!keel::is_finite(cv)) continue;
                    ec = SampleColormapLut(ax.colormapLut, cv, clo, chi, 235u);
                }
                const Vec2 p0(
                    TickEngine::DataToScreenX(gridCoordX(s, r, c, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                    TickEngine::DataToScreenY(gridCoordY(s, r, c, cols), yLo, yHi, yLog, ax.yReverse, pr)
                );
                const Vec2 p1(
                    TickEngine::DataToScreenX(gridCoordX(s, r + 1u, c, cols), state.xLo, state.xHi, ax.xLog, ax.xReverse, pr),
                    TickEngine::DataToScreenY(gridCoordY(s, r + 1u, c, cols), yLo, yHi, yLog, ax.yReverse, pr)
                );
                emitEdgeCpu(p0, p1, ec);
            }
        }
    }
}

void drawContour2D(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const SeriesSceneView& s,
    PlotSurfaceCache* surfaceCache,
    keel::u64 sceneGeneration,
    keel::usize seriesSlot
) {
    const Rect pr = box.plotRect;
    const keel::usize rows = keel::as<keel::usize>(s.gridRows);
    const keel::usize cols = keel::as<keel::usize>(s.gridCols);
    if (rows < 2u || cols < 2u || s.z.size() < rows * cols) return;
    const keel::i32 cacheSeriesId = (s.nodeId >= 0)
        ? s.nodeId
        : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(seriesSlot) + 2);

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

    const keel::f64 clo = (ax.cHi > ax.cLo) ? ax.cLo : zmin;
    const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : zmax;
    const keel::u8 fill_alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    const keel::f32 lw = keel::max(0.75f, s.lineWidth);
    const bool drawBands = s.contourFilled && (fill_alpha > 0u);
    const bool drawLines = (s.lineStyle != LineStyle::None);
    if (!drawBands && !drawLines) return;

    keel::ArenaTemp scratch = keel::get_scratch();
    keel::Allocator* scratchAlloc = scratch.allocator();

    auto emitContourGeometry = [&](ICanvas& target,
                                   keel::f32 mapXOff, keel::f32 mapYOff,
                                   keel::f32 mapW, keel::f32 mapH,
                                   keel::f64 mapUMin, keel::f64 mapUSpan,
                                   keel::f64 mapVMin, keel::f64 mapVSpan,
                                   bool cullToPlot) {
        keel::Array<keel::f64> levels(scratchAlloc);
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

        const keel::usize total = rows * cols;
        const bool xIs1D = (s.x.size() < total);
        const bool yIs1D = (s.y.size() < total);
        const keel::f64 invU = 1.0 / mapUSpan;
        const keel::f64 invV = 1.0 / mapVSpan;
        const keel::f64 mapUMax = mapUMin + mapUSpan;
        const keel::f64 mapVMax = mapVMin + mapVSpan;

        auto mapU = [&](keel::f64 u) noexcept -> keel::f32 {
            const keel::f64 t = ax.xReverse ? ((mapUMax - u) * invU) : ((u - mapUMin) * invU);
            return mapXOff + keel::as<keel::f32>(t) * mapW;
        };
        auto mapV = [&](keel::f64 v) noexcept -> keel::f32 {
            const keel::f64 t = ax.yReverse ? ((v - mapVMin) * invV) : ((mapVMax - v) * invV);
            return mapYOff + keel::as<keel::f32>(t) * mapH;
        };

        keel::Array<keel::f32> sx1D(scratchAlloc);
        keel::Array<keel::f32> sy1D(scratchAlloc);
        keel::Array<keel::f32> sxs(scratchAlloc);
        keel::Array<keel::f32> sys(scratchAlloc);
        if (xIs1D) {
            sx1D.resize(cols, 0.0f);
            for (keel::usize c = 0u; c < cols; ++c) {
                const keel::f64 xv = (c < s.x.size()) ? s.x[c] : keel::as<keel::f64>(c + 1u);
                const keel::f64 u = ax.xLog ? keel::log10(keel::max(1e-300, xv)) : xv;
                sx1D[c] = mapU(u);
            }
        } else {
            sxs.resize(total, 0.0f);
            for (keel::usize i = 0u; i < total; ++i) {
                const keel::f64 xv = s.x[i];
                const keel::f64 u = ax.xLog ? keel::log10(keel::max(1e-300, xv)) : xv;
                sxs[i] = mapU(u);
            }
        }
        if (yIs1D) {
            sy1D.resize(rows, 0.0f);
            for (keel::usize r = 0u; r < rows; ++r) {
                const keel::f64 yv = (r < s.y.size()) ? s.y[r] : keel::as<keel::f64>(r + 1u);
                const keel::f64 v = yLog ? keel::log10(keel::max(1e-300, yv)) : yv;
                sy1D[r] = mapV(v);
            }
        } else {
            sys.resize(total, 0.0f);
            for (keel::usize i = 0u; i < total; ++i) {
                const keel::f64 yv = s.y[i];
                const keel::f64 v = yLog ? keel::log10(keel::max(1e-300, yv)) : yv;
                sys[i] = mapV(v);
            }
        }

        auto getSX = [&](keel::usize r, keel::usize c) noexcept -> keel::f32 {
            return xIs1D ? sx1D[c] : sxs[r * cols + c];
        };
        auto getSY = [&](keel::usize r, keel::usize c) noexcept -> keel::f32 {
            return yIs1D ? sy1D[r] : sys[r * cols + c];
        };

        const keel::f32 pL = pr.x - lw;
        const keel::f32 pR = pr.Right() + lw;
        const keel::f32 pT = pr.y - lw;
        const keel::f32 pB = pr.Bottom() + lw;

        if (drawBands) {
            keel::f64 dataZMin = zmin;
            keel::f64 dataZMax = zmax;
            for (keel::usize idx = 0u; idx < total; ++idx) {
                const keel::f64 zv = s.z[idx];
                if (!keel::is_finite(zv)) continue;
                if (zv < dataZMin) dataZMin = zv;
                if (zv > dataZMax) dataZMax = zv;
            }
            keel::Array<keel::f64> band_bounds(scratchAlloc);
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

            keel::Array<ColoredVertex2D> band_tris(scratchAlloc);
            band_tris.reserve(cullToPlot ? ((rows - 1u) * (cols - 1u)) : ((rows - 1u) * (cols - 1u) * 6u));
            keel::StaticArray<ValVertex, 12> buf_a{};
            keel::StaticArray<ValVertex, 12> buf_b{};

            for (keel::usize r = 0u; r + 1u < rows; ++r) {
                if (cullToPlot && yIs1D) {
                    if (keel::max(sy1D[r], sy1D[r + 1u]) < pT || keel::min(sy1D[r], sy1D[r + 1u]) > pB) continue;
                }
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
                    const keel::f32 x00 = getSX(r, c), y00 = getSY(r, c);
                    const keel::f32 x01 = getSX(r, c + 1u), y01 = getSY(r, c + 1u);
                    const keel::f32 x11 = getSX(r + 1u, c + 1u), y11 = getSY(r + 1u, c + 1u);
                    const keel::f32 x10 = getSX(r + 1u, c), y10 = getSY(r + 1u, c);
                    if (cullToPlot) {
                        const keel::f32 minX = keel::min(keel::min(x00, x01), keel::min(x11, x10));
                        const keel::f32 maxX = keel::max(keel::max(x00, x01), keel::max(x11, x10));
                        if (maxX < pL || minX > pR) continue;
                        if (!yIs1D) {
                            const keel::f32 minY = keel::min(keel::min(y00, y01), keel::min(y11, y10));
                            const keel::f32 maxY = keel::max(keel::max(y00, y01), keel::max(y11, y10));
                            if (maxY < pT || minY > pB) continue;
                        }
                    }

                    const keel::f64 cell_min = keel::min(keel::min(z00, z01), keel::min(z11, z10));
                    const keel::f64 cell_max = keel::max(keel::max(z00, z01), keel::max(z11, z10));
                    const ValVertex quad[4] = {
                        {x00, y00, z00}, {x01, y01, z01}, {x11, y11, z11}, {x10, y10, z10}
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
                target.DrawTriangles(band_tris.as_ref());
            }
        }

        if (drawLines) {
            const bool solidLine = (s.lineStyle == LineStyle::Solid);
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
                    if (cullToPlot && yIs1D) {
                        if (keel::max(sy1D[r], sy1D[r + 1u]) < pT || keel::min(sy1D[r], sy1D[r + 1u]) > pB) continue;
                    }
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

                        const keel::f32 x0 = getSX(r, c), y0 = getSY(r, c);
                        const keel::f32 x1 = getSX(r, c + 1u), y1 = getSY(r, c + 1u);
                        const keel::f32 x2 = getSX(r + 1u, c + 1u), y2 = getSY(r + 1u, c + 1u);
                        const keel::f32 x3 = getSX(r + 1u, c), y3 = getSY(r + 1u, c);
                        if (cullToPlot) {
                            const keel::f32 minX = keel::min(keel::min(x0, x1), keel::min(x2, x3));
                            const keel::f32 maxX = keel::max(keel::max(x0, x1), keel::max(x2, x3));
                            if (maxX < pL || minX > pR) continue;
                            if (!yIs1D) {
                                const keel::f32 minY = keel::min(keel::min(y0, y1), keel::min(y2, y3));
                                const keel::f32 maxY = keel::max(keel::max(y0, y1), keel::max(y2, y3));
                                if (maxY < pT || minY > pB) continue;
                            }
                        }

                        auto interpEdge = [&](keel::f32 ax0, keel::f32 ay0, keel::f64 za,
                                              keel::f32 bx0, keel::f32 by0, keel::f64 zb) -> Vec2 {
                            const keel::f64 dz = zb - za;
                            const keel::f32 t = (keel::abs(dz) > 1e-15)
                                ? keel::as<keel::f32>(keel::clamp((lv - za) / dz, 0.0, 1.0))
                                : 0.5f;
                            return {ax0 + (bx0 - ax0) * t, ay0 + (by0 - ay0) * t};
                        };

                        const Vec2 e_bot = interpEdge(x0, y0, z0, x1, y1, z1);
                        const Vec2 e_rgt = interpEdge(x1, y1, z1, x2, y2, z2);
                        const Vec2 e_top = interpEdge(x3, y3, z3, x2, y2, z2);
                        const Vec2 e_lft = interpEdge(x0, y0, z0, x3, y3, z3);

                        auto seg = [&](Vec2 a, Vec2 b) {
                            if (solidLine) target.DrawLine(a, b, line_col, lw);
                            else MarkerPainter::DrawStyledSegment(target, a, b, s.lineStyle, line_col, lw);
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
    };

    const keel::f64 uLo = ax.xLog ? keel::log10(keel::max(1e-300, state.xLo)) : state.xLo;
    const keel::f64 uHi = ax.xLog ? keel::log10(keel::max(1e-300, state.xHi)) : state.xHi;
    const keel::f64 vLo = yLog ? keel::log10(keel::max(1e-300, yLo)) : yLo;
    const keel::f64 vHi = yLog ? keel::log10(keel::max(1e-300, yHi)) : yHi;
    const keel::f64 uAxisSpan = uHi - uLo;
    const keel::f64 vAxisSpan = vHi - vLo;
    if (!(uAxisSpan > 0.0) || !(vAxisSpan > 0.0) || !keel::is_finite(uLo) || !keel::is_finite(uHi) ||
        !keel::is_finite(vLo) || !keel::is_finite(vHi)) {
        return;
    }

    const keel::f32 effScale = keel::clamp(canvas.GetScale(), 0.5f, 4.0f);
    const keel::i64 padPx = drawLines ? keel::as<keel::i64>(keel::ceil(keel::as<keel::f64>((lw + 2.0f) * effScale))) : 0;
    keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
    const bool bboxOk = (surfaceCache != nullptr) &&
        resolveGridTransformedBBox(s, rows, cols, ax.xLog, yLog, surfaceCache, ax.nodeId, cacheSeriesId, seriesSlot,
                                   sceneGeneration, uMin, uMax, vMin, vMax);
    if (bboxOk) {
        const keel::f64 padU = uAxisSpan * (keel::as<keel::f64>(padPx + 2) / keel::max(1.0, keel::as<keel::f64>(pr.w * effScale)));
        const keel::f64 padV = vAxisSpan * (keel::as<keel::f64>(padPx + 2) / keel::max(1.0, keel::as<keel::f64>(pr.h * effScale)));
        if (uMax < uLo - padU || uMin > uHi + padU || vMax < vLo - padV || vMin > vHi + padV) {
            return;
        }
    }

    if (!canvas.UsesCpuFramebuffer()) {
        if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
            if (bboxOk) {
                const keel::f64 uDataSpan = uMax - uMin;
                const keel::f64 vDataSpan = vMax - vMin;
                keel::i64 spanPxW = keel::round_i64((uDataSpan / uAxisSpan) * keel::as<keel::f64>(pr.w * effScale));
                keel::i64 spanPxH = keel::round_i64((vDataSpan / vAxisSpan) * keel::as<keel::f64>(pr.h * effScale));
                PlotSurfaceCacheEntry* ce = nullptr;
                if (spanPxW >= 2 && spanPxH >= 2) {
                    const keel::u64 domainKey = keel::hash_args(
                        0x434E5432445F444BULL,
                        hashDoubleBits(uMin),
                        hashDoubleBits(uMax),
                        hashDoubleBits(vMin),
                        hashDoubleBits(vMax),
                        ax.xLog ? 1 : 0,
                        yLog ? 1 : 0,
                        keel::round_i64(keel::as<keel::f64>(effScale) * 100.0)
                    );
                    ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, seriesSlot);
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
                        ce->lastUsedTick = ++surfaceCache->tick;
                    }
                }
                const keel::i64 totalPxW = spanPxW + 2 * padPx;
                const keel::i64 totalPxH = spanPxH + 2 * padPx;
                const bool inFboCap = (totalPxW <= 4096 && totalPxH <= 4096);
                if (spanPxW >= 2 && spanPxH >= 2 && (inFboCap || surfaceCache->allowScaledLayerReuse)) {
                    surfaceCache->EnsureLayerInstanceId();
                    const keel::f32 padLogical = keel::as<keel::f32>(padPx) / effScale;
                    const keel::f32 innerW = keel::as<keel::f32>(spanPxW) / effScale;
                    const keel::f32 innerH = keel::as<keel::f32>(spanPxH) / effScale;
                    const keel::f32 bakedW = keel::as<keel::f32>(totalPxW) / effScale;
                    const keel::f32 bakedH = keel::as<keel::f32>(totalPxH) / effScale;
                    const keel::f64 fx = ax.xReverse ? ((uHi - uMax) / uAxisSpan) : ((uMin - uLo) / uAxisSpan);
                    const keel::f64 fy = ax.yReverse ? ((vMin - vLo) / vAxisSpan) : ((vHi - vMax) / vAxisSpan);
                    const Rect destRect(
                        pr.x + keel::as<keel::f32>(fx) * pr.w - padLogical,
                        pr.y + keel::as<keel::f32>(fy) * pr.h - padLogical,
                        bakedW,
                        bakedH
                    );

                    keel::Fnv1aHasher lh;
                    lh.add_int(0x434E5432445F4C59ULL);
                    lh.add_int(s.nodeId);
                    lh.add_int(rows);
                    lh.add_int(cols);
                    lh.add_int(s.contourFilled ? 1 : 0);
                    lh.add_int(keel::to_underlying(s.faceMode));
                    lh.add_int(s.faceColor.r); lh.add_int(s.faceColor.g); lh.add_int(s.faceColor.b);
                    lh.add_int(fill_alpha);
                    lh.add_int(keel::to_underlying(s.edgeMode));
                    lh.add_int(s.edgeColor.r); lh.add_int(s.edgeColor.g); lh.add_int(s.edgeColor.b);
                    lh.add_int(keel::to_underlying(s.lineStyle));
                    lh.add_int(keel::round_i64(keel::as<keel::f64>(lw) * 100.0));
                    lh.add_int(hashDoubleBits(clo));
                    lh.add_int(hashDoubleBits(chi));
                    lh.add_int(hashDoubleBits(zmin));
                    lh.add_int(hashDoubleBits(zmax));
                    lh.add_int(ax.xLog ? 1 : 0);
                    lh.add_int(yLog ? 1 : 0);
                    lh.add_int(ax.xReverse ? 1 : 0);
                    lh.add_int(ax.yReverse ? 1 : 0);
                    HashArrayExactMemoized(lh, s.x, sceneGeneration, ce, 0u);
                    HashArrayExactMemoized(lh, s.y, sceneGeneration, ce, 1u);
                    HashArrayExactMemoized(lh, s.z, sceneGeneration, ce, 2u);
                    HashArrayExactMemoized(lh, s.aux1, sceneGeneration, ce, 3u);
                    hashColormapLutDigest(lh, ax.colormapLut);
                    const keel::u64 layerKey = keel::hash_args(
                        0x434E5432445F4C59ULL,
                        surfaceCache->layerInstanceId,
                        surfaceCache->layerEpoch,
                        ax.nodeId,
                        s.nodeId,
                        seriesSlot
                    );
                    const keel::u64 layerHash = lh.state;
                    if (inFboCap && gpuLayer->DrawCachedLayer(layerKey, layerHash, destRect)) {
                        return;
                    }
                    if (surfaceCache->allowScaledLayerReuse &&
                        ce != nullptr && ce->bakedInnerPxW > 0 && ce->bakedInnerPxH > 0) {
                        const keel::f32 sPadW = (keel::as<keel::f32>(ce->bakedPadPx) / keel::as<keel::f32>(ce->bakedInnerPxW)) * innerW;
                        const keel::f32 sPadH = (keel::as<keel::f32>(ce->bakedPadPx) / keel::as<keel::f32>(ce->bakedInnerPxH)) * innerH;
                        const Rect scaledDest(
                            pr.x + keel::as<keel::f32>(fx) * pr.w - sPadW,
                            pr.y + keel::as<keel::f32>(fy) * pr.h - sPadH,
                            innerW + 2.0f * sPadW,
                            innerH + 2.0f * sPadH
                        );
                        if (gpuLayer->DrawCachedLayerScaled(layerKey, layerHash, scaledDest, 1.75f)) {
                            return;
                        }
                    }
                    if (inFboCap) {
                        DrawList localList;
                        DrawListRecorder localRec(localList, &canvas);
                        localRec.Begin(keel::as<keel::u32>(totalPxW), keel::as<keel::u32>(totalPxH), effScale);
                        emitContourGeometry(localRec, padLogical, padLogical, innerW, innerH, uMin, uDataSpan, vMin, vDataSpan, false);
                        if (gpuLayer->BakeCachedLayer(layerKey, layerHash, Vec2{bakedW, bakedH}, localList)) {
                            if (ce != nullptr) {
                                ce->bakedInnerPxW = spanPxW;
                                ce->bakedInnerPxH = spanPxH;
                                ce->bakedPadPx = padPx;
                            }
                            keel::discard(gpuLayer->DrawCachedLayer(layerKey, layerHash, destRect));
                            return;
                        }
                    }
                }
            }
        }
    }

    emitContourGeometry(canvas, pr.x, pr.y, pr.w, pr.h, uLo, uAxisSpan, vLo, vAxisSpan, true);
}

void drawPatch2D(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const SeriesSceneView& s,
    PlotSurfaceCache* surfaceCache,
    keel::u64 sceneGeneration,
    keel::usize seriesSlot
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
    const keel::f32 strokeW = keel::max(0.75f, s.lineWidth);

    auto emitPatches = [&](ICanvas& dst, Rect targetRect, keel::f64 refXLo, keel::f64 refXHi, keel::f64 refYLo, keel::f64 refYHi) {
        const keel::f64 xVisLo = keel::min(refXLo, refXHi);
        const keel::f64 xVisHi = keel::max(refXLo, refXHi);
        const keel::f64 yVisLo = keel::min(refYLo, refYHi);
        const keel::f64 yVisHi = keel::max(refYLo, refYHi);

        VectorPath path;
        keel::Array<Vec2> ring;
        ring.reserve(vpf);

        for (keel::usize f = 0u; f < nf; ++f) {
            ring.clear();
            const keel::usize base = f * vpf;
            bool hasBounds = false;
            keel::f64 fxMin = 0.0, fxMax = 0.0, fyMin = 0.0, fyMax = 0.0;
            for (keel::usize k = 0u; k < vpf && (base + k) < s.x.size() && (base + k) < s.y.size(); ++k) {
                const keel::f64 xv = s.x[base + k];
                const keel::f64 yv = s.y[base + k];
                if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
                if ((ax.xLog && xv <= 0.0) || (yLog && yv <= 0.0)) continue;
                if (!hasBounds) {
                    fxMin = fxMax = xv;
                    fyMin = fyMax = yv;
                    hasBounds = true;
                } else {
                    fxMin = keel::min(fxMin, xv);
                    fxMax = keel::max(fxMax, xv);
                    fyMin = keel::min(fyMin, yv);
                    fyMax = keel::max(fyMax, yv);
                }
            }
            if (!hasBounds) continue;
            if (fxMax < xVisLo || fxMin > xVisHi || fyMax < yVisLo || fyMin > yVisHi) continue;

            for (keel::usize k = 0u; k < vpf && (base + k) < s.x.size() && (base + k) < s.y.size(); ++k) {
                const keel::f64 xv = s.x[base + k];
                const keel::f64 yv = s.y[base + k];
                if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
                if ((ax.xLog && xv <= 0.0) || (yLog && yv <= 0.0)) continue;
                const keel::f32 sx = TickEngine::DataToScreenX(xv, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                const keel::f32 sy = TickEngine::DataToScreenY(yv, refYLo, refYHi, yLog, ax.yReverse, targetRect);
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
                    MarkerPainter::DrawStyledSegment(dst, ring[0u], ring[1u], s.lineStyle, stroke_col, strokeW);
                }
                continue;
            }

            path.Clear();
            path.AddClosedRing(ring);
            dst.DrawPath(path, PathPaint{
                .fillColor = fc,
                .strokeColor = stroke_col,
                .strokeWidthPx = strokeW,
                .renderFill = render_fill,
                .renderStroke = render_stroke,
                .dashed = (s.lineStyle == LineStyle::Dashed || s.lineStyle == LineStyle::Dotted || s.lineStyle == LineStyle::DashDot),
                .dashOnPx = (s.lineStyle == LineStyle::Dotted) ? 2.0f : 5.5f,
                .dashOffPx = 3.5f
            });
        }
    };

    bool drewGpu = false;
    if (nf >= 64u && surfaceCache != nullptr && !canvas.UsesCpuFramebuffer() &&
        keel::is_finite(state.xLo) && keel::is_finite(state.xHi) && (state.xHi > state.xLo) &&
        keel::is_finite(yLo) && keel::is_finite(yHi) && (yHi > yLo)) {
        if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
            const keel::f64 uLo = ax.xLog ? keel::log10(keel::max(1e-300, state.xLo)) : state.xLo;
            const keel::f64 uHi = ax.xLog ? keel::log10(keel::max(1e-300, state.xHi)) : state.xHi;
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
                    : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(seriesSlot) + 2);
                PlotSurfaceCacheEntry* ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, seriesSlot);
                if (ce != nullptr) ce->lastUsedTick = ++surfaceCache->tick;

                keel::Fnv1aHasher bh;
                bh.add_int(0x5054434842424F58ULL);
                bh.add_int(vpf);
                bh.add_int(nf);
                bh.add_int(ax.xLog ? 1 : 0);
                bh.add_int(yLog ? 1 : 0);
                HashArrayExactMemoized(bh, s.x, sceneGeneration, ce, 0u);
                HashArrayExactMemoized(bh, s.y, sceneGeneration, ce, 1u);
                const keel::u64 bboxHash = bh.state;

                keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
                bool bboxOk = false;
                if (ce != nullptr && ce->bboxHash == bboxHash) {
                    uMin = ce->uMin; uMax = ce->uMax;
                    vMin = ce->vMin; vMax = ce->vMax;
                    bboxOk = ce->bboxValid;
                } else {
                    const keel::usize vertCount = keel::min(nf * vpf, keel::min(s.x.size(), s.y.size()));
                    bool uHas = false, vHas = false;
                    for (keel::usize i = 0u; i < vertCount; ++i) {
                        const keel::f64 xv = s.x[i];
                        const keel::f64 yv = s.y[i];
                        if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
                        if ((ax.xLog && xv <= 0.0) || (yLog && yv <= 0.0)) continue;
                        const keel::f64 u = ax.xLog ? keel::log10(xv) : xv;
                        const keel::f64 v = yLog ? keel::log10(yv) : yv;
                        if (!keel::is_finite(u) || !keel::is_finite(v)) continue;
                        if (!uHas) { uMin = uMax = u; uHas = true; }
                        else { uMin = keel::min(uMin, u); uMax = keel::max(uMax, u); }
                        if (!vHas) { vMin = vMax = v; vHas = true; }
                        else { vMin = keel::min(vMin, v); vMax = keel::max(vMax, v); }
                    }
                    bboxOk = uHas && vHas;
                    if (bboxOk) {
                        if ((uMax - uMin) < 1e-12) {
                            const keel::f64 pad = 0.5 * keel::max(1e-9, uAxisSpan * 0.01);
                            uMin -= pad; uMax += pad;
                        }
                        if ((vMax - vMin) < 1e-12) {
                            const keel::f64 pad = 0.5 * keel::max(1e-9, vAxisSpan * 0.01);
                            vMin -= pad; vMax += pad;
                        }
                    }
                    if (ce != nullptr) {
                        ce->bboxHash = bboxHash;
                        ce->uMin = uMin; ce->uMax = uMax;
                        ce->vMin = vMin; ce->vMax = vMax;
                        ce->bboxValid = bboxOk;
                    }
                }

                if (bboxOk) {
                    const keel::f32 effScale = keel::max(0.25f, canvas.GetScale());
                    const keel::i64 padPx = keel::max<keel::i64>(
                        4,
                        keel::as<keel::i64>(keel::ceil(keel::as<keel::f64>(strokeW * effScale))) + 2
                    );
                    const BakedAxisSubWindow winX = ComputeBakedAxisSubWindow(
                        uMin, uMax, uLo, uHi, keel::as<keel::f64>(pr.w * effScale), padPx
                    );
                    const BakedAxisSubWindow winY = ComputeBakedAxisSubWindow(
                        vMin, vMax, vLo, vHi, keel::as<keel::f64>(pr.h * effScale), padPx
                    );
                    if (!winX.visible || !winY.visible) return;

                    if (winX.canBake && winY.canBake) {
                        keel::i64 spanPxW = winX.spanPx;
                        keel::i64 spanPxH = winY.spanPx;
                        const keel::u64 domainKey = keel::hash_args(
                            0x5054434832445F44ULL,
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
                        const bool inFboCap = (totalPxW <= 4096 && totalPxH <= 4096);
                        if (spanPxW >= 2 && spanPxH >= 2 && (inFboCap || surfaceCache->allowScaledLayerReuse)) {
                            const keel::f32 padLogical = keel::as<keel::f32>(padPx) / effScale;
                            const keel::f32 innerW = keel::as<keel::f32>(spanPxW) / effScale;
                            const keel::f32 innerH = keel::as<keel::f32>(spanPxH) / effScale;
                            const keel::f32 bakedW = keel::as<keel::f32>(totalPxW) / effScale;
                            const keel::f32 bakedH = keel::as<keel::f32>(totalPxH) / effScale;
                            const keel::f64 fx = ax.xReverse ? ((uHi - winX.bakeHi) / uAxisSpan) : ((winX.bakeLo - uLo) / uAxisSpan);
                            const keel::f64 fy = ax.yReverse ? ((winY.bakeLo - vLo) / vAxisSpan) : ((vHi - winY.bakeHi) / vAxisSpan);
                            const Rect destRect(
                                pr.x + keel::as<keel::f32>(fx) * pr.w - padLogical,
                                pr.y + keel::as<keel::f32>(fy) * pr.h - padLogical,
                                bakedW,
                                bakedH
                            );

                            keel::Fnv1aHasher lh;
                            lh.add_int(0x5054434832445F4CULL);
                            lh.add_int(ax.nodeId);
                            lh.add_int(s.nodeId);
                            lh.add_int(vpf);
                            lh.add_int(nf);
                            lh.add_int(alpha);
                            lh.add_int(render_fill ? 1 : 0);
                            lh.add_int(render_stroke ? 1 : 0);
                            lh.add_int(keel::to_underlying(s.faceMode));
                            lh.add_int(s.faceColor.r); lh.add_int(s.faceColor.g); lh.add_int(s.faceColor.b);
                            lh.add_int(keel::to_underlying(s.edgeMode));
                            lh.add_int(s.edgeColor.r); lh.add_int(s.edgeColor.g); lh.add_int(s.edgeColor.b);
                            lh.add_int(keel::to_underlying(s.lineStyle));
                            lh.add_int(keel::round_i64(keel::as<keel::f64>(strokeW) * 100.0));
                            lh.add_int(hashDoubleBits(clo));
                            lh.add_int(hashDoubleBits(chi));
                            lh.add_int(ax.xLog ? 1 : 0);
                            lh.add_int(yLog ? 1 : 0);
                            lh.add_int(ax.xReverse ? 1 : 0);
                            lh.add_int(ax.yReverse ? 1 : 0);
                            HashArrayExactMemoized(lh, s.x, sceneGeneration, ce, 0u);
                            HashArrayExactMemoized(lh, s.y, sceneGeneration, ce, 1u);
                            HashArrayExactMemoized(lh, s.cdata, sceneGeneration, ce, 3u);
                            hashColormapLutDigest(lh, ax.colormapLut);
                            const keel::u64 baseLayerHash = lh.state;
                            if (winX.subWindowed || winY.subWindowed) {
                                lh.add_int(1);
                                lh.add_int(hashDoubleBits(winX.bakeLo));
                                lh.add_int(hashDoubleBits(winX.bakeHi));
                                lh.add_int(hashDoubleBits(winY.bakeLo));
                                lh.add_int(hashDoubleBits(winY.bakeHi));
                            }
                            const keel::u64 layerKey = keel::hash_args(
                                0x5054434832445F4CULL,
                                surfaceCache->layerInstanceId,
                                surfaceCache->layerEpoch,
                                ax.nodeId,
                                s.nodeId,
                                seriesSlot
                            );
                            const keel::u64 layerHash = lh.state;
                            if (inFboCap && gpuLayer->DrawCachedLayer(layerKey, layerHash, destRect)) {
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
                                    const keel::f64 bFy = ax.yReverse ? ((ce->bakedLoV - vLo) / vAxisSpan) : ((vHi - ce->bakedHiV) / vAxisSpan);
                                    const keel::f32 sPadW = (keel::as<keel::f32>(ce->bakedPadPx) / keel::as<keel::f32>(ce->bakedInnerPxW)) * bInnerW;
                                    const keel::f32 sPadH = (keel::as<keel::f32>(ce->bakedPadPx) / keel::as<keel::f32>(ce->bakedInnerPxH)) * bInnerH;
                                    const Rect scaledDest(
                                        pr.x + keel::as<keel::f32>(bFx) * pr.w - sPadW,
                                        pr.y + keel::as<keel::f32>(bFy) * pr.h - sPadH,
                                        bInnerW + 2.0f * sPadW,
                                        bInnerH + 2.0f * sPadH
                                    );
                                    if (gpuLayer->DrawCachedLayerScaled(layerKey, ce->bakedLayerHash, scaledDest, 1.75f)) {
                                        drewGpu = true;
                                    }
                                }
                            }
                            if (!drewGpu && inFboCap) {
                                const keel::f64 bakeXLo = ax.xLog ? keel::pow(10.0, winX.bakeLo) : winX.bakeLo;
                                const keel::f64 bakeXHi = ax.xLog ? keel::pow(10.0, winX.bakeHi) : winX.bakeHi;
                                const keel::f64 bakeYLo = yLog ? keel::pow(10.0, winY.bakeLo) : winY.bakeLo;
                                const keel::f64 bakeYHi = yLog ? keel::pow(10.0, winY.bakeHi) : winY.bakeHi;
                                DrawList localList;
                                DrawListRecorder localRec(localList, &canvas);
                                localRec.Begin(keel::as<keel::u32>(totalPxW), keel::as<keel::u32>(totalPxH), effScale);
                                emitPatches(localRec, Rect(padLogical, padLogical, innerW, innerH), bakeXLo, bakeXHi, bakeYLo, bakeYHi);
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
    }

    if (!drewGpu) {
        emitPatches(canvas, pr, state.xLo, state.xHi, yLo, yHi);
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
    keel::Optional<PlotSurfaceCache&> surfaceCacheOpt,
    keel::u64 sceneGeneration
) {
    PlotSurfaceCache* surfaceCache = surfaceCacheOpt ? &*surfaceCacheOpt : nullptr;
    if (box.plotRect.w <= 2.0f || box.plotRect.h <= 2.0f) return;
    canvas.PushClip(box.plotRect);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible) continue;

        switch (s.kind) {
        case ChartKind::ImageIndexed:
        case ChartKind::ImageRgb:
        case ChartKind::Heatmap:
            drawImageOrHeatmap(canvas, ax, state, box, s, fig_bg, surfaceCache, sceneGeneration, si);
            break;
        case ChartKind::Surface:
            if (!ax.is3D) {
                drawSurface2D(canvas, ax, state, box, s, surfaceCache, sceneGeneration, si);
            }
            break;
        case ChartKind::Contour:
            if (!ax.is3D) {
                drawContour2D(canvas, ax, state, box, s, surfaceCache, sceneGeneration, si);
            }
            break;
        case ChartKind::Patch:
            if (!s.is3D && !ax.is3D) {
                drawPatch2D(canvas, ax, state, box, s, surfaceCache, sceneGeneration, si);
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
    const ResolvedAxesBox& box,
    keel::Optional<PlotSurfaceCache&> surfaceCacheOpt,
    keel::u64 sceneGeneration
) {
    PlotSurfaceCache* surfaceCache = surfaceCacheOpt ? &*surfaceCacheOpt : nullptr;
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
            const keel::f32 lw = keel::max(1.0f, s.lineWidth);

            auto emitScatter = [&](ICanvas& target, Rect mapRect,
                                   keel::f64 mapXLo, keel::f64 mapXHi,
                                   keel::f64 mapYLo, keel::f64 mapYHi) {
                for (keel::usize i = 0u; i < n; ++i) {
                    const keel::f32 sx = TickEngine::DataToScreenX(s.x[i], mapXLo, mapXHi, ax.xLog, ax.xReverse, mapRect);
                    const keel::f32 sy = TickEngine::DataToScreenY(s.y[i], mapYLo, mapYHi, yLog, ax.yReverse, mapRect);
                    if (!keel::is_finite(sx) || !keel::is_finite(sy)) continue;
                    if (sx < mapRect.x - 24.0f || sx > mapRect.Right() + 24.0f ||
                        sy < mapRect.y - 24.0f || sy > mapRect.Bottom() + 24.0f) {
                        continue;
                    }

                    // SizeData is marker area in points^2 (default 36 -> sqrt(36) = 6 px diameter)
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
                        target,
                        {sx, sy},
                        mk,
                        0.5f * diam,
                        edge_col,
                        s.markerEdgeMode != ColorMode::None,
                        face_col,
                        fill_marker,
                        lw
                    );
                }
            };

            bool drewGpu = false;
            if (!canvas.UsesCpuFramebuffer() && surfaceCache != nullptr && n >= 256u &&
                keel::is_finite(state.xLo) && keel::is_finite(state.xHi) && (state.xHi > state.xLo) &&
                keel::is_finite(yLo) && keel::is_finite(yHi) && (yHi > yLo)) {
                if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
                    const keel::f64 uLo = ax.xLog ? keel::log10(keel::max(1e-300, state.xLo)) : state.xLo;
                    const keel::f64 uHi = ax.xLog ? keel::log10(keel::max(1e-300, state.xHi)) : state.xHi;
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

                        keel::Fnv1aHasher bh;
                        bh.add_int(0x53435442424F5831ULL);
                        bh.add_int(ax.nodeId);
                        bh.add_int(cacheSeriesId);
                        bh.add_int(ax.xLog ? 1 : 0);
                        bh.add_int(yLog ? 1 : 0);
                        HashArrayExactMemoized(bh, s.x, sceneGeneration, ce, 0u);
                        HashArrayExactMemoized(bh, s.y, sceneGeneration, ce, 1u);
                        const keel::u64 bboxHash = bh.state;

                        keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
                        bool bboxOk = false;
                        if (ce != nullptr && ce->bboxHash == bboxHash) {
                            uMin = ce->uMin;
                            uMax = ce->uMax;
                            vMin = ce->vMin;
                            vMax = ce->vMax;
                            bboxOk = ce->bboxValid;
                        } else {
                            bool uHas = false, vHas = false;
                            for (keel::usize i = 0u; i < n; ++i) {
                                const keel::f64 xv = s.x[i];
                                const keel::f64 yv = s.y[i];
                                if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
                                if ((ax.xLog && xv <= 0.0) || (yLog && yv <= 0.0)) continue;
                                const keel::f64 u = ax.xLog ? keel::log10(xv) : xv;
                                const keel::f64 v = yLog ? keel::log10(yv) : yv;
                                if (!keel::is_finite(u) || !keel::is_finite(v)) continue;
                                if (!uHas) { uMin = uMax = u; uHas = true; }
                                else { uMin = keel::min(uMin, u); uMax = keel::max(uMax, u); }
                                if (!vHas) { vMin = vMax = v; vHas = true; }
                                else { vMin = keel::min(vMin, v); vMax = keel::max(vMax, v); }
                            }
                            bboxOk = uHas && vHas;
                            if (bboxOk) {
                                if ((uMax - uMin) < 1e-12) {
                                    const keel::f64 pad = 0.5 * keel::max(1e-9, uAxisSpan * 0.01);
                                    uMin -= pad; uMax += pad;
                                }
                                if ((vMax - vMin) < 1e-12) {
                                    const keel::f64 pad = 0.5 * keel::max(1e-9, vAxisSpan * 0.01);
                                    vMin -= pad; vMax += pad;
                                }
                            }
                            if (ce != nullptr) {
                                ce->bboxHash = bboxHash;
                                ce->uMin = uMin; ce->uMax = uMax;
                                ce->vMin = vMin; ce->vMax = vMax;
                                ce->bboxValid = bboxOk;
                            }
                        }

                        if (bboxOk) {
                            const keel::f32 effScale = keel::max(0.25f, canvas.GetScale());
                            const keel::f32 maxDiam = s.sizes.empty() ? base_diam : 64.0f;
                            const keel::i64 padPx = keel::as<keel::i64>(keel::ceil(
                                keel::as<keel::f64>((0.55f * maxDiam + lw + 2.0f) * effScale)
                            ));
                            const BakedAxisSubWindow winX = ComputeBakedAxisSubWindow(
                                uMin, uMax, uLo, uHi, keel::as<keel::f64>(pr.w * effScale), padPx
                            );
                            const BakedAxisSubWindow winY = ComputeBakedAxisSubWindow(
                                vMin, vMax, vLo, vHi, keel::as<keel::f64>(pr.h * effScale), padPx
                            );
                            if (!winX.visible || !winY.visible) {
                                continue;
                            }
                            if (winX.canBake && winY.canBake) {
                                keel::i64 spanPxW = winX.spanPx;
                                keel::i64 spanPxH = winY.spanPx;
                                const keel::u64 domainKey = keel::hash_args(
                                    0x53435432445F444BULL,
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
                                const bool inFboCap = (totalPxW <= 4096 && totalPxH <= 4096);
                                if (spanPxW >= 2 && spanPxH >= 2 && (inFboCap || surfaceCache->allowScaledLayerReuse)) {
                                    const keel::f32 padLogical = keel::as<keel::f32>(padPx) / effScale;
                                    const keel::f32 innerW = keel::as<keel::f32>(spanPxW) / effScale;
                                    const keel::f32 innerH = keel::as<keel::f32>(spanPxH) / effScale;
                                    const keel::f32 bakedW = keel::as<keel::f32>(totalPxW) / effScale;
                                    const keel::f32 bakedH = keel::as<keel::f32>(totalPxH) / effScale;
                                    const keel::f64 fx = ax.xReverse ? ((uHi - winX.bakeHi) / uAxisSpan) : ((winX.bakeLo - uLo) / uAxisSpan);
                                    const keel::f64 fy = ax.yReverse ? ((winY.bakeLo - vLo) / vAxisSpan) : ((vHi - winY.bakeHi) / vAxisSpan);
                                    const Rect destRect(
                                        pr.x + keel::as<keel::f32>(fx) * pr.w - padLogical,
                                        pr.y + keel::as<keel::f32>(fy) * pr.h - padLogical,
                                        bakedW,
                                        bakedH
                                    );

                                    keel::Fnv1aHasher lh;
                                    lh.add_int(0x53435432445F4C59ULL);
                                    lh.add_int(ax.nodeId);
                                    lh.add_int(s.nodeId);
                                    lh.add_bytes(mk.data(), mk.size());
                                    lh.add_int(keel::round_i64(keel::as<keel::f64>(base_diam) * 100.0));
                                    lh.add_int(alpha);
                                    lh.add_int(fill_marker ? 1 : 0);
                                    lh.add_int(s.color.r); lh.add_int(s.color.g); lh.add_int(s.color.b);
                                    lh.add_int(keel::to_underlying(s.markerEdgeMode));
                                    lh.add_int(s.markerEdgeColor.r); lh.add_int(s.markerEdgeColor.g); lh.add_int(s.markerEdgeColor.b);
                                    lh.add_int(keel::to_underlying(s.markerFaceMode));
                                    lh.add_int(s.markerFaceColor.r); lh.add_int(s.markerFaceColor.g); lh.add_int(s.markerFaceColor.b);
                                    lh.add_int(keel::round_i64(keel::as<keel::f64>(lw) * 100.0));
                                    lh.add_int(s.cdataCols);
                                    lh.add_int(hashDoubleBits(clo));
                                    lh.add_int(hashDoubleBits(chi));
                                    lh.add_int(ax.xLog ? 1 : 0);
                                    lh.add_int(yLog ? 1 : 0);
                                    lh.add_int(ax.xReverse ? 1 : 0);
                                    lh.add_int(ax.yReverse ? 1 : 0);
                                    HashArrayExactMemoized(lh, s.x, sceneGeneration, ce, 0u);
                                    HashArrayExactMemoized(lh, s.y, sceneGeneration, ce, 1u);
                                    HashArrayExactMemoized(lh, s.sizes, sceneGeneration, ce, 2u);
                                    HashArrayExactMemoized(lh, s.cdata, sceneGeneration, ce, 3u);
                                    hashColormapLutDigest(lh, ax.colormapLut);
                                    const keel::u64 baseLayerHash = lh.state;
                                    if (winX.subWindowed || winY.subWindowed) {
                                        lh.add_int(1);
                                        lh.add_int(hashDoubleBits(winX.bakeLo));
                                        lh.add_int(hashDoubleBits(winX.bakeHi));
                                        lh.add_int(hashDoubleBits(winY.bakeLo));
                                        lh.add_int(hashDoubleBits(winY.bakeHi));
                                    }
                                    const keel::u64 layerKey = keel::hash_args(
                                        0x53435432445F4C59ULL,
                                        surfaceCache->layerInstanceId,
                                        surfaceCache->layerEpoch,
                                        ax.nodeId,
                                        s.nodeId,
                                        si
                                    );
                                    const keel::u64 layerHash = lh.state;
                                    if (inFboCap && gpuLayer->DrawCachedLayer(layerKey, layerHash, destRect)) {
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
                                            const keel::f64 bFy = ax.yReverse ? ((ce->bakedLoV - vLo) / vAxisSpan) : ((vHi - ce->bakedHiV) / vAxisSpan);
                                            const keel::f32 sPadW = (keel::as<keel::f32>(ce->bakedPadPx) / keel::as<keel::f32>(ce->bakedInnerPxW)) * bInnerW;
                                            const keel::f32 sPadH = (keel::as<keel::f32>(ce->bakedPadPx) / keel::as<keel::f32>(ce->bakedInnerPxH)) * bInnerH;
                                            const Rect scaledDest(
                                                pr.x + keel::as<keel::f32>(bFx) * pr.w - sPadW,
                                                pr.y + keel::as<keel::f32>(bFy) * pr.h - sPadH,
                                                bInnerW + 2.0f * sPadW,
                                                bInnerH + 2.0f * sPadH
                                            );
                                            if (gpuLayer->DrawCachedLayerScaled(layerKey, ce->bakedLayerHash, scaledDest, 1.75f)) {
                                                drewGpu = true;
                                            }
                                        }
                                    }
                                    if (!drewGpu && inFboCap) {
                                        const keel::f64 bakeXLo = ax.xLog ? keel::pow(10.0, winX.bakeLo) : winX.bakeLo;
                                        const keel::f64 bakeXHi = ax.xLog ? keel::pow(10.0, winX.bakeHi) : winX.bakeHi;
                                        const keel::f64 bakeYLo = yLog ? keel::pow(10.0, winY.bakeLo) : winY.bakeLo;
                                        const keel::f64 bakeYHi = yLog ? keel::pow(10.0, winY.bakeHi) : winY.bakeHi;
                                        DrawList localList;
                                        DrawListRecorder localRec(localList, &canvas);
                                        localRec.Begin(keel::as<keel::u32>(totalPxW), keel::as<keel::u32>(totalPxH), effScale);
                                        emitScatter(localRec, Rect(padLogical, padLogical, innerW, innerH), bakeXLo, bakeXHi, bakeYLo, bakeYHi);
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
            }
            if (!drewGpu) {
                emitScatter(canvas, pr, state.xLo, state.xHi, yLo, yHi);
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

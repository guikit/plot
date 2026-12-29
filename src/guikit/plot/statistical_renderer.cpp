#include "guikit/plot/statistical_renderer.hpp"

#include "keel/hash.h"
#include "keel/math.h"
#include "keel/memory.h"
#include "guikit/graphics/draw_list.hpp"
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

template <typename EmitFn>
void tryRenderStatLayerOrDirect(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const SeriesSceneView& s,
    keel::usize seriesSlot,
    Rect pr,
    keel::f64 xLo,
    keel::f64 xHi,
    keel::f64 yLo,
    keel::f64 yHi,
    bool yLog,
    keel::f64 uMin,
    keel::f64 uMax,
    keel::f64 vMin,
    keel::f64 vMax,
    keel::i64 padPx,
    keel::u64 layerTag,
    keel::u64 baseLayerHash,
    PlotSurfaceCache* surfaceCache,
    EmitFn&& emitFn
) {
    bool drewGpu = false;
    if (surfaceCache != nullptr && !canvas.UsesCpuFramebuffer() &&
        keel::is_finite(xLo) && keel::is_finite(xHi) && (xHi > xLo) &&
        keel::is_finite(yLo) && keel::is_finite(yHi) && (yHi > yLo) &&
        keel::is_finite(uMin) && keel::is_finite(uMax) && (uMax > uMin) &&
        keel::is_finite(vMin) && keel::is_finite(vMax) && (vMax > vMin)) {
        if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
            const keel::f64 uLo = ax.xLog ? keel::log10(keel::max(1e-300, xLo)) : xLo;
            const keel::f64 uHi = ax.xLog ? keel::log10(keel::max(1e-300, xHi)) : xHi;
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

                const keel::f32 effScale = keel::max(0.25f, canvas.GetScale());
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
                        layerTag,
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
                        lh.state = baseLayerHash;
                        if (winX.subWindowed || winY.subWindowed) {
                            lh.add_int(1);
                            lh.add_int(hashDoubleBits(winX.bakeLo));
                            lh.add_int(hashDoubleBits(winX.bakeHi));
                            lh.add_int(hashDoubleBits(winY.bakeLo));
                            lh.add_int(hashDoubleBits(winY.bakeHi));
                        }
                        const keel::u64 layerKey = keel::hash_args(
                            layerTag,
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
                            emitFn(localRec, Rect(padLogical, padLogical, innerW, innerH), bakeXLo, bakeXHi, bakeYLo, bakeYHi);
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
        emitFn(canvas, pr, xLo, xHi, yLo, yHi);
    }
}

} // namespace

void StatisticalRenderer::DrawStatisticalSeries(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    Color fig_bg,
    keel::Optional<PlotSurfaceCache&> surfaceCacheOpt,
    keel::u64 sceneGeneration
) {
    PlotSurfaceCache* surfaceCache = surfaceCacheOpt ? &*surfaceCacheOpt : nullptr;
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

                auto emitBarsV = [&](ICanvas& dst, Rect targetRect, keel::f64 refXLo, keel::f64 refXHi, keel::f64 refYLo, keel::f64 refYHi) {
                    const keel::f64 xVisLo = keel::min(refXLo, refXHi);
                    const keel::f64 xVisHi = keel::max(refXLo, refXHi);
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
                        if ((cx_data + 0.5 * bar_w_data) < xVisLo || (cx_data - 0.5 * bar_w_data) > xVisHi) continue;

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
                            y0_data = keel::max(1e-12, refYLo);
                        }
                        const keel::f32 sx0 = TickEngine::DataToScreenX(cx_data - 0.5 * bar_w_data, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                        const keel::f32 sx1 = TickEngine::DataToScreenX(cx_data + 0.5 * bar_w_data, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                        const keel::f32 sy0 = TickEngine::DataToScreenY(y0_data, refYLo, refYHi, yLog, ax.yReverse, targetRect);
                        const keel::f32 sy1 = TickEngine::DataToScreenY(y1_data, refYLo, refYHi, yLog, ax.yReverse, targetRect);
                        if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) {
                            continue;
                        }
                        const keel::f32 rx = keel::min(sx0, sx1);
                        const keel::f32 ry_px = keel::min(sy0, sy1);
                        const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                        const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));
                        dst.DrawRoundRect(Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
                    }
                };

                if (!s.barStacked && n >= 64u && surfaceCache != nullptr && !canvas.UsesCpuFramebuffer()) {
                    const keel::f64 effBase = yLog ? keel::max(1e-12, yLo) : s.baseValue;
                    bool uHas = false, vHas = false;
                    keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
                    if (keel::is_finite(effBase) && (!yLog || effBase > 0.0)) {
                        vMin = vMax = yLog ? keel::log10(effBase) : effBase;
                        vHas = true;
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
                        const keel::f64 xl = cx_data - 0.5 * bar_w_data;
                        const keel::f64 xr = cx_data + 0.5 * bar_w_data;
                        if (!ax.xLog || (xl > 0.0 && xr > 0.0)) {
                            const keel::f64 ul = ax.xLog ? keel::log10(xl) : xl;
                            const keel::f64 ur = ax.xLog ? keel::log10(xr) : xr;
                            if (keel::is_finite(ul) && keel::is_finite(ur)) {
                                if (!uHas) { uMin = keel::min(ul, ur); uMax = keel::max(ul, ur); uHas = true; }
                                else { uMin = keel::min(uMin, keel::min(ul, ur)); uMax = keel::max(uMax, keel::max(ul, ur)); }
                            }
                        }
                        if (!yLog || yv > 0.0) {
                            const keel::f64 v = yLog ? keel::log10(yv) : yv;
                            if (keel::is_finite(v)) {
                                if (!vHas) { vMin = vMax = v; vHas = true; }
                                else { vMin = keel::min(vMin, v); vMax = keel::max(vMax, v); }
                            }
                        }
                    }
                    const keel::i32 cacheSeriesId = (s.nodeId >= 0)
                        ? s.nodeId
                        : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(si) + 2);
                    PlotSurfaceCacheEntry* ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, si);
                    keel::Fnv1aHasher bh;
                    bh.add_int(0x4241525632445F4CULL);
                    bh.add_int(ax.nodeId);
                    bh.add_int(s.nodeId);
                    bh.add_int(peer_cnt);
                    bh.add_int(peer_idx);
                    bh.add_int(hashDoubleBits(bar_w_data));
                    bh.add_int(hashDoubleBits(slot_step));
                    bh.add_int(hashDoubleBits(effBase));
                    bh.add_int(fill_col.r); bh.add_int(fill_col.g); bh.add_int(fill_col.b); bh.add_int(fill_col.a);
                    bh.add_int(stroke_col.r); bh.add_int(stroke_col.g); bh.add_int(stroke_col.b); bh.add_int(stroke_col.a);
                    bh.add_int(keel::round_i64(keel::as<keel::f64>(sw) * 100.0));
                    bh.add_int(ax.xLog ? 1 : 0); bh.add_int(yLog ? 1 : 0);
                    bh.add_int(ax.xReverse ? 1 : 0); bh.add_int(ax.yReverse ? 1 : 0);
                    HashArrayExactMemoized(bh, s.x, sceneGeneration, ce, 0u);
                    HashArrayExactMemoized(bh, s.y, sceneGeneration, ce, 1u);
                    HashArrayExactMemoized(bh, s.aux2, sceneGeneration, ce, 2u);
                    if (uHas && vHas) {
                        tryRenderStatLayerOrDirect(
                            canvas, ax, s, si, pr, state.xLo, state.xHi, yLo, yHi, yLog,
                            uMin, uMax, vMin, vMax, 4, 0x4241525632445F4CULL, bh.state, surfaceCache, emitBarsV
                        );
                    } else {
                        emitBarsV(canvas, pr, state.xLo, state.xHi, yLo, yHi);
                    }
                } else {
                    emitBarsV(canvas, pr, state.xLo, state.xHi, yLo, yHi);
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

                auto emitBarsH = [&](ICanvas& dst, Rect targetRect, keel::f64 refXLo, keel::f64 refXHi, keel::f64 refYLo, keel::f64 refYHi) {
                    const keel::f64 yVisLo = keel::min(refYLo, refYHi);
                    const keel::f64 yVisHi = keel::max(refYLo, refYHi);
                    for (keel::usize k = 0u; k < n; ++k) {
                        const keel::f64 y_cat = s.x[k];
                        const keel::f64 x_len = s.y[k];
                        if (!keel::is_finite(y_cat) || !keel::is_finite(x_len)) continue;

                        keel::f64 cy_data = y_cat;
                        if (peer_cnt > 1u) {
                            cy_data += (keel::as<keel::f64>(peer_idx) - 0.5 * keel::as<keel::f64>(peer_cnt - 1u)) * slot_step;
                        }
                        if ((cy_data + 0.5 * bar_h_data) < yVisLo || (cy_data - 0.5 * bar_h_data) > yVisHi) continue;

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
                            x0_data = keel::max(1e-12, refXLo);
                        }
                        const keel::f32 sx0 = TickEngine::DataToScreenX(x0_data, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                        const keel::f32 sx1 = TickEngine::DataToScreenX(x1_data, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                        const keel::f32 sy0 = TickEngine::DataToScreenY(cy_data - 0.5 * bar_h_data, refYLo, refYHi, yLog, ax.yReverse, targetRect);
                        const keel::f32 sy1 = TickEngine::DataToScreenY(cy_data + 0.5 * bar_h_data, refYLo, refYHi, yLog, ax.yReverse, targetRect);
                        if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) {
                            continue;
                        }
                        const keel::f32 rx = keel::min(sx0, sx1);
                        const keel::f32 ry_px = keel::min(sy0, sy1);
                        const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                        const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));
                        dst.DrawRoundRect(Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
                    }
                };

                if (!s.barStacked && n >= 64u && surfaceCache != nullptr && !canvas.UsesCpuFramebuffer()) {
                    const keel::f64 effBase = ax.xLog ? keel::max(1e-12, state.xLo) : s.baseValue;
                    bool uHas = false, vHas = false;
                    keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
                    if (keel::is_finite(effBase) && (!ax.xLog || effBase > 0.0)) {
                        uMin = uMax = ax.xLog ? keel::log10(effBase) : effBase;
                        uHas = true;
                    }
                    for (keel::usize k = 0u; k < n; ++k) {
                        const keel::f64 y_cat = s.x[k];
                        const keel::f64 x_len = s.y[k];
                        if (!keel::is_finite(y_cat) || !keel::is_finite(x_len)) continue;
                        keel::f64 cy_data = y_cat;
                        if (peer_cnt > 1u) {
                            cy_data += (keel::as<keel::f64>(peer_idx) - 0.5 * keel::as<keel::f64>(peer_cnt - 1u)) * slot_step;
                        }
                        if (!ax.xLog || x_len > 0.0) {
                            const keel::f64 u = ax.xLog ? keel::log10(x_len) : x_len;
                            if (keel::is_finite(u)) {
                                if (!uHas) { uMin = uMax = u; uHas = true; }
                                else { uMin = keel::min(uMin, u); uMax = keel::max(uMax, u); }
                            }
                        }
                        const keel::f64 yl = cy_data - 0.5 * bar_h_data;
                        const keel::f64 yr = cy_data + 0.5 * bar_h_data;
                        if (!yLog || (yl > 0.0 && yr > 0.0)) {
                            const keel::f64 vl = yLog ? keel::log10(yl) : yl;
                            const keel::f64 vr = yLog ? keel::log10(yr) : yr;
                            if (keel::is_finite(vl) && keel::is_finite(vr)) {
                                if (!vHas) { vMin = keel::min(vl, vr); vMax = keel::max(vl, vr); vHas = true; }
                                else { vMin = keel::min(vMin, keel::min(vl, vr)); vMax = keel::max(vMax, keel::max(vl, vr)); }
                            }
                        }
                    }
                    const keel::i32 cacheSeriesId = (s.nodeId >= 0)
                        ? s.nodeId
                        : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(si) + 2);
                    PlotSurfaceCacheEntry* ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, si);
                    keel::Fnv1aHasher bh;
                    bh.add_int(0x4241524832445F4CULL);
                    bh.add_int(ax.nodeId);
                    bh.add_int(s.nodeId);
                    bh.add_int(peer_cnt);
                    bh.add_int(peer_idx);
                    bh.add_int(hashDoubleBits(bar_h_data));
                    bh.add_int(hashDoubleBits(slot_step));
                    bh.add_int(hashDoubleBits(effBase));
                    bh.add_int(fill_col.r); bh.add_int(fill_col.g); bh.add_int(fill_col.b); bh.add_int(fill_col.a);
                    bh.add_int(stroke_col.r); bh.add_int(stroke_col.g); bh.add_int(stroke_col.b); bh.add_int(stroke_col.a);
                    bh.add_int(keel::round_i64(keel::as<keel::f64>(sw) * 100.0));
                    bh.add_int(ax.xLog ? 1 : 0); bh.add_int(yLog ? 1 : 0);
                    bh.add_int(ax.xReverse ? 1 : 0); bh.add_int(ax.yReverse ? 1 : 0);
                    HashArrayExactMemoized(bh, s.x, sceneGeneration, ce, 0u);
                    HashArrayExactMemoized(bh, s.y, sceneGeneration, ce, 1u);
                    if (uHas && vHas) {
                        tryRenderStatLayerOrDirect(
                            canvas, ax, s, si, pr, state.xLo, state.xHi, yLo, yHi, yLog,
                            uMin, uMax, vMin, vMax, 4, 0x4241524832445F4CULL, bh.state, surfaceCache, emitBarsH
                        );
                    } else {
                        emitBarsH(canvas, pr, state.xLo, state.xHi, yLo, yHi);
                    }
                } else {
                    emitBarsH(canvas, pr, state.xLo, state.xHi, yLo, yHi);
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
            auto emitHist = [&](ICanvas& dst, Rect targetRect, keel::f64 refXLo, keel::f64 refXHi, keel::f64 refYLo, keel::f64 refYHi) {
                const keel::f32 sy_base = TickEngine::DataToScreenY(base_y, refYLo, refYHi, yLog, ax.yReverse, targetRect);
                const keel::f64 xVisLo = keel::min(refXLo, refXHi);
                const keel::f64 xVisHi = keel::max(refXLo, refXHi);
                for (keel::usize b = 0u; b < nbins; ++b) {
                    const keel::f64 e0 = edges[b];
                    const keel::f64 e1 = edges[b + 1u];
                    const keel::f64 cnt = s.y[b];
                    if (!keel::is_finite(e0) || !keel::is_finite(e1) || !keel::is_finite(cnt)) continue;
                    if (yLog && cnt <= 0.0) continue;
                    if (keel::max(e0, e1) < xVisLo || keel::min(e0, e1) > xVisHi) continue;

                    const keel::f32 sx0 = TickEngine::DataToScreenX(e0, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                    const keel::f32 sx1 = TickEngine::DataToScreenX(e1, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                    const keel::f32 sy1 = TickEngine::DataToScreenY(cnt, refYLo, refYHi, yLog, ax.yReverse, targetRect);
                    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy1)) continue;

                    const keel::f32 rx = keel::min(sx0, sx1);
                    const keel::f32 ry_px = keel::min(sy_base, sy1);
                    const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                    const keel::f32 rh = keel::max(0.5f, keel::abs(sy1 - sy_base));
                    dst.DrawRoundRect(Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
                }
            };

            if (nbins >= 64u && surfaceCache != nullptr && !canvas.UsesCpuFramebuffer()) {
                bool uHas = false, vHas = false;
                keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
                if (keel::is_finite(base_y) && (!yLog || base_y > 0.0)) {
                    vMin = vMax = yLog ? keel::log10(base_y) : base_y;
                    vHas = true;
                }
                for (keel::usize i = 0u; i <= nbins; ++i) {
                    const keel::f64 ev = edges[i];
                    if (!keel::is_finite(ev) || (ax.xLog && ev <= 0.0)) continue;
                    const keel::f64 u = ax.xLog ? keel::log10(ev) : ev;
                    if (keel::is_finite(u)) {
                        if (!uHas) { uMin = uMax = u; uHas = true; }
                        else { uMin = keel::min(uMin, u); uMax = keel::max(uMax, u); }
                    }
                }
                for (keel::usize b = 0u; b < nbins; ++b) {
                    const keel::f64 cnt = s.y[b];
                    if (!keel::is_finite(cnt) || (yLog && cnt <= 0.0)) continue;
                    const keel::f64 v = yLog ? keel::log10(cnt) : cnt;
                    if (keel::is_finite(v)) {
                        if (!vHas) { vMin = vMax = v; vHas = true; }
                        else { vMin = keel::min(vMin, v); vMax = keel::max(vMax, v); }
                    }
                }
                const keel::i32 cacheSeriesId = (s.nodeId >= 0)
                    ? s.nodeId
                    : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(si) + 2);
                PlotSurfaceCacheEntry* ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, si);
                keel::Fnv1aHasher bh;
                bh.add_int(0x4849535431445F4CULL);
                bh.add_int(ax.nodeId);
                bh.add_int(s.nodeId);
                bh.add_int(fill_col.r); bh.add_int(fill_col.g); bh.add_int(fill_col.b); bh.add_int(fill_col.a);
                bh.add_int(stroke_col.r); bh.add_int(stroke_col.g); bh.add_int(stroke_col.b); bh.add_int(stroke_col.a);
                bh.add_int(keel::round_i64(keel::as<keel::f64>(sw) * 100.0));
                bh.add_int(hashDoubleBits(base_y));
                bh.add_int(ax.xLog ? 1 : 0); bh.add_int(yLog ? 1 : 0);
                bh.add_int(ax.xReverse ? 1 : 0); bh.add_int(ax.yReverse ? 1 : 0);
                HashArrayExactMemoized(bh, edges, sceneGeneration, ce, 0u);
                HashArrayExactMemoized(bh, s.y, sceneGeneration, ce, 1u);
                if (uHas && vHas) {
                    tryRenderStatLayerOrDirect(
                        canvas, ax, s, si, pr, state.xLo, state.xHi, yLo, yHi, yLog,
                        uMin, uMax, vMin, vMax, 4, 0x4849535431445F4CULL, bh.state, surfaceCache, emitHist
                    );
                } else {
                    emitHist(canvas, pr, state.xLo, state.xHi, yLo, yHi);
                }
            } else {
                emitHist(canvas, pr, state.xLo, state.xHi, yLo, yHi);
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

            auto emitHist2 = [&](ICanvas& dst, Rect targetRect, keel::f64 refXLo, keel::f64 refXHi, keel::f64 refYLo, keel::f64 refYHi) {
                const keel::f64 xVisLo = keel::min(refXLo, refXHi);
                const keel::f64 xVisHi = keel::max(refXLo, refXHi);
                const keel::f64 yVisLo = keel::min(refYLo, refYHi);
                const keel::f64 yVisHi = keel::max(refYLo, refYHi);
                for (keel::usize r = 0u; r < nbx; ++r) {
                    const keel::f64 xe0 = s.aux1[r];
                    const keel::f64 xe1 = s.aux1[r + 1u];
                    if (!keel::is_finite(xe0) || !keel::is_finite(xe1)) continue;
                    if (keel::max(xe0, xe1) < xVisLo || keel::min(xe0, xe1) > xVisHi) continue;
                    const keel::f32 sx0 = TickEngine::DataToScreenX(xe0, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                    const keel::f32 sx1 = TickEngine::DataToScreenX(xe1, refXLo, refXHi, ax.xLog, ax.xReverse, targetRect);
                    if (!keel::is_finite(sx0) || !keel::is_finite(sx1)) continue;
                    const keel::f32 rx = keel::min(sx0, sx1);
                    const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));

                    for (keel::usize c = 0u; c < nby; ++c) {
                        const keel::f64 val = s.z[r * nby + c];
                        if (!keel::is_finite(val) || val <= 0.0) continue;
                        const keel::f64 ye0 = s.aux2[c];
                        const keel::f64 ye1 = s.aux2[c + 1u];
                        if (!keel::is_finite(ye0) || !keel::is_finite(ye1)) continue;
                        if (keel::max(ye0, ye1) < yVisLo || keel::min(ye0, ye1) > yVisHi) continue;
                        const keel::f32 sy0 = TickEngine::DataToScreenY(ye0, refYLo, refYHi, yLog, ax.yReverse, targetRect);
                        const keel::f32 sy1 = TickEngine::DataToScreenY(ye1, refYLo, refYHi, yLog, ax.yReverse, targetRect);
                        if (!keel::is_finite(sy0) || !keel::is_finite(sy1)) continue;
                        const keel::f32 ry_px = keel::min(sy0, sy1);
                        const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));

                        const Color fc = SampleColormapLut(ax.colormapLut, val, clo, chi, 235u);
                        dst.DrawRoundRect(Rect(rx, ry_px, rw, rh), 0.0f, fc, stroke_col, stroke_col.a > 0u ? 0.5f : 0.0f);
                    }
                }
            };

            if ((nbx * nby) >= 64u && surfaceCache != nullptr && !canvas.UsesCpuFramebuffer()) {
                bool uHas = false, vHas = false;
                keel::f64 uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
                for (keel::usize r = 0u; r <= nbx; ++r) {
                    const keel::f64 ev = s.aux1[r];
                    if (!keel::is_finite(ev) || (ax.xLog && ev <= 0.0)) continue;
                    const keel::f64 u = ax.xLog ? keel::log10(ev) : ev;
                    if (keel::is_finite(u)) {
                        if (!uHas) { uMin = uMax = u; uHas = true; }
                        else { uMin = keel::min(uMin, u); uMax = keel::max(uMax, u); }
                    }
                }
                for (keel::usize c = 0u; c <= nby; ++c) {
                    const keel::f64 ev = s.aux2[c];
                    if (!keel::is_finite(ev) || (yLog && ev <= 0.0)) continue;
                    const keel::f64 v = yLog ? keel::log10(ev) : ev;
                    if (keel::is_finite(v)) {
                        if (!vHas) { vMin = vMax = v; vHas = true; }
                        else { vMin = keel::min(vMin, v); vMax = keel::max(vMax, v); }
                    }
                }
                const keel::i32 cacheSeriesId = (s.nodeId >= 0)
                    ? s.nodeId
                    : -(keel::as<keel::i32>(ax.nodeId >= 0 ? ax.nodeId : 0) * 1024 + keel::as<keel::i32>(si) + 2);
                PlotSurfaceCacheEntry* ce = surfaceCache->FindOrAllocEntry(ax.nodeId, cacheSeriesId, si);
                keel::Fnv1aHasher bh;
                bh.add_int(0x4849535432445F4CULL);
                bh.add_int(ax.nodeId);
                bh.add_int(s.nodeId);
                bh.add_int(nbx);
                bh.add_int(nby);
                bh.add_int(hashDoubleBits(clo));
                bh.add_int(hashDoubleBits(chi));
                bh.add_int(keel::to_underlying(s.edgeMode));
                bh.add_int(stroke_col.r); bh.add_int(stroke_col.g); bh.add_int(stroke_col.b); bh.add_int(stroke_col.a);
                bh.add_int(ax.xLog ? 1 : 0); bh.add_int(yLog ? 1 : 0);
                bh.add_int(ax.xReverse ? 1 : 0); bh.add_int(ax.yReverse ? 1 : 0);
                HashArrayExactMemoized(bh, s.aux1, sceneGeneration, ce, 0u);
                HashArrayExactMemoized(bh, s.aux2, sceneGeneration, ce, 1u);
                HashArrayExactMemoized(bh, s.z, sceneGeneration, ce, 2u);
                hashColormapLutDigest(bh, ax.colormapLut);
                if (uHas && vHas) {
                    tryRenderStatLayerOrDirect(
                        canvas, ax, s, si, pr, state.xLo, state.xHi, yLo, yHi, yLog,
                        uMin, uMax, vMin, vMax, 4, 0x4849535432445F4CULL, bh.state, surfaceCache, emitHist2
                    );
                } else {
                    emitHist2(canvas, pr, state.xLo, state.xHi, yLo, yHi);
                }
            } else {
                emitHist2(canvas, pr, state.xLo, state.xHi, yLo, yHi);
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

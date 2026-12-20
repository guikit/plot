#include "guikit/plot/hit_tester.hpp"

#include "guikit/plot/tick_engine.hpp"
#include "keel/math.h"

namespace guikit::plot {

HitTestResult HitTester::FindNearestPoint(
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    Rect plotRect,
    Vec2 cursorPx,
    keel::f32 maxRadiusPx
) noexcept {
    HitTestResult best;
    if (ax.is3D || plotRect.w <= 4.0f || plotRect.h <= 4.0f) {
        return best;
    }

    keel::f64 bestDistSq = keel::as<keel::f64>(maxRadiusPx * maxRadiusPx);

    if (ax.polar) {
        const Vec2 center(plotRect.x + plotRect.w * 0.5f, plotRect.y + plotRect.h * 0.5f);
        const keel::f32 radiusPx = keel::max(8.0f, keel::min(plotRect.w, plotRect.h) * 0.42f);
        const keel::f64 rSpan = (state.rHi > state.rLo) ? (state.rHi - state.rLo) : 1.0;
        const keel::f64 zeroDeg = (ax.thetaZeroLoc == "top") ? 90.0
                                 : (ax.thetaZeroLoc == "left") ? 180.0
                                 : (ax.thetaZeroLoc == "bottom") ? 270.0
                                 : 0.0;
        const keel::f64 dir = ax.thetaClockwise ? -1.0 : 1.0;
        const keel::f64 kDegToRad = 0.01745329251994329577;

        for (keel::usize si = 0u; si < ax.series.size(); ++si) {
            const SeriesSceneView& sd = ax.series[si];
            if (!sd.visible) continue;
            const keel::usize n = keel::min(sd.x.size(), sd.y.size());
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 theta = sd.x[i];
                const keel::f64 rho = sd.y[i];
                if (!keel::is_finite(theta) || !keel::is_finite(rho)) continue;
                const keel::f64 rn = (rho - state.rLo) / rSpan;
                const keel::f64 ang = zeroDeg * kDegToRad + dir * theta;
                const keel::f32 sx = center.x + keel::as<keel::f32>(keel::cos(ang) * rn) * radiusPx;
                const keel::f32 sy = center.y - keel::as<keel::f32>(keel::sin(ang) * rn) * radiusPx;
                const keel::f64 dx = keel::as<keel::f64>(sx - cursorPx.x);
                const keel::f64 dy = keel::as<keel::f64>(sy - cursorPx.y);
                const keel::f64 d2 = dx * dx + dy * dy;
                if (d2 < bestDistSq) {
                    bestDistSq = d2;
                    best.found = true;
                    best.axesNodeId = ax.nodeId;
                    best.seriesNodeId = sd.nodeId;
                    best.pointIndex = keel::as<keel::u64>(i);
                    best.exactX = theta / kDegToRad;
                    best.exactY = rho;
                    best.hasZ = false;
                    best.hasC = false;
                    best.rightYAxis = false;
                    best.seriesColor = sd.color;
                    best.seriesLabel = keel::String::from(sd.label);
                }
            }
        }
        return best;
    }

    HitTestResult imageFallback;
    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& sd = ax.series[si];
        if (!sd.visible) continue;

        const bool rightY = sd.rightYAxis && ax.yyEnabled;
        const keel::f64 yLo = rightY ? state.y2Lo : state.yLo;
        const keel::f64 yHi = rightY ? state.y2Hi : state.yHi;
        const bool yLog = rightY ? ax.y2Log : ax.yLog;
        const bool yRev = rightY ? false : ax.yReverse;

        if (sd.kind == ChartKind::Heatmap || sd.kind == ChartKind::ImageIndexed || sd.kind == ChartKind::ImageRgb) {
            const keel::u32 origRows = (sd.gridRows > 0u) ? sd.gridRows : sd.imageRows;
            const keel::u32 origCols = (sd.gridCols > 0u) ? sd.gridCols : sd.imageCols;
            if (origRows == 0u || origCols == 0u) continue;
            const keel::f64 qx = TickEngine::ScreenToDataX(cursorPx.x, state.xLo, state.xHi, ax.xLog, ax.xReverse, plotRect);
            const keel::f64 qy = TickEngine::ScreenToDataY(cursorPx.y, yLo, yHi, yLog, yRev, plotRect);

            keel::f64 xf = 1.0;
            keel::f64 xl = keel::as<keel::f64>(origCols);
            if (!sd.x.empty()) {
                xf = sd.x[0u];
                xl = (sd.x.size() >= 2u) ? sd.x[sd.x.size() - 1u] : xf;
            }
            keel::f64 yf = 1.0;
            keel::f64 yl = keel::as<keel::f64>(origRows);
            if (!sd.y.empty()) {
                yf = sd.y[0u];
                yl = (sd.y.size() >= 2u) ? sd.y[sd.y.size() - 1u] : yf;
            }
            const keel::f64 hx = (origCols > 1u) ? (0.5 * keel::abs(xl - xf) / keel::as<keel::f64>(origCols - 1u)) : 0.5;
            const keel::f64 hy = (origRows > 1u) ? (0.5 * keel::abs(yl - yf) / keel::as<keel::f64>(origRows - 1u)) : 0.5;
            const keel::f64 xMinEdge = keel::min(xf, xl) - hx;
            const keel::f64 xMaxEdge = keel::max(xf, xl) + hx;
            const keel::f64 yMinEdge = keel::min(yf, yl) - hy;
            const keel::f64 yMaxEdge = keel::max(yf, yl) + hy;
            if (qx >= xMinEdge && qx <= xMaxEdge && qy >= yMinEdge && qy <= yMaxEdge) {
                const keel::f64 fc = (origCols > 1u && xl != xf)
                    ? ((qx - xf) / (xl - xf)) * keel::as<keel::f64>(origCols - 1u)
                    : 0.0;
                const keel::f64 fr = (origRows > 1u && yl != yf)
                    ? ((qy - yf) / (yl - yf)) * keel::as<keel::f64>(origRows - 1u)
                    : 0.0;
                const keel::u32 cIdx = keel::as<keel::u32>(
                    keel::clamp<keel::i64>(keel::round_i64(fc), keel::i64(0), keel::as<keel::i64>(origCols) - 1)
                );
                const keel::u32 rIdx = keel::as<keel::u32>(
                    keel::clamp<keel::i64>(keel::round_i64(fr), keel::i64(0), keel::as<keel::i64>(origRows) - 1)
                );
                const keel::usize idx = keel::as<keel::usize>(cIdx) * keel::as<keel::usize>(origRows) + keel::as<keel::usize>(rIdx);
                imageFallback.found = true;
                imageFallback.axesNodeId = ax.nodeId;
                imageFallback.seriesNodeId = sd.nodeId;
                imageFallback.pointIndex = keel::as<keel::u64>(idx);
                imageFallback.exactX = (origCols > 1u)
                    ? (xf + (xl - xf) * keel::as<keel::f64>(cIdx) / keel::as<keel::f64>(origCols - 1u))
                    : xf;
                imageFallback.exactY = (origRows > 1u)
                    ? (yf + (yl - yf) * keel::as<keel::f64>(rIdx) / keel::as<keel::f64>(origRows - 1u))
                    : yf;
                imageFallback.hasZ = false;
                imageFallback.hasC = false;
                if (idx < sd.cdata.size()) {
                    imageFallback.hasC = true;
                    imageFallback.exactC = sd.cdata[idx];
                } else if (sd.kind == ChartKind::ImageIndexed && sd.imageRows > 0u && sd.imageCols > 0u) {
                    const keel::usize dr = keel::min<keel::usize>(
                        keel::as<keel::usize>(sd.imageRows) - 1u,
                        (keel::as<keel::usize>(rIdx) * keel::as<keel::usize>(sd.imageRows)) / keel::as<keel::usize>(origRows)
                    );
                    const keel::usize dc = keel::min<keel::usize>(
                        keel::as<keel::usize>(sd.imageCols) - 1u,
                        (keel::as<keel::usize>(cIdx) * keel::as<keel::usize>(sd.imageCols)) / keel::as<keel::usize>(origCols)
                    );
                    const keel::usize pOff = dr * keel::as<keel::usize>(sd.imageCols) + dc;
                    if (pOff < sd.imagePixels.size() && sd.imagePixels[pOff] < 255u) {
                        imageFallback.hasC = true;
                        imageFallback.exactC = sd.cMin + (keel::as<keel::f64>(sd.imagePixels[pOff]) / 254.0) * (sd.cMax - sd.cMin);
                    }
                }
                imageFallback.rightYAxis = rightY;
                imageFallback.seriesColor = sd.color;
                imageFallback.seriesLabel = keel::String::from(sd.label.empty() ? keel::StringRef("Image") : sd.label);
            }
            continue;
        }

        if (sd.kind != ChartKind::Line && sd.kind != ChartKind::Stairs &&
            sd.kind != ChartKind::Stem && sd.kind != ChartKind::Area &&
            sd.kind != ChartKind::ErrorBar && sd.kind != ChartKind::Scatter &&
            sd.kind != ChartKind::Bar && sd.kind != ChartKind::Histogram) {
            continue;
        }

        const keel::usize n = keel::min(sd.x.size(), sd.y.size());
        for (keel::usize i = 0u; i < n; ++i) {
            const keel::f64 px = sd.x[i];
            const keel::f64 py = sd.y[i];
            if (!keel::is_finite(px) || !keel::is_finite(py)) continue;
            const keel::f32 sx = TickEngine::DataToScreenX(px, state.xLo, state.xHi, ax.xLog, ax.xReverse, plotRect);
            const keel::f32 sy = TickEngine::DataToScreenY(py, yLo, yHi, yLog, yRev, plotRect);
            const keel::f64 dx = keel::as<keel::f64>(sx - cursorPx.x);
            const keel::f64 dy = keel::as<keel::f64>(sy - cursorPx.y);
            const keel::f64 d2 = dx * dx + dy * dy;
            if (d2 < bestDistSq) {
                bestDistSq = d2;
                best.found = true;
                best.axesNodeId = ax.nodeId;
                best.seriesNodeId = sd.nodeId;
                best.pointIndex = keel::as<keel::u64>(i);
                best.exactX = px;
                best.exactY = py;
                best.hasZ = (i < sd.z.size() && keel::is_finite(sd.z[i]));
                if (best.hasZ) best.exactZ = sd.z[i];
                best.hasC = (i < sd.cdata.size() && sd.cdataCols <= 1u && keel::is_finite(sd.cdata[i]));
                if (best.hasC) best.exactC = sd.cdata[i];
                best.rightYAxis = rightY;
                best.seriesColor = sd.color;
                best.seriesLabel = keel::String::from(sd.label);
            }
        }
    }

    if (best.found) {
        return best;
    }
    return imageFallback;
}

} // namespace guikit::plot

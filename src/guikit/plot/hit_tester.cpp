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

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& sd = ax.series[si];
        if (!sd.visible) continue;

        const bool rightY = sd.rightYAxis && ax.yyEnabled;
        const keel::f64 yLo = rightY ? state.y2Lo : state.yLo;
        const keel::f64 yHi = rightY ? state.y2Hi : state.yHi;
        const bool yLog = rightY ? ax.y2Log : ax.yLog;
        const bool yRev = rightY ? false : ax.yReverse;

        if (sd.kind == ChartKind::Heatmap || sd.kind == ChartKind::ImageIndexed || sd.kind == ChartKind::ImageRgb) {
            const keel::u32 rows = sd.imageRows > 0u ? sd.imageRows : sd.gridRows;
            const keel::u32 cols = sd.imageCols > 0u ? sd.imageCols : sd.gridCols;
            if (rows == 0u || cols == 0u) continue;
            const keel::f64 qx = TickEngine::ScreenToDataX(cursorPx.x, state.xLo, state.xHi, ax.xLog, ax.xReverse, plotRect);
            const keel::f64 qy = TickEngine::ScreenToDataY(cursorPx.y, yLo, yHi, yLog, yRev, plotRect);
            const keel::f64 x0 = (sd.x.size() >= 2u) ? sd.x[0u] : 0.5;
            const keel::f64 x1 = (sd.x.size() >= 2u) ? sd.x[sd.x.size() - 1u] : (keel::as<keel::f64>(cols) + 0.5);
            const keel::f64 y0 = (sd.y.size() >= 2u) ? sd.y[0u] : 0.5;
            const keel::f64 y1 = (sd.y.size() >= 2u) ? sd.y[sd.y.size() - 1u] : (keel::as<keel::f64>(rows) + 0.5);
            const keel::f64 tx = (qx - x0) / ((x1 != x0) ? (x1 - x0) : 1.0);
            const keel::f64 ty = (qy - y0) / ((y1 != y0) ? (y1 - y0) : 1.0);
            if (tx >= 0.0 && tx <= 1.0 && ty >= 0.0 && ty <= 1.0) {
                const keel::u32 cIdx = keel::clamp<keel::u32>(keel::as<keel::u32>(tx * keel::as<keel::f64>(cols)), 0u, cols - 1u);
                const keel::u32 rIdx = keel::clamp<keel::u32>(keel::as<keel::u32>(ty * keel::as<keel::f64>(rows)), 0u, rows - 1u);
                const keel::usize idx = keel::as<keel::usize>(cIdx) * keel::as<keel::usize>(rows) + keel::as<keel::usize>(rIdx);
                best.found = true;
                best.axesNodeId = ax.nodeId;
                best.seriesNodeId = sd.nodeId;
                best.pointIndex = keel::as<keel::u64>(idx);
                best.exactX = keel::as<keel::f64>(cIdx + 1u);
                best.exactY = keel::as<keel::f64>(rIdx + 1u);
                if (idx < sd.cdata.size()) {
                    best.hasC = true;
                    best.exactC = sd.cdata[idx];
                }
                best.rightYAxis = rightY;
                best.seriesColor = sd.color;
                best.seriesLabel = keel::String::from(sd.label.empty() ? keel::StringRef("Image") : sd.label);
                return best;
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

    return best;
}

} // namespace guikit::plot

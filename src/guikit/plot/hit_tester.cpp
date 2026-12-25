#include "guikit/plot/hit_tester.hpp"
#include "guikit/plot/plot_simd.hpp"

#include "guikit/plot/polar_renderer.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "keel/math.h"

namespace guikit::plot {

HitTestResult HitTester::FindNearestPoint(
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    Rect plotRect,
    Vec2 cursorPx,
    keel::f32 maxRadiusPx,
    bool showTickLabels
) noexcept {
    HitTestResult best;
    if (ax.is3D || plotRect.w <= 4.0f || plotRect.h <= 4.0f) {
        return best;
    }

    keel::f64 bestDistSq = keel::as<keel::f64>(maxRadiusPx * maxRadiusPx);

    if (ax.polar) {
        const Vec2 center(plotRect.x + plotRect.w * 0.5f, plotRect.y + plotRect.h * 0.5f);
        const keel::f32 radiusPx = keel::max(4.0f, PolarRenderer::ComputeRadiusPx(plotRect, showTickLabels));
        const keel::f64 rSpan = (state.rHi > state.rLo) ? (state.rHi - state.rLo) : 1.0;
        const keel::f64 zeroDeg = (ax.thetaZeroLoc == "top") ? 90.0
                                 : (ax.thetaZeroLoc == "left") ? 180.0
                                 : (ax.thetaZeroLoc == "bottom") ? 270.0
                                 : 0.0;
        const keel::f64 dir = ax.thetaClockwise ? -1.0 : 1.0;
        const keel::f64 kDegToRad = 0.01745329251994329577;
        const keel::f64 kTwoPi = 6.28318530717958647692;
        const keel::f64 clo = ax.cLo;
        const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (clo + 1.0);

        auto wrapRad2Pi = [&](keel::f64 a) noexcept -> keel::f64 {
            while (a < 0.0) a += kTwoPi;
            while (a >= kTwoPi) a -= kTwoPi;
            return a;
        };

        ResolvedAxesBox pbox{};
        pbox.plotRect = plotRect;
        pbox.showTickLabels = showTickLabels;
        keel::f64 cursorDeg = 0.0;
        keel::f64 cursorR = 0.0;
        const bool cursorInDisc = PolarRenderer::ScreenToPolar(cursorPx, ax, state, pbox, cursorDeg, cursorR);
        const keel::f64 cursorRad = cursorDeg * kDegToRad;

        HitTestResult histFallback;

        for (keel::usize si = 0u; si < ax.series.size(); ++si) {
            const SeriesSceneView& sd = ax.series[si];
            if (!sd.visible) continue;

            if (sd.kind == ChartKind::Histogram) {
                const keel::ArrayRef<keel::f64> edges = !sd.aux1.empty() ? sd.aux1 : sd.x;
                const keel::usize nbins = sd.y.size();
                if (nbins == 0u || edges.size() < nbins + 1u) continue;
                const Color binCol = (sd.faceMode == ColorMode::None) ? sd.color : sd.faceColor;
                for (keel::usize b = 0u; b < nbins; ++b) {
                    const keel::f64 rv = sd.y[b];
                    const keel::f64 e0 = edges[b];
                    const keel::f64 e1 = edges[b + 1u];
                    if (!keel::is_finite(rv) || !keel::is_finite(e0) || !keel::is_finite(e1) || rv < state.rLo) continue;
                    const keel::f64 midRad = 0.5 * (e0 + e1);
                    keel::f64 midDeg = wrapRad2Pi(midRad) / kDegToRad;
                    if (keel::abs(midDeg) < 1e-9) midDeg = 0.0;

                    keel::f64 rn = keel::clamp((rv - state.rLo) / rSpan, 0.0, 1.35);
                    if (ax.yReverse) rn = keel::clamp(1.0 - (rv - state.rLo) / rSpan, 0.0, 1.35);
                    const keel::f64 ang = zeroDeg * kDegToRad + dir * midRad;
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
                        best.pointIndex = keel::as<keel::u64>(b);
                        best.exactX = midDeg;
                        best.exactY = rv;
                        best.hasZ = false;
                        best.hasC = false;
                        best.rightYAxis = false;
                        best.seriesColor = binCol;
                        best.seriesLabel = keel::String::from(sd.label.empty() ? keel::StringRef("Bin") : sd.label);
                    }

                    if (cursorInDisc && rv > 0.0 && cursorR <= rv) {
                        const keel::f64 wLo = wrapRad2Pi(keel::min(e0, e1));
                        const keel::f64 wSpan = keel::abs(e1 - e0);
                        const keel::f64 dAng = wrapRad2Pi(cursorRad - wLo);
                        if (dAng <= wSpan || wSpan >= kTwoPi - 1e-9) {
                            histFallback.found = true;
                            histFallback.axesNodeId = ax.nodeId;
                            histFallback.seriesNodeId = sd.nodeId;
                            histFallback.pointIndex = keel::as<keel::u64>(b);
                            histFallback.exactX = midDeg;
                            histFallback.exactY = rv;
                            histFallback.hasZ = false;
                            histFallback.hasC = false;
                            histFallback.rightYAxis = false;
                            histFallback.seriesColor = binCol;
                            histFallback.seriesLabel = keel::String::from(sd.label.empty() ? keel::StringRef("Bin") : sd.label);
                        }
                    }
                }
                continue;
            }

            const keel::usize n = keel::min(sd.x.size(), sd.y.size());
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 theta = sd.x[i];
                const keel::f64 rho = sd.y[i];
                if (!keel::is_finite(theta) || !keel::is_finite(rho)) continue;
                if (rho < state.rLo || rho > state.rHi * 1.02) continue;
                keel::f64 rn = keel::clamp((rho - state.rLo) / rSpan, 0.0, 1.35);
                if (ax.yReverse) {
                    rn = keel::clamp(1.0 - (rho - state.rLo) / rSpan, 0.0, 1.35);
                }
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
                    best.hasC = (sd.cdataCols == 1u && i < sd.cdata.size() && keel::is_finite(sd.cdata[i]));
                    best.exactC = best.hasC ? sd.cdata[i] : 0.0;
                    best.rightYAxis = false;
                    if (sd.cdataCols == 1u && i < sd.cdata.size() && !ax.colormapLut.empty() && keel::is_finite(sd.cdata[i])) {
                        best.seriesColor = SampleColormapLut(ax.colormapLut, sd.cdata[i], clo, chi, 255u);
                    } else if (sd.cdataCols == 3u && (i * 3u + 2u) < sd.cdata.size()) {
                        const keel::u8 r8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(sd.cdata[i * 3u + 0u] * 255.0), keel::i64(0), keel::i64(255)));
                        const keel::u8 g8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(sd.cdata[i * 3u + 1u] * 255.0), keel::i64(0), keel::i64(255)));
                        const keel::u8 b8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(sd.cdata[i * 3u + 2u] * 255.0), keel::i64(0), keel::i64(255)));
                        best.seriesColor = Color(r8, g8, b8, 255u);
                    } else if (sd.kind == ChartKind::Scatter && sd.markerFaceMode == ColorMode::Fixed) {
                        best.seriesColor = sd.markerFaceColor;
                    } else {
                        best.seriesColor = sd.color;
                    }
                    best.seriesLabel = keel::String::from(sd.label);
                }
            }
        }
        if (best.found) return best;
        return histFallback;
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
                const keel::f64 imgCLo = ax.cLo;
                const keel::f64 imgCHi = (ax.cHi > ax.cLo) ? ax.cHi : ((sd.cMax > sd.cMin) ? sd.cMax : (imgCLo + 1.0));
                imageFallback.rightYAxis = rightY;
                imageFallback.seriesColor = (imageFallback.hasC && !ax.colormapLut.empty())
                    ? SampleColormapLut(ax.colormapLut, imageFallback.exactC, imgCLo, imgCHi, 255u)
                    : sd.color;
                imageFallback.seriesLabel = keel::String::from(sd.label.empty() ? keel::StringRef("Image") : sd.label);
            }
            continue;
        }

        if (sd.kind == ChartKind::Surface && !sd.is3D) {
            const keel::usize rows = keel::as<keel::usize>(sd.gridRows);
            const keel::usize cols = keel::as<keel::usize>(sd.gridCols);
            const bool hasZ = (sd.z.size() >= rows * cols);
            const bool hasFullC = (sd.cdata.size() >= rows * cols);
            if (rows >= 2u && cols >= 2u && (hasZ || hasFullC)) {
                auto mapNormAxisHit = [](keel::f64 val, keel::f64 lo, keel::f64 hi, bool isLog) noexcept -> keel::f64 {
                    if (isLog) {
                        if (!(val > 0.0) || !(lo > 0.0) || !(hi > lo)) return keel::kNaN;
                        return (keel::log10(val) - keel::log10(lo)) / (keel::log10(hi) - keel::log10(lo));
                    }
                    return (hi > lo) ? ((val - lo) / (hi - lo)) : 0.0;
                };
                const keel::f64 qx = TickEngine::ScreenToDataX(cursorPx.x, state.xLo, state.xHi, ax.xLog, ax.xReverse, plotRect);
                const keel::f64 qy = TickEngine::ScreenToDataY(cursorPx.y, yLo, yHi, yLog, yRev, plotRect);
                const keel::f64 qnx = mapNormAxisHit(qx, state.xLo, state.xHi, ax.xLog);
                const keel::f64 qny = mapNormAxisHit(qy, yLo, yHi, yLog);
                if (!keel::is_finite(qnx) || !keel::is_finite(qny)) continue;
                auto surfX = [&](keel::usize r, keel::usize c) noexcept -> keel::f64 {
                    if (rows >= 2u && sd.x.size() >= rows * cols) return sd.x[r * cols + c];
                    if (c < sd.x.size()) return sd.x[c];
                    return keel::as<keel::f64>(c + 1u);
                };
                auto surfY = [&](keel::usize r, keel::usize c) noexcept -> keel::f64 {
                    if (rows >= 2u && sd.y.size() >= rows * cols) return sd.y[r * cols + c];
                    if (r < sd.y.size()) return sd.y[r];
                    return keel::as<keel::f64>(r + 1u);
                };
                auto surfC = [&](keel::usize r, keel::usize c) noexcept -> keel::f64 {
                    const keel::usize idx = r * cols + c;
                    if (!sd.cdata.empty() && idx < sd.cdata.size()) return sd.cdata[idx];
                    return hasZ ? sd.z[idx] : 0.0;
                };
                auto pointInTri = [](
                    keel::f64 px, keel::f64 py,
                    keel::f64 x0, keel::f64 y0,
                    keel::f64 x1, keel::f64 y1,
                    keel::f64 x2, keel::f64 y2,
                    keel::f64& w0, keel::f64& w1, keel::f64& w2
                ) noexcept -> bool {
                    const keel::f64 denom = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
                    if (keel::abs(denom) <= 1e-18) return false;
                    w0 = ((y1 - y2) * (px - x2) + (x2 - x1) * (py - y2)) / denom;
                    w1 = ((y2 - y0) * (px - x2) + (x0 - x2) * (py - y2)) / denom;
                    w2 = 1.0 - w0 - w1;
                    constexpr keel::f64 kEps = -1e-9;
                    return w0 >= kEps && w1 >= kEps && w2 >= kEps;
                };

                const bool isInterp = (sd.faceMode == ColorMode::Interp);
                auto testCell = [&](keel::usize r, keel::usize c) noexcept -> bool {
                    const keel::f64 x00 = surfX(r, c), y00 = surfY(r, c), z00 = hasZ ? sd.z[r * cols + c] : 0.0;
                    const keel::f64 x01 = surfX(r, c + 1u), y01 = surfY(r, c + 1u), z01 = hasZ ? sd.z[r * cols + (c + 1u)] : 0.0;
                    const keel::f64 x11 = surfX(r + 1u, c + 1u), y11 = surfY(r + 1u, c + 1u), z11 = hasZ ? sd.z[(r + 1u) * cols + (c + 1u)] : 0.0;
                    const keel::f64 x10 = surfX(r + 1u, c), y10 = surfY(r + 1u, c), z10 = hasZ ? sd.z[(r + 1u) * cols + c] : 0.0;
                    if (!keel::is_finite(x00) || !keel::is_finite(y00) || !keel::is_finite(z00) ||
                        !keel::is_finite(x01) || !keel::is_finite(y01) || !keel::is_finite(z01) ||
                        !keel::is_finite(x11) || !keel::is_finite(y11) || !keel::is_finite(z11) ||
                        !keel::is_finite(x10) || !keel::is_finite(y10) || !keel::is_finite(z10)) {
                        return false;
                    }
                    const keel::f64 nx00 = mapNormAxisHit(x00, state.xLo, state.xHi, ax.xLog);
                    const keel::f64 ny00 = mapNormAxisHit(y00, yLo, yHi, yLog);
                    const keel::f64 nx01 = mapNormAxisHit(x01, state.xLo, state.xHi, ax.xLog);
                    const keel::f64 ny01 = mapNormAxisHit(y01, yLo, yHi, yLog);
                    const keel::f64 nx11 = mapNormAxisHit(x11, state.xLo, state.xHi, ax.xLog);
                    const keel::f64 ny11 = mapNormAxisHit(y11, yLo, yHi, yLog);
                    const keel::f64 nx10 = mapNormAxisHit(x10, state.xLo, state.xHi, ax.xLog);
                    const keel::f64 ny10 = mapNormAxisHit(y10, yLo, yHi, yLog);
                    if (!keel::is_finite(nx00) || !keel::is_finite(ny00) ||
                        !keel::is_finite(nx01) || !keel::is_finite(ny01) ||
                        !keel::is_finite(nx11) || !keel::is_finite(ny11) ||
                        !keel::is_finite(nx10) || !keel::is_finite(ny10)) {
                        return false;
                    }
                    const keel::f64 minNX = keel::min(keel::min(nx00, nx01), keel::min(nx11, nx10));
                    const keel::f64 maxNX = keel::max(keel::max(nx00, nx01), keel::max(nx11, nx10));
                    if (qnx < minNX || qnx > maxNX) return false;
                    const keel::f64 minNY = keel::min(keel::min(ny00, ny01), keel::min(ny11, ny10));
                    const keel::f64 maxNY = keel::max(keel::max(ny00, ny01), keel::max(ny11, ny10));
                    if (qny < minNY || qny > maxNY) return false;

                    const keel::f64 c00 = surfC(r, c);
                    const keel::f64 c01 = surfC(r, c + 1u);
                    const keel::f64 c11 = surfC(r + 1u, c + 1u);
                    const keel::f64 c10 = surfC(r + 1u, c);
                    if (isInterp) {
                        if (!keel::is_finite(c00) || !keel::is_finite(c01) ||
                            !keel::is_finite(c11) || !keel::is_finite(c10)) {
                            return false;
                        }
                    } else if (!keel::is_finite(c00) && sd.faceMode != ColorMode::Fixed) {
                        return false;
                    }

                    keel::f64 w0 = 0.0, w1 = 0.0, w2 = 0.0;
                    keel::f64 hitC = c00;
                    bool inCell = false;
                    if (pointInTri(qnx, qny, nx00, ny00, nx01, ny01, nx11, ny11, w0, w1, w2)) {
                        inCell = true;
                        if (isInterp) hitC = w0 * c00 + w1 * c01 + w2 * c11;
                    } else if (pointInTri(qnx, qny, nx00, ny00, nx11, ny11, nx10, ny10, w0, w1, w2)) {
                        inCell = true;
                        if (isInterp) hitC = w0 * c00 + w1 * c11 + w2 * c10;
                    }
                    if (!inCell) return false;

                    const keel::usize cornerR[4] = {r, r, r + 1u, r + 1u};
                    const keel::usize cornerC[4] = {c, c + 1u, c + 1u, c};
                    const keel::f64 cornerNX[4] = {nx00, nx01, nx11, nx10};
                    const keel::f64 cornerNY[4] = {ny00, ny01, ny11, ny10};
                    keel::usize nearI = 0u;
                    keel::f64 nearD2 = (qnx - cornerNX[0]) * (qnx - cornerNX[0]) + (qny - cornerNY[0]) * (qny - cornerNY[0]);
                    for (keel::usize k = 1u; k < 4u; ++k) {
                        const keel::f64 d2 = (qnx - cornerNX[k]) * (qnx - cornerNX[k]) + (qny - cornerNY[k]) * (qny - cornerNY[k]);
                        if (d2 < nearD2) {
                            nearD2 = d2;
                            nearI = k;
                        }
                    }

                    imageFallback.found = true;
                    imageFallback.axesNodeId = ax.nodeId;
                    imageFallback.seriesNodeId = sd.nodeId;
                    imageFallback.pointIndex = keel::as<keel::u64>(cornerR[nearI] * cols + cornerC[nearI]);
                    imageFallback.exactX = qx;
                    imageFallback.exactY = qy;
                    imageFallback.hasZ = false;
                    imageFallback.hasC = (sd.faceMode != ColorMode::Fixed) && keel::is_finite(hitC);
                    imageFallback.exactC = imageFallback.hasC ? hitC : 0.0;
                    imageFallback.rightYAxis = rightY;
                    if (sd.faceMode == ColorMode::Fixed) {
                        imageFallback.seriesColor = sd.faceColor;
                    } else if (imageFallback.hasC && !ax.colormapLut.empty()) {
                        const keel::f64 surfCLo = ax.cLo;
                        const keel::f64 surfCHi = (ax.cHi > ax.cLo) ? ax.cHi : ((sd.cMax > sd.cMin) ? sd.cMax : (surfCLo + 1.0));
                        imageFallback.seriesColor = SampleColormapLut(ax.colormapLut, hitC, surfCLo, surfCHi, 255u);
                    } else {
                        imageFallback.seriesColor = sd.color;
                    }
                    imageFallback.seriesLabel = keel::String::from(sd.label.empty() ? keel::StringRef("Surface") : sd.label);
                    return true;
                };

                bool hitFound = false;
                bool skipFullScan = false;
                if (rows >= 8u && cols >= 8u) {
                    const keel::f64 x0 = surfX(0u, 0u);
                    const keel::f64 xN = surfX(0u, cols - 1u);
                    const keel::f64 y0 = surfY(0u, 0u);
                    const keel::f64 yN = surfY(rows - 1u, 0u);
                    if (keel::is_finite(x0) && keel::is_finite(xN) && keel::is_finite(y0) && keel::is_finite(yN)) {
                        const bool xAsc = (xN >= x0);
                        const bool yAsc = (yN >= y0);
                        auto binSearchAxis = [](keel::usize count, keel::f64 target, bool asc, auto&& sample) noexcept -> keel::usize {
                            keel::usize lo = 0u;
                            keel::usize hi = count - 1u;
                            while (lo < hi) {
                                const keel::usize mid = lo + (hi - lo) / 2u;
                                const keel::f64 v = sample(mid);
                                if (asc ? (v < target) : (v > target)) lo = mid + 1u;
                                else hi = mid;
                            }
                            return lo;
                        };
                        const keel::usize cCand = binSearchAxis(cols, qx, xAsc, [&](keel::usize c) noexcept { return surfX(0u, c); });
                        const keel::usize rCand = binSearchAxis(rows, qy, yAsc, [&](keel::usize r) noexcept { return surfY(r, 0u); });
                        const keel::usize rLo = (rCand > 0u) ? (rCand - 1u) : 0u;
                        const keel::usize rHi = keel::min(rows - 2u, rCand + 1u);
                        const keel::usize cLo = (cCand > 0u) ? (cCand - 1u) : 0u;
                        const keel::usize cHi = keel::min(cols - 2u, cCand + 1u);
                        for (keel::usize r = rLo; r <= rHi && !hitFound; ++r) {
                            for (keel::usize c = cLo; c <= cHi; ++c) {
                                if (testCell(r, c)) {
                                    hitFound = true;
                                    break;
                                }
                            }
                        }
                        if (!hitFound && sd.x.size() < rows * cols && sd.y.size() < rows * cols) {
                            bool monoX = true;
                            for (keel::usize c = 1u; c < cols; ++c) {
                                const keel::f64 a = surfX(0u, c - 1u);
                                const keel::f64 b = surfX(0u, c);
                                if (!keel::is_finite(a) || !keel::is_finite(b) || (xAsc ? (b < a) : (b > a))) {
                                    monoX = false;
                                    break;
                                }
                            }
                            bool monoY = true;
                            if (monoX) {
                                for (keel::usize r = 1u; r < rows; ++r) {
                                    const keel::f64 a = surfY(r - 1u, 0u);
                                    const keel::f64 b = surfY(r, 0u);
                                    if (!keel::is_finite(a) || !keel::is_finite(b) || (yAsc ? (b < a) : (b > a))) {
                                        monoY = false;
                                        break;
                                    }
                                }
                            }
                            skipFullScan = monoX && monoY;
                        }
                    }
                }
                if (!hitFound && !skipFullScan) {
                    for (keel::usize r = 0u; r + 1u < rows && !hitFound; ++r) {
                        for (keel::usize c = 0u; c + 1u < cols; ++c) {
                            if (testCell(r, c)) {
                                hitFound = true;
                                break;
                            }
                        }
                    }
                }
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
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
        if (!ax.xLog && !yLog && (state.xHi > state.xLo) && (yHi > yLo) && n >= 16u) {
            bool improved = false;
            keel::usize bestIdx = 0u;
            detail::FindNearestCartesianPointLinearF64Hwy(
                sd.x.data(), sd.y.data(), n,
                state.xLo, 1.0 / (state.xHi - state.xLo),
                yLo, 1.0 / (yHi - yLo),
                ax.xReverse, yRev,
                plotRect.x, plotRect.y, plotRect.w, plotRect.h,
                cursorPx.x, cursorPx.y,
                bestDistSq, improved, bestIdx
            );
            if (improved) {
                best.found = true;
                best.axesNodeId = ax.nodeId;
                best.seriesNodeId = sd.nodeId;
                best.pointIndex = keel::as<keel::u64>(bestIdx);
                best.exactX = sd.x[bestIdx];
                best.exactY = sd.y[bestIdx];
                best.hasZ = (bestIdx < sd.z.size() && keel::is_finite(sd.z[bestIdx]));
                if (best.hasZ) best.exactZ = sd.z[bestIdx];
                best.hasC = (bestIdx < sd.cdata.size() && sd.cdataCols <= 1u && keel::is_finite(sd.cdata[bestIdx]));
                if (best.hasC) best.exactC = sd.cdata[bestIdx];
                best.rightYAxis = rightY;
                best.seriesColor = sd.color;
                best.seriesLabel = keel::String::from(sd.label);
            }
            continue;
        }
#endif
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

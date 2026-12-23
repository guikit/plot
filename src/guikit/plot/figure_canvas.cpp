#include "guikit/plot/figure_canvas.hpp"

#include "guikit/backend/system_dialogs.hpp"
#include "guikit/display/canvas_widget.hpp"
#include "guikit/graphics/draw_list.hpp"
#include "guikit/overlays/context_menu.hpp"
#include "guikit/plot/axes_layout.hpp"
#include "guikit/plot/figure_exporter.hpp"
#include "guikit/plot/figure_painter.hpp"
#include "guikit/plot/hit_tester.hpp"
#include "guikit/plot/polar_renderer.hpp"
#include "guikit/plot/scene_finalizer.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "guikit/style/style_painter.hpp"
#include "guikit/surfaces/box.hpp"
#include "keel/algo.h"
#include "keel/arena.h"
#include "keel/format.h"
#include "keel/hash.h"
#include "keel/math.h"
#include "keel/memory.h"

namespace guikit::plot {

namespace {

void DrawDataTipCallout(
    ICanvas& canvas,
    const UiTheme& theme,
    const PlotDataTip& tip,
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    const ResolvedAxesBox& box,
    Rect canvasBounds,
    bool isPinned
) {
    if (ax.is3D) return;
    Vec2 pt{};
    keel::f64 dispDeg = tip.x;
    if (ax.polar) {
        pt = PolarRenderer::PolarToScreen(ax, st, box.plotRect, box.showTickLabels, keel::deg_to_rad(tip.x), tip.y);
        while (dispDeg < 0.0) dispDeg += 360.0;
        while (dispDeg >= 360.0) dispDeg -= 360.0;
    } else {
        const keel::f64 yLo = tip.rightY ? st.y2Lo : st.yLo;
        const keel::f64 yHi = tip.rightY ? st.y2Hi : st.yHi;
        const bool yLog = tip.rightY ? ax.y2Log : ax.yLog;
        const bool yRev = tip.rightY ? false : ax.yReverse;
        pt = Vec2(
            TickEngine::DataToScreenX(tip.x, st.xLo, st.xHi, ax.xLog, ax.xReverse, box.plotRect),
            TickEngine::DataToScreenY(tip.y, yLo, yHi, yLog, yRev, box.plotRect)
        );
    }
    if (!box.plotRect.Contains(pt)) return;

    const Color accent = tip.color;
    const Color dotRing = Color::BestTextColor(accent).WithAlpha(245u);
    canvas.DrawRoundRect(Rect(pt.x - 4.5f, pt.y - 4.5f, 9.0f, 9.0f), 4.5f, accent, dotRing, 1.5f);

    const keel::String line1 = ax.polar
        ? (tip.label.empty()
            ? keel::format("Theta: {}\xC2\xB0", TickEngine::FormatValueCompact(dispDeg))
            : keel::format("{}  [#{}]", tip.label, tip.pointIndex + 1u))
        : (tip.label.empty()
            ? keel::format("X: {}", TickEngine::FormatValueCompact(tip.x))
            : keel::format("{}  [#{}]", tip.label, tip.pointIndex + 1u));
    const keel::String line2 = ax.polar
        ? (tip.label.empty()
            ? keel::format("R: {}", TickEngine::FormatValueCompact(tip.y))
            : keel::format("Theta: {}\xC2\xB0   R: {}", TickEngine::FormatValueCompact(dispDeg), TickEngine::FormatValueCompact(tip.y)))
        : (tip.label.empty()
            ? keel::format("Y: {}", TickEngine::FormatValueCompact(tip.y))
            : keel::format("X: {}   Y: {}", TickEngine::FormatValueCompact(tip.x), TickEngine::FormatValueCompact(tip.y)));
    const keel::String line3 = tip.hasC
        ? keel::format("Val: {}", TickEngine::FormatValueCompact(tip.c))
        : (tip.hasZ ? keel::format("Z: {}", TickEngine::FormatValueCompact(tip.z)) : keel::String{});

    const keel::f32 fs = 10.5f;
    const keel::f32 w1 = canvas.MeasureTextStyled(line1.as_ref(), fs, FontStyle::Monospace).x;
    const keel::f32 w2 = canvas.MeasureTextStyled(line2.as_ref(), fs, FontStyle::Monospace).x;
    const keel::f32 w3 = line3.empty() ? 0.0f : canvas.MeasureTextStyled(line3.as_ref(), fs, FontStyle::Monospace).x;
    const keel::f32 cardW = keel::max(108.0f, keel::max(w1, keel::max(w2, w3)) + 18.0f);
    const keel::f32 nRows = line3.empty() ? 2.0f : 3.0f;
    const keel::f32 cardH = nRows * 15.0f + 10.0f;

    keel::f32 cx = pt.x + 10.0f;
    keel::f32 cy = pt.y - cardH - 8.0f;
    if (cx + cardW > canvasBounds.Right() - 6.0f) cx = pt.x - cardW - 10.0f;
    if (cy < canvasBounds.y + 6.0f) cy = pt.y + 10.0f;

    const Rect cardR(keel::round(cx), keel::round(cy), keel::round(cardW), keel::round(cardH));
    const Color cardBg = theme.palette.surfaceElevated.WithAlpha(isPinned ? 246u : 232u);
    const Color cardStroke = theme.EnsureReadableAccent(accent, cardBg, 2.5f);
    const Color textHi = theme.palette.textPrimary;
    const Color textLo = theme.palette.textSecondary;
    const keel::f32 cardRadius = theme.GetRadius(UiSize::Sm);
    canvas.DrawRoundRect(cardR, cardRadius, cardBg, cardStroke, isPinned ? 1.5f : 1.0f);
    canvas.DrawTextBoxStyled(line1.as_ref(), Rect(cardR.x + 8.0f, cardR.y + 4.0f, cardR.w - 14.0f, 15.0f), fs, textHi, FontStyle::Monospace, 0.0f, 0.5f);
    canvas.DrawTextBoxStyled(line2.as_ref(), Rect(cardR.x + 8.0f, cardR.y + 19.0f, cardR.w - 14.0f, 15.0f), fs, textLo, FontStyle::Monospace, 0.0f, 0.5f);
    if (!line3.empty()) {
        canvas.DrawTextBoxStyled(line3.as_ref(), Rect(cardR.x + 8.0f, cardR.y + 34.0f, cardR.w - 14.0f, 15.0f), fs, textLo, FontStyle::Monospace, 0.0f, 0.5f);
    }
}

[[nodiscard]] keel::u64 ComputeSceneCacheHash(
    const FigureSceneView& fig,
    keel::ArrayRef<AxesInteractiveState> states,
    Rect bounds,
    keel::i32 focusedAxesId,
    keel::f32 scale
) noexcept {
    keel::Fnv1aHasher h;
    h.add_int(fig.figNodeId);
    h.add_int(fig.sceneGeneration);
    h.add_int(focusedAxesId);
    h.add_int(fig.superTitleVisible ? 1 : 0);
    h.add_bytes(fig.superTitle.data(), fig.superTitle.size());
    h.add_int(keel::round_i64(keel::as<keel::f64>(fig.superTitleFontSize) * 100.0));
    h.add_int(fig.superTitleBold ? 1 : 0);
    h.add_int(keel::to_underlying(fig.canvasTheme));
    h.add_int(keel::to_underlying(fig.seriesPalette));
    h.add_int(fig.hasCustomSeriesPalette ? 1 : 0);
    h.add_int(fig.bgColor.r); h.add_int(fig.bgColor.g); h.add_int(fig.bgColor.b);
    h.add_int(keel::round_i64(bounds.w));
    h.add_int(keel::round_i64(bounds.h));
    h.add_int(keel::round_i64(keel::as<keel::f64>(scale) * 100.0));
    h.add_int(fig.axes.size());
    for (keel::usize a = 0u; a < fig.axes.size(); ++a) {
        const AxesSceneView& ax = fig.axes[a];
        h.add_int(ax.nodeId);
        h.add_int(ax.visible ? 1 : 0);
        h.add_int(ax.boxOn ? 1 : 0);
        h.add_int(ax.xGrid ? 1 : 0);
        h.add_int(ax.yGrid ? 1 : 0);
        h.add_int(ax.zGrid ? 1 : 0);
        h.add_int(ax.gridMinor ? 1 : 0);
        h.add_int(ax.xMinorGrid ? 1 : 0);
        h.add_int(ax.yMinorGrid ? 1 : 0);
        h.add_int(ax.zMinorGrid ? 1 : 0);
        h.add_int(keel::to_underlying(ax.gridLineStyle));
        h.add_int(keel::round_i64(keel::as<keel::f64>(ax.gridAlpha) * 1000.0));
        h.add_int(keel::to_underlying(ax.aspectPreset));
        h.add_int(ax.tightLimits ? 1 : 0);
        h.add_int(ax.titleVisible ? 1 : 0);
        h.add_int(ax.xLabelVisible ? 1 : 0);
        h.add_int(ax.yLabelVisible ? 1 : 0);
        h.add_int(ax.y2LabelVisible ? 1 : 0);
        h.add_int(ax.zLabelVisible ? 1 : 0);
        h.add_int(ax.cellLabelVisible ? 1 : 0);
        h.add_int(ax.colormapReversed ? 1 : 0);
        h.add_int(ax.legendVisible ? 1 : 0);
        h.add_int(ax.legendBoxOn ? 1 : 0);
        h.add_bytes(ax.legendLocation.data(), ax.legendLocation.size());
        h.add_int(ax.colorbarVisible ? 1 : 0);
        h.add_bytes(ax.colorbarLocation.data(), ax.colorbarLocation.size());
        h.add_int(ax.thetaClockwise ? 1 : 0);
        h.add_bytes(ax.thetaZeroLoc.data(), ax.thetaZeroLoc.size());
        h.add_int(ax.xReverse ? 1 : 0);
        h.add_int(ax.yReverse ? 1 : 0);
        h.add_int(ax.zReverse ? 1 : 0);
        h.add_int(ax.xLog ? 1 : 0);
        h.add_int(ax.yLog ? 1 : 0);
        h.add_int(ax.y2Log ? 1 : 0);
        h.add_int(ax.zLog ? 1 : 0);
        h.add_int(ax.hasDataAspect ? 1 : 0);
        if (ax.hasDataAspect) {
            h.add_bytes(&ax.darX, sizeof(keel::f64));
            h.add_bytes(&ax.darY, sizeof(keel::f64));
        }
        h.add_int(ax.hasPba ? 1 : 0);
        if (ax.hasPba) {
            h.add_bytes(&ax.pbaX, sizeof(keel::f64));
            h.add_bytes(&ax.pbaY, sizeof(keel::f64));
        }
        h.add_bytes(&ax.posLeft, sizeof(keel::f64));
        h.add_bytes(&ax.posBottom, sizeof(keel::f64));
        h.add_bytes(&ax.posWidth, sizeof(keel::f64));
        h.add_bytes(&ax.posHeight, sizeof(keel::f64));
        h.add_int(ax.posIsOuterSlot ? 1 : 0);
        h.add_int(keel::round_i64(keel::as<keel::f64>(ax.fontSize) * 100.0));
        h.add_int(ax.fontBold ? 1 : 0);
        h.add_int(ax.fontItalic ? 1 : 0);
        h.add_int(keel::round_i64(keel::as<keel::f64>(ax.xTickRot) * 10.0));
        h.add_int(keel::round_i64(keel::as<keel::f64>(ax.yTickRot) * 10.0));
        h.add_int(ax.yyEnabled ? 1 : 0);
        h.add_bytes(&ax.cLo, sizeof(keel::f64));
        h.add_bytes(&ax.cHi, sizeof(keel::f64));
        h.add_bytes(ax.title.data(), ax.title.size());
        h.add_bytes(ax.subtitle.data(), ax.subtitle.size());
        h.add_bytes(ax.xLabel.data(), ax.xLabel.size());
        h.add_bytes(ax.yLabel.data(), ax.yLabel.size());
        h.add_bytes(ax.yLabel2.data(), ax.yLabel2.size());
        h.add_bytes(ax.zLabel.data(), ax.zLabel.size());
        h.add_bytes(ax.colorbarLabel.data(), ax.colorbarLabel.size());
        h.add_int(ax.legendEntries.size());
        h.add_bytes(ax.colormapName.data(), ax.colormapName.size());
        h.add_int(ax.colormapLut.size());
        if (!ax.colormapLut.empty()) {
            const Color c0 = ax.colormapLut[0u];
            const Color c1 = ax.colormapLut[ax.colormapLut.size() - 1u];
            h.add_int(c0.r); h.add_int(c0.g); h.add_int(c0.b);
            h.add_int(c1.r); h.add_int(c1.g); h.add_int(c1.b);
        }
        h.add_int(ax.series.size());
        for (keel::usize s = 0u; s < ax.series.size(); ++s) {
            const SeriesSceneView& sd = ax.series[s];
            h.add_int(keel::to_underlying(sd.kind));
            h.add_int(sd.visible ? 1 : 0);
            h.add_int(sd.color.r); h.add_int(sd.color.g); h.add_int(sd.color.b);
            h.add_int(keel::to_underlying(sd.lineStyle));
            h.add_int(keel::round_i64(keel::as<keel::f64>(sd.lineWidth) * 100.0));
            h.add_bytes(sd.marker.data(), sd.marker.size());
            h.add_int(keel::round_i64(keel::as<keel::f64>(sd.markerSize) * 100.0));
            h.add_int(keel::to_underlying(sd.faceMode));
            h.add_int(sd.faceColor.r); h.add_int(sd.faceColor.g); h.add_int(sd.faceColor.b);
            h.add_int(keel::round_i64(keel::as<keel::f64>(sd.faceAlpha) * 1000.0));
            h.add_int(keel::to_underlying(sd.edgeMode));
            h.add_int(sd.edgeColor.r); h.add_int(sd.edgeColor.g); h.add_int(sd.edgeColor.b);
            h.add_int(keel::to_underlying(sd.markerFaceMode));
            h.add_int(sd.markerFaceColor.r); h.add_int(sd.markerFaceColor.g); h.add_int(sd.markerFaceColor.b);
            h.add_int(keel::to_underlying(sd.markerEdgeMode));
            h.add_int(sd.markerEdgeColor.r); h.add_int(sd.markerEdgeColor.g); h.add_int(sd.markerEdgeColor.b);
            h.add_int(sd.x.size());
            h.add_int(sd.y.size());
            h.add_int(sd.cdata.size());
            if (sd.kind == ChartKind::Text) {
                h.add_bytes(sd.label.data(), sd.label.size());
                h.add_int(sd.halign);
                h.add_int(sd.valign);
                h.add_int(sd.textClip ? 1 : 0);
                h.add_int(sd.textBox ? 1 : 0);
                h.add_int(keel::round_i64(keel::as<keel::f64>(sd.textMargin) * 100.0));
                h.add_int(keel::round_i64(keel::as<keel::f64>(sd.textRotation) * 10.0));
                h.add_int(keel::round_i64(keel::as<keel::f64>(sd.fontSize) * 100.0));
                h.add_int(sd.fontBold ? 1 : 0);
                h.add_int(sd.fontItalic ? 1 : 0);
            }
        }
    }
    for (keel::usize i = 0u; i < states.size(); ++i) {
        const AxesInteractiveState& s = states[i];
        h.add_int(s.axesNodeId);
        h.add_int(s.hiddenSeriesIds.size());
        h.add_bytes(&s.xLo, sizeof(keel::f64));
        h.add_bytes(&s.xHi, sizeof(keel::f64));
        h.add_bytes(&s.yLo, sizeof(keel::f64));
        h.add_bytes(&s.yHi, sizeof(keel::f64));
        h.add_bytes(&s.y2Lo, sizeof(keel::f64));
        h.add_bytes(&s.y2Hi, sizeof(keel::f64));
        h.add_bytes(&s.zLo, sizeof(keel::f64));
        h.add_bytes(&s.zHi, sizeof(keel::f64));
        h.add_bytes(&s.rLo, sizeof(keel::f64));
        h.add_bytes(&s.rHi, sizeof(keel::f64));
        h.add_bytes(&s.viewAz, sizeof(keel::f64));
        h.add_bytes(&s.viewEl, sizeof(keel::f64));
        h.add_bytes(&s.zoom3D, sizeof(keel::f64));
        h.add_bytes(&s.pan3DX, sizeof(keel::f64));
        h.add_bytes(&s.pan3DY, sizeof(keel::f64));
        h.add_int(s.hasGridOverride ? 1 : 0);
        h.add_int(s.overrideMajorGrid ? 1 : 0);
        h.add_int(s.overrideMinorGrid ? 1 : 0);
        h.add_int(s.hasLegendOverride ? 1 : 0);
        h.add_int(s.overrideLegendVisible ? 1 : 0);
        h.add_int(s.hasColorbarOverride ? 1 : 0);
        h.add_int(s.overrideColorbarVisible ? 1 : 0);
        h.add_bytes(s.colormapOverride.data(), s.colormapOverride.size());
    }
    return h.state;
}

} // namespace

void FigureCanvas::Reset() noexcept {
    m_lastFigNodeId = -1;
    m_lastSceneGen = 0u;
    m_activeAxesId = -1;
    m_tool = PlotTool::Pan;
    m_userSelectedTool = false;
    m_axesStates.clear();
    m_layoutBoxes.clear();
    m_pinnedTips.clear();
    m_pendingPinReplaceLast = false;
    m_hasFinalizedScene = false;
    m_finalizedSceneKey = 0u;
    m_lastNotifiedViewportW = 0u;
    m_lastNotifiedViewportH = 0u;
    m_hasHoverReadout = false;
    m_hoveredSubplotId = -1;
    m_hasHoverTip = false;
    m_dragMode = DragMode::None;
    m_dragMoved = false;
    m_wheelLodPending = false;
    m_baseCache.Invalidate();
    m_surfaceCache.Clear();
}

AxesInteractiveState* FigureCanvas::FindOrCreateAxesState(const AxesSceneView& ax) {
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        if (m_axesStates[i].axesNodeId == ax.nodeId) {
            return &m_axesStates[i];
        }
    }
    AxesInteractiveState st;
    st.axesNodeId = ax.nodeId;
    st.ReconcileRawStyleChanges(ax);
    st.SyncFromSceneIfIdle(ax);
    m_axesStates.push_back(keel::move(st));
    return &m_axesStates.back();
}

const AxesInteractiveState* FigureCanvas::FindAxesState(keel::i32 axesId) const noexcept {
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        if (m_axesStates[i].axesNodeId == axesId) return &m_axesStates[i];
    }
    return nullptr;
}

const AxesSceneView* FigureCanvas::FindAxes(const FigureSceneView& scene, keel::i32 axesId) const noexcept {
    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        if (scene.axes[i].nodeId == axesId) return &scene.axes[i];
    }
    return nullptr;
}

void FigureCanvas::SyncStatesFromScene(const FigureSceneView& scene) {
    if (scene.figNodeId != m_lastFigNodeId) {
        m_lastFigNodeId = scene.figNodeId;
        m_lastSceneGen = scene.sceneGeneration;
        m_axesStates.clear();
        m_pinnedTips.clear();
        m_pendingPinReplaceLast = false;
        m_hasFinalizedScene = false;
        m_finalizedSceneKey = 0u;
        m_lastNotifiedViewportW = 0u;
        m_lastNotifiedViewportH = 0u;
        m_hasHoverTip = false;
        m_hoveredSubplotId = -1;
        m_dragMoved = false;
        m_activeAxesId = scene.currentAxesId;
        m_baseCache.Invalidate();
    } else if (scene.sceneGeneration != m_lastSceneGen) {
        m_lastSceneGen = scene.sceneGeneration;
        m_baseCache.Invalidate();
    }

    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        AxesInteractiveState* st = FindOrCreateAxesState(scene.axes[i]);
        if (m_dragMode == DragMode::None && !m_wheelLodPending) {
            st->SyncFromSceneIfIdle(scene.axes[i]);
        }
    }

    // Prune closed axes
    keel::usize idx = 0u;
    while (idx < m_axesStates.size()) {
        bool alive = false;
        for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
            if (scene.axes[i].nodeId == m_axesStates[idx].axesNodeId) {
                alive = true;
                break;
            }
        }
        if (!alive) {
            m_axesStates.swap_remove(idx);
        } else {
            ++idx;
        }
    }

    if (m_activeAxesId < 0 || FindAxes(scene, m_activeAxesId) == nullptr) {
        m_activeAxesId = (scene.currentAxesId >= 0)
            ? scene.currentAxesId
            : (scene.axes.empty() ? -1 : scene.axes[0u].nodeId);
    }
}

void FigureCanvas::PropagateLinkedAxes(const FigureSceneView& scene, const AxesSceneView& srcAx, const AxesInteractiveState& srcSt) {
    if (srcAx.linkGroupId < 0 || (!srcAx.linkX && !srcAx.linkY)) return;
    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        const AxesSceneView& other = scene.axes[i];
        if (other.nodeId == srcAx.nodeId || other.linkGroupId != srcAx.linkGroupId) continue;
        AxesInteractiveState* ost = FindOrCreateAxesState(other);
        if (srcAx.linkX && other.linkX) {
            ost->xLo = srcSt.xLo;
            ost->xHi = srcSt.xHi;
            ost->hasLocalLimits = true;
        }
        if (srcAx.linkY && other.linkY) {
            ost->yLo = srcSt.yLo;
            ost->yHi = srcSt.yHi;
            ost->hasLocalLimits = true;
        }
    }
}

void FigureCanvas::EmitViewportOverrides(const FigureSceneView& scene, IFigureHost* host) {
    if (host == nullptr) return;
    keel::Array<AxesViewportOverride> overrides;
    overrides.reserve(m_axesStates.size());
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        const AxesInteractiveState& st = m_axesStates[i];
        AxesViewportOverride ov;
        ov.axesNodeId = st.axesNodeId;
        for (keel::usize b = 0u; b < m_layoutBoxes.size(); ++b) {
            if (m_layoutBoxes[b].axesNodeId == st.axesNodeId) {
                ov.plotWidthPx = keel::max<keel::u32>(64u, keel::as<keel::u32>(m_layoutBoxes[b].plotRect.w));
                ov.plotHeightPx = keel::max<keel::u32>(64u, keel::as<keel::u32>(m_layoutBoxes[b].plotRect.h));
                break;
            }
        }
        if (st.hasLocalLimits) {
            ov.hasXLim = true; ov.xLo = st.xLo; ov.xHi = st.xHi;
            ov.hasYLim = true; ov.yLo = st.yLo; ov.yHi = st.yHi;
            ov.hasY2Lim = true; ov.y2Lo = st.y2Lo; ov.y2Hi = st.y2Hi;
            ov.hasRLim = true; ov.rLo = st.rLo; ov.rHi = st.rHi;
        }
        if (st.hasLocalView) {
            ov.hasView = true; ov.viewAz = st.viewAz; ov.viewEl = st.viewEl;
        }
        overrides.push_back(ov);
    }
    const keel::u32 vw = keel::max<keel::u32>(64u, keel::as<keel::u32>(m_lastCanvasBounds.w));
    const keel::u32 vh = keel::max<keel::u32>(64u, keel::as<keel::u32>(m_lastCanvasBounds.h));
    m_lastNotifiedViewportW = vw;
    m_lastNotifiedViewportH = vh;
    host->NotifyViewportOverrides(
        scene.figNodeId,
        vw,
        vh,
        overrides.as_ref()
    );
}

void FigureCanvas::CommitLimits(const FigureSceneView& scene, AxesInteractiveState& st, const AxesSceneView& ax, IFigureHost* host) {
    st.hasLocalLimits = true;
    st.PushHistorySnapshot();
    PropagateLinkedAxes(scene, ax, st);
    m_baseCache.Invalidate();
    if (host != nullptr) {
        AxesLimitsCommit c;
        if (ax.polar) {
            c.hasRLim = true; c.rLo = st.rLo; c.rHi = st.rHi;
        } else {
            c.hasXLim = true; c.xLo = st.xLo; c.xHi = st.xHi;
            c.hasYLim = true; c.yLo = st.yLo; c.yHi = st.yHi;
            if (ax.yyEnabled) {
                c.hasY2Lim = true; c.y2Lo = st.y2Lo; c.y2Hi = st.y2Hi;
            }
        }
        host->CommitAxesLimits(scene.figNodeId, st.axesNodeId, c);
        EmitViewportOverrides(scene, host);
    }
}

void FigureCanvas::CommitView3D(const FigureSceneView& scene, AxesInteractiveState& st, IFigureHost* host) {
    st.hasLocalView = true;
    st.PushHistorySnapshot();
    m_baseCache.Invalidate();
    if (host != nullptr) {
        host->CommitAxesView3D(scene.figNodeId, st.axesNodeId, st.viewAz, st.viewEl);
    }
}

PlotTool FigureCanvas::EffectiveToolForAxes(const AxesSceneView* ax) const noexcept {
    if (!m_userSelectedTool && ax != nullptr && ax->is3D) {
        return PlotTool::Orbit3D;
    }
    if (m_tool == PlotTool::Orbit3D && ax != nullptr && !ax->is3D) {
        return PlotTool::Pan;
    }
    return m_tool;
}

void FigureCanvas::RestoreAxesAutoView(const FigureSceneView& scene, keel::i32 axesId, IFigureHost* host) {
    const AxesSceneView* ax = FindAxes(scene, axesId);
    if (ax == nullptr) return;
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    st->xLo = ax->autoXLo; st->xHi = ax->autoXHi;
    st->yLo = ax->autoYLo; st->yHi = ax->autoYHi;
    st->y2Lo = ax->autoY2Lo; st->y2Hi = ax->autoY2Hi;
    st->zLo = ax->autoZLo; st->zHi = ax->autoZHi;
    st->rLo = ax->autoRLo; st->rHi = ax->autoRHi;
    if (ax->is3D) {
        if (host == nullptr) {
            st->viewAz = ax->viewAz;
            st->viewEl = ax->viewEl;
        }
        st->zoom3D = 1.0;
        st->pan3DX = 0.0;
        st->pan3DY = 0.0;
        st->hasLocalView = false;
    }
    st->hasLocalLimits = false;
    if (host != nullptr) {
        st->history.clear();
        st->historyPos = 0u;
        PropagateLinkedAxes(scene, *ax, *st);
        m_baseCache.Invalidate();
        host->ResetAxesView(scene.figNodeId, axesId);
    } else {
        st->PushHistorySnapshot();
        PropagateLinkedAxes(scene, *ax, *st);
        m_baseCache.Invalidate();
    }
}

void FigureCanvas::ApplyHistoryStep(const FigureSceneView& scene, bool forward, IFigureHost* host) {
    const AxesSceneView* ax = FindAxes(scene, m_activeAxesId);
    if (ax == nullptr) return;
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    const bool moved = forward ? st->Redo() : st->Undo();
    if (!moved) return;
    PropagateLinkedAxes(scene, *ax, *st);
    m_baseCache.Invalidate();
    if (host != nullptr) {
        if (ax->is3D) {
            host->CommitAxesView3D(scene.figNodeId, st->axesNodeId, st->viewAz, st->viewEl);
        } else {
            AxesLimitsCommit c;
            c.hasXLim = true; c.xLo = st->xLo; c.xHi = st->xHi;
            c.hasYLim = true; c.yLo = st->yLo; c.yHi = st->yHi;
            if (ax->yyEnabled) {
                c.hasY2Lim = true; c.y2Lo = st->y2Lo; c.y2Hi = st->y2Hi;
            }
            host->CommitAxesLimits(scene.figNodeId, st->axesNodeId, c);
        }
        EmitViewportOverrides(scene, host);
    }
}

void FigureCanvas::ApplyStepZoom(const FigureSceneView& scene, keel::f64 factor, IFigureHost* host) {
    const AxesSceneView* ax = FindAxes(scene, m_activeAxesId);
    if (ax == nullptr) return;
    AxesInteractiveState* st = FindOrCreateAxesState(*ax);
    if (ax->is3D) {
        const keel::f64 oldZ = (st->zoom3D > 1e-6) ? st->zoom3D : 1.0;
        const keel::f64 newZ = keel::clamp(oldZ / keel::max(1e-6, factor), 0.25, 16.0);
        const keel::f64 ratio = newZ / oldZ;
        st->zoom3D = newZ;
        st->pan3DX *= ratio;
        st->pan3DY *= ratio;
        st->hasLocalView = true;
        st->PushHistorySnapshot();
        m_baseCache.Invalidate();
        return;
    }
    if (ax->polar) {
        st->rHi = st->rLo + keel::max(1e-12, (st->rHi - st->rLo) * factor);
    } else {
        TickEngine::ZoomInterval(st->xLo, st->xHi, 0.5, factor, ax->xLog, ax->xReverse);
        TickEngine::ZoomInterval(st->yLo, st->yHi, 0.5, factor, ax->yLog, ax->yReverse);
        if (ax->yyEnabled) {
            TickEngine::ZoomInterval(st->y2Lo, st->y2Hi, 0.5, factor, ax->y2Log, false);
        }
    }
    CommitLimits(scene, *st, *ax, host);
}

bool FigureCanvas::ExportToFile(
    const FigureSceneView& rawScene,
    ExportFormat fmt,
    keel::StringRef filePath,
    IFigureHost* host,
    keel::u32 widthPx,
    keel::u32 heightPx,
    keel::i32 focusedAxesId
) {
    if (filePath.empty()) return false;
    const keel::i32 reqFocusId = (focusedAxesId == -2) ? m_frameFocusedId : focusedAxesId;
    const bool isFocusedSubplot = (reqFocusId >= 0) &&
                                  (rawScene.axes.size() > 1u) &&
                                  (FindAxes(rawScene, reqFocusId) != nullptr);
    const keel::i32 exportFocusId = isFocusedSubplot ? reqFocusId : -1;
    const bool allowHostWholeFigureExport = !isFocusedSubplot || (fmt != ExportFormat::Png && fmt != ExportFormat::Svg);
    if (host != nullptr && allowHostWholeFigureExport &&
        host->ExportFigureToFile(rawScene.figNodeId, fmt, filePath, widthPx, heightPx, m_exportBgMode)) {
        return true;
    }
    if (fmt == ExportFormat::Svg) {
        const bool ok = FigureExporter::SaveSvgToFile(rawScene, filePath, widthPx, heightPx, m_axesStates.as_ref(), exportFocusId, m_exportBgMode);
        m_statusBanner = ok
            ? keel::format("Exported SVG '{}'", filePath)
            : keel::format("SVG export failed: '{}'", filePath);
        return ok;
    }
    if (fmt == ExportFormat::Png) {
        if (FigureExporter::SavePngToFile(rawScene, filePath, widthPx, heightPx, m_axesStates.as_ref(), exportFocusId, m_exportBgMode)) {
            m_statusBanner = keel::format("Exported PNG '{}' ({}x{})", filePath, widthPx, heightPx);
            return true;
        }
        if (m_frameFocusedId == exportFocusId &&
            m_baseCache.valid && !m_baseCache.pixels.empty() && m_baseCache.width > 0u && m_baseCache.height > 0u) {
            const bool ok = FigureExporter::SaveAbgrPixelsToPng(
                m_baseCache.pixels.as_ref(), m_baseCache.width, m_baseCache.height, filePath
            );
            m_statusBanner = ok
                ? keel::format("Exported PNG '{}' ({}x{})", filePath, m_baseCache.width, m_baseCache.height)
                : keel::format("PNG export failed: '{}'", filePath);
            return ok;
        }
        m_statusBanner = keel::format("PNG export failed: '{}'", filePath);
        return false;
    }
    m_statusBanner = keel::String::from("Format requires a vector print host backend");
    return false;
}

void FigureCanvas::TriggerExportDialog(
    Context& ui,
    const FigureSceneView& rawScene,
    ExportFormat fmt,
    IFigureHost* host,
    keel::StringRef defaultDir
) {
    keel::StringRef title = "Export Figure as PNG";
    keel::StringRef ext = "png";
    FileDialogFilter filter{"PNG Images (*.png)", "*.png"};
    switch (fmt) {
        case ExportFormat::Png: break;
        case ExportFormat::Svg:
            title = "Export Figure as Vector SVG";
            ext = "svg";
            filter = {"SVG Vector Graphics (*.svg)", "*.svg"};
            break;
        case ExportFormat::Pdf:
            title = "Export Figure as PDF";
            ext = "pdf";
            filter = {"PDF Documents (*.pdf)", "*.pdf"};
            break;
        case ExportFormat::Eps:
            title = "Export Figure as EPS";
            ext = "eps";
            filter = {"PostScript (*.eps)", "*.eps"};
            break;
    }
    const keel::i32 figNum = rawScene.figNumber > 0 ? rawScene.figNumber : 1;
    keel::String defName = keel::format("figure_{}.{}", figNum, ext);
    if ((fmt == ExportFormat::Png || fmt == ExportFormat::Svg) &&
        m_frameFocusedId >= 0 && rawScene.axes.size() > 1u &&
        FindAxes(rawScene, m_frameFocusedId) != nullptr) {
        keel::Array<keel::usize> order;
        AxesLayout::CollectVisualSubplotOrder(rawScene.axes, order);
        for (keel::usize k = 0u; k < order.size(); ++k) {
            if (rawScene.axes[order[k]].nodeId == m_frameFocusedId) {
                defName = keel::format("figure_{}_subplot_{}.{}", figNum, k + 1u, ext);
                break;
            }
        }
    }
    const FileDialogFilter filters[2] = {filter, {"All Files (*.*)", "*.*"}};

    FileDialogOptions dopts;
    dopts.kind = FileDialogKind::SaveFile;
    dopts.title = title;
    dopts.defaultPath = defaultDir;
    dopts.defaultName = defName.as_ref();
    dopts.filters = keel::ArrayRef<FileDialogFilter>(filters, 2u);

    const FileDialogResult sel = ShowSaveFileDialog(ui, dopts);
    if (sel.accepted && !sel.paths.empty()) {
        keel::discard(ExportToFile(rawScene, fmt, sel.paths[0u].as_ref(), host));
    }
}

FigureCanvasResponse FigureCanvas::Render(
    Context& ui,
    const FigureSceneView& rawScene,
    const FigureCanvasOptions& opts
) {
    FigureCanvasResponse out;

    // Reset per-figure state before finalizing so zoom-window LOD & local overrides apply to the right figure.
    if (rawScene.figNodeId != m_lastFigNodeId) {
        if (m_lastFigNodeId >= 0) {
            m_tool = PlotTool::Pan;
            m_userSelectedTool = false;
        }
        m_lastFigNodeId = rawScene.figNodeId;
        m_lastSceneGen = rawScene.sceneGeneration;
        m_axesStates.clear();
        m_pinnedTips.clear();
        m_pendingPinReplaceLast = false;
        m_hasFinalizedScene = false;
        m_finalizedSceneKey = 0u;
        m_lastNotifiedViewportW = 0u;
        m_lastNotifiedViewportH = 0u;
        m_hasHoverTip = false;
        m_hoveredSubplotId = -1;
        m_dragMoved = false;
        m_activeAxesId = rawScene.currentAxesId;
        m_hasLastIdeDark = false;
        m_baseCache.Invalidate();
    } else {
        auto axesAliveInRaw = [&](keel::i32 axId) noexcept -> bool {
            for (keel::usize i = 0u; i < rawScene.axes.size(); ++i) {
                if (rawScene.axes[i].nodeId == axId) {
                    return true;
                }
            }
            return false;
        };
        bool prunedDeadAxes = false;
        keel::usize s = 0u;
        while (s < m_axesStates.size()) {
            if (!axesAliveInRaw(m_axesStates[s].axesNodeId)) {
                m_axesStates.swap_remove(s);
                prunedDeadAxes = true;
            } else {
                ++s;
            }
        }
        keel::usize t = 0u;
        while (t < m_pinnedTips.size()) {
            if (!axesAliveInRaw(m_pinnedTips[t].axesNodeId)) {
                m_pinnedTips.swap_remove(t);
                prunedDeadAxes = true;
            } else {
                ++t;
            }
        }
        if (prunedDeadAxes || (m_activeAxesId >= 0 && !axesAliveInRaw(m_activeAxesId))) {
            m_activeAxesId = rawScene.currentAxesId;
            if (prunedDeadAxes) {
                m_tool = PlotTool::Pan;
                m_userSelectedTool = false;
            }
            m_hasHoverTip = false;
            m_hoveredSubplotId = -1;
            m_baseCache.Invalidate();
        }
        for (keel::usize i = 0u; i < rawScene.axes.size(); ++i) {
            const keel::i32 axId = rawScene.axes[i].nodeId;
            for (keel::usize si = 0u; si < m_axesStates.size(); ++si) {
                if (m_axesStates[si].axesNodeId == axId) {
                    m_axesStates[si].ReconcileRawStyleChanges(rawScene.axes[i]);
                    break;
                }
            }
        }
    }

    const keel::u32 approxW = keel::max<keel::u32>(200u, keel::as<keel::u32>(m_lastCanvasBounds.w > 10.0f ? m_lastCanvasBounds.w : 800.0f));
    const bool curIdeDark = ui.GetTheme().palette.background.IsDarkSurface();
    if (rawScene.ok && rawScene.canvasTheme == FigureCanvasTheme::FollowIde && opts.host != nullptr) {
        const Color expectedBg = curIdeDark ? Color(20u, 24u, 32u, 255u) : Color(255u, 255u, 255u, 255u);
        const bool hostBgMismatch = (rawScene.bgColor.r != expectedBg.r ||
                                     rawScene.bgColor.g != expectedBg.g ||
                                     rawScene.bgColor.b != expectedBg.b);
        if ((!m_hasLastIdeDark || m_lastIdeDark != curIdeDark) && hostBgMismatch) {
            FigureStylePatch syncPatch;
            syncPatch.op = FigurePatchOp::SetCanvasTheme;
            syncPatch.u8Param = keel::to_underlying(FigureCanvasTheme::FollowIde);
            syncPatch.ideIsDark = curIdeDark;
            opts.host->ApplyStylePatch(rawScene.figNodeId, kAllAxesScope, syncPatch);
            m_baseCache.Invalidate();
        }
    }
    m_hasLastIdeDark = true;
    m_lastIdeDark = curIdeDark;
    FigureSceneView effRaw = rawScene;
    effRaw.bgColor = ResolveEffectiveFigureBg(rawScene, curIdeDark);

    auto hashF64Bits = [](keel::Fnv1aHasher& hasher, keel::f64 v) noexcept {
        keel::u64 bits = 0u;
        keel::mem_copy(&bits, &v, sizeof(bits));
        hasher.add_int(bits);
    };
    auto hashStr = [](keel::Fnv1aHasher& hasher, keel::StringRef s) noexcept {
        hasher.add_int(s.size());
        hasher.add_chars(s.data(), s.size());
    };
    keel::Fnv1aHasher fk;
    fk.add_int(effRaw.ok ? 1 : 0);
    fk.add_int(effRaw.figNodeId);
    fk.add_int(effRaw.sceneGeneration);
    fk.add_int(effRaw.bgColor.r);
    fk.add_int(effRaw.bgColor.g);
    fk.add_int(effRaw.bgColor.b);
    fk.add_int(effRaw.bgColor.a);
    fk.add_int(keel::to_underlying(effRaw.canvasTheme));
    fk.add_int(keel::to_underlying(effRaw.seriesPalette));
    fk.add_int(effRaw.hasCustomSeriesPalette ? 1 : 0);
    fk.add_int(approxW / 32u);
    hashStr(fk, effRaw.superTitle);
    fk.add_int(effRaw.superTitleVisible ? 1 : 0);
    fk.add_int(effRaw.annotations.size());
    fk.add_int(effRaw.axes.size());
    for (keel::usize i = 0u; i < effRaw.axes.size(); ++i) {
        const AxesSceneView& ax = effRaw.axes[i];
        fk.add_int(ax.nodeId);
        fk.add_int(ax.visible ? 1 : 0);
        fk.add_int(ax.boxOn ? 1 : 0);
        fk.add_int(ax.xGrid ? 1 : 0);
        fk.add_int(ax.yGrid ? 1 : 0);
        fk.add_int(ax.zGrid ? 1 : 0);
        fk.add_int(ax.gridMinor ? 1 : 0);
        fk.add_int(keel::to_underlying(ax.gridLineStyle));
        fk.add_int(keel::round_i64(keel::as<keel::f64>(ax.gridAlpha) * 1000.0));
        fk.add_int(ax.colorbarVisible ? 1 : 0);
        hashStr(fk, ax.colorbarLocation);
        hashStr(fk, ax.colorbarLabel);
        fk.add_int(ax.legendVisible ? 1 : 0);
        hashStr(fk, ax.legendLocation);
        hashStr(fk, ax.colormapName);
        fk.add_int(ax.colormapReversed ? 1 : 0);
        fk.add_int(ax.colormapLut.size());
        hashStr(fk, ax.title);
        hashStr(fk, ax.xLabel);
        hashStr(fk, ax.yLabel);
        fk.add_int(ax.xReverse ? 1 : 0);
        fk.add_int(ax.yReverse ? 1 : 0);
        fk.add_int(ax.xLog ? 1 : 0);
        fk.add_int(ax.yLog ? 1 : 0);
        fk.add_int(ax.hasDataAspect ? 1 : 0);
        fk.add_int(ax.hasPba ? 1 : 0);
        hashF64Bits(fk, ax.xLo);
        hashF64Bits(fk, ax.xHi);
        hashF64Bits(fk, ax.yLo);
        hashF64Bits(fk, ax.yHi);
        hashF64Bits(fk, ax.cLo);
        hashF64Bits(fk, ax.cHi);
        hashF64Bits(fk, ax.viewAz);
        hashF64Bits(fk, ax.viewEl);
        hashF64Bits(fk, ax.posLeft);
        hashF64Bits(fk, ax.posBottom);
        hashF64Bits(fk, ax.posWidth);
        hashF64Bits(fk, ax.posHeight);
        fk.add_int(ax.posIsOuterSlot ? 1 : 0);
        fk.add_int(ax.series.size());
        if (const AxesInteractiveState* st = FindAxesState(ax.nodeId)) {
            fk.add_int(st->hasLocalLimits ? 1 : 0);
            if (st->hasLocalLimits) {
                hashF64Bits(fk, st->xLo);
                hashF64Bits(fk, st->xHi);
                hashF64Bits(fk, st->yLo);
                hashF64Bits(fk, st->yHi);
                hashF64Bits(fk, st->y2Lo);
                hashF64Bits(fk, st->y2Hi);
            }
            fk.add_int(st->hiddenSeriesIds.size());
            for (keel::usize h = 0u; h < st->hiddenSeriesIds.size(); ++h) {
                fk.add_int(st->hiddenSeriesIds[h]);
            }
        }
    }
    const bool canReuseFinalized = (effRaw.sceneGeneration > 0u) && m_hasFinalizedScene && (m_finalizedSceneKey == fk.state);
    if (!canReuseFinalized) {
        m_frameArena.reset();
        m_frameScene = SceneFinalizer::FinalizeFigure(effRaw, m_frameArena, approxW, true, m_axesStates.as_ref());
        m_finalizedSceneKey = fk.state;
        m_hasFinalizedScene = (effRaw.sceneGeneration > 0u);
    }
    const FigureSceneView scene = m_frameScene;

    SyncStatesFromScene(scene);

    // Poll async exact hit-test refinements from remote host (if any)
    if (opts.host != nullptr) {
        HitTestResult asyncHit;
        if (opts.host->PollAsyncHitTest(asyncHit) && asyncHit.found) {
            PlotDataTip tip;
            tip.axesNodeId = asyncHit.axesNodeId;
            tip.seriesNodeId = asyncHit.seriesNodeId;
            tip.pointIndex = asyncHit.pointIndex;
            tip.x = asyncHit.exactX;
            tip.y = asyncHit.exactY;
            tip.z = asyncHit.exactZ;
            tip.c = asyncHit.exactC;
            tip.hasZ = asyncHit.hasZ;
            tip.hasC = asyncHit.hasC;
            tip.rightY = asyncHit.rightYAxis;
            tip.color = asyncHit.seriesColor;
            tip.label = keel::move(asyncHit.seriesLabel);
            if (asyncHit.pinOnResult) {
                if (m_pendingPinReplaceLast && !m_pinnedTips.empty()) {
                    m_pinnedTips.back() = tip.clone();
                } else {
                    if (!asyncHit.appendPin) m_pinnedTips.clear();
                    m_pinnedTips.push_back(tip.clone());
                }
                m_pendingPinReplaceLast = false;
                ui.RequestRepaint(2);
            } else {
                m_hasHoverTip = true;
                m_hoverTip = keel::move(tip);
            }
        }
        keel::String hostBanner = opts.host->ConsumeStatusBanner();
        if (!hostBanner.empty()) {
            m_statusBanner = keel::move(hostBanner);
        }
    }

    // Debounce wheel LOD refresh for remote hosts
    if (m_wheelLodPending && (ui.GetCurrentTimeSec() - m_lastWheelSec) >= 0.14) {
        m_wheelLodPending = false;
        if (const AxesSceneView* ax = FindAxes(scene, m_activeAxesId)) {
            if (AxesInteractiveState* st = FindOrCreateAxesState(*ax)) {
                if (ax->is3D) {
                    st->hasLocalView = true;
                    st->PushHistorySnapshot();
                    m_baseCache.Invalidate();
                } else {
                    CommitLimits(scene, *st, *ax, opts.host);
                    out.limitsCommitted = true;
                }
            }
        }
    }

    const bool curSubplotFocused = (opts.focusedAxesId >= 0) && (scene.axes.size() > 1u) && (FindAxes(scene, opts.focusedAxesId) != nullptr);
    const keel::i32 effectiveFocusedId = curSubplotFocused ? opts.focusedAxesId : -1;
    if (curSubplotFocused) {
        m_activeAxesId = effectiveFocusedId;
    }
    const AxesSceneView* activeAx = FindAxes(scene, m_activeAxesId);
    if (activeAx == nullptr && !scene.axes.empty()) {
        activeAx = &scene.axes[0u];
        m_activeAxesId = activeAx->nodeId;
    }
    const AxesInteractiveState* activeSt = (activeAx != nullptr) ? FindAxesState(activeAx->nodeId) : nullptr;
    const bool hasFocusSubplotCb = opts.onFocusSubplot ? true : false;
    const bool isMultiSubplotOverview = (scene.axes.size() > 1u) && !curSubplotFocused;
    const keel::i32 patchTargetAxesId = isMultiSubplotOverview ? kAllAxesScope : m_activeAxesId;

    bool anyAxes3D = false;
    for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
        if (scene.axes[i].is3D || scene.axes[i].has3DContent) {
            anyAxes3D = true;
            break;
        }
    }

    const UiTheme& curTheme = ui.GetTheme();
    const ChromeMetrics chrome = curTheme.Painter().GetChromeMetrics(curTheme);
    const bool useSunkenWell = (opts.border.width > 0.0f) ||
                               (!opts.border.color.IsNone() && chrome.recessedRegions);
    const keel::f32 effWellBorderW = (opts.border.width > 0.0f)
        ? opts.border.width
        : (useSunkenWell ? 1.0f : 0.0f);

    if (opts.showToolbar) {
        FigureToolbarOptions tOpts;
        tOpts.hostConnected = opts.hostConnected;
        tOpts.hasActiveFigure = (scene.figNodeId >= 0 || !scene.axes.empty());
        tOpts.scene = &scene;
        tOpts.activeAxes = activeAx;
        tOpts.anyAxes3D = anyAxes3D;
        tOpts.activeTool = EffectiveToolForAxes(activeAx);
        if (activeSt != nullptr) {
            tOpts.hasActiveViewOverride = true;
            tOpts.activeViewAz = activeSt->viewAz;
            tOpts.activeViewEl = activeSt->viewEl;
        }
        tOpts.exportBgMode = m_exportBgMode;
        tOpts.canBack = (activeSt != nullptr) && activeSt->CanUndo();
        tOpts.canForward = (activeSt != nullptr) && activeSt->CanRedo();
        tOpts.isSubplotFocused = curSubplotFocused;
        tOpts.isMultiSubplotOverview = isMultiSubplotOverview;
        tOpts.showNewFigureButton = opts.showNewFigureButton;
        tOpts.showClearButton = opts.showClearButton;
        tOpts.showPopoutButton = opts.showPopoutButton;
        tOpts.showVectorPrintExport = opts.showVectorPrintExport || (opts.host != nullptr && opts.host->SupportsVectorPrintExport());
        tOpts.border = Border{
            .width = (useSunkenWell && chrome.recessedRegions) ? 0.0f : 1.0f,
            .radius = 0.0f
        };

        FigureToolbarCallbacks tCb;
        tCb.onSelectTool = [&](PlotTool t) { m_tool = t; m_userSelectedTool = true; m_hasHoverTip = false; };
        tCb.onStepZoom = [&](keel::f64 f) { ApplyStepZoom(scene, f, opts.host); out.limitsCommitted = true; };
        tCb.onRestoreView = [&]() { RestoreAxesAutoView(scene, m_activeAxesId, opts.host); };
        tCb.onHistoryBack = [&]() { ApplyHistoryStep(scene, false, opts.host); };
        tCb.onHistoryForward = [&]() { ApplyHistoryStep(scene, true, opts.host); };
        tCb.onShowAllSubplots = [&]() { if (opts.onShowAllSubplots) opts.onShowAllSubplots(); };
        tCb.onPopout = [&]() { if (opts.onPopout) opts.onPopout(); };
        tCb.onSetExportBgMode = [&](ExportBackgroundMode mode) { m_exportBgMode = mode; };
        tCb.onNewFigure = [&]() {
            if (opts.onNewFigure) opts.onNewFigure();
            else if (opts.host != nullptr) opts.host->CreateFigure();
        };
        tCb.onClearFigure = [&]() {
            if (opts.onClearFigure) opts.onClearFigure();
            else if (opts.host != nullptr) opts.host->ClearFigure(scene.figNodeId);
        };
        tCb.onApplyStylePatch = [&](const FigureStylePatch& rawPatch) {
            FigureStylePatch patch = rawPatch.clone();
            patch.ideIsDark = ui.GetTheme().palette.background.IsDarkSurface();

            const bool clearsLimits =
                (patch.op == FigurePatchOp::ResetCategory &&
                 (keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::All ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::Fit ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::Axes)) ||
                (patch.op == FigurePatchOp::FitAxes) ||
                (patch.op == FigurePatchOp::SetAspectPreset) ||
                (patch.op == FigurePatchOp::SetAxisLog) ||
                (patch.op == FigurePatchOp::SetAxisReverse);
            const bool clearsView =
                (patch.op == FigurePatchOp::ResetCategory &&
                 (keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::All ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::View)) ||
                (patch.op == FigurePatchOp::SetView3D);
            const bool clearsZoom3D =
                (patch.op == FigurePatchOp::FitAxes) ||
                (patch.op == FigurePatchOp::ResetCategory &&
                 (keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::All ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::Fit ||
                  keel::from_underlying<StyleResetCategory>(patch.u8Param) == StyleResetCategory::View)) ||
                (patch.op == FigurePatchOp::SetView3D);

            if (opts.host != nullptr) {
                if (clearsLimits || clearsView || clearsZoom3D) {
                    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
                        if (patchTargetAxesId >= 0 && m_axesStates[i].axesNodeId != patchTargetAxesId) continue;
                        if (clearsLimits) m_axesStates[i].hasLocalLimits = false;
                        if (clearsView) m_axesStates[i].hasLocalView = false;
                        if (clearsZoom3D) {
                            m_axesStates[i].zoom3D = 1.0;
                            m_axesStates[i].pan3DX = 0.0;
                            m_axesStates[i].pan3DY = 0.0;
                        }
                        m_axesStates[i].history.clear();
                        m_axesStates[i].historyPos = 0u;
                    }
                }
                opts.host->ApplyStylePatch(scene.figNodeId, patchTargetAxesId, patch);
            } else {
                for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                    const AxesSceneView& targetAx = scene.axes[i];
                    if (patchTargetAxesId >= 0 && targetAx.nodeId != patchTargetAxesId) continue;
                    AxesInteractiveState* st = FindOrCreateAxesState(targetAx);
                    if (st == nullptr) continue;
                    if (patch.op == FigurePatchOp::SetGridMajor) {
                        st->hasGridOverride = true;
                        st->overrideMajorGrid = patch.boolParam;
                    } else if (patch.op == FigurePatchOp::SetGridMinor) {
                        st->hasGridOverride = true;
                        st->overrideMinorGrid = patch.boolParam;
                    } else if (patch.op == FigurePatchOp::SetLegendVisible) {
                        st->hasLegendOverride = true;
                        st->overrideLegendVisible = patch.boolParam;
                    } else if (patch.op == FigurePatchOp::SetColorbarVisible) {
                        st->hasColorbarOverride = true;
                        st->overrideColorbarVisible = patch.boolParam;
                    } else if (patch.op == FigurePatchOp::SetColormap) {
                        st->colormapOverride = patch.strParam.clone();
                    } else if (patch.op == FigurePatchOp::SetView3D) {
                        if (!targetAx.polar && !targetAx.isHeatmap) {
                            st->viewAz = patch.f64A;
                            st->viewEl = keel::clamp(patch.f64B, -90.0, 90.0);
                            st->zoom3D = 1.0;
                            st->pan3DX = 0.0;
                            st->pan3DY = 0.0;
                            st->hasLocalView = true;
                            st->PushHistorySnapshot();
                        }
                    } else if (patch.op == FigurePatchOp::FitAxes) {
                        st->hasLocalLimits = false;
                        st->zoom3D = 1.0;
                        st->pan3DX = 0.0;
                        st->pan3DY = 0.0;
                        st->history.clear();
                        st->historyPos = 0u;
                    } else if (patch.op == FigurePatchOp::ResetCategory) {
                        const StyleResetCategory cat = keel::from_underlying<StyleResetCategory>(patch.u8Param);
                        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Grid) {
                            st->hasGridOverride = false;
                        }
                        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Decoration) {
                            st->hasLegendOverride = false;
                            st->hasColorbarOverride = false;
                        }
                        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Colormap) {
                            st->colormapOverride.clear();
                        }
                        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Fit) {
                            st->hasLocalLimits = false;
                            st->zoom3D = 1.0;
                            st->pan3DX = 0.0;
                            st->pan3DY = 0.0;
                        }
                        if (cat == StyleResetCategory::All || cat == StyleResetCategory::View) {
                            st->hasLocalView = false;
                            st->viewAz = targetAx.viewAz;
                            st->viewEl = targetAx.viewEl;
                            st->zoom3D = 1.0;
                            st->pan3DX = 0.0;
                            st->pan3DY = 0.0;
                        }
                        if (clearsLimits || clearsView || clearsZoom3D) {
                            st->history.clear();
                            st->historyPos = 0u;
                        }
                    }
                }
            }
            m_baseCache.Invalidate();
            ui.RequestRepaint(2);
        };
        tCb.onSetGrid = [&](bool maj, bool minOn) {
            if (opts.host != nullptr) {
                opts.host->SetAxesGrid(scene.figNodeId, m_activeAxesId, maj, minOn);
            } else if (activeAx != nullptr) {
                if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasGridOverride = true;
                    st->overrideMajorGrid = maj;
                    st->overrideMinorGrid = minOn;
                }
            }
            m_baseCache.Invalidate();
            ui.RequestRepaint(2);
        };
        tCb.onToggleLegend = [&]() {
            if (opts.host != nullptr) {
                opts.host->ToggleAxesLegend(scene.figNodeId, m_activeAxesId);
            } else if (activeAx != nullptr) {
                if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasLegendOverride = true;
                    st->overrideLegendVisible = !activeAx->legendVisible;
                }
            }
            m_baseCache.Invalidate();
            ui.RequestRepaint(2);
        };
        tCb.onToggleColorbar = [&]() {
            if (opts.host != nullptr) {
                opts.host->ToggleAxesColorbar(scene.figNodeId, m_activeAxesId);
            } else if (activeAx != nullptr) {
                if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasColorbarOverride = true;
                    st->overrideColorbarVisible = !activeAx->colorbarVisible;
                }
            }
            m_baseCache.Invalidate();
            ui.RequestRepaint(2);
        };
        tCb.onSelectColormap = [&](keel::StringRef cname) {
            if (opts.host != nullptr) {
                opts.host->SetFigureColormap(scene.figNodeId, m_activeAxesId, cname);
            } else if (activeAx != nullptr) {
                if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->colormapOverride = keel::String::from(cname);
                }
            } else {
                for (keel::usize i = 0u; i < scene.axes.size(); ++i) {
                    if (AxesInteractiveState* st = FindOrCreateAxesState(scene.axes[i])) {
                        st->colormapOverride = keel::String::from(cname);
                    }
                }
            }
            m_baseCache.Invalidate();
            ui.RequestRepaint(2);
        };
        tCb.onExport = [&](ExportFormat fmt) {
            TriggerExportDialog(ui, effRaw, fmt, opts.host, opts.defaultExportDir);
        };

        FigureToolbar::Render(ui, tOpts, tCb);
    }

    const Color activeAccent = ui.GetTheme().GetSemanticAccent(UiVariant::Primary);
    m_frameFocusedId = effectiveFocusedId;
    m_frameActiveAccent = activeAccent;
    m_frameTheme = ui.GetTheme();

    const keel::f32 curScale = (ui.GetCanvas() != nullptr) ? ui.GetCanvas()->GetScale() : 1.0f;
    keel::Fnv1aHasher dmgH;
    dmgH.state = ComputeSceneCacheHash(scene, m_axesStates.as_ref(), m_lastCanvasBounds, effectiveFocusedId, curScale);
    dmgH.add_int(m_hoveredSubplotId);
    dmgH.add_int(m_pinnedTips.size());
    dmgH.add_int(m_hasHoverTip ? 1 : 0);
    dmgH.add_int(keel::to_underlying(m_dragMode));
    const keel::u64 widgetDamageHash = dmgH.state;

    FigureCanvas* self = this;
    const bool fitW = (opts.width.ResolveMode(SizeMode::Stretch) == SizeMode::Fit);
    const bool fitH = (opts.height.ResolveMode(SizeMode::Stretch) == SizeMode::Fit);
    Border wellBorder = opts.border;
    wellBorder.width = effWellBorderW;
    if (!opts.border.radius.has_value()) {
        wellBorder.radius = 0.0f;
    }

    Response cres{};
    if (auto well = Box(ui, {
        .gap = 0.0f,
        .padding = Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .background = StateColor::None(),
        .border = useSunkenWell ? wellBorder : Border{.width = 0.0f, .radius = 0.0f},
        .surface = useSunkenWell ? SurfaceRole::Sunken : SurfaceRole::None,
        .clipChildren = useSunkenWell
    })) {
        cres = CanvasWidget(
            ui,
            {
                .intrinsicSize = {320.0f, 240.0f},
                .focusable = true,
                .clip = true,
                .contentHash = widgetDamageHash,
                .width = fitW ? AxisSize(SizeMode::Fit) : AxisSize(SizeMode::Stretch),
                .height = fitH ? AxisSize(SizeMode::Fit) : AxisSize(SizeMode::Stretch),
            },
            [self](ICanvas& canvas, Rect bounds, const Response& /*state*/, const UiTheme& /*th*/) {
                if (bounds.w < 4.0f || bounds.h < 4.0f) return;
                self->m_lastCanvasBounds = bounds;

                const FigureSceneView& fscene = self->m_frameScene;
                const keel::i32 focusedId = self->m_frameFocusedId;
                const Color accent = self->m_frameActiveAccent;

                AxesLayout::ComputeFigureLayout(
                    fscene, self->m_axesStates.as_ref(), bounds, &canvas, self->m_superTitleRect, self->m_layoutBoxes, focusedId
                );

                const keel::u64 curHash = ComputeSceneCacheHash(
                    fscene, self->m_axesStates.as_ref(), bounds, focusedId, canvas.GetScale()
                );
                const bool interactiveDrag =
                    (self->m_dragMode == DragMode::Orbit3D || self->m_dragMode == DragMode::Pan);
                bool restored = false;
                if (!interactiveDrag) {
                    if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
                        const keel::u64 layerKey = 0x4643414E00000000ULL ^ keel::as<keel::u64>(keel::as<keel::u32>(fscene.figNodeId));
                        if (gpuLayer->DrawCachedLayer(layerKey, curHash, bounds)) {
                            restored = true;
                        } else {
                            Rect localSuperTitle{};
                            keel::Array<ResolvedAxesBox> localBoxes;
                            const Rect localBounds(0.0f, 0.0f, bounds.w, bounds.h);
                            AxesLayout::ComputeFigureLayout(
                                fscene, self->m_axesStates.as_ref(), localBounds, &canvas, localSuperTitle, localBoxes, focusedId
                            );
                            DrawList localList;
                            DrawListRecorder localRec(localList, &canvas);
                            localRec.Begin(
                                keel::as<keel::u32>(keel::max(1, keel::round_i32(bounds.w * canvas.GetScale()))),
                                keel::as<keel::u32>(keel::max(1, keel::round_i32(bounds.h * canvas.GetScale()))),
                                canvas.GetScale()
                            );
                            FigurePainter::PaintBaseScene(
                                localRec, localBounds, fscene, self->m_axesStates.as_ref(), localBoxes.as_ref(),
                                localSuperTitle, self->m_activeAxesId, accent, &self->m_surfaceCache
                            );
                            if (gpuLayer->BakeCachedLayer(layerKey, curHash, Vec2{bounds.w, bounds.h}, localList)) {
                                restored = gpuLayer->DrawCachedLayer(layerKey, curHash, bounds);
                            }
                        }
                    }
                }
                const bool canUseCache = !interactiveDrag && !restored && canvas.UsesCpuFramebuffer();
                if (canUseCache && self->m_baseCache.valid && self->m_baseCache.stateHash == curHash &&
                    keel::abs(self->m_baseCache.rect.x - bounds.x) < 0.5f &&
                    keel::abs(self->m_baseCache.rect.y - bounds.y) < 0.5f &&
                    keel::abs(self->m_baseCache.rect.w - bounds.w) < 0.5f &&
                    keel::abs(self->m_baseCache.rect.h - bounds.h) < 0.5f) {
                    restored = canvas.RestoreRegion(
                        bounds, PixelRef(self->m_baseCache.pixels.as_ref(), self->m_baseCache.width, self->m_baseCache.height)
                    );
                }

                if (!restored) {
                    FigurePainter::PaintBaseScene(
                        canvas, bounds, fscene, self->m_axesStates.as_ref(), self->m_layoutBoxes.as_ref(),
                        self->m_superTitleRect, self->m_activeAxesId, accent, &self->m_surfaceCache
                    );
                    if (canUseCache) {
                        keel::u32 cw = 0u, ch = 0u;
                        if (canvas.CaptureRegion(bounds, self->m_baseCache.pixels, cw, ch)) {
                            self->m_baseCache.width = cw;
                            self->m_baseCache.height = ch;
                            self->m_baseCache.rect = bounds;
                            self->m_baseCache.stateHash = curHash;
                            self->m_baseCache.valid = true;
                        }
                    }
                }

                // Post-cache subplot hover highlight card overlay (zero base-cache invalidation)
                if (focusedId < 0 && fscene.axes.size() > 1u && self->m_hoveredSubplotId >= 0) {
                    for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                        const ResolvedAxesBox& hbox = self->m_layoutBoxes[b];
                        if (hbox.axesNodeId == self->m_hoveredSubplotId &&
                            hbox.cardRect.w >= 4.0f && hbox.cardRect.h >= 4.0f) {
                            const Color hoverAccent = self->m_frameTheme.EnsureReadableAccent(accent, fscene.bgColor, 2.6f);
                            canvas.DrawRoundRect(hbox.cardRect, 5.0f, hoverAccent.WithAlpha(16u), hoverAccent.WithAlpha(175u), 1.25f);
                            break;
                        }
                    }
                }

                // Box-zoom marquee overlay
                if (self->m_dragMode == DragMode::BoxZoom) {
                    const keel::f32 x0 = keel::min(self->m_dragStartMouse.x, self->m_dragCurMouse.x);
                    const keel::f32 y0 = keel::min(self->m_dragStartMouse.y, self->m_dragCurMouse.y);
                    const keel::f32 w = keel::abs(self->m_dragCurMouse.x - self->m_dragStartMouse.x);
                    const keel::f32 h = keel::abs(self->m_dragCurMouse.y - self->m_dragStartMouse.y);
                    if (w > 2.0f && h > 2.0f) {
                        canvas.DrawRoundRect(Rect(x0, y0, w, h), 0.0f, accent.WithAlpha(40u), accent, 1.5f);
                    }
                }

                // Pinned & hovered DataTips
                for (keel::usize ti = 0u; ti < self->m_pinnedTips.size(); ++ti) {
                    const PlotDataTip& tip = self->m_pinnedTips[ti];
                    if (focusedId >= 0 && tip.axesNodeId != focusedId) continue;
                    const AxesSceneView* tax = self->FindAxes(fscene, tip.axesNodeId);
                    const AxesInteractiveState* tst = self->FindAxesState(tip.axesNodeId);
                    if (tax == nullptr || tst == nullptr) continue;
                    for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                        if (self->m_layoutBoxes[b].axesNodeId == tip.axesNodeId) {
                            DrawDataTipCallout(canvas, self->m_frameTheme, tip, *tax, *tst, self->m_layoutBoxes[b], bounds, true);
                            break;
                        }
                    }
                }
                if (self->m_hasHoverTip && self->m_tool == PlotTool::DataCursor) {
                    const AxesSceneView* tax = self->FindAxes(fscene, self->m_hoverTip.axesNodeId);
                    const AxesInteractiveState* tst = self->FindAxesState(self->m_hoverTip.axesNodeId);
                    if (tax != nullptr && tst != nullptr) {
                        for (keel::usize b = 0u; b < self->m_layoutBoxes.size(); ++b) {
                            if (self->m_layoutBoxes[b].axesNodeId == self->m_hoverTip.axesNodeId) {
                                DrawDataTipCallout(canvas, self->m_frameTheme, self->m_hoverTip, *tax, *tst, self->m_layoutBoxes[b], bounds, false);
                                break;
                            }
                        }
                    }
                }
            }
        );
    }
    m_canvasId = cres.id;

    // Ensure layout boxes match current focus state immediately and refresh LOD on substantial resize
    if (cres.rect.w > 16.0f && cres.rect.h > 16.0f) {
        m_lastCanvasBounds = cres.rect;

        bool layoutFocusMismatch = (m_layoutBoxes.size() != scene.axes.size());
        if (!layoutFocusMismatch && scene.axes.size() > 1u) {
            for (keel::usize i = 0u; i < m_layoutBoxes.size(); ++i) {
                const bool shouldBeVisible = (effectiveFocusedId < 0) ||
                                             (m_layoutBoxes[i].axesNodeId == effectiveFocusedId);
                const bool isVisible = (m_layoutBoxes[i].plotRect.w >= 2.0f && m_layoutBoxes[i].plotRect.h >= 2.0f);
                if (shouldBeVisible != isVisible) {
                    layoutFocusMismatch = true;
                    break;
                }
            }
        }
        if (layoutFocusMismatch) {
            AxesLayout::ComputeFigureLayout(
                scene, m_axesStates.as_ref(), cres.rect, ui.GetCanvas(), m_superTitleRect, m_layoutBoxes, effectiveFocusedId
            );
        }

        if (opts.host != nullptr && !scene.axes.empty()) {
            const keel::u32 curVw = keel::as<keel::u32>(keel::max(320.0f, cres.rect.w));
            const keel::u32 curVh = keel::as<keel::u32>(keel::max(240.0f, cres.rect.h));
            if (m_lastNotifiedViewportW == 0u) {
                m_lastNotifiedViewportW = curVw;
                m_lastNotifiedViewportH = curVh;
                if (curVw > 1140u || curVh > 780u) {
                    EmitViewportOverrides(scene, opts.host);
                }
            } else if (keel::abs(keel::as<keel::i32>(curVw) - keel::as<keel::i32>(m_lastNotifiedViewportW)) > 180 ||
                       keel::abs(keel::as<keel::i32>(curVh) - keel::as<keel::i32>(m_lastNotifiedViewportH)) > 140) {
                EmitViewportOverrides(scene, opts.host);
            }
        }
    }

    // ── Interaction Handling ───────────────────────────────────────────────
    const Vec2 mouse = ui.GetMousePos();
    m_hasHoverReadout = false;
    keel::usize hitIdx = keel::kInvalidIndex;
    bool overXRuler = false;
    bool overYLeftRuler = false;
    bool overYRightRuler = false;

    const bool canDrillDownSubplots = (scene.axes.size() > 1u) && (effectiveFocusedId < 0) && hasFocusSubplotCb;
    const bool mouseOverOpenPopup = ui.IsPointInOpenPopup(mouse);

    if ((cres.hovered && !mouseOverOpenPopup) || m_dragMode != DragMode::None) {
        // First pass: strict plotRect hit (topmost / reverse paint order)
        for (keel::usize k = scene.axes.size(); k > 0u; --k) {
            const keel::usize i = k - 1u;
            if (i >= m_layoutBoxes.size()) continue;
            if (effectiveFocusedId >= 0 && scene.axes[i].nodeId != effectiveFocusedId) continue;
            const Rect pr = m_layoutBoxes[i].plotRect;
            if (pr.w < 4.0f || pr.h < 4.0f) continue;
            if (pr.Contains(mouse)) { hitIdx = i; break; }
        }
        // Second pass: ruler bands only for visible 2D Cartesian axes (clamped to cardRect in multi-subplot overview)
        if (hitIdx == keel::kInvalidIndex) {
            const bool clampToCard = (scene.axes.size() > 1u && effectiveFocusedId < 0);
            for (keel::usize k = scene.axes.size(); k > 0u; --k) {
                const keel::usize i = k - 1u;
                if (i >= m_layoutBoxes.size()) continue;
                const AxesSceneView& ax = scene.axes[i];
                if (effectiveFocusedId >= 0 && ax.nodeId != effectiveFocusedId) continue;
                if (!ax.visible || ax.polar || ax.is3D) continue;
                const Rect pr = m_layoutBoxes[i].plotRect;
                if (pr.w < 4.0f || pr.h < 4.0f) continue;
                if (clampToCard && !m_layoutBoxes[i].cardRect.Contains(mouse)) continue;
                const Rect xBand(pr.x, pr.Bottom(), pr.w, 34.0f);
                const Rect ylBand(pr.x - 56.0f, pr.y, 56.0f, pr.h);
                const Rect yrBand(pr.Right(), pr.y, 56.0f, pr.h);
                if (xBand.Contains(mouse)) { hitIdx = i; overXRuler = true; break; }
                if (ylBand.Contains(mouse)) { hitIdx = i; overYLeftRuler = true; break; }
                if (ax.yyEnabled && yrBand.Contains(mouse)) { hitIdx = i; overYRightRuler = true; break; }
            }
        }
    }

    keel::usize cardHitIdx = keel::kInvalidIndex;
    if (cres.hovered && !mouseOverOpenPopup) {
        for (keel::usize k = scene.axes.size(); k > 0u; --k) {
            const keel::usize i = k - 1u;
            if (i >= m_layoutBoxes.size()) continue;
            if (effectiveFocusedId >= 0 && scene.axes[i].nodeId != effectiveFocusedId) continue;
            const Rect pr = m_layoutBoxes[i].plotRect;
            if (pr.w >= 4.0f && pr.h >= 4.0f && pr.Contains(mouse)) {
                cardHitIdx = i;
                break;
            }
        }
        if (cardHitIdx == keel::kInvalidIndex) {
            for (keel::usize k = scene.axes.size(); k > 0u; --k) {
                const keel::usize i = k - 1u;
                if (i >= m_layoutBoxes.size()) continue;
                if (effectiveFocusedId >= 0 && scene.axes[i].nodeId != effectiveFocusedId) continue;
                const Rect cr = m_layoutBoxes[i].cardRect;
                if (cr.w >= 4.0f && cr.h >= 4.0f && cr.Contains(mouse)) {
                    cardHitIdx = i;
                    break;
                }
            }
        }
    }

    const keel::i32 nextHoveredSubplot = (canDrillDownSubplots && m_dragMode == DragMode::None && cardHitIdx != keel::kInvalidIndex)
        ? scene.axes[cardHitIdx].nodeId
        : -1;
    if (nextHoveredSubplot != m_hoveredSubplotId) {
        m_hoveredSubplotId = nextHoveredSubplot;
        ui.RequestRepaint(2);
    }

    if (cres.hovered && !mouseOverOpenPopup && ui.IsMouseClicked(MouseButton::Right) && cardHitIdx != keel::kInvalidIndex) {
        m_activeAxesId = scene.axes[cardHitIdx].nodeId;
    }

    const bool overLegend = (cardHitIdx != keel::kInvalidIndex) &&
                            m_layoutBoxes[cardHitIdx].hasLegend &&
                            m_layoutBoxes[cardHitIdx].legendRect.Contains(mouse);
    bool subplotDrilledDown = false;
    if (canDrillDownSubplots && cardHitIdx != keel::kInvalidIndex && !overLegend && ui.IsMouseDoubleClicked()) {
        ui.ConsumeMouseClick();
        m_dragMode = DragMode::None;
        m_dragMoved = false;
        m_activeAxesId = scene.axes[cardHitIdx].nodeId;
        m_hoveredSubplotId = -1;
        opts.onFocusSubplot(m_activeAxesId);
        ui.RequestRepaint(2);
        subplotDrilledDown = true;
    } else if (cres.hovered && !mouseOverOpenPopup && cardHitIdx != keel::kInvalidIndex && hitIdx == keel::kInvalidIndex && ui.IsMouseClicked(MouseButton::Left)) {
        m_activeAxesId = scene.axes[cardHitIdx].nodeId;
    }

    if (!subplotDrilledDown && hitIdx != keel::kInvalidIndex) {
        const AxesSceneView& ax = scene.axes[hitIdx];
        const ResolvedAxesBox& box = m_layoutBoxes[hitIdx];
        AxesInteractiveState* st = FindOrCreateAxesState(ax);

        if (box.plotRect.Contains(mouse) && ax.polar) {
            if (PolarRenderer::ScreenToPolar(mouse, ax, *st, box, m_hoverDataX, m_hoverDataY)) {
                m_hasHoverReadout = true;
                m_hoverAxesId = ax.nodeId;
                out.hoverIsPolar = true;
            }
            if (m_tool == PlotTool::DataCursor) {
                const HitTestResult localHit = HitTester::FindNearestPoint(ax, *st, box.plotRect, mouse, 24.0f, box.showTickLabels);
                if (localHit.found) {
                    m_hasHoverTip = true;
                    m_hoverTip.axesNodeId = ax.nodeId;
                    m_hoverTip.seriesNodeId = localHit.seriesNodeId;
                    m_hoverTip.pointIndex = localHit.pointIndex;
                    m_hoverTip.x = localHit.exactX;
                    m_hoverTip.y = localHit.exactY;
                    m_hoverTip.z = localHit.exactZ;
                    m_hoverTip.c = localHit.exactC;
                    m_hoverTip.hasZ = localHit.hasZ;
                    m_hoverTip.hasC = localHit.hasC;
                    m_hoverTip.rightY = localHit.rightYAxis;
                    m_hoverTip.color = localHit.seriesColor;
                    m_hoverTip.label = localHit.seriesLabel.clone();
                } else {
                    m_hasHoverTip = false;
                }
            }
        } else if (box.plotRect.Contains(mouse) && !ax.polar && !ax.is3D) {
            m_hasHoverReadout = true;
            m_hoverAxesId = ax.nodeId;
            m_hoverDataX = TickEngine::ScreenToDataX(mouse.x, st->xLo, st->xHi, ax.xLog, ax.xReverse, box.plotRect);
            m_hoverDataY = TickEngine::ScreenToDataY(mouse.y, st->yLo, st->yHi, ax.yLog, ax.yReverse, box.plotRect);

            if (m_tool == PlotTool::DataCursor) {
                const HitTestResult localHit = HitTester::FindNearestPoint(ax, *st, box.plotRect, mouse, 24.0f, box.showTickLabels);
                if (localHit.found) {
                    m_hasHoverTip = true;
                    m_hoverTip.axesNodeId = ax.nodeId;
                    m_hoverTip.seriesNodeId = localHit.seriesNodeId;
                    m_hoverTip.pointIndex = localHit.pointIndex;
                    m_hoverTip.x = localHit.exactX;
                    m_hoverTip.y = localHit.exactY;
                    m_hoverTip.z = localHit.exactZ;
                    m_hoverTip.c = localHit.exactC;
                    m_hoverTip.hasZ = localHit.hasZ;
                    m_hoverTip.hasC = localHit.hasC;
                    m_hoverTip.rightY = localHit.rightYAxis;
                    m_hoverTip.color = localHit.seriesColor;
                    m_hoverTip.label = localHit.seriesLabel.clone();
                } else {
                    m_hasHoverTip = false;
                }
                if (opts.host != nullptr) {
                    AsyncHitTestQuery hq;
                    hq.figNodeId = scene.figNodeId;
                    hq.axesNodeId = ax.nodeId;
                    hq.queryX = m_hoverDataX;
                    hq.queryY = m_hoverDataY;
                    hq.xLo = st->xLo; hq.xHi = st->xHi;
                    hq.yLo = st->yLo; hq.yHi = st->yHi;
                    hq.y2Lo = st->y2Lo; hq.y2Hi = st->y2Hi;
                    hq.xLog = ax.xLog; hq.yLog = ax.yLog; hq.y2Log = ax.y2Log;
                    opts.host->RequestAsyncHitTest(hq);
                }
            }
        }

        // Wheel Zoom
        const Vec2 wheel = ui.GetMouseWheel();
        if (keel::abs(wheel.y) > 0.001f) {
            ui.ConsumeMouseWheel();
            m_activeAxesId = ax.nodeId;
            const keel::f64 factor = (wheel.y > 0.0f) ? 0.82 : (1.0 / 0.82);
            const Rect pr = box.plotRect;
            const keel::f64 axNorm = keel::clamp(keel::as<keel::f64>((mouse.x - pr.x) / keel::max(1.0f, pr.w)), 0.0, 1.0);
            const keel::f64 ayNorm = keel::clamp(1.0 - keel::as<keel::f64>((mouse.y - pr.y) / keel::max(1.0f, pr.h)), 0.0, 1.0);

            if (ax.is3D) {
                const keel::f64 oldZ = (st->zoom3D > 1e-6) ? st->zoom3D : 1.0;
                const keel::f64 newZ = keel::clamp(oldZ / factor, 0.25, 16.0);
                const keel::f64 ratio = newZ / oldZ;
                const keel::f64 mxOff = keel::as<keel::f64>(mouse.x - pr.Center().x) / keel::max(1.0, keel::as<keel::f64>(pr.w));
                const keel::f64 myOff = keel::as<keel::f64>(mouse.y - pr.Center().y) / keel::max(1.0, keel::as<keel::f64>(pr.h));
                st->zoom3D = newZ;
                st->pan3DX = mxOff * (1.0 - ratio) + st->pan3DX * ratio;
                st->pan3DY = myOff * (1.0 - ratio) + st->pan3DY * ratio;
                st->hasLocalView = true;
            } else {
                if (ax.polar) {
                    st->rHi = st->rLo + keel::max(1e-12, (st->rHi - st->rLo) * factor);
                } else if (overXRuler) {
                    TickEngine::ZoomInterval(st->xLo, st->xHi, axNorm, factor, ax.xLog, ax.xReverse);
                } else if (overYLeftRuler) {
                    TickEngine::ZoomInterval(st->yLo, st->yHi, ayNorm, factor, ax.yLog, ax.yReverse);
                } else if (overYRightRuler) {
                    TickEngine::ZoomInterval(st->y2Lo, st->y2Hi, ayNorm, factor, ax.y2Log, false);
                } else {
                    TickEngine::ZoomInterval(st->xLo, st->xHi, axNorm, factor, ax.xLog, ax.xReverse);
                    TickEngine::ZoomInterval(st->yLo, st->yHi, ayNorm, factor, ax.yLog, ax.yReverse);
                    if (ax.yyEnabled) {
                        TickEngine::ZoomInterval(st->y2Lo, st->y2Hi, ayNorm, factor, ax.y2Log, false);
                    }
                }
                st->hasLocalLimits = true;
                PropagateLinkedAxes(scene, ax, *st);
            }
            m_wheelLodPending = true;
            m_lastWheelSec = ui.GetCurrentTimeSec();
            m_baseCache.Invalidate();
            ui.RequestRepaint(2);
        }

        // Click / Double-click / Drag start
        if (!canDrillDownSubplots && ui.IsMouseDoubleClicked() && box.plotRect.Contains(mouse) &&
            !(box.hasLegend && box.legendRect.Contains(mouse))) {
            ui.ConsumeMouseClick();
            m_activeAxesId = ax.nodeId;
            RestoreAxesAutoView(scene, ax.nodeId, opts.host);
        } else if (ui.IsMouseClicked(MouseButton::Left)) {
            m_activeAxesId = ax.nodeId;
            bool clickedLegend = false;
            if (box.hasLegend && box.legendRect.Contains(mouse) && !ax.legendEntries.empty()) {
                const keel::f32 fs = box.legendFontSize;
                const keel::f32 rowH = keel::ceil(fs * 1.55f);
                const keel::i32 rowI = keel::as<keel::i32>(keel::floor((mouse.y - (box.legendRect.y + 5.0f)) / rowH));
                if (rowI >= 0 && keel::as<keel::usize>(rowI) < ax.legendEntries.size()) {
                    const keel::i32 sid = ax.legendEntries[keel::as<keel::usize>(rowI)].seriesNodeId;
                    if (opts.host != nullptr && sid > 0) {
                        clickedLegend = true;
                        opts.host->ToggleSeriesVisible(scene.figNodeId, ax.nodeId, sid);
                        m_baseCache.Invalidate();
                        ui.RequestRepaint(2);
                    } else if (opts.host == nullptr && sid >= 0) {
                        clickedLegend = true;
                        st->ToggleSeriesHidden(sid);
                        m_baseCache.Invalidate();
                        ui.RequestRepaint(2);
                    }
                }
            }

            if (!clickedLegend && box.plotRect.Contains(mouse)) {
                const bool shift = ui.GetKeyModifiers().shift;
                const PlotTool effTool = EffectiveToolForAxes(&ax);
                if (effTool == PlotTool::DataCursor) {
                    bool pinnedLocally = false;
                    if (m_hasHoverTip && m_hoverTip.axesNodeId == ax.nodeId) {
                        if (!shift) m_pinnedTips.clear();
                        m_pinnedTips.push_back(m_hoverTip.clone());
                        pinnedLocally = true;
                        ui.RequestRepaint(2);
                    } else if (!ax.is3D) {
                        const HitTestResult clickHit = HitTester::FindNearestPoint(ax, *st, box.plotRect, mouse, 28.0f, box.showTickLabels);
                        if (clickHit.found) {
                            if (!shift) m_pinnedTips.clear();
                            PlotDataTip tip;
                            tip.axesNodeId = ax.nodeId;
                            tip.seriesNodeId = clickHit.seriesNodeId;
                            tip.pointIndex = clickHit.pointIndex;
                            tip.x = clickHit.exactX;
                            tip.y = clickHit.exactY;
                            tip.z = clickHit.exactZ;
                            tip.c = clickHit.exactC;
                            tip.hasZ = clickHit.hasZ;
                            tip.hasC = clickHit.hasC;
                            tip.rightY = clickHit.rightYAxis;
                            tip.color = clickHit.seriesColor;
                            tip.label = clickHit.seriesLabel.clone();
                            m_pinnedTips.push_back(keel::move(tip));
                            pinnedLocally = true;
                            ui.RequestRepaint(2);
                        }
                    }
                    if (opts.host != nullptr && !ax.polar && !ax.is3D) {
                        m_pendingPinReplaceLast = pinnedLocally;
                        AsyncHitTestQuery hq;
                        hq.figNodeId = scene.figNodeId;
                        hq.axesNodeId = ax.nodeId;
                        hq.queryX = TickEngine::ScreenToDataX(mouse.x, st->xLo, st->xHi, ax.xLog, ax.xReverse, box.plotRect);
                        hq.queryY = TickEngine::ScreenToDataY(mouse.y, st->yLo, st->yHi, ax.yLog, ax.yReverse, box.plotRect);
                        hq.xLo = st->xLo; hq.xHi = st->xHi;
                        hq.yLo = st->yLo; hq.yHi = st->yHi;
                        hq.y2Lo = st->y2Lo; hq.y2Hi = st->y2Hi;
                        hq.xLog = ax.xLog; hq.yLog = ax.yLog; hq.y2Log = ax.y2Log;
                        hq.pinOnResult = true;
                        hq.appendPin = shift;
                        opts.host->RequestAsyncHitTest(hq);
                    }
                } else if (effTool == PlotTool::ZoomIn || effTool == PlotTool::ZoomOut) {
                    const keel::f64 factor = (effTool == PlotTool::ZoomIn) ? 0.68 : (1.0 / 0.68);
                    const Rect pr = box.plotRect;
                    if (ax.is3D) {
                        const keel::f64 oldZ = (st->zoom3D > 1e-6) ? st->zoom3D : 1.0;
                        const keel::f64 newZ = keel::clamp(oldZ / factor, 0.25, 16.0);
                        const keel::f64 ratio = newZ / oldZ;
                        const keel::f64 mxOff = keel::as<keel::f64>(mouse.x - pr.Center().x) / keel::max(1.0, keel::as<keel::f64>(pr.w));
                        const keel::f64 myOff = keel::as<keel::f64>(mouse.y - pr.Center().y) / keel::max(1.0, keel::as<keel::f64>(pr.h));
                        st->zoom3D = newZ;
                        st->pan3DX = mxOff * (1.0 - ratio) + st->pan3DX * ratio;
                        st->pan3DY = myOff * (1.0 - ratio) + st->pan3DY * ratio;
                        st->hasLocalView = true;
                        st->PushHistorySnapshot();
                        m_baseCache.Invalidate();
                    } else {
                        const keel::f64 axNorm = keel::clamp(keel::as<keel::f64>((mouse.x - pr.x) / keel::max(1.0f, pr.w)), 0.0, 1.0);
                        const keel::f64 ayNorm = keel::clamp(1.0 - keel::as<keel::f64>((mouse.y - pr.y) / keel::max(1.0f, pr.h)), 0.0, 1.0);
                        TickEngine::ZoomInterval(st->xLo, st->xHi, axNorm, factor, ax.xLog, ax.xReverse);
                        TickEngine::ZoomInterval(st->yLo, st->yHi, ayNorm, factor, ax.yLog, ax.yReverse);
                        CommitLimits(scene, *st, ax, opts.host);
                        out.limitsCommitted = true;
                    }
                } else if (ax.is3D && effTool == PlotTool::Orbit3D && !shift) {
                    m_dragMode = DragMode::Orbit3D;
                    m_dragAxesId = ax.nodeId;
                    m_dragMoved = false;
                    m_dragStartMouse = mouse;
                    m_dragCurMouse = mouse;
                    m_dragStartSnap = st->CurrentSnapshot();
                } else if (effTool == PlotTool::BoxZoom || shift) {
                    m_dragMode = DragMode::BoxZoom;
                    m_dragAxesId = ax.nodeId;
                    m_dragMoved = false;
                    m_dragStartMouse = mouse;
                    m_dragCurMouse = mouse;
                    m_dragStartSnap = st->CurrentSnapshot();
                } else {
                    m_dragMode = DragMode::Pan;
                    m_dragAxesId = ax.nodeId;
                    m_dragMoved = false;
                    m_dragStartMouse = mouse;
                    m_dragCurMouse = mouse;
                    m_dragStartSnap = st->CurrentSnapshot();
                }
            }
        } else if (ui.IsMouseClicked(MouseButton::Middle) && box.plotRect.Contains(mouse)) {
            m_activeAxesId = ax.nodeId;
            m_dragMode = DragMode::Pan;
            m_dragAxesId = ax.nodeId;
            m_dragMoved = false;
            m_dragStartMouse = mouse;
            m_dragCurMouse = mouse;
            m_dragStartSnap = st->CurrentSnapshot();
        }
    }

    // Active drag update & release
    if (m_dragMode != DragMode::None) {
        const bool held = ui.IsMouseDown(MouseButton::Left) || ui.IsMouseDown(MouseButton::Middle);
        m_dragCurMouse = mouse;
        const AxesSceneView* dax = FindAxes(scene, m_dragAxesId);
        AxesInteractiveState* st = (dax != nullptr) ? FindOrCreateAxesState(*dax) : nullptr;
        Rect pr{};
        for (keel::usize b = 0u; b < m_layoutBoxes.size(); ++b) {
            if (m_layoutBoxes[b].axesNodeId == m_dragAxesId) {
                pr = m_layoutBoxes[b].plotRect;
                break;
            }
        }

        if (held && dax != nullptr && st != nullptr && pr.w > 8.0f && pr.h > 8.0f) {
            const keel::f32 dx = mouse.x - m_dragStartMouse.x;
            const keel::f32 dy = mouse.y - m_dragStartMouse.y;
            if (!m_dragMoved && (keel::abs(dx) > 1.5f || keel::abs(dy) > 1.5f)) {
                m_dragMoved = true;
            }
            if (m_dragMode == DragMode::Pan && m_dragMoved) {
                if (dax->is3D) {
                    st->pan3DX = m_dragStartSnap.pan3DX + keel::as<keel::f64>(dx / pr.w);
                    st->pan3DY = m_dragStartSnap.pan3DY + keel::as<keel::f64>(dy / pr.h);
                    st->hasLocalView = true;
                    m_baseCache.Invalidate();
                } else {
                    st->xLo = m_dragStartSnap.xLo;
                    st->xHi = m_dragStartSnap.xHi;
                    st->yLo = m_dragStartSnap.yLo;
                    st->yHi = m_dragStartSnap.yHi;
                    st->y2Lo = m_dragStartSnap.y2Lo;
                    st->y2Hi = m_dragStartSnap.y2Hi;
                    TickEngine::PanInterval(st->xLo, st->xHi, -keel::as<keel::f64>(dx / pr.w), dax->xLog, dax->xReverse);
                    TickEngine::PanInterval(st->yLo, st->yHi, keel::as<keel::f64>(dy / pr.h), dax->yLog, dax->yReverse);
                    if (dax->yyEnabled) {
                        TickEngine::PanInterval(st->y2Lo, st->y2Hi, keel::as<keel::f64>(dy / pr.h), dax->y2Log, false);
                    }
                    st->hasLocalLimits = true;
                    PropagateLinkedAxes(scene, *dax, *st);
                    m_baseCache.Invalidate();
                }
            } else if (m_dragMode == DragMode::Orbit3D && m_dragMoved) {
                st->viewAz = m_dragStartSnap.viewAz - keel::as<keel::f64>(dx) * 0.45;
                st->viewEl = keel::clamp(m_dragStartSnap.viewEl + keel::as<keel::f64>(dy) * 0.45, -89.9, 89.9);
                st->hasLocalView = true;
                m_baseCache.Invalidate();
            }
            ui.RequestRepaint(2);
        } else if (!held) {
            if (dax != nullptr && st != nullptr && pr.w > 8.0f && pr.h > 8.0f) {
                if (m_dragMode == DragMode::Pan) {
                    if (m_dragMoved) {
                        if (dax->is3D) {
                            st->hasLocalView = true;
                            st->PushHistorySnapshot();
                            m_baseCache.Invalidate();
                        } else {
                            CommitLimits(scene, *st, *dax, opts.host);
                            out.limitsCommitted = true;
                        }
                    }
                } else if (m_dragMode == DragMode::Orbit3D) {
                    if (m_dragMoved) {
                        CommitView3D(scene, *st, opts.host);
                        out.view3DCommitted = true;
                    } else {
                        st->viewAz = m_dragStartSnap.viewAz;
                        st->viewEl = m_dragStartSnap.viewEl;
                    }
                } else if (m_dragMode == DragMode::BoxZoom) {
                    const keel::f32 x0 = keel::clamp(keel::min(m_dragStartMouse.x, m_dragCurMouse.x), pr.x, pr.Right());
                    const keel::f32 x1 = keel::clamp(keel::max(m_dragStartMouse.x, m_dragCurMouse.x), pr.x, pr.Right());
                    const keel::f32 y0 = keel::clamp(keel::min(m_dragStartMouse.y, m_dragCurMouse.y), pr.y, pr.Bottom());
                    const keel::f32 y1 = keel::clamp(keel::max(m_dragStartMouse.y, m_dragCurMouse.y), pr.y, pr.Bottom());
                    if ((x1 - x0) > 6.0f && (y1 - y0) > 6.0f && !dax->polar) {
                        if (dax->is3D) {
                            const keel::f64 boxW = keel::as<keel::f64>(x1 - x0);
                            const keel::f64 boxH = keel::as<keel::f64>(y1 - y0);
                            const keel::f64 scaleMul = keel::min(keel::as<keel::f64>(pr.w) / boxW, keel::as<keel::f64>(pr.h) / boxH);
                            const keel::f64 oldZ = (st->zoom3D > 1e-6) ? st->zoom3D : 1.0;
                            const keel::f64 newZ = keel::clamp(oldZ * scaleMul, 0.25, 16.0);
                            const keel::f64 ratio = newZ / oldZ;
                            const keel::f64 bxOff = keel::as<keel::f64>(0.5f * (x0 + x1) - pr.Center().x) / keel::max(1.0, keel::as<keel::f64>(pr.w));
                            const keel::f64 byOff = keel::as<keel::f64>(0.5f * (y0 + y1) - pr.Center().y) / keel::max(1.0, keel::as<keel::f64>(pr.h));
                            st->zoom3D = newZ;
                            st->pan3DX = (st->pan3DX - bxOff) * ratio;
                            st->pan3DY = (st->pan3DY - byOff) * ratio;
                            st->hasLocalView = true;
                            st->PushHistorySnapshot();
                            m_baseCache.Invalidate();
                        } else {
                            const keel::f64 dx0 = TickEngine::ScreenToDataX(x0, st->xLo, st->xHi, dax->xLog, dax->xReverse, pr);
                            const keel::f64 dx1 = TickEngine::ScreenToDataX(x1, st->xLo, st->xHi, dax->xLog, dax->xReverse, pr);
                            const keel::f64 dy0 = TickEngine::ScreenToDataY(y1, st->yLo, st->yHi, dax->yLog, dax->yReverse, pr);
                            const keel::f64 dy1 = TickEngine::ScreenToDataY(y0, st->yLo, st->yHi, dax->yLog, dax->yReverse, pr);
                            st->xLo = keel::min(dx0, dx1);
                            st->xHi = keel::max(dx0, dx1);
                            st->yLo = keel::min(dy0, dy1);
                            st->yHi = keel::max(dy0, dy1);
                            CommitLimits(scene, *st, *dax, opts.host);
                            out.limitsCommitted = true;
                        }
                    }
                }
            }
            m_dragMode = DragMode::None;
            m_dragMoved = false;
            ui.RequestRepaint(2);
        }
    }

    // Manipulation cursors (Default at rest; Grabbing during active pan/orbit; Crosshair for BoxZoom / DataCursor)
    if ((m_dragMode == DragMode::Pan || m_dragMode == DragMode::Orbit3D) && m_dragMoved) {
        ui.SetCursor(CursorType::Grabbing);
    } else if (m_dragMode == DragMode::BoxZoom) {
        ui.SetCursor(CursorType::Crosshair);
    } else if (cres.hovered && !ui.IsPointInOpenPopup(mouse) &&
               hitIdx != keel::kInvalidIndex && m_layoutBoxes[hitIdx].plotRect.Contains(mouse)) {
        const bool shiftBoxZoom = ui.GetKeyModifiers().shift &&
                                  m_tool != PlotTool::ZoomIn && m_tool != PlotTool::ZoomOut;
        if (m_tool == PlotTool::BoxZoom || m_tool == PlotTool::DataCursor || shiftBoxZoom) {
            ui.SetCursor(CursorType::Crosshair);
        }
    }

    // Keyboard shortcuts while canvas is hovered/focused (no ConsumeShortcut!)
    if (cres.hovered || cres.focused) {
        if (ui.IsKeyPressed(Key::Escape) && !m_pinnedTips.empty()) {
            m_pinnedTips.clear();
            m_pendingPinReplaceLast = false;
            ui.RequestRepaint(2);
        } else if (ui.IsKeyPressed(Key::Home) || ui.IsKeyPressed(Key::R)) {
            RestoreAxesAutoView(scene, m_activeAxesId, opts.host);
        }
    }

    // Right-click context menu
    if (auto cmenu = ContextMenuOnRightClick(ui, cres, {.size = UiSize::Sm})) {
        if (scene.axes.size() > 1u) {
            if (curSubplotFocused) {
                if (cmenu.Item("Show All Subplots", {.icon = Icon::Collapse()})) {
                    if (opts.onShowAllSubplots) opts.onShowAllSubplots();
                }
            } else if (opts.onFocusSubplot) {
                if (cmenu.Item("Focus Subplot", {.icon = Icon::Expand(), .disabled = (m_activeAxesId < 0)})) {
                    opts.onFocusSubplot(m_activeAxesId);
                }
            }
            cmenu.Separator();
        }
        if (opts.onOpenOverview) {
            if (cmenu.Item("Figures Overview", {.icon = Icon::ArrowUp()})) {
                opts.onOpenOverview();
            }
            cmenu.Separator();
        }
        if (cmenu.Item("Restore Auto View", {.disabled = (m_activeAxesId < 0)})) {
            RestoreAxesAutoView(scene, m_activeAxesId, opts.host);
        }
        if (cmenu.Item("Clear Pinned Data Tips", {.disabled = m_pinnedTips.empty()})) {
            m_pinnedTips.clear();
            m_pendingPinReplaceLast = false;
        }
        if (activeAx != nullptr) {
            cmenu.Separator();
            if (cmenu.Item("Toggle Grid")) {
                const bool gon = activeAx->xGrid || activeAx->yGrid;
                if (opts.host != nullptr) {
                    opts.host->SetAxesGrid(scene.figNodeId, m_activeAxesId, !gon, false);
                } else if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasGridOverride = true;
                    st->overrideMajorGrid = !gon;
                    st->overrideMinorGrid = false;
                }
                m_baseCache.Invalidate();
                ui.RequestRepaint(2);
            }
            if (cmenu.Item("Toggle Legend")) {
                if (opts.host != nullptr) {
                    opts.host->ToggleAxesLegend(scene.figNodeId, m_activeAxesId);
                } else if (AxesInteractiveState* st = FindOrCreateAxesState(*activeAx)) {
                    st->hasLegendOverride = true;
                    st->overrideLegendVisible = !activeAx->legendVisible;
                }
                m_baseCache.Invalidate();
                ui.RequestRepaint(2);
            }
        }
        cmenu.Separator();
        if (cmenu.Item("Export PNG Image...")) {
            TriggerExportDialog(ui, rawScene, ExportFormat::Png, opts.host, opts.defaultExportDir);
        }
        if (cmenu.Item("Export Vector SVG...")) {
            TriggerExportDialog(ui, rawScene, ExportFormat::Svg, opts.host, opts.defaultExportDir);
        }
    }

    // Aggregate point/LOD metrics for caller status bar
    keel::u64 totalPts = 0u;
    keel::usize renderPts = 0u;
    bool anyDec = false;
    for (keel::usize a = 0u; a < scene.axes.size(); ++a) {
        if (effectiveFocusedId >= 0 && scene.axes[a].nodeId != effectiveFocusedId) continue;
        for (keel::usize s = 0u; s < scene.axes[a].series.size(); ++s) {
            const SeriesSceneView& sd = scene.axes[a].series[s];
            totalPts += sd.rawPointCount;
            renderPts += sd.x.size();
            anyDec = anyDec || sd.isPreDecimated;
        }
    }

    out.hasHoverReadout = m_hasHoverReadout;
    out.hoverAxesId = m_hoverAxesId;
    out.hoverSubplotId = m_hoveredSubplotId;
    out.hoverDataX = m_hoverDataX;
    out.hoverDataY = m_hoverDataY;
    out.activeAxesId = m_activeAxesId;
    out.focusedAxesId = effectiveFocusedId;
    out.totalRawPoints = totalPts;
    out.totalRenderPoints = renderPts;
    out.anyDecimated = anyDec;
    out.statusBanner = m_statusBanner.clone();
    return out;
}

} // namespace guikit::plot

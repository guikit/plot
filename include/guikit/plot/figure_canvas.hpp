#pragma once

#include "guikit/context.hpp"
#include "guikit/core/geometry.hpp"
#include "guikit/core/id.hpp"
#include "guikit/core/sizing.hpp"
#include "guikit/plot/figure_toolbar.hpp"
#include "guikit/plot/i_figure_host.hpp"
#include "guikit/plot/plot_types.hpp"
#include "guikit/style/state_color.hpp"
#include "keel/arena.h"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/function.h"
#include "keel/optional.h"
#include "keel/smart_ptr.h"
#include "keel/string.h"

namespace guikit::plot {

/// Options for `FigureCanvas::Render`.
struct FigureCanvasOptions {
    bool showToolbar = false;
    bool showNewFigureButton = false;
    bool showClearButton = false;
    bool showPopoutButton = false;
    bool showVectorPrintExport = false;
    bool hostConnected = true;
    bool disableDragInteraction = false;
    keel::i32 focusedAxesId = -1;
    keel::StringRef defaultExportDir{};
    AxisSize width{SizeMode::Stretch};
    AxisSize height{SizeMode::Stretch};
    Border border{};
    keel::Optional<IFigureHost&> host = keel::kNullOpt;

    /// Optional extra context-menu / chrome callbacks injected by `FiguresExplorer` or callers.
    keel::Function<void()> onShowAllSubplots{};
    keel::Function<void(keel::i32 axesId)> onFocusSubplot{};
    keel::Function<void()> onOpenOverview{};
    keel::Function<void()> onNewFigure{};
    keel::Function<void()> onClearFigure{};
    keel::Function<void()> onPopout{};
};

/// Live telemetry & interaction result returned by `FigureCanvas::Render`.
struct FigureCanvasResponse {
    bool hasHoverReadout = false;
    keel::i32 hoverAxesId = -1;
    keel::i32 hoverSubplotId = -1;
    keel::f64 hoverDataX = 0.0;
    keel::f64 hoverDataY = 0.0;
    bool hoverIsPolar = false;
    keel::i32 activeAxesId = -1;
    keel::i32 focusedAxesId = -1;
    bool limitsCommitted = false;
    bool view3DCommitted = false;
    keel::u64 totalRawPoints = 0u;
    keel::usize totalRenderPoints = 0u;
    bool anyDecimated = false;
    keel::String statusBanner{};
};

/// Reusable interactive single-figure canvas with 60+ FPS Pan/Zoom/BoxZoom/3D Orbit,
/// linked axes synchronization, 64-step history, base-layer pixel cache, DataTips,
/// and built-in SVG/PNG export.
class FigureCanvas {
public:
    FigureCanvas() noexcept;
    ~FigureCanvas() noexcept;

    void Reset() noexcept;
    void InvalidateCache() noexcept {
        m_baseCache.Invalidate();
        m_surfaceCache.Invalidate();
        m_lastLayoutAxesCount = 0u;
        ++m_layerEpoch;
    }
    void ClearPinnedTips() noexcept { m_pinnedTips.clear(); }

    FigureCanvasResponse Render(
        Context& ui,
        const FigureSceneView& rawScene,
        const FigureCanvasOptions& opts = {}
    );

    [[nodiscard]] PlotTool ActiveTool() const noexcept { return m_tool; }
    void SetActiveTool(PlotTool tool) noexcept { m_tool = tool; m_userSelectedTool = true; }

    [[nodiscard]] keel::i32 LastFigureId() const noexcept { return m_lastFigNodeId; }
    [[nodiscard]] keel::i32 ActiveAxesId() const noexcept { return m_activeAxesId; }
    void SetActiveAxesId(keel::i32 axesId) noexcept { m_activeAxesId = axesId; }
    [[nodiscard]] keel::i32 HoveredSubplotId() const noexcept { return m_hoveredSubplotId; }

    [[nodiscard]] Id CanvasWidgetId() const noexcept { return m_canvasId; }
    [[nodiscard]] keel::ArrayRef<AxesInteractiveState> InteractiveStates() const noexcept { return m_axesStates; }
    [[nodiscard]] keel::ArrayRef<AxesInteractiveState> InteractiveStates() noexcept { return m_axesStates; }
    [[nodiscard]] keel::ArrayRef<ResolvedAxesBox> LayoutBoxes() const noexcept { return m_layoutBoxes; }
    [[nodiscard]] keel::ArrayRef<PlotDataTip> PinnedDataTips() const noexcept { return m_pinnedTips; }

    void RestoreAxesAutoView(const FigureSceneView& scene, keel::i32 axesId, keel::Optional<IFigureHost&> host = keel::kNullOpt);
    void RestoreSingleAxisAutoView(const FigureSceneView& scene, keel::i32 axesId, keel::u8 axisMask, keel::Optional<IFigureHost&> host = keel::kNullOpt);
    void SetAxesAutoFitMask(const FigureSceneView& scene, keel::i32 axesId, keel::u8 mask, keel::Optional<IFigureHost&> host = keel::kNullOpt);
    void ToggleAxesAutoFit(const FigureSceneView& scene, keel::i32 axesId, keel::u8 axisBit, keel::Optional<IFigureHost&> host = keel::kNullOpt);
    void ApplyHistoryStep(const FigureSceneView& scene, bool forward, keel::Optional<IFigureHost&> host = keel::kNullOpt);
    void ApplyStepZoom(const FigureSceneView& scene, keel::f64 factor, keel::Optional<IFigureHost&> host = keel::kNullOpt);
    void TriggerExportDialog(Context& ui, const FigureSceneView& rawScene, ExportFormat fmt, keel::Optional<IFigureHost&> host = keel::kNullOpt, keel::StringRef defaultDir = {});

    [[nodiscard]] bool ExportToFile(
        const FigureSceneView& rawScene,
        ExportFormat fmt,
        keel::StringRef filePath,
        keel::Optional<IFigureHost&> host = keel::kNullOpt,
        keel::u32 widthPx = 1400u,
        keel::u32 heightPx = 980u,
        keel::i32 focusedAxesId = -2
    );

private:
    enum class DragMode : keel::u8 {
        None = 0u,
        Pan = 1u,
        BoxZoom = 2u,
        Orbit3D = 3u,
    };

    enum class RulerZone : keel::u8 {
        None = 0u,
        X = 1u,
        YLeft = 2u,
        YRight = 3u,
    };

    [[nodiscard]] FigureSceneView ApplyLocalFigureOverrides(const FigureSceneView& rawScene, bool ideIsDark) const noexcept;
    [[nodiscard]] AxesInteractiveState* FindOrCreateAxesState(const AxesSceneView& ax);
    [[nodiscard]] const AxesInteractiveState* FindAxesState(keel::i32 axesId) const noexcept;
    [[nodiscard]] const AxesSceneView* FindAxes(const FigureSceneView& scene, keel::i32 axesId) const noexcept;
    [[nodiscard]] PlotTool EffectiveToolForAxes(const AxesSceneView* ax) const noexcept;
    [[nodiscard]] bool IsDataAspectLocked(const AxesSceneView& ax) const noexcept;
    bool ApplyAutoFitToState(const AxesSceneView& ax, AxesInteractiveState& st) const noexcept;
    void SyncStatesFromScene(const FigureSceneView& scene);
    void PropagateLinkedAxes(const FigureSceneView& scene, const AxesSceneView& srcAx, const AxesInteractiveState& srcSt);
    void EmitViewportOverrides(const FigureSceneView& scene, keel::Optional<IFigureHost&> host);
    void CommitLimits(const FigureSceneView& scene, AxesInteractiveState& st, const AxesSceneView& ax, keel::Optional<IFigureHost&> host, keel::u8 axisMask = kAxisMaskAll);
    void CommitView3D(const FigureSceneView& scene, AxesInteractiveState& st, keel::Optional<IFigureHost&> host);
    void CancelPendingWheelCommit(keel::i32 axesId = -1) noexcept;

    struct FigureLocalStyleState {
        bool hasCanvasThemeOverride = false;
        FigureCanvasTheme canvasThemeOverride = FigureCanvasTheme::Default;
        bool hasSeriesPaletteOverride = false;
        SeriesPalette seriesPaletteOverride = SeriesPalette::Classic;
        bool customSeriesPaletteOverride = false;
        bool hasSuperTitleVisibleOverride = false;
        bool superTitleVisibleOverride = true;

        bool rawInit = false;
        FigureCanvasTheme lastRawCanvasTheme = FigureCanvasTheme::Default;
        SeriesPalette lastRawSeriesPalette = SeriesPalette::Classic;
        bool lastRawCustomSeriesPalette = false;
        bool lastRawSuperTitleVisible = true;

        void Reset() noexcept {
            *this = FigureLocalStyleState{};
        }

        void ReconcileRawFigureChanges(const FigureSceneView& rawScene) noexcept {
            if (!rawInit) {
                lastRawCanvasTheme = rawScene.canvasTheme;
                lastRawSeriesPalette = rawScene.seriesPalette;
                lastRawCustomSeriesPalette = rawScene.hasCustomSeriesPalette;
                lastRawSuperTitleVisible = rawScene.superTitleVisible;
                rawInit = true;
                return;
            }
            if (rawScene.canvasTheme != lastRawCanvasTheme) {
                lastRawCanvasTheme = rawScene.canvasTheme;
                hasCanvasThemeOverride = false;
            }
            if (rawScene.seriesPalette != lastRawSeriesPalette ||
                rawScene.hasCustomSeriesPalette != lastRawCustomSeriesPalette) {
                lastRawSeriesPalette = rawScene.seriesPalette;
                lastRawCustomSeriesPalette = rawScene.hasCustomSeriesPalette;
                hasSeriesPaletteOverride = false;
            }
            if (rawScene.superTitleVisible != lastRawSuperTitleVisible) {
                lastRawSuperTitleVisible = rawScene.superTitleVisible;
                hasSuperTitleVisibleOverride = false;
            }
        }
    };

    FigureLocalStyleState m_figStyle{};
    keel::u64 m_layerInstanceId = 0u;
    keel::u64 m_layerEpoch = 1u;
    keel::i32 m_lastFigNodeId = -1;
    keel::u64 m_lastSceneGen = 0u;
    keel::i32 m_activeAxesId = -1;
    bool m_hasLastIdeDark = false;
    bool m_lastIdeDark = false;
    PlotTool m_tool = PlotTool::Pan;
    bool m_userSelectedTool = false;
    ExportBackgroundMode m_exportBgMode = ExportBackgroundMode::AsShown;

    keel::Array<AxesInteractiveState> m_axesStates{};
    keel::Array<ResolvedAxesBox> m_layoutBoxes{};
    Rect m_superTitleRect{};
    Rect m_lastLayoutBounds{};
    keel::i32 m_lastLayoutFocusedId = -2;
    keel::i32 m_lastLayoutFigNodeId = -1;
    keel::usize m_lastLayoutAxesCount = 0u;
    PlotBaseLayerCache m_baseCache{};
    PlotSurfaceCache m_surfaceCache{};

    struct AxesBakedGeom {
        keel::i32 axesNodeId = -1;
        keel::u64 contentHash = 0u;
        keel::u32 consecutiveHashMisses = 0u;
        Vec2 tileSize{};
        Rect localPlotRect{};
    };
    keel::Array<AxesBakedGeom> m_axesBakedGeoms{};
    Rect m_prevObservedBounds{};
    Vec2 m_prevUiViewport{};
    keel::f32 m_prevOptFixedW = -1.0f;
    keel::f32 m_prevOptFixedH = -1.0f;
    keel::f64 m_lastResizeSec = -100.0;
    keel::u64 m_lastResizeFrame = 0u;
    keel::f64 m_frameTimeSec = 0.0;
    keel::u64 m_frameIndex = 0u;
    keel::u32 m_frozenFinalizeApproxW = 0u;
    keel::u32 m_frameFinalizedBucket = 0u;
    bool m_resizeActive = false;
    bool m_pendingResizeViewportNotify = false;

    Id m_canvasId{Id::Null()};
    Rect m_lastCanvasBounds{};
    keel::u32 m_lastNotifiedViewportW = 0u;
    keel::u32 m_lastNotifiedViewportH = 0u;
    DragMode m_dragMode = DragMode::None;
    RulerZone m_dragRuler = RulerZone::None;
    keel::u8 m_dragPanAxisMask = 0u;
    keel::i32 m_dragAxesId = -1;
    bool m_dragMoved = false;
    bool m_dragCtrl = false;
    bool m_dragAlt = false;
    Vec2 m_dragStartMouse{};
    Vec2 m_dragCurMouse{};
    Vec2 m_dragLastMovedMouse{};
    Vec2 m_prevDragMotionMouse{};
    keel::f64 m_lastDragMotionSec = -100.0;
    bool m_hostMotionNotified = false;
    AxesViewSnapshot m_dragStartSnap{};
    keel::i32 m_hoveredRulerAxesId = -1;
    RulerZone m_hoveredRulerZone = RulerZone::None;
    bool m_hoveredAutoBadge = false;
    bool m_hoveredAutoBadgeRight = false;
    bool m_wheelLodPending = false;
    keel::u8 m_pendingWheelAxisMask = 0u;
    keel::i32 m_wheelAxesId = -1;
    keel::f64 m_lastWheelSec = 0.0;
    keel::f64 m_lastPanLodSec = -100.0;
    keel::u64 m_lastEmittedHostLodHash = 0u;

    bool m_hasHoverReadout = false;
    keel::i32 m_hoverAxesId = -1;
    keel::i32 m_hoveredSubplotId = -1;
    keel::f64 m_hoverDataX = 0.0;
    keel::f64 m_hoverDataY = 0.0;
    bool m_hasHoverTip = false;
    bool m_pendingPinReplaceLast = false;
    PlotDataTip m_hoverTip{};
    keel::Array<PlotDataTip> m_pinnedTips{};
    keel::String m_statusBanner{};

    struct PendingAsyncExport {
        bool active = false;
        ExportFormat fmt = ExportFormat::Png;
        keel::String path{};
        bool downloadToHost = false;
    };
    PendingAsyncExport m_pendingAsyncExport{};
    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};

    // Persistent per-frame scene storage (stays alive until `Context::EndFrame` executes `CanvasWidget` draw thunk).
    keel::Arena m_frameArena{4u * 1024u * 1024u};
    bool m_hasFinalizedScene = false;
    keel::u64 m_finalizedSceneKey = 0u;
    FigureSceneView m_frameScene{};
    keel::i32 m_frameFocusedId = -1;
    Color m_frameActiveAccent{};
    UiTheme m_frameTheme{};
};

} // namespace guikit::plot

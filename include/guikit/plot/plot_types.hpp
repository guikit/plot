#pragma once

#include "guikit/core/geometry.hpp"
#include "guikit/graphics/color.hpp"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/ref.h"
#include "keel/string.h"

namespace guikit::plot {

/// Supported scientific chart primitives across 2D Cartesian, Statistical, Matrix/Contour, Polar, and 3D axes.
enum class ChartKind : keel::u8 {
    Line = 0u,
    Stairs = 1u,
    Stem = 2u,
    Area = 3u,
    ErrorBar = 4u,
    Scatter = 5u,
    Bar = 6u,
    Histogram = 7u,
    Histogram2 = 8u,
    BoxChart = 9u,
    Patch = 10u,
    Rectangle = 11u,
    Quiver = 12u,
    Surface = 13u,
    Contour = 14u,
    ImageIndexed = 15u,
    ImageRgb = 16u,
    Heatmap = 17u,
    Text = 18u,
    ConstantLine = 19u,
};

/// Stroke dash pattern for lines, borders, and legend swatches.
enum class LineStyle : keel::u8 {
    Solid = 0u,
    Dashed = 1u,
    Dotted = 2u,
    DashDot = 3u,
    None = 4u,
};

/// Color binding policy for series faces, edges, and markers.
enum class ColorMode : keel::u8 {
    Fixed = 0u,
    None = 1u,
    Flat = 2u,
    Interp = 3u,
    Auto = 4u,
};

/// Interactive navigation / inspection tool selected on the Figure toolbar.
enum class PlotTool : keel::u8 {
    Pan = 0u,
    BoxZoom = 1u,
    ZoomIn = 2u,
    ZoomOut = 3u,
    DataCursor = 4u,
    Orbit3D = 5u,
};

/// Supported figure export formats.
enum class ExportFormat : keel::u8 {
    Png = 0u,
    Svg = 1u,
    Pdf = 2u,
    Eps = 3u,
};

/// Aspect ratio presets for thumbnail cards inside `FiguresGallery`.
enum class PreviewAspect : keel::u8 {
    Widescreen16x9 = 0u,
    Standard4x3 = 1u,
    Square1x1 = 2u,
};

/// Hierarchical navigation level inside `FiguresExplorer`.
enum class FigureNavLevel : keel::u8 {
    Overview = 0u,
    SingleFigure = 1u,
    SingleSubplot = 2u,
};

/// Non-owning statistical summary of a single box-and-whisker group.
struct BoxSummaryView {
    keel::f64 xPos = 1.0;
    keel::f64 boxWidth = 0.5;
    keel::f64 q1 = 0.0;
    keel::f64 median = 0.0;
    keel::f64 q3 = 0.0;
    keel::f64 whiskerLo = 0.0;
    keel::f64 whiskerHi = 0.0;
    keel::ArrayRef<keel::f64> outliers{};
};

/// Non-owning view of a single plotted series inside an axes scene.
struct SeriesSceneView {
    keel::i32 nodeId = -1;
    ChartKind kind = ChartKind::Line;
    bool visible = true;
    bool handleVisible = true;
    bool rightYAxis = false;
    bool is3D = false;
    bool isPreDecimated = false;
    bool contourFilled = false;
    bool contourAtZMin = false;
    bool barStacked = false;
    bool barHorizontal = false;
    bool quiverAutoscale = true;
    bool fontBold = false;
    bool fontItalic = false;
    bool textClip = false;
    bool textBox = false;
    keel::u8 halign = 0u;
    keel::u8 valign = 2u;
    keel::u8 cdataCols = 0u;
    keel::u64 rawPointCount = 0u;
    keel::u32 gridRows = 0u;
    keel::u32 gridCols = 0u;
    keel::u32 imageRows = 0u;
    keel::u32 imageCols = 0u;

    keel::StringRef label{};
    keel::StringRef marker{};

    keel::ArrayRef<keel::f64> x{};
    keel::ArrayRef<keel::f64> y{};
    keel::ArrayRef<keel::f64> z{};
    keel::ArrayRef<keel::f64> aux1{};
    keel::ArrayRef<keel::f64> aux2{};
    keel::ArrayRef<keel::f64> sizes{};
    keel::ArrayRef<keel::f64> cdata{};
    keel::ArrayRef<keel::u8> imagePixels{};
    keel::ArrayRef<BoxSummaryView> boxes{};

    Color color{0u, 114u, 189u, 255u};
    Color faceColor{0u, 114u, 189u, 255u};
    Color edgeColor{38u, 38u, 38u, 255u};
    Color markerFaceColor{0u, 114u, 189u, 255u};
    Color markerEdgeColor{0u, 114u, 189u, 255u};
    ColorMode faceMode = ColorMode::Fixed;
    ColorMode edgeMode = ColorMode::Fixed;
    ColorMode markerFaceMode = ColorMode::None;
    ColorMode markerEdgeMode = ColorMode::Auto;
    LineStyle lineStyle = LineStyle::Solid;
    keel::f32 lineWidth = 1.0f;
    keel::f32 markerSize = 6.0f;
    keel::f32 faceAlpha = 1.0f;
    keel::f64 barWidth = 0.8;
    keel::f64 baseValue = 0.0;
    keel::f64 quiverScale = 0.9;
    keel::f64 cMin = 0.0;
    keel::f64 cMax = 1.0;
    keel::f32 fontSize = 10.0f;
    keel::f32 textRotation = 0.0f;
    keel::f32 textMargin = 3.0f;
};

/// Non-owning view of a single legend row.
struct LegendEntryView {
    keel::i32 seriesNodeId = -1;
    bool seriesVisible = true;
    bool isPatch = false;
    Color color{0u, 114u, 189u, 255u};
    Color faceColor{0u, 114u, 189u, 255u};
    ColorMode faceMode = ColorMode::Fixed;
    LineStyle lineStyle = LineStyle::Solid;
    keel::f32 lineWidth = 1.0f;
    keel::StringRef marker{};
    keel::StringRef label{};
};

/// Non-owning view of a single axes (2D Cartesian, Heatmap, Polar, or 3D) inside a figure scene.
struct AxesSceneView {
    keel::i32 nodeId = -1;
    bool isHeatmap = false;
    bool polar = false;
    bool is3D = false;
    bool visible = true;
    bool boxOn = true;
    bool xGrid = false;
    bool yGrid = false;
    bool zGrid = false;
    bool gridMinor = false;
    bool xLog = false;
    bool yLog = false;
    bool y2Log = false;
    bool zLog = false;
    bool xReverse = false;
    bool yReverse = false;
    bool zReverse = false;
    bool yyEnabled = false;
    bool hasYLeftColor = false;
    bool hasYRightColor = false;
    bool hasDataAspect = false;
    bool hasPba = false;
    bool thetaClockwise = false;
    bool colorbarVisible = false;
    bool legendVisible = false;
    bool legendBoxOn = true;
    bool fontBold = false;
    bool fontItalic = false;
    bool cellLabelVisible = true;
    bool linkX = false;
    bool linkY = false;
    keel::i32 linkGroupId = -1;

    bool hasExplicitXLim = false;
    bool hasExplicitYLim = false;
    bool hasExplicitY2Lim = false;
    bool hasExplicitZLim = false;
    bool hasExplicitRLim = false;
    bool hasExplicitCLim = false;

    keel::f64 posLeft = 0.13;
    keel::f64 posBottom = 0.11;
    keel::f64 posWidth = 0.775;
    keel::f64 posHeight = 0.815;

    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    keel::f64 zLo = 0.0;
    keel::f64 zHi = 1.0;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
    keel::f64 cLo = 0.0;
    keel::f64 cHi = 1.0;

    keel::f64 autoXLo = 0.0;
    keel::f64 autoXHi = 1.0;
    keel::f64 autoYLo = 0.0;
    keel::f64 autoYHi = 1.0;
    keel::f64 autoY2Lo = 0.0;
    keel::f64 autoY2Hi = 1.0;
    keel::f64 autoZLo = 0.0;
    keel::f64 autoZHi = 1.0;
    keel::f64 autoRLo = 0.0;
    keel::f64 autoRHi = 1.0;

    keel::f64 darX = 1.0;
    keel::f64 darY = 1.0;
    keel::f64 darZ = 1.0;
    keel::f64 pbaX = 1.0;
    keel::f64 pbaY = 1.0;
    keel::f64 pbaZ = 1.0;

    keel::f64 viewAz = 0.0;
    keel::f64 viewEl = 90.0;
    keel::f64 rAxisDeg = 80.0;

    Color yLeftColor{38u, 38u, 38u, 255u};
    Color yRightColor{217u, 83u, 25u, 255u};

    keel::f32 fontSize = 10.0f;
    keel::f32 lineWidth = 0.75f;
    keel::f32 xTickRot = 0.0f;
    keel::f32 yTickRot = 0.0f;

    keel::StringRef title{};
    keel::StringRef subtitle{};
    keel::StringRef xLabel{};
    keel::StringRef yLabel{};
    keel::StringRef yLabel2{};
    keel::StringRef zLabel{};
    keel::StringRef thetaZeroLoc{};
    keel::StringRef colormapName{};
    keel::StringRef colorbarLocation{};
    keel::StringRef colorbarLabel{};
    keel::StringRef legendLocation{};

    keel::ArrayRef<keel::f64> xTicks{};
    keel::ArrayRef<keel::f64> yTicks{};
    keel::ArrayRef<keel::f64> zTicks{};
    keel::ArrayRef<keel::f64> rTicks{};
    keel::ArrayRef<keel::f64> thetaTicks{};
    keel::ArrayRef<keel::StringRef> xTickLabels{};
    keel::ArrayRef<keel::StringRef> yTickLabels{};
    keel::ArrayRef<keel::StringRef> zTickLabels{};
    keel::ArrayRef<keel::StringRef> thetaTickLabels{};

    keel::ArrayRef<Color> colormapLut{};
    keel::ArrayRef<LegendEntryView> legendEntries{};
    keel::ArrayRef<SeriesSceneView> series{};
};

/// Non-owning view of a normalized figure-space annotation overlay.
struct AnnotationSceneView {
    keel::i32 nodeId = -1;
    keel::StringRef shapeType{};
    keel::f64 x1 = 0.0;
    keel::f64 y1 = 0.0;
    keel::f64 x2 = 0.1;
    keel::f64 y2 = 0.1;
    keel::StringRef text{};
    Color color{38u, 38u, 38u, 255u};
    Color faceColor{255u, 255u, 255u, 255u};
    bool hasFaceColor = false;
    keel::f32 fontSize = 10.0f;
    bool fontBold = false;
    bool fontItalic = false;
};

/// Non-owning root view of a complete scientific figure scene (zero-copy over caller arrays or arena slices).
struct FigureSceneView {
    bool ok = true;
    keel::StringRef errorMsg{};
    keel::i32 figNodeId = -1;
    keel::i32 figNumber = 1;
    keel::i32 currentAxesId = -1;
    keel::u64 sceneGeneration = 0u;
    keel::f64 figWidth = 560.0;
    keel::f64 figHeight = 420.0;
    Color bgColor{255u, 255u, 255u, 255u};
    keel::StringRef name{};
    keel::StringRef displayTitle{};
    keel::StringRef superTitle{};
    keel::f32 superTitleFontSize = 14.0f;
    bool superTitleBold = true;
    keel::ArrayRef<AxesSceneView> axes{};
    keel::ArrayRef<AnnotationSceneView> annotations{};
};

/// Lightweight metadata entry for a figure inside `FiguresGallery` and `FiguresExplorer`.
struct FigureSummary {
    keel::i32 nodeId = -1;
    keel::i32 number = 1;
    keel::u64 generation = 0u;
    bool visible = true;
    bool numberTitle = true;
    keel::u32 axesCount = 0u;
    keel::String name{};
    keel::String displayTitle{};

    [[nodiscard]] FigureSummary clone(keel::Allocator* alloc = nullptr) const {
        FigureSummary out;
        out.nodeId = nodeId;
        out.number = number;
        out.generation = generation;
        out.visible = visible;
        out.numberTitle = numberTitle;
        out.axesCount = axesCount;
        out.name = name.clone(alloc);
        out.displayTitle = displayTitle.clone(alloc);
        return out;
    }
};

/// Viewport override forwarded to a remote host for LOD re-decimation.
struct AxesViewportOverride {
    keel::i32 axesNodeId = -1;
    keel::u32 plotWidthPx = 800u;
    keel::u32 plotHeightPx = 500u;
    bool hasXLim = false;
    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    bool hasYLim = false;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    bool hasY2Lim = false;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    bool hasZLim = false;
    keel::f64 zLo = 0.0;
    keel::f64 zHi = 1.0;
    bool hasRLim = false;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
    bool hasView = false;
    keel::f64 viewAz = -37.5;
    keel::f64 viewEl = 30.0;
};

/// Committed axes limits payload sent to `IFigureHost::CommitAxesLimits`.
struct AxesLimitsCommit {
    bool hasXLim = false;
    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    bool hasYLim = false;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    bool hasY2Lim = false;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    bool hasRLim = false;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
};

/// Saved viewport snapshot for Back / Forward zoom & camera history.
struct AxesViewSnapshot {
    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    keel::f64 zLo = 0.0;
    keel::f64 zHi = 1.0;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
    keel::f64 viewAz = 0.0;
    keel::f64 viewEl = 90.0;
};

/// Pinned or hovered data-cursor callout card anchored in data space.
struct PlotDataTip {
    keel::i32 axesNodeId = -1;
    keel::i32 seriesNodeId = -1;
    keel::u64 pointIndex = 0u;
    keel::f64 x = 0.0;
    keel::f64 y = 0.0;
    keel::f64 z = 0.0;
    keel::f64 c = 0.0;
    bool hasZ = false;
    bool hasC = false;
    bool rightY = false;
    Color color{0u, 114u, 189u, 255u};
    keel::String label{};

    [[nodiscard]] PlotDataTip clone(keel::Allocator* alloc = nullptr) const {
        PlotDataTip out;
        out.axesNodeId = axesNodeId;
        out.seriesNodeId = seriesNodeId;
        out.pointIndex = pointIndex;
        out.x = x;
        out.y = y;
        out.z = z;
        out.c = c;
        out.hasZ = hasZ;
        out.hasC = hasC;
        out.rightY = rightY;
        out.color = color;
        out.label = label.clone(alloc);
        return out;
    }
};

/// Result returned by local `HitTester` or async `IFigureHost` hit-test queries.
struct HitTestResult {
    bool found = false;
    keel::i32 axesNodeId = -1;
    keel::i32 seriesNodeId = -1;
    keel::u64 pointIndex = 0u;
    keel::f64 exactX = 0.0;
    keel::f64 exactY = 0.0;
    keel::f64 exactZ = 0.0;
    keel::f64 exactC = 0.0;
    bool hasZ = false;
    bool hasC = false;
    bool rightYAxis = false;
    bool pinOnResult = false;
    bool appendPin = false;
    Color seriesColor{0u, 114u, 189u, 255u};
    keel::String seriesLabel{};
};

/// Query dispatched to `IFigureHost::RequestAsyncHitTest` for pre-decimated series.
struct AsyncHitTestQuery {
    keel::i32 figNodeId = -1;
    keel::i32 axesNodeId = -1;
    keel::f64 queryX = 0.0;
    keel::f64 queryY = 0.0;
    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    bool xLog = false;
    bool yLog = false;
    bool y2Log = false;
    bool pinOnResult = false;
    bool appendPin = false;
};

/// Resolved screen-space geometry for a single subplot/axes inside a figure canvas.
struct ResolvedAxesBox {
    keel::i32 axesNodeId = -1;
    Rect outerRect{};
    Rect cardRect{};
    Rect plotRect{};
    Rect colorbarRect{};
    Rect legendRect{};
    bool hasColorbar = false;
    bool colorbarHorizontal = false;
    bool hasLegend = false;
};

/// Client-side interactive camera/limits state per axes (instant 60+ FPS pan/zoom/orbit + undo/redo stack).
struct AxesInteractiveState {
    keel::i32 axesNodeId = -1;
    bool hasLocalLimits = false;
    bool hasLocalView = false;
    bool lodRefreshNeeded = false;

    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    keel::f64 zLo = 0.0;
    keel::f64 zHi = 1.0;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
    keel::f64 viewAz = 0.0;
    keel::f64 viewEl = 90.0;

    keel::Array<AxesViewSnapshot> history{};
    keel::usize historyPos = 0u;

    // Local style/visibility overrides (used when `IFigureHost == nullptr`, e.g. immediate-mode `Plot`/`Figure`).
    bool hasGridOverride = false;
    bool overrideMajorGrid = false;
    bool overrideMinorGrid = false;
    bool hasLegendOverride = false;
    bool overrideLegendVisible = false;
    bool hasColorbarOverride = false;
    bool overrideColorbarVisible = false;
    keel::String colormapOverride{};
    keel::Array<keel::i32> hiddenSeriesIds{};

    // Track caller raw defaults so external UI toggles (e.g. showroom checkboxes) supersede stale local overrides.
    bool rawInit = false;
    bool lastRawMajorGrid = false;
    bool lastRawMinorGrid = false;
    bool lastRawLegend = false;
    bool lastRawColorbar = false;
    keel::String lastRawColormap{};

    [[nodiscard]] bool IsSeriesHidden(keel::i32 seriesNodeId) const noexcept {
        for (keel::usize i = 0u; i < hiddenSeriesIds.size(); ++i) {
            if (hiddenSeriesIds[i] == seriesNodeId) return true;
        }
        return false;
    }

    void ToggleSeriesHidden(keel::i32 seriesNodeId) {
        if (seriesNodeId < 0) return;
        for (keel::usize i = 0u; i < hiddenSeriesIds.size(); ++i) {
            if (hiddenSeriesIds[i] == seriesNodeId) {
                hiddenSeriesIds.swap_remove(i);
                return;
            }
        }
        hiddenSeriesIds.push_back(seriesNodeId);
    }

    void ReconcileRawStyleChanges(const AxesSceneView& rawAx) {
        const bool rawMaj = rawAx.xGrid || rawAx.yGrid || rawAx.zGrid;
        if (!rawInit) {
            lastRawMajorGrid = rawMaj;
            lastRawMinorGrid = rawAx.gridMinor;
            lastRawLegend = rawAx.legendVisible;
            lastRawColorbar = rawAx.colorbarVisible;
            lastRawColormap = keel::String::from(rawAx.colormapName);
            rawInit = true;
            return;
        }
        if (rawMaj != lastRawMajorGrid || rawAx.gridMinor != lastRawMinorGrid) {
            lastRawMajorGrid = rawMaj;
            lastRawMinorGrid = rawAx.gridMinor;
            hasGridOverride = false;
        }
        if (rawAx.legendVisible != lastRawLegend) {
            lastRawLegend = rawAx.legendVisible;
            hasLegendOverride = false;
        }
        if (rawAx.colorbarVisible != lastRawColorbar) {
            lastRawColorbar = rawAx.colorbarVisible;
            hasColorbarOverride = false;
        }
        if (rawAx.colormapName != lastRawColormap.as_ref()) {
            lastRawColormap = keel::String::from(rawAx.colormapName);
            colormapOverride.clear();
        }
    }

    void SyncFromSceneIfIdle(const AxesSceneView& ax) noexcept {
        if (!hasLocalLimits) {
            xLo = ax.xLo;
            xHi = ax.xHi;
            yLo = ax.yLo;
            yHi = ax.yHi;
            y2Lo = ax.y2Lo;
            y2Hi = ax.y2Hi;
            zLo = ax.zLo;
            zHi = ax.zHi;
            rLo = ax.rLo;
            rHi = ax.rHi;
        }
        if (!hasLocalView) {
            viewAz = ax.viewAz;
            viewEl = ax.viewEl;
        }
        if (history.empty()) {
            history.push_back(CurrentSnapshot());
            historyPos = 0u;
        }
    }

    [[nodiscard]] AxesViewSnapshot CurrentSnapshot() const noexcept {
        return AxesViewSnapshot{
            xLo, xHi, yLo, yHi, y2Lo, y2Hi, zLo, zHi, rLo, rHi, viewAz, viewEl
        };
    }

    void PushHistorySnapshot() {
        const AxesViewSnapshot snap = CurrentSnapshot();
        while (history.size() > historyPos + 1u) {
            history.pop_back();
        }
        if (!history.empty()) {
            const AxesViewSnapshot& prev = history.back();
            if (prev.xLo == snap.xLo && prev.xHi == snap.xHi &&
                prev.yLo == snap.yLo && prev.yHi == snap.yHi &&
                prev.rLo == snap.rLo && prev.rHi == snap.rHi &&
                prev.viewAz == snap.viewAz && prev.viewEl == snap.viewEl) {
                return;
            }
        }
        if (history.size() >= 64u) {
            history.erase(0u);
        }
        history.push_back(snap);
        historyPos = history.size() - 1u;
    }

    void ApplySnapshot(const AxesViewSnapshot& s) noexcept {
        xLo = s.xLo;
        xHi = s.xHi;
        yLo = s.yLo;
        yHi = s.yHi;
        y2Lo = s.y2Lo;
        y2Hi = s.y2Hi;
        zLo = s.zLo;
        zHi = s.zHi;
        rLo = s.rLo;
        rHi = s.rHi;
        viewAz = s.viewAz;
        viewEl = s.viewEl;
        hasLocalLimits = true;
        hasLocalView = true;
        lodRefreshNeeded = true;
    }

    [[nodiscard]] bool CanUndo() const noexcept {
        return historyPos > 0u && !history.empty();
    }

    [[nodiscard]] bool CanRedo() const noexcept {
        return !history.empty() && (historyPos + 1u < history.size());
    }

    bool Undo() noexcept {
        if (!CanUndo()) return false;
        --historyPos;
        ApplySnapshot(history[historyPos]);
        return true;
    }

    bool Redo() noexcept {
        if (!CanRedo()) return false;
        ++historyPos;
        ApplySnapshot(history[historyPos]);
        return true;
    }
};

/// Retained CPU base-layer pixel cache (`ICanvas::CaptureRegion` / `RestoreRegion`) for zero-cost overlays.
struct PlotBaseLayerCache {
    keel::Array<keel::u32> pixels{};
    keel::u32 width = 0u;
    keel::u32 height = 0u;
    Rect rect{};
    keel::u64 stateHash = 0u;
    bool valid = false;

    void Invalidate() noexcept {
        valid = false;
    }
};

/// Returns a copy of `c` with overridden alpha channel `alpha`.
[[nodiscard]] constexpr Color WithPlotAlpha(Color c, keel::u8 alpha = 255u) noexcept {
    return Color(c.r, c.g, c.b, alpha);
}

/// Evaluates whether a figure/axes surface color is dark using linear WCAG sRGB luminance.
[[nodiscard]] constexpr bool IsDarkFigureSurface(Color c) noexcept {
    return c.IsDarkSurface();
}

/// Resolves primary axes/ruler/title ink color against `figBg`.
[[nodiscard]] constexpr Color ResolveFigureInk(Color figBg) noexcept {
    return IsDarkFigureSurface(figBg)
        ? Color(226u, 232u, 240u, 255u)
        : Color(38u, 38u, 38u, 255u);
}

/// Resolves subtle grid/cell-border stroke against `surfaceBg`.
[[nodiscard]] constexpr Color ResolveFigureSubtleStroke(Color surfaceBg, keel::u8 alpha) noexcept {
    return IsDarkFigureSurface(surfaceBg)
        ? Color::DefaultLightInk().WithAlpha(alpha)
        : Color(38u, 38u, 38u, alpha);
}

/// Linearly samples a colormap LUT in `[cLo, cHi]` with clamping.
[[nodiscard]] inline Color SampleColormapLut(
    keel::ArrayRef<Color> lut,
    keel::f64 val,
    keel::f64 cLo,
    keel::f64 cHi,
    keel::u8 alpha = 255u
) noexcept {
    if (lut.empty()) {
        return Color(0u, 114u, 189u, alpha);
    }
    const keel::f64 span = (cHi > cLo) ? (cHi - cLo) : 1.0;
    keel::f64 t = (val - cLo) / span;
    if (!(t >= 0.0)) t = 0.0;
    if (t > 1.0) t = 1.0;
    const keel::usize idx = keel::as<keel::usize>(t * keel::as<keel::f64>(lut.size() - 1u) + 0.5);
    const Color c = lut[idx < lut.size() ? idx : (lut.size() - 1u)];
    return Color(c.r, c.g, c.b, alpha);
}

} // namespace guikit::plot

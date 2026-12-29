#pragma once

#include "guikit/context.hpp"
#include "guikit/plot/plot_types.hpp"
#include "guikit/style/state_color.hpp"
#include "keel/core.h"
#include "keel/function.h"
#include "keel/optional.h"
#include "keel/string.h"

namespace guikit::plot {

/// Action callbacks dispatched by `FigureToolbar`.
struct FigureToolbarCallbacks {
    keel::Function<void()> onNewFigure{};
    keel::Function<void()> onShowAllSubplots{};
    keel::Function<void(PlotTool tool)> onSelectTool{};
    keel::Function<void(keel::f64 zoomFactor)> onStepZoom{};
    keel::Function<void()> onRestoreView{};
    keel::Function<void(keel::u8 axisMask)> onToggleAutoFit{};
    keel::Function<void()> onHistoryBack{};
    keel::Function<void()> onHistoryForward{};
    keel::Function<void(bool majorOn, bool minorOn)> onSetGrid{};
    keel::Function<void()> onToggleLegend{};
    keel::Function<void()> onToggleColorbar{};
    keel::Function<void(keel::StringRef cmapName)> onSelectColormap{};
    keel::Function<void(const FigureStylePatch& patch)> onApplyStylePatch{};
    keel::Function<void(ExportBackgroundMode mode)> onSetExportBgMode{};
    keel::Function<void()> onClearFigure{};
    keel::Function<void(ExportFormat fmt)> onExport{};
    keel::Function<void()> onPopout{};
};

/// Configuration for `FigureToolbar`.
struct FigureToolbarOptions {
    bool hostConnected = true;
    bool hasActiveFigure = true;
    keel::Optional<const FigureSceneView&> scene = keel::kNullOpt;
    keel::Optional<const AxesSceneView&> activeAxes = keel::kNullOpt;
    bool anyAxes3D = false;
    PlotTool activeTool = PlotTool::Pan;
    bool hasActiveViewOverride = false;
    keel::f64 activeViewAz = -37.5;
    keel::f64 activeViewEl = 30.0;
    keel::u8 activeAutoFitMask = 0u;
    bool anyAutoFitActive = false;
    bool activeDataAspectLocked = false;
    ExportBackgroundMode exportBgMode = ExportBackgroundMode::AsShown;
    bool canBack = false;
    bool canForward = false;
    bool isSubplotFocused = false;
    bool isMultiSubplotOverview = false;
    bool showNewFigureButton = false;
    bool showClearButton = false;
    bool showPopoutButton = false;
    bool showVectorPrintExport = false;
    Border border{};
};

/// Scientific figure toolbar: Pan/BoxZoom/DataTip/Orbit tools, Grid/Legend/Colorbar/Colormap controls, and Export.
class FigureToolbar {
public:
    static void Render(
        Context& ui,
        const FigureToolbarOptions& opts,
        const FigureToolbarCallbacks& cb
    );
};

} // namespace guikit::plot

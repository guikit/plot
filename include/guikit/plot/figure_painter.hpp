#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/core/geometry.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/core.h"
#include "keel/optional.h"

namespace guikit::plot {

/// Unified stateless figure painter dispatching to the 2D, statistical, matrix/contour, polar, and 3D renderers.
class FigurePainter {
public:
    static void PaintFigureBackdropAndSuperTitle(
        ICanvas& canvas,
        Rect bounds,
        const FigureSceneView& figData,
        Rect superTitleRect
    );

    static void PaintSingleAxes(
        ICanvas& canvas,
        const FigureSceneView& figData,
        const AxesSceneView& ax,
        const AxesInteractiveState& st,
        const ResolvedAxesBox& box,
        Color figBg,
        bool isActive = false,
        Color activeAccent = Color(0u, 122u, 204u, 220u),
        keel::Optional<PlotSurfaceCache&> surfaceCache = keel::kNullOpt
    );

    static void PaintFigureAnnotations(
        ICanvas& canvas,
        Rect bounds,
        const FigureSceneView& figData
    );

    static void PaintBaseScene(
        ICanvas& canvas,
        Rect bounds,
        const FigureSceneView& figData,
        keel::ArrayRef<AxesInteractiveState> states,
        keel::ArrayRef<ResolvedAxesBox> boxes,
        Rect superTitleRect,
        keel::i32 activeAxesId = -1,
        Color activeAccent = Color(0u, 122u, 204u, 220u),
        keel::Optional<PlotSurfaceCache&> surfaceCache = keel::kNullOpt
    );

    /// Renders a pre-finalized scene preview into `bounds` without re-running `SceneFinalizer`.
    static void PaintFinalizedPreview(
        ICanvas& canvas,
        Rect bounds,
        const FigureSceneView& finalizedScene,
        keel::Optional<PlotSurfaceCache&> surfaceCache = keel::kNullOpt
    );

    /// Renders a static vector preview of `rawScene` into `bounds` (used by gallery thumbnails & tests).
    static void PaintPreview(
        ICanvas& canvas,
        Rect bounds,
        const FigureSceneView& rawScene,
        keel::Optional<PlotSurfaceCache&> surfaceCache = keel::kNullOpt
    );
};

} // namespace guikit::plot

#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/core/geometry.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/core.h"

namespace guikit::plot {

/// Unified stateless figure painter dispatching to the 2D, statistical, matrix/contour, polar, and 3D renderers.
class FigurePainter {
public:
    static void PaintBaseScene(
        ICanvas& canvas,
        Rect bounds,
        const FigureSceneView& figData,
        keel::ArrayRef<AxesInteractiveState> states,
        keel::ArrayRef<ResolvedAxesBox> boxes,
        Rect superTitleRect,
        keel::i32 activeAxesId = -1,
        Color activeAccent = Color(0u, 122u, 204u, 220u)
    );

    /// Renders a static vector preview of `rawScene` into `bounds` (used by gallery thumbnails & tests).
    static void PaintPreview(
        ICanvas& canvas,
        Rect bounds,
        const FigureSceneView& rawScene
    );
};

} // namespace guikit::plot

#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/core/geometry.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/array.h"

namespace guikit::plot {

/// Computes screen-space subplot, colorbar, legend, and aspect-constrained plot rectangles inside a figure canvas.
class AxesLayout {
public:
    static void ComputeFigureLayout(
        const FigureSceneView& fig,
        keel::ArrayRef<AxesInteractiveState> interactiveStates,
        Rect canvasBounds,
        ICanvas* canvas,
        Rect& outSuperTitleRect,
        keel::Array<ResolvedAxesBox>& outBoxes,
        keel::i32 focusedAxesId = -1
    );

    /// Sorts subplot axes indices in canonical top-to-bottom, left-to-right visual order.
    static void CollectVisualSubplotOrder(
        keel::ArrayRef<AxesSceneView> axes,
        keel::Array<keel::usize>& outOrder
    );
};

} // namespace guikit::plot

#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/core/geometry.hpp"
#include "guikit/graphics/color.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/core.h"
#include "keel/string.h"

namespace guikit::plot {

/// Shared vector painter for line styles (`-`, `--`, `:`, `-.`) and all 13 standard scientific point markers.
class MarkerPainter {
public:
    static void DrawStyledSegment(
        ICanvas& canvas,
        Vec2 p0,
        Vec2 p1,
        LineStyle style,
        Color color,
        keel::f32 widthPx
    );

    static void DrawStyledPolyline(
        ICanvas& canvas,
        keel::ArrayRef<Vec2> pts,
        LineStyle style,
        Color color,
        keel::f32 widthPx
    );

    static void DrawMarker(
        ICanvas& canvas,
        Vec2 center,
        keel::StringRef marker,
        keel::f32 radiusPx,
        Color edgeColor,
        bool drawEdge,
        Color faceColor,
        bool drawFace,
        keel::f32 strokePx = 1.25f
    );
};

} // namespace guikit::plot

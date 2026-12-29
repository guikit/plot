#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/optional.h"

namespace guikit::plot {

/// Renders Cartesian 2D axes backdrop, major/minor grids, rulers/labels, `yyaxis`, and 1D/2D signal series
/// (`Line`, `Stairs`, `Stem`, `Area`, `ErrorBar`, `ConstantLine`, and `Text`).
class Cartesian2DRenderer {
public:
    static void DrawBackdropAndGrids(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& st,
        const ResolvedAxesBox& box,
        Color figBg
    );

    static void DrawSignalSeries(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& st,
        const ResolvedAxesBox& box,
        Color figBg,
        keel::Optional<PlotSurfaceCache&> surfaceCache = keel::kNullOpt,
        keel::u64 sceneGeneration = 0u
    );

    static void DrawTextAtScreenPoint(
        ICanvas& canvas,
        const SeriesSceneView& s,
        Vec2 pt,
        Rect clipRect
    );

    static void DrawTextSeries(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& st,
        const ResolvedAxesBox& box,
        Color figBg = Color(255u, 255u, 255u, 255u)
    );

    static void DrawAxesBorderAndTitles(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& st,
        const ResolvedAxesBox& box,
        bool isActiveAxes,
        Color figBg,
        Color activeAccent = Color(0u, 122u, 204u, 220u)
    );
};

} // namespace guikit::plot

#pragma once

#include "guikit/plot/plot_types.hpp"
#include "keel/core.h"
#include "keel/ref.h"
#include "keel/string.h"

namespace guikit::plot {

/// Self-contained vector SVG and raster PNG exporter (zero external engine dependency).
class FigureExporter {
public:
    /// Renders `rawScene` into a clean UTF-8 SVG document string (preserving optional interactive view states & subplot focus).
    [[nodiscard]] static keel::String RenderSvg(
        const FigureSceneView& rawScene,
        keel::u32 widthPx = 1200u,
        keel::u32 heightPx = 800u,
        keel::ArrayRef<AxesInteractiveState> states = {},
        keel::i32 focusedAxesId = -1,
        ExportBackgroundMode bgMode = ExportBackgroundMode::AsShown
    );

    /// Renders `rawScene` to SVG and writes it to `filePath`.
    [[nodiscard]] static bool SaveSvgToFile(
        const FigureSceneView& rawScene,
        keel::StringRef filePath,
        keel::u32 widthPx = 1200u,
        keel::u32 heightPx = 800u,
        keel::ArrayRef<AxesInteractiveState> states = {},
        keel::i32 focusedAxesId = -1,
        ExportBackgroundMode bgMode = ExportBackgroundMode::AsShown
    );

    /// Rasterizes `rawScene` offscreen into `outAbgrPixels` (`widthPx * heightPx` ABGR8888) on any backend.
    [[nodiscard]] static bool RenderPngPixels(
        const FigureSceneView& rawScene,
        keel::u32 widthPx,
        keel::u32 heightPx,
        keel::Array<keel::u32>& outAbgrPixels,
        keel::ArrayRef<AxesInteractiveState> states = {},
        keel::i32 focusedAxesId = -1,
        ExportBackgroundMode bgMode = ExportBackgroundMode::AsShown
    );

    /// Rasterizes `rawScene` offscreen and writes a PNG image to `filePath` (works on OpenGL, CPU, and headless backends).
    [[nodiscard]] static bool SavePngToFile(
        const FigureSceneView& rawScene,
        keel::StringRef filePath,
        keel::u32 widthPx = 1400u,
        keel::u32 heightPx = 980u,
        keel::ArrayRef<AxesInteractiveState> states = {},
        keel::i32 focusedAxesId = -1,
        ExportBackgroundMode bgMode = ExportBackgroundMode::AsShown
    );

    /// Encodes `ABGR8888` pixels (from `ICanvas::CaptureRegion`) as a PNG file.
    [[nodiscard]] static bool SaveAbgrPixelsToPng(
        keel::ArrayRef<keel::u32> abgrPixels,
        keel::u32 widthPx,
        keel::u32 heightPx,
        keel::StringRef filePath
    );
};

} // namespace guikit::plot

#pragma once

#include "guikit/context.hpp"
#include "guikit/core/sizing.hpp"
#include "guikit/graphics/color.hpp"
#include "guikit/graphics/colormap.hpp"
#include "guikit/plot/figure_canvas.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/optional.h"
#include "keel/ref.h"
#include "keel/smart_ptr.h"
#include "keel/string.h"

namespace guikit::plot {

/// Style options for individual immediate-mode series calls (`ax.Line(...)`, `ax.Scatter(...)`, etc.).
struct SeriesOptions {
    Color color{};
    bool hasColor = false;
    Color faceColor{};
    bool hasFaceColor = false;
    Color edgeColor{38u, 38u, 38u, 255u};
    bool hasEdgeColor = false;
    LineStyle lineStyle = LineStyle::Solid;
    keel::f32 lineWidth = 1.6f;
    keel::StringRef marker{};
    keel::f32 markerSize = 6.0f;
    keel::f32 faceAlpha = 1.0f;
    keel::f64 barWidth = 0.75;
    keel::f64 baseValue = 0.0;
    bool rightYAxis = false;
    bool stacked = false;
    bool horizontal = false;
    bool contourFilled = false;
    keel::StringRef colormapName{};
};

/// Options for configuring an immediate-mode axes or subplot inside `Figure(...)` or standalone `Plot(...)`.
struct PlotOptions {
    keel::StringRef title{};
    keel::StringRef subtitle{};
    keel::StringRef xLabel{};
    keel::StringRef yLabel{};
    keel::StringRef yLabel2{};
    keel::StringRef zLabel{};
    bool grid = true;
    bool gridMinor = false;
    bool box = true;
    bool legend = false;
    bool colorbar = false;
    bool xLog = false;
    bool yLog = false;
    bool y2Log = false;
    bool zLog = false;
    bool xReverse = false;
    bool yReverse = false;
    bool yyEnabled = false;
    bool polar = false;
    bool is3D = false;
    bool isHeatmap = false;
    bool equalAspect = false;
    bool linkX = false;
    bool linkY = false;
    keel::i32 linkGroupId = -1;
    keel::StringRef colormapName{"parula"};
    keel::StringRef colorbarLabel{};
    keel::StringRef legendLocation{"northeast"};
    keel::Optional<keel::f64> xMin{keel::kNullOpt};
    keel::Optional<keel::f64> xMax{keel::kNullOpt};
    keel::Optional<keel::f64> yMin{keel::kNullOpt};
    keel::Optional<keel::f64> yMax{keel::kNullOpt};
    keel::f64 viewAz = -37.5;
    keel::f64 viewEl = 30.0;

    // Standalone `Plot(...)` container options (ignored for `Subplot(...)`)
    bool showToolbar = false;
    Color bgColor{255u, 255u, 255u, 255u};
    AxisSize width{SizeMode::Stretch};
    AxisSize height{SizeMode::Stretch};
    Border border{};
};

/// Options for a multi-subplot immediate-mode `Figure(ui, "id", opts)` scope.
struct FigureScopeOptions {
    keel::StringRef superTitle{};
    keel::f32 superTitleFontSize = 14.0f;
    bool superTitleBold = true;
    bool showToolbar = true;
    Color bgColor{255u, 255u, 255u, 255u};
    AxisSize width{SizeMode::Stretch};
    AxisSize height{SizeMode::Stretch};
    Border border{};
};

class FigureScope;

/// Zero-copy immediate-mode axes builder returned by `Plot(...)` or `fig.Subplot(...)`.
/// Callers pass `keel::ArrayRef<keel::f64>` pointing to their own buffers (zero data copying).
class [[nodiscard]] AxesScope {
public:
    AxesScope(FigureScope* owner, keel::i32 axesIndex, keel::UniquePtr<FigureScope> ownedOwner = {}) noexcept;
    ~AxesScope() noexcept;

    AxesScope(const AxesScope&) = delete;
    AxesScope& operator=(const AxesScope&) = delete;
    AxesScope(AxesScope&& other) noexcept;
    AxesScope& operator=(AxesScope&&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return m_owner != nullptr; }

    void Line(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts = {});
    void Stairs(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts = {});
    void Stem(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts = {});
    void Area(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts = {});
    void ErrorBar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> errLo, keel::ArrayRef<keel::f64> errHi = {}, const SeriesOptions& opts = {});
    void Scatter(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts = {});
    void Bar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts = {});
    void Histogram(keel::StringRef label, keel::ArrayRef<keel::f64> edges, keel::ArrayRef<keel::f64> counts, const SeriesOptions& opts = {});
    void BoxChart(keel::StringRef label, keel::ArrayRef<BoxSummaryView> boxes, const SeriesOptions& opts = {});
    void Heatmap(keel::ArrayRef<keel::f64> valuesColMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Contour(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zColMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void ImageRgb(keel::ArrayRef<keel::u8> rgbPixels, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void PolarLine(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho, const SeriesOptions& opts = {});
    void PolarScatter(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho, const SeriesOptions& opts = {});
    void Surface(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zColMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Mesh(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zColMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Plot3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, const SeriesOptions& opts = {});
    void Scatter3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, const SeriesOptions& opts = {});
    void ConstantLineX(keel::f64 xVal, keel::StringRef label = {}, const SeriesOptions& opts = {});
    void ConstantLineY(keel::f64 yVal, keel::StringRef label = {}, const SeriesOptions& opts = {});
    void Text(keel::f64 x, keel::f64 y, keel::StringRef text, const SeriesOptions& opts = {});

private:
    void PushSeries(SeriesSceneView s);

    FigureScope* m_owner = nullptr;
    keel::UniquePtr<FigureScope> m_ownedOwner{};
    keel::i32 m_axesIndex = -1;
};

/// Zero-copy immediate-mode multi-subplot figure builder scope. Renders automatically on destruction.
class [[nodiscard]] FigureScope {
public:
    FigureScope(Context& ui, keel::StringRef id, const FigureScopeOptions& opts);
    ~FigureScope() noexcept;

    FigureScope(const FigureScope&) = delete;
    FigureScope& operator=(const FigureScope&) = delete;
    FigureScope(FigureScope&& other) noexcept;
    FigureScope& operator=(FigureScope&&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return m_ui != nullptr; }

    [[nodiscard]] AxesScope Axes(const PlotOptions& opts = {});
    [[nodiscard]] AxesScope Subplot(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, const PlotOptions& opts = {});
    [[nodiscard]] AxesScope PolarSubplot(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, const PlotOptions& opts = {});
    [[nodiscard]] AxesScope Subplot3D(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, const PlotOptions& opts = {});

private:
    friend class AxesScope;
    friend AxesScope Plot(Context& ui, keel::StringRef id, const PlotOptions& opts);

    struct AxesBuildEntry {
        AxesSceneView axes{};
        keel::Array<SeriesSceneView> series{};
        keel::f64 constValStorage[2]{};
    };

    void AppendSeriesTo(keel::i32 axesIndex, SeriesSceneView s);
    void FinalizeAndRender();

    Context* m_ui = nullptr;
    keel::u64 m_stateKey = 0u;
    FigureScopeOptions m_opts{};
    keel::Array<AxesBuildEntry> m_entries{};
    keel::Array<keel::UniquePtr<keel::f64>> m_scalarPool{};
    keel::i32 m_nextAxesId = 1;
    keel::i32 m_nextSeriesId = 1;
};

/// Opens a standalone immediate-mode single-axes plot widget (`guikit::plot::Plot(ui, "id", opts)`).
[[nodiscard]] AxesScope Plot(Context& ui, keel::StringRef id, const PlotOptions& opts = {});

/// Opens an immediate-mode multi-subplot figure widget (`guikit::plot::Figure(ui, "id", opts)`).
[[nodiscard]] FigureScope Figure(Context& ui, keel::StringRef id, const FigureScopeOptions& opts = {});

} // namespace guikit::plot

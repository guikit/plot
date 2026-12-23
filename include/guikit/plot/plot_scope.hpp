#pragma once

#include "guikit/context.hpp"
#include "guikit/core/sizing.hpp"
#include "guikit/graphics/color.hpp"
#include "guikit/graphics/colormap.hpp"
#include "guikit/plot/figure_canvas.hpp"
#include "guikit/plot/plot_stats.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/arena.h"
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
    bool quiverAutoscale = true;
    keel::f64 quiverScale = 0.9;
    keel::f64 curvatureX = 0.0;
    keel::f64 curvatureY = 0.0;
    keel::u32 numLevels = 0u;
    keel::u8 cdataCols = 1u;
    keel::ArrayRef<keel::f64> sizes{};
    keel::ArrayRef<keel::f64> cdata{};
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
    bool tightLimits = false;
    bool linkX = false;
    bool linkY = false;
    keel::i32 linkGroupId = -1;
    keel::StringRef colormapName{"parula"};
    keel::StringRef colorbarLabel{};
    keel::StringRef legendLocation{"northeast"};
    keel::f32 xTickRot = 0.0f;
    keel::f32 yTickRot = 0.0f;
    bool hasYLeftColor = false;
    bool hasYRightColor = false;
    Color yLeftColor{0u, 114u, 189u, 255u};
    Color yRightColor{217u, 83u, 25u, 255u};
    keel::ArrayRef<keel::f64> xTicks{};
    keel::ArrayRef<keel::f64> yTicks{};
    keel::ArrayRef<keel::StringRef> xTickLabels{};
    keel::ArrayRef<keel::StringRef> yTickLabels{};
    keel::Optional<keel::f64> xMin{keel::kNullOpt};
    keel::Optional<keel::f64> xMax{keel::kNullOpt};
    keel::Optional<keel::f64> yMin{keel::kNullOpt};
    keel::Optional<keel::f64> yMax{keel::kNullOpt};
    keel::Optional<keel::f64> zMin{keel::kNullOpt};
    keel::Optional<keel::f64> zMax{keel::kNullOpt};
    keel::Optional<keel::f64> rMin{keel::kNullOpt};
    keel::Optional<keel::f64> rMax{keel::kNullOpt};
    keel::Optional<keel::f64> cMin{keel::kNullOpt};
    keel::Optional<keel::f64> cMax{keel::kNullOpt};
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
    void HistogramSamples(keel::StringRef label, keel::ArrayRef<keel::f64> samples, keel::u32 numBins = 0u, HistogramNorm norm = HistogramNorm::Count, const SeriesOptions& opts = {});
    void Histogram2(keel::ArrayRef<keel::f64> xEdges, keel::ArrayRef<keel::f64> yEdges, keel::ArrayRef<keel::f64> countsRowMajor, keel::u32 nbx, keel::u32 nby, const SeriesOptions& opts = {});
    void Histogram2Samples(keel::ArrayRef<keel::f64> xSamples, keel::ArrayRef<keel::f64> ySamples, keel::u32 binsX = 16u, keel::u32 binsY = 16u, HistogramNorm norm = HistogramNorm::Count, const SeriesOptions& opts = {});
    void BoxChart(keel::StringRef label, keel::ArrayRef<BoxSummaryView> boxes, const SeriesOptions& opts = {});
    void BoxChartSamples(keel::ArrayRef<keel::f64> groupIds, keel::ArrayRef<keel::f64> values, keel::StringRef label = {}, const SeriesOptions& opts = {});
    void Heatmap(keel::ArrayRef<keel::f64> valuesRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void ImageIndexed(keel::ArrayRef<keel::f64> valuesRowMajor, keel::u32 rows, keel::u32 cols, keel::ArrayRef<keel::f64> xVec = {}, keel::ArrayRef<keel::f64> yVec = {}, const SeriesOptions& opts = {});
    void Contour(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Contourf(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Pcolor(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Quiver(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> u, keel::ArrayRef<keel::f64> v, const SeriesOptions& opts = {});
    void Patch(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts = {});
    void Rectangle(keel::f64 x, keel::f64 y, keel::f64 w, keel::f64 h, const SeriesOptions& opts = {});
    void ImageRgb(keel::ArrayRef<keel::u8> rgbOrRgbaPixels, keel::u32 rows, keel::u32 cols, keel::ArrayRef<keel::f64> xVec = {}, keel::ArrayRef<keel::f64> yVec = {}, const SeriesOptions& opts = {});
    void PolarLine(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho, const SeriesOptions& opts = {});
    void PolarScatter(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho, const SeriesOptions& opts = {});
    void PolarHistogram(keel::StringRef label, keel::ArrayRef<keel::f64> thetaEdges, keel::ArrayRef<keel::f64> counts, const SeriesOptions& opts = {});
    void PolarHistogramSamples(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRadSamples, keel::u32 numBins = 20u, HistogramNorm norm = HistogramNorm::Count, const SeriesOptions& opts = {});
    void Pie(keel::ArrayRef<keel::f64> values, keel::ArrayRef<keel::f64> explode = {}, keel::ArrayRef<keel::StringRef> labels = {});
    void Surface(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Mesh(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Surfc(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Waterfall(keel::ArrayRef<keel::f64> xVecOrGrid, keel::ArrayRef<keel::f64> yVecOrGrid, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Plot3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, const SeriesOptions& opts = {});
    void Scatter3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, const SeriesOptions& opts = {});
    void Stem3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, const SeriesOptions& opts = {});
    void Contour3(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts = {});
    void Quiver3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, keel::ArrayRef<keel::f64> u, keel::ArrayRef<keel::f64> v, keel::ArrayRef<keel::f64> w, const SeriesOptions& opts = {});
    void Text3(keel::f64 x, keel::f64 y, keel::f64 z, keel::StringRef text, const SeriesOptions& opts = {});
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
    [[nodiscard]] AxesScope SubplotSpan(keel::i32 rows, keel::i32 cols, keel::i32 firstIndex1Based, keel::i32 lastIndex1Based, const PlotOptions& opts = {});
    [[nodiscard]] AxesScope PolarSubplot(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, const PlotOptions& opts = {});
    [[nodiscard]] AxesScope Subplot3D(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, const PlotOptions& opts = {});
    void TextboxAnnotation(Rect normRect, keel::StringRef text, bool hasEdge = true, keel::u8 halign = 1u);
    void Annotation(keel::StringRef shapeType, keel::f64 x1, keel::f64 y1, keel::f64 x2, keel::f64 y2, keel::StringRef text = {});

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
    keel::Array<AnnotationSceneView> m_annotations{};
    keel::Arena m_scopeArena{64u * 1024u};
    keel::i32 m_nextAxesId = 1;
    keel::i32 m_nextSeriesId = 1;
    keel::i32 m_nextAnnotationId = 1;
};

/// Opens a standalone immediate-mode single-axes plot widget (`guikit::plot::Plot(ui, "id", opts)`).
[[nodiscard]] AxesScope Plot(Context& ui, keel::StringRef id, const PlotOptions& opts = {});

/// Opens an immediate-mode multi-subplot figure widget (`guikit::plot::Figure(ui, "id", opts)`).
[[nodiscard]] FigureScope Figure(Context& ui, keel::StringRef id, const FigureScopeOptions& opts = {});

} // namespace guikit::plot

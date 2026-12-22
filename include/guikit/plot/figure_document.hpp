#pragma once

#include "guikit/plot/plot_types.hpp"
#include "keel/arena.h"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/ref.h"
#include "keel/string.h"

namespace guikit::plot {

/// Owning storage for a single box-and-whisker group inside `SeriesDocument`.
struct BoxSummaryDocument {
    keel::f64 xPos = 1.0;
    keel::f64 boxWidth = 0.5;
    keel::f64 q1 = 0.0;
    keel::f64 median = 0.0;
    keel::f64 q3 = 0.0;
    keel::f64 whiskerLo = 0.0;
    keel::f64 whiskerHi = 0.0;
    keel::Array<keel::f64> outliers{};
};

/// Owning storage for a single series inside `AxesDocument`.
struct SeriesDocument {
    keel::i32 nodeId = -1;
    keel::i32 seriesIndex = -1;
    ChartKind kind = ChartKind::Line;
    bool visible = true;
    bool handleVisible = true;
    bool rightYAxis = false;
    bool is3D = false;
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
    keel::u32 gridRows = 0u;
    keel::u32 gridCols = 0u;
    keel::u32 imageRows = 0u;
    keel::u32 imageCols = 0u;

    keel::String label{};
    keel::String marker{};

    keel::Array<keel::f64> x{};
    keel::Array<keel::f64> y{};
    keel::Array<keel::f64> z{};
    keel::Array<keel::f64> aux1{};
    keel::Array<keel::f64> aux2{};
    keel::Array<keel::f64> sizes{};
    keel::Array<keel::f64> cdata{};
    keel::Array<keel::u8> imagePixels{};
    keel::Array<BoxSummaryDocument> boxes{};

    Color color{0u, 114u, 189u, 255u};
    Color faceColor{0u, 114u, 189u, 255u};
    Color edgeColor{38u, 38u, 38u, 255u};
    Color markerFaceColor{0u, 114u, 189u, 255u};
    Color markerEdgeColor{0u, 114u, 189u, 255u};
    ColorMode faceMode = ColorMode::Auto;
    ColorMode edgeMode = ColorMode::Fixed;
    ColorMode markerFaceMode = ColorMode::None;
    ColorMode markerEdgeMode = ColorMode::Auto;
    LineStyle lineStyle = LineStyle::Solid;
    keel::f32 lineWidth = 1.5f;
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

/// Owning storage for a single axes/subplot inside `FigureDocument`.
class AxesDocument {
public:
    keel::i32 nodeId = 1;
    bool isHeatmap = false;
    bool polar = false;
    bool is3D = false;
    bool has3DContent = false;
    bool visible = true;
    bool boxOn = true;
    bool xGrid = false;
    bool yGrid = false;
    bool zGrid = false;
    bool gridMinor = false;
    bool xMinorGrid = false;
    bool yMinorGrid = false;
    bool zMinorGrid = false;
    LineStyle gridLineStyle = LineStyle::Solid;
    LineStyle minorGridLineStyle = LineStyle::Dotted;
    keel::f32 gridAlpha = 0.15f;
    AxesAspectPreset aspectPreset = AxesAspectPreset::Auto;
    bool tightLimits = false;
    bool titleVisible = true;
    bool xLabelVisible = true;
    bool yLabelVisible = true;
    bool y2LabelVisible = true;
    bool zLabelVisible = true;
    bool colormapReversed = false;
    bool climAuto = true;
    bool xLog = false;
    bool yLog = false;
    bool y2Log = false;
    bool zLog = false;
    bool xReverse = false;
    bool yReverse = false;
    bool zReverse = false;
    bool yyEnabled = false;
    bool hasDataAspect = false;
    bool hasPba = false;
    bool thetaClockwise = false;
    bool colorbarVisible = false;
    bool legendVisible = false;
    bool legendBoxOn = true;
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
    bool posIsOuterSlot = false;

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

    keel::f64 darX = 1.0;
    keel::f64 darY = 1.0;
    keel::f64 darZ = 1.0;
    keel::f64 pbaX = 1.0;
    keel::f64 pbaY = 1.0;
    keel::f64 pbaZ = 1.0;

    keel::f64 viewAz = -37.5;
    keel::f64 viewEl = 30.0;
    keel::f64 rAxisDeg = 80.0;

    keel::f32 fontSize = 10.0f;
    keel::f32 lineWidth = 0.75f;

    keel::String title{};
    keel::String subtitle{};
    keel::String xLabel{};
    keel::String yLabel{};
    keel::String yLabel2{};
    keel::String zLabel{};
    keel::String colormapName{keel::String::from("parula")};
    keel::String colorbarLocation{keel::String::from("eastoutside")};
    keel::String colorbarLabel{};
    keel::String legendLocation{keel::String::from("northeast")};
    keel::String thetaZeroLoc{keel::String::from("right")};

    /// Lossless snapshot of script-authored axes properties used by `ResetCategory`.
    struct AxesBaseline {
        bool valid = false;
        bool visible = true;
        bool boxOn = true;
        bool xGrid = false;
        bool yGrid = false;
        bool zGrid = false;
        bool xMinorGrid = false;
        bool yMinorGrid = false;
        bool zMinorGrid = false;
        LineStyle gridLineStyle = LineStyle::Solid;
        LineStyle minorGridLineStyle = LineStyle::Dotted;
        keel::f32 gridAlpha = 0.15f;
        bool xLog = false;
        bool yLog = false;
        bool y2Log = false;
        bool zLog = false;
        bool xReverse = false;
        bool yReverse = false;
        bool zReverse = false;
        bool thetaClockwise = false;
        keel::String thetaZeroLoc{};
        bool hasDataAspect = false;
        bool hasPba = false;
        keel::f64 darX = 1.0, darY = 1.0, darZ = 1.0;
        keel::f64 pbaX = 1.0, pbaY = 1.0, pbaZ = 1.0;
        AxesAspectPreset aspectPreset = AxesAspectPreset::Auto;
        bool tightLimits = false;
        bool hasExplicitXLim = false;
        bool hasExplicitYLim = false;
        bool hasExplicitY2Lim = false;
        bool hasExplicitZLim = false;
        bool hasExplicitRLim = false;
        bool hasExplicitCLim = false;
        keel::f64 xLo = 0.0, xHi = 1.0;
        keel::f64 yLo = 0.0, yHi = 1.0;
        keel::f64 y2Lo = 0.0, y2Hi = 1.0;
        keel::f64 zLo = 0.0, zHi = 1.0;
        keel::f64 rLo = 0.0, rHi = 1.0;
        keel::f64 cLo = 0.0, cHi = 1.0;
        bool climAuto = true;
        keel::f64 viewAz = -37.5;
        keel::f64 viewEl = 30.0;
        bool titleVisible = true;
        bool xLabelVisible = true;
        bool yLabelVisible = true;
        bool y2LabelVisible = true;
        bool zLabelVisible = true;
        bool cellLabelVisible = true;
        bool legendVisible = false;
        bool legendBoxOn = true;
        keel::String legendLocation{};
        bool colorbarVisible = false;
        keel::String colorbarLocation{};
        keel::String colormapName{};
        bool colormapReversed = false;
    };

    AxesBaseline baseline{};
    void CaptureBaselineIfNeeded();

    keel::Array<keel::f64> xTicks{};
    keel::Array<keel::f64> yTicks{};
    keel::Array<keel::String> xTickLabels{};
    keel::Array<keel::String> yTickLabels{};
    keel::Array<SeriesDocument> series{};

    SeriesDocument& AddLine(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y);
    SeriesDocument& AddScatter(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::f32 markerSize = 6.0f);
    SeriesDocument& AddBar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::f64 barWidth = 0.75);
    SeriesDocument& AddHistogram(keel::StringRef label, keel::ArrayRef<keel::f64> edges, keel::ArrayRef<keel::f64> counts);
    SeriesDocument& AddPolarLine(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho);
    SeriesDocument& AddHeatmap(keel::ArrayRef<keel::f64> valuesColMajor, keel::u32 rows, keel::u32 cols);
    SeriesDocument& AddSurface(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zColMajor, keel::u32 rows, keel::u32 cols);
    SeriesDocument& AddText(keel::f64 x, keel::f64 y, keel::StringRef text, Color color = Color(33u, 33u, 33u, 255u), keel::f32 textFontSize = 10.0f);

    [[nodiscard]] keel::i32 NextSeriesId() noexcept { return m_nextSeriesId++; }

private:
    keel::i32 m_nextSeriesId = 1;
};

/// Retained owning C++ scientific figure document suitable for dynamic UIs, CSV loaders, and `InMemoryFigureHost`.
class FigureDocument {
public:
    keel::i32 figNodeId = 1;
    keel::i32 figNumber = 1;
    keel::u64 generation = 1u;
    keel::i32 currentAxesId = -1;
    Color bgColor{255u, 255u, 255u, 255u};
    keel::String name{};
    keel::String displayTitle{};
    keel::String superTitle{};
    keel::f32 superTitleFontSize = 14.0f;
    bool superTitleBold = true;
    bool superTitleVisible = true;
    FigureCanvasTheme canvasTheme = FigureCanvasTheme::Default;
    SeriesPalette seriesPalette = SeriesPalette::Classic;
    bool hasCustomSeriesPalette = false;
    keel::Array<AxesDocument> axes{};

    struct FigureBaseline {
        bool valid = false;
        Color bgColor{255u, 255u, 255u, 255u};
        bool superTitleVisible = true;
        FigureCanvasTheme canvasTheme = FigureCanvasTheme::Default;
        SeriesPalette seriesPalette = SeriesPalette::Classic;
        bool hasCustomSeriesPalette = false;
    };
    FigureBaseline baseline{};

    void Clear() noexcept;
    void TouchGeneration() noexcept { ++generation; }
    void CaptureBaselineIfNeeded();
    void ApplyStylePatch(keel::i32 targetAxesId, const FigureStylePatch& patch);

    AxesDocument& AddAxes(keel::StringRef title = {});
    AxesDocument& AddSubplot(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, keel::StringRef title = {});
    [[nodiscard]] AxesDocument* FindAxes(keel::i32 axesNodeId) noexcept;
    [[nodiscard]] const AxesDocument* FindAxes(keel::i32 axesNodeId) const noexcept;
    [[nodiscard]] FigureSummary BuildSummary() const;
    [[nodiscard]] FigureSceneView BuildView(keel::Arena& arena) const;

private:
    keel::i32 m_nextAxesId = 1;
};

} // namespace guikit::plot

#include "guikit/plot/figure_document.hpp"

#include "keel/format.h"

namespace guikit::plot {

namespace {

[[nodiscard]] keel::Array<keel::f64> CopyF64(keel::ArrayRef<keel::f64> src) {
    keel::Array<keel::f64> out;
    out.reserve(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        out.push_back(src[i]);
    }
    return out;
}

} // namespace

SeriesDocument& AxesDocument::AddLine(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Line;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.6f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddScatter(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::f32 markerSize) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Scatter;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.marker = keel::String::from("o");
    s.markerSize = markerSize;
    s.markerFaceMode = ColorMode::Flat;
    s.faceMode = ColorMode::Auto;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddBar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::f64 barWidth) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Bar;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.barWidth = barWidth;
    s.faceMode = ColorMode::Auto;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddHistogram(keel::StringRef label, keel::ArrayRef<keel::f64> edges, keel::ArrayRef<keel::f64> counts) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Histogram;
    s.label = keel::String::from(label);
    s.x = CopyF64(edges);
    s.y = CopyF64(counts);
    s.faceMode = ColorMode::Auto;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddPolarLine(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho) {
    polar = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Line;
    s.label = keel::String::from(label);
    s.x = CopyF64(thetaRad);
    s.y = CopyF64(rho);
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.6f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddHeatmap(keel::ArrayRef<keel::f64> valuesColMajor, keel::u32 rows, keel::u32 cols) {
    isHeatmap = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Heatmap;
    s.gridRows = rows;
    s.gridCols = cols;
    s.imageRows = rows;
    s.imageCols = cols;
    s.cdata = CopyF64(valuesColMajor);
    s.cdataCols = 1u;
    s.faceMode = ColorMode::Flat;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddSurface(
    keel::ArrayRef<keel::f64> xVec,
    keel::ArrayRef<keel::f64> yVec,
    keel::ArrayRef<keel::f64> zColMajor,
    keel::u32 rows,
    keel::u32 cols
) {
    is3D = true;
    xGrid = true;
    yGrid = true;
    zGrid = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Surface;
    s.is3D = true;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = CopyF64(xVec);
    s.y = CopyF64(yVec);
    s.z = CopyF64(zColMajor);
    s.cdata = CopyF64(zColMajor);
    s.faceMode = ColorMode::Flat;
    s.edgeMode = ColorMode::Fixed;
    s.edgeColor = Color(38u, 38u, 38u, 90u);
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddText(keel::f64 x, keel::f64 y, keel::StringRef text, Color color, keel::f32 textFontSize) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Text;
    s.handleVisible = false;
    s.label = keel::String::from(text);
    s.x.push_back(x);
    s.y.push_back(y);
    s.color = color;
    s.faceMode = ColorMode::None;
    s.edgeMode = ColorMode::None;
    s.fontSize = textFontSize;
    series.push_back(keel::move(s));
    return series.back();
}

void FigureDocument::Clear() noexcept {
    axes.clear();
    currentAxesId = -1;
    m_nextAxesId = 1;
    ++generation;
}

AxesDocument& FigureDocument::AddAxes(keel::StringRef title) {
    AxesDocument ax;
    ax.nodeId = m_nextAxesId++;
    ax.title = keel::String::from(title);
    axes.push_back(keel::move(ax));
    currentAxesId = axes.back().nodeId;
    ++generation;
    return axes.back();
}

AxesDocument& FigureDocument::AddSubplot(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, keel::StringRef title) {
    const keel::i32 rCount = (rows < 1) ? 1 : rows;
    const keel::i32 cCount = (cols < 1) ? 1 : cols;
    const keel::i32 idx0 = (index1Based < 1) ? 0 : (index1Based - 1);
    const keel::i32 row = idx0 / cCount;
    const keel::i32 col = idx0 % cCount;

    const keel::f64 padL = 0.08;
    const keel::f64 padR = 0.05;
    const keel::f64 padB = 0.10;
    const keel::f64 padT = superTitle.empty() ? 0.08 : 0.12;
    const keel::f64 gapX = (cCount > 1) ? 0.08 : 0.0;
    const keel::f64 gapY = (rCount > 1) ? 0.13 : 0.0;

    const keel::f64 cellW = (1.0 - padL - padR - gapX * keel::as<keel::f64>(cCount - 1)) / keel::as<keel::f64>(cCount);
    const keel::f64 cellH = (1.0 - padT - padB - gapY * keel::as<keel::f64>(rCount - 1)) / keel::as<keel::f64>(rCount);

    AxesDocument& ax = AddAxes(title);
    ax.posLeft = padL + keel::as<keel::f64>(col) * (cellW + gapX);
    ax.posWidth = (cellW > 0.05) ? cellW : 0.05;
    ax.posHeight = (cellH > 0.05) ? cellH : 0.05;
    const keel::i32 invRow = (rCount - 1) - row;
    ax.posBottom = padB + keel::as<keel::f64>(invRow) * (cellH + gapY);
    return ax;
}

AxesDocument* FigureDocument::FindAxes(keel::i32 axesNodeId) noexcept {
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        if (axes[i].nodeId == axesNodeId) {
            return &axes[i];
        }
    }
    return nullptr;
}

const AxesDocument* FigureDocument::FindAxes(keel::i32 axesNodeId) const noexcept {
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        if (axes[i].nodeId == axesNodeId) {
            return &axes[i];
        }
    }
    return nullptr;
}

FigureSummary FigureDocument::BuildSummary() const {
    FigureSummary sum;
    sum.nodeId = figNodeId;
    sum.number = figNumber;
    sum.generation = generation;
    sum.visible = true;
    sum.numberTitle = true;
    sum.axesCount = keel::as<keel::u32>(axes.size());
    sum.name = name.clone();
    sum.displayTitle = displayTitle.empty()
        ? (name.empty() ? keel::format("Figure {}", figNumber) : keel::format("Figure {}: {}", figNumber, name))
        : displayTitle.clone();
    return sum;
}

FigureSceneView FigureDocument::BuildView(keel::Arena& arena) const {
    FigureSceneView out;
    out.ok = true;
    out.figNodeId = figNodeId;
    out.figNumber = figNumber;
    out.currentAxesId = currentAxesId;
    out.sceneGeneration = generation;
    out.bgColor = bgColor;
    out.name = name.as_ref();
    out.displayTitle = displayTitle.as_ref();
    out.superTitle = superTitle.as_ref();
    out.superTitleFontSize = superTitleFontSize;
    out.superTitleBold = superTitleBold;

    if (!axes.empty()) {
        auto axViews = arena.alloc_slice<AxesSceneView>(axes.size());
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            const AxesDocument& d = axes[i];
            AxesSceneView av;
            av.nodeId = d.nodeId;
            av.isHeatmap = d.isHeatmap;
            av.polar = d.polar;
            av.is3D = d.is3D;
            av.visible = d.visible;
            av.boxOn = d.boxOn;
            av.xGrid = d.xGrid;
            av.yGrid = d.yGrid;
            av.zGrid = d.zGrid;
            av.gridMinor = d.gridMinor;
            av.xLog = d.xLog;
            av.yLog = d.yLog;
            av.y2Log = d.y2Log;
            av.zLog = d.zLog;
            av.xReverse = d.xReverse;
            av.yReverse = d.yReverse;
            av.zReverse = d.zReverse;
            av.yyEnabled = d.yyEnabled;
            av.hasDataAspect = d.hasDataAspect;
            av.hasPba = d.hasPba;
            av.thetaClockwise = d.thetaClockwise;
            av.colorbarVisible = d.colorbarVisible;
            av.legendVisible = d.legendVisible;
            av.legendBoxOn = d.legendBoxOn;
            av.cellLabelVisible = d.cellLabelVisible;
            av.linkX = d.linkX;
            av.linkY = d.linkY;
            av.linkGroupId = d.linkGroupId;
            av.hasExplicitXLim = d.hasExplicitXLim;
            av.hasExplicitYLim = d.hasExplicitYLim;
            av.hasExplicitY2Lim = d.hasExplicitY2Lim;
            av.hasExplicitZLim = d.hasExplicitZLim;
            av.hasExplicitRLim = d.hasExplicitRLim;
            av.hasExplicitCLim = d.hasExplicitCLim;
            av.posLeft = d.posLeft;
            av.posBottom = d.posBottom;
            av.posWidth = d.posWidth;
            av.posHeight = d.posHeight;
            av.xLo = d.xLo;
            av.xHi = d.xHi;
            av.yLo = d.yLo;
            av.yHi = d.yHi;
            av.y2Lo = d.y2Lo;
            av.y2Hi = d.y2Hi;
            av.zLo = d.zLo;
            av.zHi = d.zHi;
            av.rLo = d.rLo;
            av.rHi = d.rHi;
            av.cLo = d.cLo;
            av.cHi = d.cHi;
            av.darX = d.darX;
            av.darY = d.darY;
            av.darZ = d.darZ;
            av.pbaX = d.pbaX;
            av.pbaY = d.pbaY;
            av.pbaZ = d.pbaZ;
            av.viewAz = d.viewAz;
            av.viewEl = d.viewEl;
            av.rAxisDeg = d.rAxisDeg;
            av.fontSize = d.fontSize;
            av.lineWidth = d.lineWidth;
            av.title = d.title.as_ref();
            av.subtitle = d.subtitle.as_ref();
            av.xLabel = d.xLabel.as_ref();
            av.yLabel = d.yLabel.as_ref();
            av.yLabel2 = d.yLabel2.as_ref();
            av.zLabel = d.zLabel.as_ref();
            av.colormapName = d.colormapName.as_ref();
            av.colorbarLocation = d.colorbarLocation.as_ref();
            av.colorbarLabel = d.colorbarLabel.as_ref();
            av.legendLocation = d.legendLocation.as_ref();
            av.xTicks = d.xTicks.as_ref();
            av.yTicks = d.yTicks.as_ref();
            if (!d.xTickLabels.empty()) {
                auto xl = arena.alloc_slice<keel::StringRef>(d.xTickLabels.size());
                for (keel::usize k = 0u; k < d.xTickLabels.size(); ++k) xl[k] = d.xTickLabels[k].as_ref();
                av.xTickLabels = keel::ArrayRef<keel::StringRef>(xl.data(), xl.size());
            }
            if (!d.yTickLabels.empty()) {
                auto yl = arena.alloc_slice<keel::StringRef>(d.yTickLabels.size());
                for (keel::usize k = 0u; k < d.yTickLabels.size(); ++k) yl[k] = d.yTickLabels[k].as_ref();
                av.yTickLabels = keel::ArrayRef<keel::StringRef>(yl.data(), yl.size());
            }
            if (!d.series.empty()) {
                auto sv = arena.alloc_slice<SeriesSceneView>(d.series.size());
                for (keel::usize j = 0u; j < d.series.size(); ++j) {
                    const SeriesDocument& sd = d.series[j];
                    SeriesSceneView s;
                    s.nodeId = sd.nodeId;
                    s.kind = sd.kind;
                    s.visible = sd.visible;
                    s.handleVisible = sd.handleVisible;
                    s.rightYAxis = sd.rightYAxis;
                    s.is3D = sd.is3D;
                    s.contourFilled = sd.contourFilled;
                    s.contourAtZMin = sd.contourAtZMin;
                    s.barStacked = sd.barStacked;
                    s.barHorizontal = sd.barHorizontal;
                    s.quiverAutoscale = sd.quiverAutoscale;
                    s.fontBold = sd.fontBold;
                    s.fontItalic = sd.fontItalic;
                    s.textClip = sd.textClip;
                    s.textBox = sd.textBox;
                    s.halign = sd.halign;
                    s.valign = sd.valign;
                    s.cdataCols = sd.cdataCols;
                    s.gridRows = sd.gridRows;
                    s.gridCols = sd.gridCols;
                    s.imageRows = sd.imageRows;
                    s.imageCols = sd.imageCols;
                    s.label = sd.label.as_ref();
                    s.marker = sd.marker.as_ref();
                    s.x = sd.x.as_ref();
                    s.y = sd.y.as_ref();
                    s.z = sd.z.as_ref();
                    s.aux1 = sd.aux1.as_ref();
                    s.aux2 = sd.aux2.as_ref();
                    s.sizes = sd.sizes.as_ref();
                    s.cdata = sd.cdata.as_ref();
                    s.imagePixels = sd.imagePixels.as_ref();
                    if (!sd.boxes.empty()) {
                        auto bv = arena.alloc_slice<BoxSummaryView>(sd.boxes.size());
                        for (keel::usize b = 0u; b < sd.boxes.size(); ++b) {
                            const BoxSummaryDocument& bd = sd.boxes[b];
                            bv[b] = BoxSummaryView{
                                bd.xPos, bd.boxWidth, bd.q1, bd.median, bd.q3,
                                bd.whiskerLo, bd.whiskerHi, bd.outliers.as_ref()
                            };
                        }
                        s.boxes = keel::ArrayRef<BoxSummaryView>(bv.data(), bv.size());
                    }
                    s.color = sd.color;
                    s.faceColor = sd.faceColor;
                    s.edgeColor = sd.edgeColor;
                    s.markerFaceColor = sd.markerFaceColor;
                    s.markerEdgeColor = sd.markerEdgeColor;
                    s.faceMode = sd.faceMode;
                    s.edgeMode = sd.edgeMode;
                    s.markerFaceMode = sd.markerFaceMode;
                    s.markerEdgeMode = sd.markerEdgeMode;
                    s.lineStyle = sd.lineStyle;
                    s.lineWidth = sd.lineWidth;
                    s.markerSize = sd.markerSize;
                    s.faceAlpha = sd.faceAlpha;
                    s.barWidth = sd.barWidth;
                    s.baseValue = sd.baseValue;
                    s.quiverScale = sd.quiverScale;
                    s.cMin = sd.cMin;
                    s.cMax = sd.cMax;
                    s.fontSize = sd.fontSize;
                    s.textRotation = sd.textRotation;
                    s.textMargin = sd.textMargin;
                    sv[j] = s;
                }
                av.series = keel::ArrayRef<SeriesSceneView>(sv.data(), sv.size());
            }
            axViews[i] = av;
        }
        out.axes = keel::ArrayRef<AxesSceneView>(axViews.data(), axViews.size());
    }
    return out;
}

} // namespace guikit::plot

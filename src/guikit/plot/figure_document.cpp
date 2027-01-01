#include "guikit/plot/figure_document.hpp"
#include "guikit/plot/plot_stats.hpp"

#include "keel/format.h"
#include "keel/math.h"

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

[[nodiscard]] keel::Array<keel::f64> BuildUniformLevels(keel::ArrayRef<keel::f64> z, keel::u32 numLevels) {
    keel::Array<keel::f64> out;
    if (numLevels == 0u || z.empty()) return out;
    keel::f64 zLo = keel::Limits<keel::f64>::infinity();
    keel::f64 zHi = -keel::Limits<keel::f64>::infinity();
    for (keel::usize i = 0u; i < z.size(); ++i) {
        if (!keel::is_finite(z[i])) continue;
        if (z[i] < zLo) zLo = z[i];
        if (z[i] > zHi) zHi = z[i];
    }
    if (!keel::is_finite(zLo) || !(zHi > zLo)) return out;
    out.reserve(numLevels);
    for (keel::u32 i = 1u; i <= numLevels; ++i) {
        out.push_back(zLo + (zHi - zLo) * keel::as<keel::f64>(i) / keel::as<keel::f64>(numLevels + 1u));
    }
    return out;
}

[[nodiscard]] keel::Array<keel::u8> CopyU8(keel::ArrayRef<keel::u8> src) {
    keel::Array<keel::u8> out;
    out.reserve(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        out.push_back(src[i]);
    }
    return out;
}

[[nodiscard]] keel::Array<keel::String> CopyStrings(keel::ArrayRef<keel::StringRef> src) {
    keel::Array<keel::String> out;
    out.reserve(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        out.push_back(keel::String::from(src[i]));
    }
    return out;
}

} // namespace

AxesDocument& AxesDocument::SetXTicks(keel::ArrayRef<keel::f64> ticks, keel::ArrayRef<keel::StringRef> labels) {
    xTicks = CopyF64(ticks);
    xTickLabels = CopyStrings(labels);
    return *this;
}

AxesDocument& AxesDocument::SetYTicks(keel::ArrayRef<keel::f64> ticks, keel::ArrayRef<keel::StringRef> labels) {
    yTicks = CopyF64(ticks);
    yTickLabels = CopyStrings(labels);
    return *this;
}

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

SeriesDocument& AxesDocument::AddStairs(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Stairs;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.5f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddStem(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::f64 baseValue) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Stem;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.baseValue = baseValue;
    s.marker = keel::String::from("o");
    s.markerSize = 5.5f;
    s.markerFaceMode = ColorMode::Auto;
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.3f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddArea(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::f64 baseValue) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Area;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.baseValue = baseValue;
    s.faceAlpha = 0.78f;
    s.faceMode = ColorMode::Auto;
    s.edgeMode = ColorMode::Fixed;
    s.lineWidth = 1.0f;
    series.push_back(keel::move(s));
    return series.back();
}

void AxesDocument::AddStackedArea(
    keel::ArrayRef<keel::f64> x,
    keel::ArrayRef<keel::ArrayRef<keel::f64>> layersY,
    keel::ArrayRef<keel::StringRef> labels,
    keel::f32 faceAlpha
) {
    if (x.empty() || layersY.empty()) return;
    keel::Array<keel::f64> prevTop;
    keel::Array<keel::f64> accumPos;
    prevTop.resize(x.size(), 0.0);
    accumPos.resize(x.size(), 0.0);
    for (keel::usize li = 0u; li < layersY.size(); ++li) {
        const keel::ArrayRef<keel::f64> ly = layersY[li];
        const keel::usize n = keel::min(x.size(), ly.size());
        if (n < 2u) continue;
        keel::Array<keel::f64> px;
        keel::Array<keel::f64> py;
        px.reserve(n * 2u);
        py.reserve(n * 2u);
        for (keel::usize k = 0u; k < n; ++k) {
            const keel::f64 v = keel::is_finite(ly[k]) ? ly[k] : 0.0;
            accumPos[k] += v;
            px.push_back(x[k]);
            py.push_back(accumPos[k]);
        }
        for (keel::usize k = n; k-- > 0u;) {
            px.push_back(x[k]);
            py.push_back(prevTop[k]);
            prevTop[k] = accumPos[k];
        }
        const keel::StringRef lbl = (li < labels.size()) ? labels[li] : keel::StringRef{};
        SeriesDocument s;
        s.nodeId = NextSeriesId();
        s.kind = ChartKind::Patch;
        s.label = keel::String::from(lbl);
        s.gridRows = keel::as<keel::u32>(px.size());
        s.gridCols = 1u;
        s.x = keel::move(px);
        s.y = keel::move(py);
        s.faceMode = ColorMode::Auto;
        s.faceAlpha = faceAlpha;
        s.edgeMode = ColorMode::Fixed;
        s.edgeColor = Color(38u, 38u, 38u, 190u);
        s.lineWidth = 0.9f;
        s.barStacked = true;
        series.push_back(keel::move(s));
    }
}

SeriesDocument& AxesDocument::AddErrorBar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> errSymmetric) {
    return AddErrorBar(label, x, y, errSymmetric, errSymmetric);
}

SeriesDocument& AxesDocument::AddErrorBar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> errNeg, keel::ArrayRef<keel::f64> errPos) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::ErrorBar;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.aux1 = CopyF64(errNeg);
    s.aux2 = CopyF64(errPos);
    s.marker = keel::String::from("o");
    s.markerSize = 5.5f;
    s.markerFaceMode = ColorMode::Auto;
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.3f;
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
    s.lineStyle = LineStyle::None;
    s.markerSize = markerSize;
    s.markerFaceMode = ColorMode::Flat;
    s.faceMode = ColorMode::Auto;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddScatter(
    keel::StringRef label,
    keel::ArrayRef<keel::f64> x,
    keel::ArrayRef<keel::f64> y,
    keel::ArrayRef<keel::f64> sizes,
    keel::ArrayRef<keel::f64> cdata,
    keel::f32 markerSize
) {
    SeriesDocument& s = AddScatter(label, x, y, markerSize);
    s.sizes = CopyF64(sizes);
    s.cdata = CopyF64(cdata);
    s.cdataCols = (!cdata.empty() && cdata.size() == x.size() * 3u && x.size() > 3u) ? 3u : 1u;
    if (!cdata.empty()) {
        s.markerEdgeMode = ColorMode::None;
        s.faceMode = ColorMode::Flat;
    }
    return s;
}

SeriesDocument& AxesDocument::AddPatch(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, Color fillColor, keel::f32 faceAlpha, bool hasEdge) {
    const keel::usize n = keel::min(x.size(), y.size());
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Patch;
    s.label = keel::String::from(label);
    s.gridRows = keel::as<keel::u32>(n);
    s.gridCols = 1u;
    s.x = CopyF64(keel::ArrayRef<keel::f64>(x.data(), n));
    s.y = CopyF64(keel::ArrayRef<keel::f64>(y.data(), n));
    s.color = fillColor;
    s.faceColor = fillColor;
    s.faceMode = ColorMode::Fixed;
    s.faceAlpha = faceAlpha;
    s.edgeMode = hasEdge ? ColorMode::Fixed : ColorMode::None;
    s.edgeColor = Color(38u, 38u, 38u, 220u);
    s.lineWidth = 1.0f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddRectangle(keel::f64 x, keel::f64 y, keel::f64 w, keel::f64 h, keel::f64 curvatureX, keel::f64 curvatureY) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Rectangle;
    s.handleVisible = false;
    s.x.push_back(x);
    s.x.push_back(y);
    s.x.push_back(w);
    s.x.push_back(h);
    s.aux1.push_back(curvatureX);
    s.aux1.push_back(curvatureY);
    s.faceMode = ColorMode::None;
    s.edgeMode = ColorMode::Fixed;
    s.edgeColor = Color(38u, 38u, 38u, 240u);
    s.lineWidth = 1.2f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddConstantLineX(keel::f64 xVal, keel::StringRef label, LineStyle style) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::ConstantLine;
    s.handleVisible = false;
    s.label = keel::String::from(label);
    s.x.push_back(xVal);
    s.aux1.push_back(0.0);
    s.color = Color(72u, 78u, 88u, 220u);
    s.lineStyle = style;
    s.lineWidth = 1.1f;
    s.faceMode = ColorMode::Fixed;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddConstantLineY(keel::f64 yVal, keel::StringRef label, LineStyle style) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::ConstantLine;
    s.handleVisible = false;
    s.label = keel::String::from(label);
    s.x.push_back(yVal);
    s.aux1.push_back(1.0);
    s.color = Color(72u, 78u, 88u, 220u);
    s.lineStyle = style;
    s.lineWidth = 1.1f;
    s.faceMode = ColorMode::Fixed;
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

SeriesDocument& AxesDocument::AddBarH(keel::StringRef label, keel::ArrayRef<keel::f64> yCategories, keel::ArrayRef<keel::f64> widths, keel::f64 barWidth) {
    SeriesDocument& s = AddBar(label, yCategories, widths, barWidth);
    s.barHorizontal = true;
    return s;
}

SeriesDocument& AxesDocument::AddHistogram(keel::StringRef label, keel::ArrayRef<keel::f64> edges, keel::ArrayRef<keel::f64> counts) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Histogram;
    s.label = keel::String::from(label);
    s.aux1 = CopyF64(edges);
    s.x = CopyF64(edges);
    s.y = CopyF64(counts);
    s.faceMode = ColorMode::Auto;
    s.faceAlpha = 0.62f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddHistogramSamples(keel::StringRef label, keel::ArrayRef<keel::f64> samples, keel::u32 numBins, HistogramNorm norm) {
    keel::Array<keel::f64> edges;
    keel::Array<keel::f64> values;
    ComputeHistogram1D(samples, numBins, norm, edges, values);
    return AddHistogram(label, edges.as_ref(), values.as_ref());
}

SeriesDocument& AxesDocument::AddHistogram2(keel::ArrayRef<keel::f64> xEdges, keel::ArrayRef<keel::f64> yEdges, keel::ArrayRef<keel::f64> countsRowMajor, keel::u32 nbx, keel::u32 nby) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Histogram2;
    s.gridRows = nbx;
    s.gridCols = nby;
    s.aux1 = CopyF64(xEdges);
    s.aux2 = CopyF64(yEdges);
    s.z = CopyF64(countsRowMajor);
    s.faceMode = ColorMode::Flat;
    s.edgeMode = ColorMode::None;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddHistogram2Samples(keel::ArrayRef<keel::f64> xSamples, keel::ArrayRef<keel::f64> ySamples, keel::u32 binsX, keel::u32 binsY, HistogramNorm norm) {
    keel::Array<keel::f64> xe, ye, counts;
    ComputeHistogram2D(xSamples, ySamples, binsX, binsY, norm, xe, ye, counts);
    const keel::u32 nbx = (xe.size() > 1u) ? keel::as<keel::u32>(xe.size() - 1u) : 0u;
    const keel::u32 nby = (ye.size() > 1u) ? keel::as<keel::u32>(ye.size() - 1u) : 0u;
    return AddHistogram2(xe.as_ref(), ye.as_ref(), counts.as_ref(), nbx, nby);
}

SeriesDocument& AxesDocument::AddBoxChart(keel::StringRef label, keel::ArrayRef<BoxSummaryDocument> boxes) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::BoxChart;
    s.label = keel::String::from(label);
    s.faceMode = ColorMode::Auto;
    s.marker = keel::String::from("o");
    s.boxes.reserve(boxes.size());
    for (keel::usize i = 0u; i < boxes.size(); ++i) {
        BoxSummaryDocument copy;
        copy.xPos = boxes[i].xPos;
        copy.boxWidth = boxes[i].boxWidth;
        copy.q1 = boxes[i].q1;
        copy.median = boxes[i].median;
        copy.q3 = boxes[i].q3;
        copy.whiskerLo = boxes[i].whiskerLo;
        copy.whiskerHi = boxes[i].whiskerHi;
        copy.outliers = CopyF64(boxes[i].outliers.as_ref());
        s.boxes.push_back(keel::move(copy));
    }
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddBoxChartSamples(keel::ArrayRef<keel::f64> groupIds, keel::ArrayRef<keel::f64> values, keel::StringRef label) {
    keel::Array<BoxSummaryDocument> boxes;
    ComputeGroupedBoxSummaries(groupIds, values, boxes);
    return AddBoxChart(label, boxes.as_ref());
}

SeriesDocument& AxesDocument::AddHeatmap(keel::ArrayRef<keel::f64> valuesRowMajor, keel::u32 rows, keel::u32 cols) {
    isHeatmap = true;
    yReverse = true;
    colorbarVisible = true;
    cellLabelVisible = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Heatmap;
    s.gridRows = rows;
    s.gridCols = cols;
    s.imageRows = rows;
    s.imageCols = cols;
    s.z = CopyF64(valuesRowMajor);
    s.cdata = CopyF64(valuesRowMajor);
    s.cdataCols = 1u;
    s.faceMode = ColorMode::Flat;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddHeatmap(
    keel::ArrayRef<keel::f64> valuesRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    keel::ArrayRef<keel::StringRef> xLabels,
    keel::ArrayRef<keel::StringRef> yLabels
) {
    SeriesDocument& s = AddHeatmap(valuesRowMajor, rows, cols);
    xTickLabels = CopyStrings(xLabels);
    yTickLabels = CopyStrings(yLabels);
    xTicks.clear();
    yTicks.clear();
    for (keel::usize c = 0u; c < xLabels.size(); ++c) xTicks.push_back(keel::as<keel::f64>(c + 1u));
    for (keel::usize r = 0u; r < yLabels.size(); ++r) yTicks.push_back(keel::as<keel::f64>(r + 1u));
    return s;
}

SeriesDocument& AxesDocument::AddImageIndexed(
    keel::ArrayRef<keel::f64> valuesRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    keel::ArrayRef<keel::f64> xVec,
    keel::ArrayRef<keel::f64> yVec
) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::ImageIndexed;
    s.gridRows = rows;
    s.gridCols = cols;
    s.imageRows = rows;
    s.imageCols = cols;
    s.x = CopyF64(xVec);
    s.y = CopyF64(yVec);
    s.z = CopyF64(valuesRowMajor);
    s.cdata = CopyF64(valuesRowMajor);
    s.cdataCols = 1u;
    s.faceMode = ColorMode::Flat;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddImageRgb(
    keel::ArrayRef<keel::u8> rgbOrRgbaPixels,
    keel::u32 rows,
    keel::u32 cols,
    keel::ArrayRef<keel::f64> xVec,
    keel::ArrayRef<keel::f64> yVec
) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::ImageRgb;
    s.gridRows = rows;
    s.gridCols = cols;
    s.imageRows = rows;
    s.imageCols = cols;
    s.x = CopyF64(xVec);
    s.y = CopyF64(yVec);
    s.imagePixels = CopyU8(rgbOrRgbaPixels);
    s.faceMode = ColorMode::Fixed;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddContour(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    keel::u32 numLevels,
    bool filled
) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Contour;
    s.contourFilled = filled;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = CopyF64(xVecOrGrid);
    s.y = CopyF64(yVecOrGrid);
    s.z = CopyF64(zRowMajor);
    s.cdata = CopyF64(zRowMajor);
    s.aux1 = BuildUniformLevels(zRowMajor, numLevels);
    s.faceMode = filled ? ColorMode::Flat : ColorMode::None;
    s.edgeMode = filled ? ColorMode::Fixed : ColorMode::Flat;
    s.edgeColor = Color(38u, 38u, 38u, 200u);
    s.lineWidth = filled ? 0.7f : 1.1f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddContourf(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    keel::u32 numLevels
) {
    return AddContour(xVecOrGrid, yVecOrGrid, zRowMajor, rows, cols, numLevels, true);
}

SeriesDocument& AxesDocument::AddPcolor(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols
) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Surface;
    s.is3D = false;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = CopyF64(xVecOrGrid);
    s.y = CopyF64(yVecOrGrid);
    s.z = CopyF64(zRowMajor);
    s.cdata = CopyF64(zRowMajor);
    s.faceMode = ColorMode::Interp;
    s.edgeMode = ColorMode::None;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddQuiver(
    keel::StringRef label,
    keel::ArrayRef<keel::f64> x,
    keel::ArrayRef<keel::f64> y,
    keel::ArrayRef<keel::f64> u,
    keel::ArrayRef<keel::f64> v,
    keel::f64 scale
) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Quiver;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.aux1 = CopyF64(u);
    s.aux2 = CopyF64(v);
    s.quiverScale = scale;
    s.quiverAutoscale = (scale > 0.0);
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.0f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddSurface(
    keel::ArrayRef<keel::f64> xVec,
    keel::ArrayRef<keel::f64> yVec,
    keel::ArrayRef<keel::f64> zRowMajor,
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
    has3DContent = true;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = CopyF64(xVec);
    s.y = CopyF64(yVec);
    s.z = CopyF64(zRowMajor);
    s.cdata = CopyF64(zRowMajor);
    s.faceMode = ColorMode::Interp;
    s.edgeMode = ColorMode::Fixed;
    s.edgeColor = Color(38u, 38u, 38u, 90u);
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddMesh(
    keel::ArrayRef<keel::f64> xVec,
    keel::ArrayRef<keel::f64> yVec,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols
) {
    SeriesDocument& s = AddSurface(xVec, yVec, zRowMajor, rows, cols);
    s.faceMode = ColorMode::Fixed;
    s.faceColor = Color(255u, 255u, 255u, 255u);
    s.faceAlpha = 1.0f;
    s.edgeMode = ColorMode::Flat;
    s.lineWidth = 0.9f;
    return s;
}

SeriesDocument& AxesDocument::AddSurfc(
    keel::ArrayRef<keel::f64> xVec,
    keel::ArrayRef<keel::f64> yVec,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    keel::u32 numLevels
) {
    SeriesDocument& c3 = AddContour3(xVec, yVec, zRowMajor, rows, cols, numLevels);
    c3.contourAtZMin = true;
    return AddSurface(xVec, yVec, zRowMajor, rows, cols);
}

SeriesDocument& AxesDocument::AddWaterfall(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols
) {
    is3D = true;
    has3DContent = true;
    xGrid = true;
    yGrid = true;
    zGrid = true;
    SeriesDocument patch;
    BuildWaterfallSeries(xVecOrGrid, yVecOrGrid, zRowMajor, rows, cols, patch);
    patch.nodeId = NextSeriesId();
    series.push_back(keel::move(patch));
    return series.back();
}

SeriesDocument& AxesDocument::AddPlot3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z) {
    is3D = true;
    has3DContent = true;
    xGrid = true;
    yGrid = true;
    zGrid = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Line;
    s.is3D = true;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.z = CopyF64(z);
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.7f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddScatter3(
    keel::StringRef label,
    keel::ArrayRef<keel::f64> x,
    keel::ArrayRef<keel::f64> y,
    keel::ArrayRef<keel::f64> z,
    keel::ArrayRef<keel::f64> sizes,
    keel::ArrayRef<keel::f64> cdata,
    keel::f32 markerSize
) {
    is3D = true;
    has3DContent = true;
    xGrid = true;
    yGrid = true;
    zGrid = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Scatter;
    s.is3D = true;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.z = CopyF64(z);
    s.sizes = CopyF64(sizes);
    s.cdata = CopyF64(cdata);
    s.cdataCols = (!cdata.empty() && cdata.size() == x.size() * 3u && x.size() > 3u) ? 3u : 1u;
    s.marker = keel::String::from("o");
    s.lineStyle = LineStyle::None;
    s.markerSize = markerSize;
    s.markerFaceMode = ColorMode::Flat;
    s.markerEdgeMode = cdata.empty() ? ColorMode::Auto : ColorMode::None;
    s.faceMode = cdata.empty() ? ColorMode::Auto : ColorMode::Flat;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddStem3(
    keel::StringRef label,
    keel::ArrayRef<keel::f64> x,
    keel::ArrayRef<keel::f64> y,
    keel::ArrayRef<keel::f64> z,
    keel::f64 baseValue
) {
    is3D = true;
    has3DContent = true;
    xGrid = true;
    yGrid = true;
    zGrid = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Stem;
    s.is3D = true;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.z = CopyF64(z);
    s.baseValue = baseValue;
    s.marker = keel::String::from("o");
    s.markerSize = 5.0f;
    s.markerFaceMode = ColorMode::Auto;
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.15f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddContour3(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    keel::u32 numLevels
) {
    is3D = true;
    has3DContent = true;
    xGrid = true;
    yGrid = true;
    zGrid = true;
    SeriesDocument& s = AddContour(xVecOrGrid, yVecOrGrid, zRowMajor, rows, cols, numLevels, false);
    s.is3D = true;
    return s;
}

SeriesDocument& AxesDocument::AddQuiver3(
    keel::StringRef label,
    keel::ArrayRef<keel::f64> x,
    keel::ArrayRef<keel::f64> y,
    keel::ArrayRef<keel::f64> z,
    keel::ArrayRef<keel::f64> u,
    keel::ArrayRef<keel::f64> v,
    keel::ArrayRef<keel::f64> w,
    keel::f64 scale
) {
    is3D = true;
    has3DContent = true;
    xGrid = true;
    yGrid = true;
    zGrid = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Quiver;
    s.is3D = true;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.z = CopyF64(z);
    s.aux1 = CopyF64(u);
    s.aux2 = CopyF64(v);
    s.sizes = CopyF64(w);
    s.quiverScale = scale;
    s.quiverAutoscale = (scale > 0.0);
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.15f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddText3(keel::f64 x, keel::f64 y, keel::f64 z, keel::StringRef text, Color color, keel::f32 textFontSize) {
    is3D = true;
    has3DContent = true;
    SeriesDocument& s = AddText(x, y, text, color, textFontSize);
    s.is3D = true;
    s.z.push_back(z);
    return s;
}

SeriesDocument& AxesDocument::AddPolarLine(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho) {
    polar = true;
    xGrid = true;
    yGrid = true;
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

SeriesDocument& AxesDocument::AddPolarScatter(
    keel::StringRef label,
    keel::ArrayRef<keel::f64> thetaRad,
    keel::ArrayRef<keel::f64> rho,
    keel::ArrayRef<keel::f64> sizes,
    keel::ArrayRef<keel::f64> cdata,
    keel::f32 markerSize
) {
    polar = true;
    xGrid = true;
    yGrid = true;
    SeriesDocument& s = AddScatter(label, thetaRad, rho, sizes, cdata, markerSize);
    return s;
}

SeriesDocument& AxesDocument::AddPolarHistogram(keel::StringRef label, keel::ArrayRef<keel::f64> thetaEdges, keel::ArrayRef<keel::f64> counts) {
    polar = true;
    xGrid = true;
    yGrid = true;
    return AddHistogram(label, thetaEdges, counts);
}

SeriesDocument& AxesDocument::AddPolarHistogramSamples(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRadSamples, keel::u32 numBins, HistogramNorm norm) {
    keel::Array<keel::f64> edges;
    keel::Array<keel::f64> values;
    ComputePolarHistogram(thetaRadSamples, numBins, norm, edges, values);
    return AddPolarHistogram(label, edges.as_ref(), values.as_ref());
}

void AxesDocument::AddPie(keel::ArrayRef<keel::f64> values, keel::ArrayRef<keel::f64> explode, keel::ArrayRef<keel::StringRef> labels) {
    PopulatePieAxes(*this, values, explode, labels);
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

void AxesDocument::CaptureBaselineIfNeeded() {
    if (baseline.valid) return;
    baseline.valid = true;
    baseline.visible = visible;
    baseline.boxOn = boxOn;
    baseline.xGrid = xGrid;
    baseline.yGrid = yGrid;
    baseline.zGrid = zGrid;
    baseline.xMinorGrid = xMinorGrid || gridMinor;
    baseline.yMinorGrid = yMinorGrid || gridMinor;
    baseline.zMinorGrid = zMinorGrid || gridMinor;
    baseline.gridLineStyle = gridLineStyle;
    baseline.minorGridLineStyle = minorGridLineStyle;
    baseline.gridAlpha = gridAlpha;
    baseline.xLog = xLog;
    baseline.yLog = yLog;
    baseline.y2Log = y2Log;
    baseline.zLog = zLog;
    baseline.xReverse = xReverse;
    baseline.yReverse = yReverse;
    baseline.zReverse = zReverse;
    baseline.thetaClockwise = thetaClockwise;
    baseline.thetaZeroLoc = thetaZeroLoc.clone();
    baseline.hasDataAspect = hasDataAspect;
    baseline.hasPba = hasPba;
    baseline.darX = darX; baseline.darY = darY; baseline.darZ = darZ;
    baseline.pbaX = pbaX; baseline.pbaY = pbaY; baseline.pbaZ = pbaZ;
    baseline.aspectPreset = aspectPreset;
    baseline.tightLimits = tightLimits;
    baseline.hasExplicitXLim = hasExplicitXLim;
    baseline.hasExplicitYLim = hasExplicitYLim;
    baseline.hasExplicitY2Lim = hasExplicitY2Lim;
    baseline.hasExplicitZLim = hasExplicitZLim;
    baseline.hasExplicitRLim = hasExplicitRLim;
    baseline.hasExplicitCLim = hasExplicitCLim;
    baseline.xLo = xLo; baseline.xHi = xHi;
    baseline.yLo = yLo; baseline.yHi = yHi;
    baseline.y2Lo = y2Lo; baseline.y2Hi = y2Hi;
    baseline.zLo = zLo; baseline.zHi = zHi;
    baseline.rLo = rLo; baseline.rHi = rHi;
    baseline.cLo = cLo; baseline.cHi = cHi;
    baseline.climAuto = climAuto;
    baseline.viewAz = viewAz;
    baseline.viewEl = viewEl;
    baseline.titleVisible = titleVisible;
    baseline.xLabelVisible = xLabelVisible;
    baseline.yLabelVisible = yLabelVisible;
    baseline.y2LabelVisible = y2LabelVisible;
    baseline.zLabelVisible = zLabelVisible;
    baseline.cellLabelVisible = cellLabelVisible;
    baseline.legendVisible = legendVisible;
    baseline.legendBoxOn = legendBoxOn;
    baseline.legendLocation = legendLocation.clone();
    baseline.colorbarVisible = colorbarVisible;
    baseline.colorbarLocation = colorbarLocation.clone();
    baseline.colormapName = colormapName.clone();
    baseline.customColormapLut = customColormapLut.clone();
    baseline.colormapReversed = colormapReversed;
}

void FigureDocument::CaptureBaselineIfNeeded() {
    if (!baseline.valid) {
        baseline.valid = true;
        baseline.bgColor = bgColor;
        baseline.superTitleVisible = superTitleVisible;
        baseline.canvasTheme = canvasTheme;
        baseline.seriesPalette = seriesPalette;
        baseline.hasCustomSeriesPalette = hasCustomSeriesPalette;
    }
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        axes[i].CaptureBaselineIfNeeded();
    }
}

namespace {

void ResetAxesCategory(AxesDocument& ax, StyleResetCategory cat, keel::u8 axisMask = kAxisMaskAll) {
    ax.CaptureBaselineIfNeeded();
    const auto& b = ax.baseline;
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Fit) {
        const keel::u8 m = (cat == StyleResetCategory::All) ? kAxisMaskAll : axisMask;
        if ((m & kAxisMaskX) != 0u) {
            ax.hasExplicitXLim = b.hasExplicitXLim;
            ax.xLo = b.xLo; ax.xHi = b.xHi;
        }
        if ((m & kAxisMaskY) != 0u) {
            ax.hasExplicitYLim = b.hasExplicitYLim;
            ax.yLo = b.yLo; ax.yHi = b.yHi;
        }
        if ((m & kAxisMaskY2) != 0u) {
            ax.hasExplicitY2Lim = b.hasExplicitY2Lim;
            ax.y2Lo = b.y2Lo; ax.y2Hi = b.y2Hi;
        }
        if ((m & kAxisMaskZ) != 0u) {
            ax.hasExplicitZLim = b.hasExplicitZLim;
            ax.zLo = b.zLo; ax.zHi = b.zHi;
        }
        if ((m & kAxisMaskR) != 0u) {
            ax.hasExplicitRLim = b.hasExplicitRLim;
            ax.rLo = b.rLo; ax.rHi = b.rHi;
        }
        if (m == kAxisMaskAll) {
            ax.tightLimits = b.tightLimits;
        }
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::View) {
        ax.viewAz = b.viewAz;
        ax.viewEl = b.viewEl;
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Axes) {
        ax.visible = b.visible;
        ax.boxOn = b.boxOn;
        ax.xLog = b.xLog;
        ax.yLog = b.yLog;
        ax.y2Log = b.y2Log;
        ax.zLog = b.zLog;
        ax.xReverse = b.xReverse;
        ax.yReverse = b.yReverse;
        ax.zReverse = b.zReverse;
        ax.thetaClockwise = b.thetaClockwise;
        ax.thetaZeroLoc = b.thetaZeroLoc.clone();
        ax.hasDataAspect = b.hasDataAspect;
        ax.hasPba = b.hasPba;
        ax.darX = b.darX; ax.darY = b.darY; ax.darZ = b.darZ;
        ax.pbaX = b.pbaX; ax.pbaY = b.pbaY; ax.pbaZ = b.pbaZ;
        ax.aspectPreset = b.aspectPreset;
        ax.tightLimits = b.tightLimits;
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Grid) {
        ax.xGrid = b.xGrid;
        ax.yGrid = b.yGrid;
        ax.zGrid = b.zGrid;
        ax.xMinorGrid = b.xMinorGrid;
        ax.yMinorGrid = b.yMinorGrid;
        ax.zMinorGrid = b.zMinorGrid;
        ax.gridMinor = ax.xMinorGrid || ax.yMinorGrid || ax.zMinorGrid;
        ax.gridLineStyle = b.gridLineStyle;
        ax.minorGridLineStyle = b.minorGridLineStyle;
        ax.gridAlpha = b.gridAlpha;
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Decoration) {
        ax.titleVisible = b.titleVisible;
        ax.xLabelVisible = b.xLabelVisible;
        ax.yLabelVisible = b.yLabelVisible;
        ax.y2LabelVisible = b.y2LabelVisible;
        ax.zLabelVisible = b.zLabelVisible;
        ax.cellLabelVisible = b.cellLabelVisible;
        ax.legendVisible = b.legendVisible;
        ax.legendBoxOn = b.legendBoxOn;
        ax.legendLocation = b.legendLocation.clone();
        ax.colorbarVisible = b.colorbarVisible;
        ax.colorbarLocation = b.colorbarLocation.clone();
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Colormap) {
        ax.colormapName = b.colormapName.clone();
        ax.customColormapLut = b.customColormapLut.clone();
        ax.colormapReversed = b.colormapReversed;
        ax.hasExplicitCLim = b.hasExplicitCLim;
        ax.cLo = b.cLo;
        ax.cHi = b.cHi;
        ax.climAuto = b.climAuto;
    }
}

void ApplyPatchToAxes(AxesDocument& ax, const FigureStylePatch& patch) {
    ax.CaptureBaselineIfNeeded();
    switch (patch.op) {
        case FigurePatchOp::ResetCategory:
            ResetAxesCategory(ax, keel::from_underlying<StyleResetCategory>(patch.u8Param), patch.axisMask);
            break;
        case FigurePatchOp::FitAxes: {
            const keel::u8 m = patch.axisMask;
            if ((m & kAxisMaskX) != 0u) ax.hasExplicitXLim = false;
            if ((m & kAxisMaskY) != 0u) ax.hasExplicitYLim = false;
            if ((m & kAxisMaskY2) != 0u) ax.hasExplicitY2Lim = false;
            if ((m & kAxisMaskZ) != 0u) ax.hasExplicitZLim = false;
            if ((m & kAxisMaskR) != 0u) ax.hasExplicitRLim = false;
            ax.tightLimits = true;
            break;
        }
        case FigurePatchOp::SetView3D:
            if (!ax.polar && !ax.isHeatmap) {
                ax.viewAz = patch.f64A;
                ax.viewEl = (patch.f64B < -90.0) ? -90.0 : ((patch.f64B > 90.0) ? 90.0 : patch.f64B);
            }
            break;
        case FigurePatchOp::SetAxesVisible:
            ax.visible = patch.boolParam;
            break;
        case FigurePatchOp::SetBoxOn:
            ax.boxOn = patch.boolParam;
            break;
        case FigurePatchOp::SetAxisReverse:
            if ((patch.axisMask & kAxisMaskX) != 0u) ax.xReverse = patch.boolParam;
            if ((patch.axisMask & (kAxisMaskY | kAxisMaskR)) != 0u) ax.yReverse = patch.boolParam;
            if ((patch.axisMask & kAxisMaskZ) != 0u) ax.zReverse = patch.boolParam;
            break;
        case FigurePatchOp::SetAxisLog:
            if (!ax.polar && !ax.isHeatmap) {
                if ((patch.axisMask & kAxisMaskX) != 0u) { ax.xLog = patch.boolParam; ax.hasExplicitXLim = false; }
                if ((patch.axisMask & kAxisMaskY) != 0u) { ax.yLog = patch.boolParam; ax.hasExplicitYLim = false; }
                if ((patch.axisMask & kAxisMaskY2) != 0u) { ax.y2Log = patch.boolParam; ax.hasExplicitY2Lim = false; }
                if ((patch.axisMask & kAxisMaskZ) != 0u) { ax.zLog = patch.boolParam; ax.hasExplicitZLim = false; }
            }
            break;
        case FigurePatchOp::SetAspectPreset: {
            const AxesAspectPreset p = keel::from_underlying<AxesAspectPreset>(patch.u8Param);
            ax.aspectPreset = p;
            ax.hasDataAspect = false;
            ax.hasPba = false;
            ax.tightLimits = false;
            if (p == AxesAspectPreset::Equal) {
                ax.hasDataAspect = true;
                ax.darX = ax.darY = ax.darZ = 1.0;
            } else if (p == AxesAspectPreset::Square) {
                ax.hasPba = true;
                ax.pbaX = ax.pbaY = ax.pbaZ = 1.0;
            } else if (p == AxesAspectPreset::Tight) {
                ax.tightLimits = true;
            } else if (p == AxesAspectPreset::Image) {
                ax.hasDataAspect = true;
                ax.darX = ax.darY = ax.darZ = 1.0;
                ax.tightLimits = true;
            }
            break;
        }
        case FigurePatchOp::SetPolarClockwise:
            if (ax.polar) ax.thetaClockwise = patch.boolParam;
            break;
        case FigurePatchOp::SetPolarZeroLoc:
            if (ax.polar && !patch.strParam.empty()) {
                ax.thetaZeroLoc = patch.strParam.clone();
            }
            break;
        case FigurePatchOp::SetGridMajor: {
            const keel::u8 m = patch.axisMask;
            if ((m & (kAxisMaskX | kAxisMaskTheta)) != 0u) ax.xGrid = patch.boolParam;
            if ((m & (kAxisMaskY | kAxisMaskR)) != 0u) ax.yGrid = patch.boolParam;
            if ((m & kAxisMaskZ) != 0u) ax.zGrid = patch.boolParam;
            break;
        }
        case FigurePatchOp::SetGridMinor: {
            const keel::u8 m = patch.axisMask;
            if ((m & (kAxisMaskX | kAxisMaskTheta)) != 0u) ax.xMinorGrid = patch.boolParam;
            if ((m & (kAxisMaskY | kAxisMaskR)) != 0u) ax.yMinorGrid = patch.boolParam;
            if ((m & kAxisMaskZ) != 0u) ax.zMinorGrid = patch.boolParam;
            ax.gridMinor = ax.xMinorGrid || ax.yMinorGrid || ax.zMinorGrid;
            break;
        }
        case FigurePatchOp::SetGridStyle:
            ax.gridLineStyle = keel::from_underlying<LineStyle>(patch.u8Param);
            break;
        case FigurePatchOp::SetGridAlpha: {
            const keel::f32 a = keel::as<keel::f32>(patch.f64A);
            ax.gridAlpha = (a < 0.04f) ? 0.04f : ((a > 0.65f) ? 0.65f : a);
            break;
        }
        case FigurePatchOp::SetLabelVisible: {
            const PlotLabelSlot slot = keel::from_underlying<PlotLabelSlot>(patch.u8Param);
            if (slot == PlotLabelSlot::Title) ax.titleVisible = patch.boolParam;
            else if (slot == PlotLabelSlot::XLabel) ax.xLabelVisible = patch.boolParam;
            else if (slot == PlotLabelSlot::YLabel) ax.yLabelVisible = patch.boolParam;
            else if (slot == PlotLabelSlot::Y2Label) ax.y2LabelVisible = patch.boolParam;
            else if (slot == PlotLabelSlot::ZLabel) ax.zLabelVisible = patch.boolParam;
            break;
        }
        case FigurePatchOp::SetLegendVisible:
            ax.legendVisible = patch.boolParam;
            break;
        case FigurePatchOp::SetLegendBox:
            ax.legendBoxOn = patch.boolParam;
            break;
        case FigurePatchOp::SetLegendLocation:
            if (!patch.strParam.empty()) ax.legendLocation = patch.strParam.clone();
            break;
        case FigurePatchOp::SetColorbarVisible:
            ax.colorbarVisible = patch.boolParam;
            break;
        case FigurePatchOp::SetColorbarLocation:
            if (!patch.strParam.empty()) ax.colorbarLocation = patch.strParam.clone();
            break;
        case FigurePatchOp::SetCellLabelsVisible:
            ax.cellLabelVisible = patch.boolParam;
            break;
        case FigurePatchOp::SetColormap:
            if (!patch.strParam.empty()) {
                ax.colormapName = patch.strParam.clone();
                ax.customColormapLut.clear();
            }
            break;
        case FigurePatchOp::SetColormapReversed:
            ax.colormapReversed = patch.boolParam;
            break;
        case FigurePatchOp::SetCLimAuto:
            ax.hasExplicitCLim = false;
            ax.climAuto = true;
            break;
        case FigurePatchOp::FitCLim: {
            bool found = false;
            keel::f64 lo = keel::Limits<keel::f64>::infinity();
            keel::f64 hi = -keel::Limits<keel::f64>::infinity();
            auto includeVal = [&](keel::f64 v) {
                if (keel::is_finite(v)) {
                    lo = keel::min(lo, v);
                    hi = keel::max(hi, v);
                    found = true;
                }
            };
            for (keel::usize si = 0u; si < ax.series.size(); ++si) {
                const SeriesDocument& s = ax.series[si];
                if (!s.visible) continue;
                const bool hasColorDataKind =
                    (s.kind == ChartKind::Surface || s.kind == ChartKind::Contour ||
                     s.kind == ChartKind::ImageIndexed || s.kind == ChartKind::Heatmap);
                if (!s.cdata.empty() && s.cdataCols != 3u) {
                    for (keel::usize k = 0u; k < s.cdata.size(); ++k) includeVal(s.cdata[k]);
                } else if (hasColorDataKind && !s.z.empty()) {
                    for (keel::usize k = 0u; k < s.z.size(); ++k) includeVal(s.z[k]);
                } else if (hasColorDataKind && keel::is_finite(s.cMin) && keel::is_finite(s.cMax) && s.cMax > s.cMin) {
                    includeVal(s.cMin);
                    includeVal(s.cMax);
                }
            }
            if (found) {
                if (!(hi > lo)) hi = lo + 1.0;
                ax.cLo = lo;
                ax.cHi = hi;
            } else {
                ax.cLo = 0.0;
                ax.cHi = 1.0;
            }
            ax.hasExplicitCLim = true;
            ax.climAuto = false;
            break;
        }
        case FigurePatchOp::SetCanvasTheme:
        case FigurePatchOp::SetSeriesPalette:
            break;
    }
}

} // namespace

void FigureDocument::ApplyStylePatch(keel::i32 targetAxesId, const FigureStylePatch& patch) {
    CaptureBaselineIfNeeded();
    if (patch.op == FigurePatchOp::ResetCategory) {
        const StyleResetCategory cat = keel::from_underlying<StyleResetCategory>(patch.u8Param);
        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Theme) {
            bgColor = baseline.bgColor;
            canvasTheme = baseline.canvasTheme;
            seriesPalette = baseline.seriesPalette;
            hasCustomSeriesPalette = baseline.hasCustomSeriesPalette;
        }
        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Decoration) {
            superTitleVisible = baseline.superTitleVisible;
        }
    } else if (patch.op == FigurePatchOp::SetCanvasTheme) {
        canvasTheme = keel::from_underlying<FigureCanvasTheme>(patch.u8Param);
        TouchGeneration();
        return;
    } else if (patch.op == FigurePatchOp::SetSeriesPalette) {
        seriesPalette = keel::from_underlying<SeriesPalette>(patch.u8Param);
        hasCustomSeriesPalette = true;
        TouchGeneration();
        return;
    } else if (patch.op == FigurePatchOp::SetLabelVisible &&
               keel::from_underlying<PlotLabelSlot>(patch.u8Param) == PlotLabelSlot::SuperTitle) {
        superTitleVisible = patch.boolParam;
        TouchGeneration();
        return;
    }

    if (targetAxesId < 0) {
        bool filterColorbarAxes = false;
        if (patch.op == FigurePatchOp::SetColorbarVisible && patch.boolParam) {
            for (keel::usize i = 0u; i < axes.size(); ++i) {
                const AxesDocument& ax = axes[i];
                bool usesCmap = ax.isHeatmap || ax.colorbarVisible;
                if (!usesCmap) {
                    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
                        const SeriesDocument& s = ax.series[si];
                        if (s.kind == ChartKind::Surface ||
                            s.kind == ChartKind::Contour ||
                            s.kind == ChartKind::Heatmap ||
                            s.kind == ChartKind::ImageIndexed ||
                            s.kind == ChartKind::Histogram2 ||
                            (!s.cdata.empty() && s.cdataCols != 3u)) {
                            usesCmap = true;
                            break;
                        }
                    }
                }
                if (usesCmap) {
                    filterColorbarAxes = true;
                    break;
                }
            }
        }
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            if (filterColorbarAxes) {
                const AxesDocument& ax = axes[i];
                bool usesCmap = ax.isHeatmap || ax.colorbarVisible;
                if (!usesCmap) {
                    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
                        const SeriesDocument& s = ax.series[si];
                        if (s.kind == ChartKind::Surface ||
                            s.kind == ChartKind::Contour ||
                            s.kind == ChartKind::Heatmap ||
                            s.kind == ChartKind::ImageIndexed ||
                            s.kind == ChartKind::Histogram2 ||
                            (!s.cdata.empty() && s.cdataCols != 3u)) {
                            usesCmap = true;
                            break;
                        }
                    }
                }
                if (!usesCmap) continue;
            }
            ApplyPatchToAxes(axes[i], patch);
        }
    } else if (AxesDocument* ax = FindAxes(targetAxesId)) {
        ApplyPatchToAxes(*ax, patch);
    }
    TouchGeneration();
}

void FigureDocument::Clear() noexcept {
    axes.clear();
    annotations.clear();
    currentAxesId = -1;
    m_nextAxesId = 1;
    m_nextAnnotationId = 1;
    baseline = {};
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
    ax.posIsOuterSlot = true;
    return ax;
}

AxesDocument& FigureDocument::AddSubplotSpan(keel::i32 rows, keel::i32 cols, keel::i32 firstIndex1Based, keel::i32 lastIndex1Based, keel::StringRef title) {
    const keel::i32 rCount = (rows < 1) ? 1 : rows;
    const keel::i32 cCount = (cols < 1) ? 1 : cols;
    const keel::i32 i0 = (firstIndex1Based < 1) ? 0 : (firstIndex1Based - 1);
    const keel::i32 i1 = (lastIndex1Based < 1) ? i0 : (lastIndex1Based - 1);
    const keel::i32 r0 = i0 / cCount;
    const keel::i32 c0 = i0 % cCount;
    const keel::i32 r1 = i1 / cCount;
    const keel::i32 c1 = i1 % cCount;
    const keel::i32 minR = keel::min(r0, r1);
    const keel::i32 maxR = keel::max(r0, r1);
    const keel::i32 minC = keel::min(c0, c1);
    const keel::i32 maxC = keel::max(c0, c1);

    const keel::f64 padL = 0.08;
    const keel::f64 padR = 0.05;
    const keel::f64 padB = 0.10;
    const keel::f64 padT = superTitle.empty() ? 0.08 : 0.12;
    const keel::f64 gapX = (cCount > 1) ? 0.08 : 0.0;
    const keel::f64 gapY = (rCount > 1) ? 0.13 : 0.0;

    const keel::f64 cellW = (1.0 - padL - padR - gapX * keel::as<keel::f64>(cCount - 1)) / keel::as<keel::f64>(cCount);
    const keel::f64 cellH = (1.0 - padT - padB - gapY * keel::as<keel::f64>(rCount - 1)) / keel::as<keel::f64>(rCount);

    AxesDocument& ax = AddAxes(title);
    ax.posLeft = padL + keel::as<keel::f64>(minC) * (cellW + gapX);
    ax.posWidth = keel::max(0.05, keel::as<keel::f64>(maxC - minC + 1) * cellW + keel::as<keel::f64>(maxC - minC) * gapX);
    ax.posHeight = keel::max(0.05, keel::as<keel::f64>(maxR - minR + 1) * cellH + keel::as<keel::f64>(maxR - minR) * gapY);
    const keel::i32 invRow = (rCount - 1) - maxR;
    ax.posBottom = padB + keel::as<keel::f64>(invRow) * (cellH + gapY);
    ax.posIsOuterSlot = true;
    return ax;
}

AnnotationDocument& FigureDocument::AddTextboxAnnotation(Rect normRect, keel::StringRef text, bool hasEdge, keel::u8 halign) {
    AnnotationDocument an;
    an.nodeId = m_nextAnnotationId++;
    an.shapeType = keel::String::from("textbox");
    an.x1 = normRect.x;
    an.y1 = normRect.y;
    an.x2 = normRect.x + normRect.w;
    an.y2 = normRect.y + normRect.h;
    an.text = keel::String::from(text);
    an.hasEdge = hasEdge;
    an.halign = halign;
    an.valign = 1u;
    annotations.push_back(keel::move(an));
    ++generation;
    return annotations.back();
}

AnnotationDocument& FigureDocument::AddAnnotation(keel::StringRef shapeType, keel::f64 x1, keel::f64 y1, keel::f64 x2, keel::f64 y2, keel::StringRef text) {
    AnnotationDocument an;
    an.nodeId = m_nextAnnotationId++;
    an.shapeType = keel::String::from(shapeType);
    an.x1 = x1;
    an.y1 = y1;
    an.x2 = x2;
    an.y2 = y2;
    an.text = keel::String::from(text);
    annotations.push_back(keel::move(an));
    ++generation;
    return annotations.back();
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
    out.superTitleVisible = superTitleVisible;
    out.canvasTheme = canvasTheme;
    out.seriesPalette = seriesPalette;
    out.hasCustomSeriesPalette = hasCustomSeriesPalette;

    if (!axes.empty()) {
        auto axViews = arena.alloc_slice<AxesSceneView>(axes.size());
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            const AxesDocument& d = axes[i];
            AxesSceneView av;
            av.nodeId = d.nodeId;
            av.isHeatmap = d.isHeatmap;
            av.polar = d.polar;
            av.is3D = d.is3D;
            av.has3DContent = d.has3DContent || d.is3D;
            av.visible = d.visible;
            av.boxOn = d.boxOn;
            av.xGrid = d.xGrid;
            av.yGrid = d.yGrid;
            av.zGrid = d.zGrid;
            av.gridMinor = d.gridMinor || d.xMinorGrid || d.yMinorGrid || d.zMinorGrid;
            av.xMinorGrid = d.xMinorGrid || (d.gridMinor && !d.yMinorGrid && !d.zMinorGrid);
            av.yMinorGrid = d.yMinorGrid || (d.gridMinor && !d.xMinorGrid && !d.zMinorGrid);
            av.zMinorGrid = d.zMinorGrid || (d.gridMinor && !d.xMinorGrid && !d.yMinorGrid);
            av.gridLineStyle = d.gridLineStyle;
            av.minorGridLineStyle = d.minorGridLineStyle;
            av.gridAlpha = d.gridAlpha;
            av.aspectPreset = d.aspectPreset;
            av.tightLimits = d.tightLimits;
            av.titleVisible = d.titleVisible;
            av.xLabelVisible = d.xLabelVisible;
            av.yLabelVisible = d.yLabelVisible;
            av.y2LabelVisible = d.y2LabelVisible;
            av.zLabelVisible = d.zLabelVisible;
            av.colormapReversed = d.colormapReversed;
            av.climAuto = d.climAuto;
            av.xLog = d.xLog;
            av.yLog = d.yLog;
            av.y2Log = d.y2Log;
            av.zLog = d.zLog;
            av.xReverse = d.xReverse;
            av.yReverse = d.yReverse;
            av.zReverse = d.zReverse;
            av.yyEnabled = d.yyEnabled;
            av.hasYLeftColor = d.hasYLeftColor;
            av.hasYRightColor = d.hasYRightColor;
            av.yLeftColor = d.yLeftColor;
            av.yRightColor = d.yRightColor;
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
            av.posIsOuterSlot = d.posIsOuterSlot;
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
            if (d.baseline.valid) {
                if (d.baseline.hasExplicitXLim) { av.autoXLo = d.baseline.xLo; av.autoXHi = d.baseline.xHi; }
                if (d.baseline.hasExplicitYLim) { av.autoYLo = d.baseline.yLo; av.autoYHi = d.baseline.yHi; }
                if (d.baseline.hasExplicitY2Lim) { av.autoY2Lo = d.baseline.y2Lo; av.autoY2Hi = d.baseline.y2Hi; }
                if (d.baseline.hasExplicitZLim) { av.autoZLo = d.baseline.zLo; av.autoZHi = d.baseline.zHi; }
                if (d.baseline.hasExplicitRLim) { av.autoRLo = d.baseline.rLo; av.autoRHi = d.baseline.rHi; }
            } else {
                if (d.hasExplicitXLim) { av.autoXLo = d.xLo; av.autoXHi = d.xHi; }
                if (d.hasExplicitYLim) { av.autoYLo = d.yLo; av.autoYHi = d.yHi; }
                if (d.hasExplicitY2Lim) { av.autoY2Lo = d.y2Lo; av.autoY2Hi = d.y2Hi; }
                if (d.hasExplicitZLim) { av.autoZLo = d.zLo; av.autoZHi = d.zHi; }
                if (d.hasExplicitRLim) { av.autoRLo = d.rLo; av.autoRHi = d.rHi; }
            }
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
            av.xTickRot = d.xTickRot;
            av.yTickRot = d.yTickRot;
            av.title = d.title.as_ref();
            av.subtitle = d.subtitle.as_ref();
            av.xLabel = d.xLabel.as_ref();
            av.yLabel = d.yLabel.as_ref();
            av.yLabel2 = d.yLabel2.as_ref();
            av.zLabel = d.zLabel.as_ref();
            av.thetaZeroLoc = d.thetaZeroLoc.as_ref();
            av.colormapName = d.colormapName.as_ref();
            av.colormapReversed = d.colormapReversed;
            av.colormapLut = d.customColormapLut.as_ref();
            av.colorbarLocation = d.colorbarLocation.as_ref();
            av.colorbarLabel = d.colorbarLabel.as_ref();
            av.legendLocation = d.legendLocation.as_ref();
            av.xTicks = d.xTicks.as_ref();
            av.yTicks = d.yTicks.as_ref();
            av.zTicks = d.zTicks.as_ref();
            av.rTicks = d.rTicks.as_ref();
            av.thetaTicks = d.thetaTicks.as_ref();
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
            if (!d.zTickLabels.empty()) {
                auto zl = arena.alloc_slice<keel::StringRef>(d.zTickLabels.size());
                for (keel::usize k = 0u; k < d.zTickLabels.size(); ++k) zl[k] = d.zTickLabels[k].as_ref();
                av.zTickLabels = keel::ArrayRef<keel::StringRef>(zl.data(), zl.size());
            }
            if (!d.thetaTickLabels.empty()) {
                auto tl = arena.alloc_slice<keel::StringRef>(d.thetaTickLabels.size());
                for (keel::usize k = 0u; k < d.thetaTickLabels.size(); ++k) tl[k] = d.thetaTickLabels[k].as_ref();
                av.thetaTickLabels = keel::ArrayRef<keel::StringRef>(tl.data(), tl.size());
            }
            if (!d.series.empty()) {
                auto sv = arena.alloc_slice<SeriesSceneView>(d.series.size());
                for (keel::usize j = 0u; j < d.series.size(); ++j) {
                    const SeriesDocument& sd = d.series[j];
                    SeriesSceneView s;
                    s.nodeId = sd.nodeId;
                    s.seriesIndex = sd.seriesIndex;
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
    if (!annotations.empty()) {
        auto anViews = arena.alloc_slice<AnnotationSceneView>(annotations.size());
        for (keel::usize i = 0u; i < annotations.size(); ++i) {
            const AnnotationDocument& ad = annotations[i];
            AnnotationSceneView av;
            av.nodeId = ad.nodeId;
            av.shapeType = ad.shapeType.as_ref();
            av.x1 = ad.x1;
            av.y1 = ad.y1;
            av.x2 = ad.x2;
            av.y2 = ad.y2;
            av.text = ad.text.as_ref();
            av.color = ad.color;
            av.faceColor = ad.faceColor;
            av.hasFaceColor = ad.hasFaceColor;
            av.hasEdge = ad.hasEdge;
            av.halign = ad.halign;
            av.valign = ad.valign;
            av.fontSize = ad.fontSize;
            av.fontBold = ad.fontBold;
            av.fontItalic = ad.fontItalic;
            anViews[i] = av;
        }
        out.annotations = keel::ArrayRef<AnnotationSceneView>(anViews.data(), anViews.size());
    }
    return out;
}

} // namespace guikit::plot

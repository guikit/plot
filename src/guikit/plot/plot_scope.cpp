#include "guikit/plot/plot_scope.hpp"

#include "guikit/plot/colormaps.hpp"
#include "keel/format.h"
#include "keel/hash.h"
#include "keel/math.h"
#include "keel/smart_ptr.h"

namespace guikit::plot {

namespace {

struct PooledCanvasState {
    keel::u64 key = 0u;
    keel::UniquePtr<FigureCanvas> canvas{};
    keel::i32 focusedAxesId = -1;
    keel::u64 lastTouchEpoch = 0u;
};

struct ScopeCanvasRegistry {
    keel::Array<PooledCanvasState> entries{};
    keel::u64 epoch = 0u;
    keel::u64 lastSweepEpoch = 0u;

    [[nodiscard]] PooledCanvasState* Find(keel::u64 key) noexcept {
        for (keel::usize i = 0u; i < entries.size(); ++i) {
            if (entries[i].key == key) {
                return &entries[i];
            }
        }
        return nullptr;
    }

    PooledCanvasState& Acquire(keel::u64 key) {
        ++epoch;
        for (keel::usize i = 0u; i < entries.size(); ++i) {
            if (entries[i].key == key) {
                entries[i].lastTouchEpoch = epoch;
                return entries[i];
            }
        }
        PooledCanvasState st;
        st.key = key;
        st.canvas = keel::make_unique<FigureCanvas>();
        st.lastTouchEpoch = epoch;
        entries.push_back(keel::move(st));

        // Periodically sweep closed immediate-mode plots so destroyed tabs never leak memory.
        if (epoch - lastSweepEpoch > 240u) {
            lastSweepEpoch = epoch;
            keel::usize idx = 0u;
            while (idx < entries.size()) {
                if (epoch - entries[idx].lastTouchEpoch > 600u) {
                    entries.swap_remove(idx);
                } else {
                    ++idx;
                }
            }
        }
        for (keel::usize i = 0u; i < entries.size(); ++i) {
            if (entries[i].key == key) {
                return entries[i];
            }
        }
        return entries.back();
    }
};

ScopeCanvasRegistry& GetRegistry() noexcept {
    static ScopeCanvasRegistry reg;
    return reg;
}

[[nodiscard]] AxesSceneView BuildAxesFromOptions(keel::i32 nodeId, const PlotOptions& opts) noexcept {
    AxesSceneView ax;
    ax.nodeId = nodeId;
    ax.title = opts.title;
    ax.subtitle = opts.subtitle;
    ax.xLabel = opts.xLabel;
    ax.yLabel = opts.yLabel;
    ax.yLabel2 = opts.yLabel2;
    ax.zLabel = opts.zLabel;
    ax.xGrid = opts.grid;
    ax.yGrid = opts.grid;
    ax.zGrid = opts.grid;
    ax.gridMinor = opts.gridMinor;
    ax.boxOn = opts.box;
    ax.legendVisible = opts.legend;
    ax.colorbarVisible = opts.colorbar;
    ax.xLog = opts.xLog;
    ax.yLog = opts.yLog;
    ax.y2Log = opts.y2Log;
    ax.zLog = opts.zLog;
    ax.xReverse = opts.xReverse;
    ax.yReverse = opts.yReverse;
    ax.yyEnabled = opts.yyEnabled;
    ax.polar = opts.polar;
    ax.is3D = opts.is3D;
    ax.isHeatmap = opts.isHeatmap;
    ax.hasDataAspect = opts.equalAspect;
    ax.tightLimits = opts.tightLimits;
    ax.linkX = opts.linkX;
    ax.linkY = opts.linkY;
    ax.linkGroupId = opts.linkGroupId;
    ax.colormapName = opts.colormapName;
    ax.colorbarLabel = opts.colorbarLabel;
    ax.legendLocation = opts.legendLocation;
    ax.xTickRot = opts.xTickRot;
    ax.yTickRot = opts.yTickRot;
    ax.hasYLeftColor = opts.hasYLeftColor;
    ax.hasYRightColor = opts.hasYRightColor;
    ax.yLeftColor = opts.yLeftColor;
    ax.yRightColor = opts.yRightColor;
    ax.xTicks = opts.xTicks;
    ax.yTicks = opts.yTicks;
    ax.xTickLabels = opts.xTickLabels;
    ax.yTickLabels = opts.yTickLabels;
    ax.viewAz = opts.viewAz;
    ax.viewEl = opts.viewEl;
    if (opts.xMin.has_value() && opts.xMax.has_value() && *opts.xMax > *opts.xMin) {
        ax.hasExplicitXLim = true;
        ax.xLo = *opts.xMin;
        ax.xHi = *opts.xMax;
    }
    if (opts.yMin.has_value() && opts.yMax.has_value() && *opts.yMax > *opts.yMin) {
        ax.hasExplicitYLim = true;
        ax.yLo = *opts.yMin;
        ax.yHi = *opts.yMax;
    }
    if (opts.zMin.has_value() && opts.zMax.has_value() && *opts.zMax > *opts.zMin) {
        ax.hasExplicitZLim = true;
        ax.zLo = *opts.zMin;
        ax.zHi = *opts.zMax;
    }
    if (opts.rMin.has_value() && opts.rMax.has_value() && *opts.rMax > *opts.rMin) {
        ax.hasExplicitRLim = true;
        ax.rLo = *opts.rMin;
        ax.rHi = *opts.rMax;
    }
    if (opts.cMin.has_value() && opts.cMax.has_value() && *opts.cMax > *opts.cMin) {
        ax.hasExplicitCLim = true;
        ax.climAuto = false;
        ax.cLo = *opts.cMin;
        ax.cHi = *opts.cMax;
    }
    return ax;
}

void ApplySeriesOptions(SeriesSceneView& s, const SeriesOptions& opts) noexcept {
    if (opts.hasColor) {
        s.color = opts.color;
        s.faceColor = opts.color;
        s.markerFaceColor = opts.color;
        s.markerEdgeColor = opts.color;
        s.faceMode = ColorMode::Fixed;
    } else {
        s.faceMode = ColorMode::Auto;
    }
    if (opts.hasFaceColor) {
        s.faceColor = opts.faceColor;
        s.faceMode = ColorMode::Fixed;
    }
    if (opts.hasEdgeColor) {
        s.edgeColor = opts.edgeColor;
        s.edgeMode = ColorMode::Fixed;
    }
    s.lineStyle = opts.lineStyle;
    s.lineWidth = opts.lineWidth;
    s.marker = opts.marker;
    s.markerSize = opts.markerSize;
    s.faceAlpha = opts.faceAlpha;
    s.barWidth = opts.barWidth;
    s.baseValue = opts.baseValue;
    s.rightYAxis = opts.rightYAxis;
    s.barStacked = opts.stacked;
    s.barHorizontal = opts.horizontal;
    s.contourFilled = opts.contourFilled;
    s.quiverAutoscale = opts.quiverAutoscale;
    s.quiverScale = opts.quiverScale;
    if (!opts.sizes.empty()) s.sizes = opts.sizes;
    if (!opts.cdata.empty()) {
        s.cdata = opts.cdata;
        s.cdataCols = opts.cdataCols;
    }
}

[[nodiscard]] keel::ArrayRef<keel::f64> BuildUniformLevelsArena(keel::Arena& arena, keel::ArrayRef<keel::f64> z, keel::u32 numLevels) {
    if (numLevels == 0u || z.empty()) return {};
    keel::f64 zLo = keel::Limits<keel::f64>::infinity();
    keel::f64 zHi = -keel::Limits<keel::f64>::infinity();
    for (keel::usize i = 0u; i < z.size(); ++i) {
        if (!keel::is_finite(z[i])) continue;
        if (z[i] < zLo) zLo = z[i];
        if (z[i] > zHi) zHi = z[i];
    }
    if (!keel::is_finite(zLo) || !(zHi > zLo)) return {};
    auto out = arena.alloc_slice<keel::f64>(numLevels);
    for (keel::u32 i = 0u; i < numLevels; ++i) {
        out[i] = zLo + (zHi - zLo) * keel::as<keel::f64>(i + 1u) / keel::as<keel::f64>(numLevels + 1u);
    }
    return keel::ArrayRef<keel::f64>(out.data(), numLevels);
}

[[nodiscard]] keel::StringRef CopyStrArena(keel::Arena& arena, keel::StringRef src) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<char>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) dst[i] = src[i];
    return keel::StringRef(dst.data(), src.size());
}

} // namespace

// ── AxesScope ─────────────────────────────────────────────────────────────────

AxesScope::AxesScope(FigureScope* owner, keel::i32 axesIndex, keel::UniquePtr<FigureScope> ownedOwner) noexcept
    : m_owner(ownedOwner ? ownedOwner.get() : owner)
    , m_ownedOwner(keel::move(ownedOwner))
    , m_axesIndex(axesIndex) {}

AxesScope::~AxesScope() noexcept = default;

AxesScope::AxesScope(AxesScope&& other) noexcept
    : m_owner(other.m_owner)
    , m_ownedOwner(keel::move(other.m_ownedOwner))
    , m_axesIndex(other.m_axesIndex) {
    other.m_owner = nullptr;
    other.m_axesIndex = -1;
}

void AxesScope::PushSeries(SeriesSceneView s) {
    if (m_owner != nullptr) {
        m_owner->AppendSeriesTo(m_axesIndex, s);
    }
}

void AxesScope::Line(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Line;
    s.label = label;
    s.x = x;
    s.y = y;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Stairs(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Stairs;
    s.label = label;
    s.x = x;
    s.y = y;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Stem(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Stem;
    s.label = label;
    s.x = x;
    s.y = y;
    s.marker = opts.marker.empty() ? keel::StringRef("o") : opts.marker;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Area(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Area;
    s.label = label;
    s.x = x;
    s.y = y;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::ErrorBar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> errLo, keel::ArrayRef<keel::f64> errHi, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::ErrorBar;
    s.label = label;
    s.x = x;
    s.y = y;
    s.aux1 = errLo;
    s.aux2 = errHi.empty() ? errLo : errHi;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Scatter(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Scatter;
    s.label = label;
    s.x = x;
    s.y = y;
    s.marker = opts.marker.empty() ? keel::StringRef("o") : opts.marker;
    s.markerFaceMode = ColorMode::Flat;
    ApplySeriesOptions(s, opts);
    s.lineStyle = LineStyle::None;
    PushSeries(s);
}

void AxesScope::Bar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Bar;
    s.label = label;
    s.x = x;
    s.y = y;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Histogram(keel::StringRef label, keel::ArrayRef<keel::f64> edges, keel::ArrayRef<keel::f64> counts, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Histogram;
    s.label = label;
    s.aux1 = edges;
    s.x = edges;
    s.y = counts;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::HistogramSamples(keel::StringRef label, keel::ArrayRef<keel::f64> samples, keel::u32 numBins, HistogramNorm norm, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    keel::ArrayRef<keel::f64> edges, vals;
    ComputeHistogram1DArena(samples, numBins, norm, m_owner->m_scopeArena, edges, vals);
    Histogram(label, edges, vals, opts);
}

void AxesScope::Histogram2(keel::ArrayRef<keel::f64> xEdges, keel::ArrayRef<keel::f64> yEdges, keel::ArrayRef<keel::f64> countsRowMajor, keel::u32 nbx, keel::u32 nby, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Histogram2;
    s.gridRows = nbx;
    s.gridCols = nby;
    s.aux1 = xEdges;
    s.aux2 = yEdges;
    s.z = countsRowMajor;
    ApplySeriesOptions(s, opts);
    s.faceMode = ColorMode::Flat;
    s.edgeMode = ColorMode::None;
    PushSeries(s);
}

void AxesScope::Histogram2Samples(keel::ArrayRef<keel::f64> xSamples, keel::ArrayRef<keel::f64> ySamples, keel::u32 binsX, keel::u32 binsY, HistogramNorm norm, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    keel::ArrayRef<keel::f64> xe, ye, counts;
    ComputeHistogram2DArena(xSamples, ySamples, binsX, binsY, norm, m_owner->m_scopeArena, xe, ye, counts);
    const keel::u32 nbx = (xe.size() > 1u) ? keel::as<keel::u32>(xe.size() - 1u) : 0u;
    const keel::u32 nby = (ye.size() > 1u) ? keel::as<keel::u32>(ye.size() - 1u) : 0u;
    Histogram2(xe, ye, counts, nbx, nby, opts);
}

void AxesScope::BoxChart(keel::StringRef label, keel::ArrayRef<BoxSummaryView> boxes, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::BoxChart;
    s.label = label;
    s.boxes = boxes;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::BoxChartSamples(keel::ArrayRef<keel::f64> groupIds, keel::ArrayRef<keel::f64> values, keel::StringRef label, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    keel::ArrayRef<BoxSummaryView> boxes;
    ComputeGroupedBoxSummariesArena(groupIds, values, m_owner->m_scopeArena, boxes);
    BoxChart(label, boxes, opts);
}

void AxesScope::Heatmap(keel::ArrayRef<keel::f64> valuesRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    if (m_owner != nullptr && m_axesIndex >= 0 && keel::as<keel::usize>(m_axesIndex) < m_owner->m_entries.size()) {
        auto& ax = m_owner->m_entries[keel::as<keel::usize>(m_axesIndex)].axes;
        ax.isHeatmap = true;
        ax.yReverse = true;
        ax.colorbarVisible = true;
    }
    SeriesSceneView s;
    s.kind = ChartKind::Heatmap;
    s.gridRows = rows;
    s.gridCols = cols;
    s.imageRows = rows;
    s.imageCols = cols;
    s.z = valuesRowMajor;
    s.cdata = valuesRowMajor;
    s.cdataCols = 1u;
    ApplySeriesOptions(s, opts);
    s.faceMode = ColorMode::Flat;
    PushSeries(s);
}

void AxesScope::ImageIndexed(keel::ArrayRef<keel::f64> valuesRowMajor, keel::u32 rows, keel::u32 cols, keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::ImageIndexed;
    s.gridRows = rows;
    s.gridCols = cols;
    s.imageRows = rows;
    s.imageCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = valuesRowMajor;
    s.cdata = valuesRowMajor;
    s.cdataCols = 1u;
    ApplySeriesOptions(s, opts);
    s.faceMode = ColorMode::Flat;
    PushSeries(s);
}

void AxesScope::Contour(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Contour;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = zRowMajor;
    s.cdata = zRowMajor;
    if (m_owner != nullptr && opts.numLevels > 0u) {
        s.aux1 = BuildUniformLevelsArena(m_owner->m_scopeArena, zRowMajor, opts.numLevels);
    }
    ApplySeriesOptions(s, opts);
    s.contourFilled = opts.contourFilled;
    s.faceMode = s.contourFilled ? ColorMode::Flat : ColorMode::None;
    s.edgeMode = s.contourFilled ? ColorMode::Fixed : ColorMode::Flat;
    PushSeries(s);
}

void AxesScope::Contourf(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesOptions fo = opts;
    fo.contourFilled = true;
    if (fo.numLevels == 0u) fo.numLevels = 12u;
    Contour(xVec, yVec, zRowMajor, rows, cols, fo);
}

void AxesScope::Pcolor(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Surface;
    s.is3D = false;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = zRowMajor;
    s.cdata = zRowMajor;
    ApplySeriesOptions(s, opts);
    s.faceMode = opts.hasFaceColor ? ColorMode::Fixed : ColorMode::Interp;
    s.edgeMode = opts.hasEdgeColor ? ColorMode::Fixed : ColorMode::None;
    PushSeries(s);
}

void AxesScope::Quiver(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> u, keel::ArrayRef<keel::f64> v, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Quiver;
    s.label = label;
    s.x = x;
    s.y = y;
    s.aux1 = u;
    s.aux2 = v;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Patch(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, const SeriesOptions& opts) {
    const keel::usize n = keel::min(x.size(), y.size());
    SeriesSceneView s;
    s.kind = ChartKind::Patch;
    s.label = label;
    s.gridRows = keel::as<keel::u32>(n);
    s.gridCols = 1u;
    s.x = x;
    s.y = y;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Rectangle(keel::f64 x, keel::f64 y, keel::f64 w, keel::f64 h, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    auto rectData = m_owner->m_scopeArena.alloc_slice<keel::f64>(4u);
    auto curvData = m_owner->m_scopeArena.alloc_slice<keel::f64>(2u);
    rectData[0u] = x; rectData[1u] = y; rectData[2u] = w; rectData[3u] = h;
    curvData[0u] = opts.curvatureX; curvData[1u] = opts.curvatureY;
    SeriesSceneView s;
    s.kind = ChartKind::Rectangle;
    s.handleVisible = false;
    s.x = keel::ArrayRef<keel::f64>(rectData.data(), 4u);
    s.aux1 = keel::ArrayRef<keel::f64>(curvData.data(), 2u);
    ApplySeriesOptions(s, opts);
    if (!opts.hasFaceColor && !opts.hasColor) s.faceMode = ColorMode::None;
    PushSeries(s);
}

void AxesScope::ImageRgb(keel::ArrayRef<keel::u8> rgbOrRgbaPixels, keel::u32 rows, keel::u32 cols, keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::ImageRgb;
    s.imageRows = rows;
    s.imageCols = cols;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.imagePixels = rgbOrRgbaPixels;
    ApplySeriesOptions(s, opts);
    s.faceMode = ColorMode::Fixed;
    PushSeries(s);
}

void AxesScope::PolarLine(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho, const SeriesOptions& opts) {
    if (m_owner != nullptr && m_axesIndex >= 0 && keel::as<keel::usize>(m_axesIndex) < m_owner->m_entries.size()) {
        m_owner->m_entries[keel::as<keel::usize>(m_axesIndex)].axes.polar = true;
    }
    Line(label, thetaRad, rho, opts);
}

void AxesScope::PolarScatter(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho, const SeriesOptions& opts) {
    if (m_owner != nullptr && m_axesIndex >= 0 && keel::as<keel::usize>(m_axesIndex) < m_owner->m_entries.size()) {
        m_owner->m_entries[keel::as<keel::usize>(m_axesIndex)].axes.polar = true;
    }
    Scatter(label, thetaRad, rho, opts);
}

void AxesScope::PolarHistogram(keel::StringRef label, keel::ArrayRef<keel::f64> thetaEdges, keel::ArrayRef<keel::f64> counts, const SeriesOptions& opts) {
    if (m_owner != nullptr && m_axesIndex >= 0 && keel::as<keel::usize>(m_axesIndex) < m_owner->m_entries.size()) {
        m_owner->m_entries[keel::as<keel::usize>(m_axesIndex)].axes.polar = true;
    }
    Histogram(label, thetaEdges, counts, opts);
}

void AxesScope::PolarHistogramSamples(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRadSamples, keel::u32 numBins, HistogramNorm norm, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    keel::ArrayRef<keel::f64> edges, vals;
    ComputePolarHistogramArena(thetaRadSamples, numBins, norm, m_owner->m_scopeArena, edges, vals);
    PolarHistogram(label, edges, vals, opts);
}

void AxesScope::Pie(keel::ArrayRef<keel::f64> values, keel::ArrayRef<keel::f64> explode, keel::ArrayRef<keel::StringRef> labels) {
    if (m_owner == nullptr || m_axesIndex < 0 || keel::as<keel::usize>(m_axesIndex) >= m_owner->m_entries.size()) return;
    AxesSceneView& ax = m_owner->m_entries[keel::as<keel::usize>(m_axesIndex)].axes;
    keel::f64 total = 0.0;
    for (keel::usize i = 0u; i < values.size(); ++i) {
        if (keel::is_finite(values[i]) && values[i] > 0.0) total += values[i];
    }
    if (!(total > 0.0)) return;
    ax.visible = false;
    ax.boxOn = false;
    ax.xGrid = false;
    ax.yGrid = false;
    ax.hasDataAspect = true;
    ax.darX = ax.darY = ax.darZ = 1.0;
    ax.hasExplicitXLim = true; ax.xLo = -1.38; ax.xHi = 1.38;
    ax.hasExplicitYLim = true; ax.yLo = -1.38; ax.yHi = 1.38;

    constexpr keel::f64 kTwoPi = 6.28318530717958647692;
    constexpr keel::f64 kHalfPi = 1.57079632679489661923;
    keel::f64 ang = kHalfPi;
    for (keel::usize i = 0u; i < values.size(); ++i) {
        const keel::f64 v = values[i];
        if (!keel::is_finite(v) || v <= 0.0) continue;
        const keel::f64 frac = v / total;
        const keel::f64 sweep = frac * kTwoPi;
        const keel::f64 mid = ang + sweep * 0.5;
        const keel::f64 expOff = (i < explode.size() && explode[i] > 0.0) ? 0.10 : 0.0;
        const keel::f64 ox = expOff * keel::cos(mid);
        const keel::f64 oy = expOff * keel::sin(mid);
        const keel::u32 steps = keel::max<keel::u32>(8u, keel::as<keel::u32>(keel::ceil_i32(sweep * 24.0)));
        const keel::usize nv = keel::as<keel::usize>(steps) + 2u;
        auto xs = m_owner->m_scopeArena.alloc_slice<keel::f64>(nv);
        auto ys = m_owner->m_scopeArena.alloc_slice<keel::f64>(nv);
        xs[0u] = ox; ys[0u] = oy;
        for (keel::u32 k = 0u; k <= steps; ++k) {
            const keel::f64 a = ang + sweep * (keel::as<keel::f64>(k) / keel::as<keel::f64>(steps));
            xs[k + 1u] = ox + keel::cos(a);
            ys[k + 1u] = oy + keel::sin(a);
        }
        SeriesSceneView w;
        w.kind = ChartKind::Patch;
        w.gridRows = keel::as<keel::u32>(nv);
        w.gridCols = 1u;
        w.x = keel::ArrayRef<keel::f64>(xs.data(), nv);
        w.y = keel::ArrayRef<keel::f64>(ys.data(), nv);
        w.faceMode = ColorMode::Fixed;
        w.faceColor = DefaultSeriesColor(i);
        w.faceAlpha = 0.96f;
        w.edgeMode = ColorMode::Fixed;
        w.edgeColor = Color(38u, 38u, 38u, 220u);
        w.lineWidth = 1.0f;
        PushSeries(w);

        const keel::f64 cs = keel::cos(mid);
        const keel::f64 sn = keel::sin(mid);
        auto tx = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
        auto ty = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
        tx[0u] = (1.12 + expOff) * cs;
        ty[0u] = (1.12 + expOff) * sn;
        const keel::String lbl = (i < labels.size() && !labels[i].empty())
            ? keel::String::from(labels[i])
            : keel::format("{:.0f}%", frac * 100.0);
        SeriesSceneView t;
        t.kind = ChartKind::Text;
        t.handleVisible = false;
        t.label = CopyStrArena(m_owner->m_scopeArena, lbl.as_ref());
        t.x = keel::ArrayRef<keel::f64>(tx.data(), 1u);
        t.y = keel::ArrayRef<keel::f64>(ty.data(), 1u);
        t.color = Color(32u, 34u, 38u, 255u);
        t.faceMode = ColorMode::None;
        t.edgeMode = ColorMode::None;
        t.fontSize = 9.5f;
        t.halign = (cs > 0.15) ? 0u : ((cs < -0.15) ? 2u : 1u);
        t.valign = (sn > 0.35) ? 3u : ((sn < -0.35) ? 1u : 2u);
        PushSeries(t);
        ang += sweep;
    }
}

void AxesScope::Surface(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Surface;
    s.is3D = true;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = zRowMajor;
    s.cdata = zRowMajor;
    ApplySeriesOptions(s, opts);
    s.faceMode = opts.hasFaceColor ? ColorMode::Fixed : ColorMode::Interp;
    s.edgeColor = opts.hasEdgeColor ? opts.edgeColor : Color(38u, 38u, 38u, 85u);
    s.edgeMode = ColorMode::Fixed;
    PushSeries(s);
}

void AxesScope::Mesh(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Surface;
    s.is3D = true;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = zRowMajor;
    s.cdata = zRowMajor;
    ApplySeriesOptions(s, opts);
    s.faceMode = ColorMode::Fixed;
    if (!opts.hasFaceColor) {
        s.faceColor = Color(255u, 255u, 255u, 255u);
    }
    s.edgeMode = opts.hasEdgeColor ? ColorMode::Fixed : ColorMode::Flat;
    PushSeries(s);
}

void AxesScope::Surfc(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesOptions co = opts;
    if (co.numLevels == 0u) co.numLevels = 10u;
    Contour3(xVec, yVec, zRowMajor, rows, cols, co);
    if (m_owner != nullptr && m_axesIndex >= 0 && keel::as<keel::usize>(m_axesIndex) < m_owner->m_entries.size()) {
        auto& list = m_owner->m_entries[keel::as<keel::usize>(m_axesIndex)].series;
        if (!list.empty()) list.back().contourAtZMin = true;
    }
    Surface(xVec, yVec, zRowMajor, rows, cols, opts);
}

void AxesScope::Waterfall(keel::ArrayRef<keel::f64> xVecOrGrid, keel::ArrayRef<keel::f64> yVecOrGrid, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    SeriesSceneView patch;
    BuildWaterfallSeriesView(xVecOrGrid, yVecOrGrid, zRowMajor, rows, cols, m_owner->m_scopeArena, patch);
    if (opts.faceAlpha < 0.999f) patch.faceAlpha = opts.faceAlpha;
    if (opts.lineWidth > 0.0f) patch.lineWidth = opts.lineWidth;
    PushSeries(patch);
}

void AxesScope::Plot3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Line;
    s.is3D = true;
    s.label = label;
    s.x = x;
    s.y = y;
    s.z = z;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Scatter3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Scatter;
    s.is3D = true;
    s.label = label;
    s.x = x;
    s.y = y;
    s.z = z;
    s.marker = opts.marker.empty() ? keel::StringRef("o") : opts.marker;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Stem3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Stem;
    s.is3D = true;
    s.label = label;
    s.x = x;
    s.y = y;
    s.z = z;
    s.marker = opts.marker.empty() ? keel::StringRef("o") : opts.marker;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Contour3(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zRowMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Contour;
    s.is3D = true;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = zRowMajor;
    s.cdata = zRowMajor;
    if (m_owner != nullptr) {
        s.aux1 = BuildUniformLevelsArena(m_owner->m_scopeArena, zRowMajor, opts.numLevels > 0u ? opts.numLevels : 12u);
    }
    ApplySeriesOptions(s, opts);
    s.contourFilled = false;
    PushSeries(s);
}

void AxesScope::Quiver3(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::ArrayRef<keel::f64> z, keel::ArrayRef<keel::f64> u, keel::ArrayRef<keel::f64> v, keel::ArrayRef<keel::f64> w, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Quiver;
    s.is3D = true;
    s.label = label;
    s.x = x;
    s.y = y;
    s.z = z;
    s.aux1 = u;
    s.aux2 = v;
    s.sizes = w;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Text3(keel::f64 x, keel::f64 y, keel::f64 z, keel::StringRef text, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    auto px = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    auto py = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    auto pz = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    px[0u] = x; py[0u] = y; pz[0u] = z;
    SeriesSceneView s;
    s.kind = ChartKind::Text;
    s.is3D = true;
    s.handleVisible = false;
    s.label = text;
    s.x = keel::ArrayRef<keel::f64>(px.data(), 1u);
    s.y = keel::ArrayRef<keel::f64>(py.data(), 1u);
    s.z = keel::ArrayRef<keel::f64>(pz.data(), 1u);
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::ConstantLineX(keel::f64 xVal, keel::StringRef label, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    auto px = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    auto flag = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    px[0u] = xVal; flag[0u] = 0.0;
    SeriesSceneView s;
    s.kind = ChartKind::ConstantLine;
    s.label = label;
    s.x = keel::ArrayRef<keel::f64>(px.data(), 1u);
    s.aux1 = keel::ArrayRef<keel::f64>(flag.data(), 1u);
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::ConstantLineY(keel::f64 yVal, keel::StringRef label, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    auto py = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    auto flag = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    py[0u] = yVal; flag[0u] = 1.0;
    SeriesSceneView s;
    s.kind = ChartKind::ConstantLine;
    s.label = label;
    s.x = keel::ArrayRef<keel::f64>(py.data(), 1u);
    s.aux1 = keel::ArrayRef<keel::f64>(flag.data(), 1u);
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Text(keel::f64 x, keel::f64 y, keel::StringRef text, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    auto px = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    auto py = m_owner->m_scopeArena.alloc_slice<keel::f64>(1u);
    px[0u] = x; py[0u] = y;
    SeriesSceneView s;
    s.kind = ChartKind::Text;
    s.label = text;
    s.x = keel::ArrayRef<keel::f64>(px.data(), 1u);
    s.y = keel::ArrayRef<keel::f64>(py.data(), 1u);
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

// ── FigureScope ───────────────────────────────────────────────────────────────

FigureScope::FigureScope(Context& ui, keel::StringRef id, const FigureScopeOptions& opts)
    : m_ui(&ui)
    , m_stateKey(keel::fnv1a64(id))
    , m_opts(opts) {}

FigureScope::~FigureScope() noexcept {
    FinalizeAndRender();
}

FigureScope::FigureScope(FigureScope&& other) noexcept
    : m_ui(other.m_ui)
    , m_stateKey(other.m_stateKey)
    , m_opts(other.m_opts)
    , m_entries(keel::move(other.m_entries))
    , m_annotations(keel::move(other.m_annotations))
    , m_scopeArena(keel::move(other.m_scopeArena))
    , m_nextAxesId(other.m_nextAxesId)
    , m_nextSeriesId(other.m_nextSeriesId)
    , m_nextAnnotationId(other.m_nextAnnotationId) {
    other.m_ui = nullptr;
}

void FigureScope::AppendSeriesTo(keel::i32 axesIndex, SeriesSceneView s) {
    if (axesIndex < 0 || keel::as<keel::usize>(axesIndex) >= m_entries.size()) return;
    s.nodeId = m_nextSeriesId++;
    m_entries[keel::as<keel::usize>(axesIndex)].series.push_back(s);
}

AxesScope FigureScope::Axes(const PlotOptions& opts) {
    AxesBuildEntry entry;
    entry.axes = BuildAxesFromOptions(m_nextAxesId++, opts);
    m_entries.push_back(keel::move(entry));
    return AxesScope(this, keel::as<keel::i32>(m_entries.size() - 1u));
}

AxesScope FigureScope::Subplot(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, const PlotOptions& opts) {
    const keel::i32 rCount = (rows < 1) ? 1 : rows;
    const keel::i32 cCount = (cols < 1) ? 1 : cols;
    const keel::i32 idx0 = (index1Based < 1) ? 0 : (index1Based - 1);
    const keel::i32 row = idx0 / cCount;
    const keel::i32 col = idx0 % cCount;

    const keel::f64 padL = 0.08;
    const keel::f64 padR = 0.05;
    const keel::f64 padB = 0.10;
    const keel::f64 padT = m_opts.superTitle.empty() ? 0.08 : 0.12;
    const keel::f64 gapX = (cCount > 1) ? 0.08 : 0.0;
    const keel::f64 gapY = (rCount > 1) ? 0.13 : 0.0;

    const keel::f64 cellW = (1.0 - padL - padR - gapX * keel::as<keel::f64>(cCount - 1)) / keel::as<keel::f64>(cCount);
    const keel::f64 cellH = (1.0 - padT - padB - gapY * keel::as<keel::f64>(rCount - 1)) / keel::as<keel::f64>(rCount);

    AxesBuildEntry entry;
    entry.axes = BuildAxesFromOptions(m_nextAxesId++, opts);
    entry.axes.posLeft = padL + keel::as<keel::f64>(col) * (cellW + gapX);
    entry.axes.posWidth = (cellW > 0.05) ? cellW : 0.05;
    entry.axes.posHeight = (cellH > 0.05) ? cellH : 0.05;
    const keel::i32 invRow = (rCount - 1) - row;
    entry.axes.posBottom = padB + keel::as<keel::f64>(invRow) * (cellH + gapY);
    m_entries.push_back(keel::move(entry));
    return AxesScope(this, keel::as<keel::i32>(m_entries.size() - 1u));
}

AxesScope FigureScope::SubplotSpan(keel::i32 rows, keel::i32 cols, keel::i32 firstIndex1Based, keel::i32 lastIndex1Based, const PlotOptions& opts) {
    const keel::i32 rCount = (rows < 1) ? 1 : rows;
    const keel::i32 cCount = (cols < 1) ? 1 : cols;
    const keel::i32 i0 = (firstIndex1Based < 1) ? 0 : (firstIndex1Based - 1);
    const keel::i32 i1 = (lastIndex1Based < 1) ? i0 : (lastIndex1Based - 1);
    const keel::i32 minR = keel::min(i0 / cCount, i1 / cCount);
    const keel::i32 maxR = keel::max(i0 / cCount, i1 / cCount);
    const keel::i32 minC = keel::min(i0 % cCount, i1 % cCount);
    const keel::i32 maxC = keel::max(i0 % cCount, i1 % cCount);

    const keel::f64 padL = 0.08;
    const keel::f64 padR = 0.05;
    const keel::f64 padB = 0.10;
    const keel::f64 padT = m_opts.superTitle.empty() ? 0.08 : 0.12;
    const keel::f64 gapX = (cCount > 1) ? 0.08 : 0.0;
    const keel::f64 gapY = (rCount > 1) ? 0.13 : 0.0;

    const keel::f64 cellW = (1.0 - padL - padR - gapX * keel::as<keel::f64>(cCount - 1)) / keel::as<keel::f64>(cCount);
    const keel::f64 cellH = (1.0 - padT - padB - gapY * keel::as<keel::f64>(rCount - 1)) / keel::as<keel::f64>(rCount);

    AxesBuildEntry entry;
    entry.axes = BuildAxesFromOptions(m_nextAxesId++, opts);
    entry.axes.posLeft = padL + keel::as<keel::f64>(minC) * (cellW + gapX);
    entry.axes.posWidth = keel::max(0.05, keel::as<keel::f64>(maxC - minC + 1) * cellW + keel::as<keel::f64>(maxC - minC) * gapX);
    entry.axes.posHeight = keel::max(0.05, keel::as<keel::f64>(maxR - minR + 1) * cellH + keel::as<keel::f64>(maxR - minR) * gapY);
    const keel::i32 invRow = (rCount - 1) - maxR;
    entry.axes.posBottom = padB + keel::as<keel::f64>(invRow) * (cellH + gapY);
    m_entries.push_back(keel::move(entry));
    return AxesScope(this, keel::as<keel::i32>(m_entries.size() - 1u));
}

void FigureScope::TextboxAnnotation(Rect normRect, keel::StringRef text, bool hasEdge, keel::u8 halign) {
    AnnotationSceneView an;
    an.nodeId = m_nextAnnotationId++;
    an.shapeType = "textbox";
    an.x1 = normRect.x;
    an.y1 = normRect.y;
    an.x2 = normRect.x + normRect.w;
    an.y2 = normRect.y + normRect.h;
    an.text = text;
    an.hasEdge = hasEdge;
    an.halign = halign;
    an.valign = 1u;
    m_annotations.push_back(an);
}

void FigureScope::Annotation(keel::StringRef shapeType, keel::f64 x1, keel::f64 y1, keel::f64 x2, keel::f64 y2, keel::StringRef text) {
    AnnotationSceneView an;
    an.nodeId = m_nextAnnotationId++;
    an.shapeType = shapeType;
    an.x1 = x1;
    an.y1 = y1;
    an.x2 = x2;
    an.y2 = y2;
    an.text = text;
    m_annotations.push_back(an);
}

AxesScope FigureScope::PolarSubplot(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, const PlotOptions& opts) {
    PlotOptions p = opts;
    p.polar = true;
    return Subplot(rows, cols, index1Based, p);
}

AxesScope FigureScope::Subplot3D(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, const PlotOptions& opts) {
    PlotOptions p = opts;
    p.is3D = true;
    return Subplot(rows, cols, index1Based, p);
}

void FigureScope::FinalizeAndRender() {
    if (m_ui == nullptr) return;
    Context& ui = *m_ui;
    m_ui = nullptr;

    keel::Array<AxesSceneView> axesViews;
    axesViews.reserve(m_entries.size());
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        AxesSceneView av = m_entries[i].axes;
        av.series = m_entries[i].series.as_ref();
        axesViews.push_back(av);
    }

    keel::Fnv1aHasher genHash;
    genHash.add_bytes(m_opts.superTitle.data(), m_opts.superTitle.size());
    genHash.add_int(m_opts.bgColor.r);
    genHash.add_int(m_opts.bgColor.g);
    genHash.add_int(m_opts.bgColor.b);
    genHash.add_int(m_opts.bgColor.a);
    genHash.add_int(axesViews.size());
    auto hashSamples = [&genHash](keel::ArrayRef<keel::f64> arr) {
        genHash.add_int(arr.size());
        if (!arr.empty()) {
            genHash.add_bytes(&arr[0u], sizeof(keel::f64));
            genHash.add_bytes(&arr[arr.size() / 2u], sizeof(keel::f64));
            genHash.add_bytes(&arr[arr.size() - 1u], sizeof(keel::f64));
        }
    };
    for (keel::usize i = 0u; i < axesViews.size(); ++i) {
        const AxesSceneView& av = axesViews[i];
        genHash.add_int(av.nodeId);
        genHash.add_bytes(av.title.data(), av.title.size());
        genHash.add_bytes(av.xLabel.data(), av.xLabel.size());
        genHash.add_bytes(av.yLabel.data(), av.yLabel.size());
        genHash.add_bytes(av.zLabel.data(), av.zLabel.size());
        genHash.add_bytes(av.colormapName.data(), av.colormapName.size());
        genHash.add_int(av.xGrid ? 1 : 0);
        genHash.add_int(av.yGrid ? 1 : 0);
        genHash.add_int(av.gridMinor ? 1 : 0);
        genHash.add_int(av.legendVisible ? 1 : 0);
        genHash.add_int(av.colorbarVisible ? 1 : 0);
        genHash.add_int(av.polar ? 1 : 0);
        genHash.add_int(av.is3D ? 1 : 0);
        genHash.add_int(av.hasExplicitXLim ? 1 : 0);
        genHash.add_int(av.hasExplicitYLim ? 1 : 0);
        if (av.hasExplicitXLim) {
            genHash.add_bytes(&av.xLo, sizeof(keel::f64));
            genHash.add_bytes(&av.xHi, sizeof(keel::f64));
        }
        if (av.hasExplicitYLim) {
            genHash.add_bytes(&av.yLo, sizeof(keel::f64));
            genHash.add_bytes(&av.yHi, sizeof(keel::f64));
        }
        genHash.add_int(av.series.size());
        for (keel::usize j = 0u; j < av.series.size(); ++j) {
            const SeriesSceneView& sd = av.series[j];
            genHash.add_int(keel::to_underlying(sd.kind));
            genHash.add_int(sd.visible ? 1 : 0);
            genHash.add_int(sd.color.r);
            genHash.add_int(sd.color.g);
            genHash.add_int(sd.color.b);
            genHash.add_int(sd.color.a);
            genHash.add_bytes(&sd.lineWidth, sizeof(keel::f32));
            genHash.add_bytes(sd.label.data(), sd.label.size());
            genHash.add_bytes(sd.marker.data(), sd.marker.size());
            hashSamples(sd.x);
            hashSamples(sd.y);
            hashSamples(sd.z);
            hashSamples(sd.cdata);
        }
    }

    genHash.add_int(m_annotations.size());
    for (keel::usize i = 0u; i < m_annotations.size(); ++i) {
        const AnnotationSceneView& an = m_annotations[i];
        genHash.add_bytes(an.shapeType.data(), an.shapeType.size());
        genHash.add_bytes(an.text.data(), an.text.size());
        genHash.add_bytes(&an.x1, sizeof(keel::f64));
        genHash.add_bytes(&an.y1, sizeof(keel::f64));
        genHash.add_bytes(&an.x2, sizeof(keel::f64));
        genHash.add_bytes(&an.y2, sizeof(keel::f64));
    }

    FigureSceneView fig;
    fig.ok = true;
    fig.figNodeId = keel::as<keel::i32>(m_stateKey & 0x7FFFFFFFu);
    fig.figNumber = 1;
    fig.currentAxesId = axesViews.empty() ? -1 : axesViews[0u].nodeId;
    fig.sceneGeneration = (genHash.state != 0u) ? genHash.state : 1u;
    fig.bgColor = m_opts.bgColor;
    fig.superTitle = m_opts.superTitle;
    fig.superTitleFontSize = m_opts.superTitleFontSize;
    fig.superTitleBold = m_opts.superTitleBold;
    fig.axes = axesViews.as_ref();
    fig.annotations = m_annotations.as_ref();

    PooledCanvasState& entry = GetRegistry().Acquire(m_stateKey);
    FigureCanvas& canvas = *entry.canvas;
    if (fig.axes.size() <= 1u) {
        entry.focusedAxesId = -1;
    } else if (entry.focusedAxesId >= 0) {
        bool foundFocused = false;
        for (keel::usize i = 0u; i < fig.axes.size(); ++i) {
            if (fig.axes[i].nodeId == entry.focusedAxesId) {
                foundFocused = true;
                break;
            }
        }
        if (!foundFocused) entry.focusedAxesId = -1;
    }

    FigureCanvasOptions copts;
    copts.showToolbar = m_opts.showToolbar;
    copts.focusedAxesId = entry.focusedAxesId;
    copts.width = m_opts.width;
    copts.height = m_opts.height;
    copts.border = m_opts.border;
    if (fig.axes.size() > 1u) {
        const keel::u64 stateKey = m_stateKey;
        copts.onFocusSubplot = [stateKey](keel::i32 aid) {
            if (PooledCanvasState* st = GetRegistry().Find(stateKey)) {
                st->focusedAxesId = aid;
                st->canvas->SetActiveAxesId(aid);
                st->canvas->InvalidateCache();
            }
        };
        copts.onShowAllSubplots = [stateKey]() {
            if (PooledCanvasState* st = GetRegistry().Find(stateKey)) {
                st->focusedAxesId = -1;
                st->canvas->InvalidateCache();
            }
        };
    }
    keel::discard(canvas.Render(ui, fig, copts));
}

// ── Free Entrypoints ──────────────────────────────────────────────────────────

AxesScope Plot(Context& ui, keel::StringRef id, const PlotOptions& opts) {
    FigureScopeOptions fopts;
    fopts.showToolbar = opts.showToolbar;
    fopts.bgColor = opts.bgColor;
    fopts.width = opts.width;
    fopts.height = opts.height;
    fopts.border = opts.border;
    auto owned = keel::make_unique<FigureScope>(ui, id, fopts);
    FigureScope* raw = owned.get();
    FigureScope::AxesBuildEntry entry;
    entry.axes = BuildAxesFromOptions(raw->m_nextAxesId++, opts);
    raw->m_entries.push_back(keel::move(entry));
    return AxesScope(nullptr, 0, keel::move(owned));
}

FigureScope Figure(Context& ui, keel::StringRef id, const FigureScopeOptions& opts) {
    return FigureScope(ui, id, opts);
}

} // namespace guikit::plot

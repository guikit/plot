#include "guikit/plot/plot_scope.hpp"

#include "keel/hash.h"
#include "keel/smart_ptr.h"

namespace guikit::plot {

namespace {

struct PooledCanvasState {
    keel::u64 key = 0u;
    keel::UniquePtr<FigureCanvas> canvas{};
    keel::u64 lastTouchEpoch = 0u;
};

struct ScopeCanvasRegistry {
    keel::Array<PooledCanvasState> entries{};
    keel::u64 epoch = 0u;
    keel::u64 lastSweepEpoch = 0u;

    FigureCanvas& Acquire(keel::u64 key) {
        ++epoch;
        for (keel::usize i = 0u; i < entries.size(); ++i) {
            if (entries[i].key == key) {
                entries[i].lastTouchEpoch = epoch;
                return *entries[i].canvas;
            }
        }
        PooledCanvasState st;
        st.key = key;
        st.canvas = keel::make_unique<FigureCanvas>();
        st.lastTouchEpoch = epoch;
        FigureCanvas* ptr = st.canvas.get();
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
        return *ptr;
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
    ax.linkX = opts.linkX;
    ax.linkY = opts.linkY;
    ax.linkGroupId = opts.linkGroupId;
    ax.colormapName = opts.colormapName;
    ax.colorbarLabel = opts.colorbarLabel;
    ax.legendLocation = opts.legendLocation;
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
    s.x = edges;
    s.y = counts;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::BoxChart(keel::StringRef label, keel::ArrayRef<BoxSummaryView> boxes, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::BoxChart;
    s.label = label;
    s.boxes = boxes;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Heatmap(keel::ArrayRef<keel::f64> valuesColMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Heatmap;
    s.gridRows = rows;
    s.gridCols = cols;
    s.imageRows = rows;
    s.imageCols = cols;
    s.cdata = valuesColMajor;
    s.cdataCols = 1u;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Contour(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zColMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Contour;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = zColMajor;
    s.cdata = zColMajor;
    ApplySeriesOptions(s, opts);
    s.contourFilled = opts.contourFilled;
    PushSeries(s);
}

void AxesScope::ImageRgb(keel::ArrayRef<keel::u8> rgbPixels, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::ImageRgb;
    s.imageRows = rows;
    s.imageCols = cols;
    s.imagePixels = rgbPixels;
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::PolarLine(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho, const SeriesOptions& opts) {
    Line(label, thetaRad, rho, opts);
}

void AxesScope::PolarScatter(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho, const SeriesOptions& opts) {
    Scatter(label, thetaRad, rho, opts);
}

void AxesScope::Surface(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zColMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Surface;
    s.is3D = true;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = zColMajor;
    s.cdata = zColMajor;
    ApplySeriesOptions(s, opts);
    s.faceMode = opts.hasFaceColor ? ColorMode::Fixed : ColorMode::Flat;
    s.edgeColor = opts.hasEdgeColor ? opts.edgeColor : Color(38u, 38u, 38u, 85u);
    s.edgeMode = ColorMode::Fixed;
    PushSeries(s);
}

void AxesScope::Mesh(keel::ArrayRef<keel::f64> xVec, keel::ArrayRef<keel::f64> yVec, keel::ArrayRef<keel::f64> zColMajor, keel::u32 rows, keel::u32 cols, const SeriesOptions& opts) {
    SeriesSceneView s;
    s.kind = ChartKind::Surface;
    s.is3D = true;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = xVec;
    s.y = yVec;
    s.z = zColMajor;
    s.cdata = zColMajor;
    ApplySeriesOptions(s, opts);
    s.faceMode = ColorMode::None;
    s.edgeMode = opts.hasEdgeColor ? ColorMode::Fixed : ColorMode::Flat;
    PushSeries(s);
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

void AxesScope::ConstantLineX(keel::f64 xVal, keel::StringRef label, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    auto vp = keel::make_unique<keel::f64>(xVal);
    const keel::f64* ptr = vp.get();
    m_owner->m_scalarPool.push_back(keel::move(vp));
    SeriesSceneView s;
    s.kind = ChartKind::ConstantLine;
    s.label = label;
    s.x = keel::ArrayRef<keel::f64>(ptr, 1u);
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::ConstantLineY(keel::f64 yVal, keel::StringRef label, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    auto vp = keel::make_unique<keel::f64>(yVal);
    const keel::f64* ptr = vp.get();
    m_owner->m_scalarPool.push_back(keel::move(vp));
    SeriesSceneView s;
    s.kind = ChartKind::ConstantLine;
    s.label = label;
    s.y = keel::ArrayRef<keel::f64>(ptr, 1u);
    ApplySeriesOptions(s, opts);
    PushSeries(s);
}

void AxesScope::Text(keel::f64 x, keel::f64 y, keel::StringRef text, const SeriesOptions& opts) {
    if (m_owner == nullptr) return;
    auto vx = keel::make_unique<keel::f64>(x);
    auto vy = keel::make_unique<keel::f64>(y);
    const keel::f64* px = vx.get();
    const keel::f64* py = vy.get();
    m_owner->m_scalarPool.push_back(keel::move(vx));
    m_owner->m_scalarPool.push_back(keel::move(vy));
    SeriesSceneView s;
    s.kind = ChartKind::Text;
    s.label = text;
    s.x = keel::ArrayRef<keel::f64>(px, 1u);
    s.y = keel::ArrayRef<keel::f64>(py, 1u);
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
    , m_scalarPool(keel::move(other.m_scalarPool))
    , m_nextAxesId(other.m_nextAxesId)
    , m_nextSeriesId(other.m_nextSeriesId) {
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

    FigureCanvas& canvas = GetRegistry().Acquire(m_stateKey);
    FigureCanvasOptions copts;
    copts.showToolbar = m_opts.showToolbar;
    copts.width = m_opts.width;
    copts.height = m_opts.height;
    copts.border = m_opts.border;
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

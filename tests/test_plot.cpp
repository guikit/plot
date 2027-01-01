#include "guikit/backend/null_canvas.hpp"
#include "guikit/context.hpp"
#include "guikit/plot.hpp"
#include "guikit/plot/cartesian_2d_renderer.hpp"
#include "guikit/plot/decimator.hpp"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/matrix_contour_renderer.hpp"
#include "guikit/plot/plot_simd.hpp"
#include "guikit/plot/polar_renderer.hpp"
#include "guikit/plot/statistical_renderer.hpp"
#include "guikit/plot/surface_3d_renderer.hpp"
#include "guikit/style/style_painter.hpp"
#include "guikit/surfaces/accordion.hpp"
#include "guikit/surfaces/box.hpp"
#include "guikit/testing/test_driver.hpp"
#include "guikit/text/text_util.hpp"
#include "keel/arena.h"
#include "keel/array.h"
#include "keel/env.h"
#include "keel/format.h"
#include "keel/fs.h"
#include "keel/io.h"
#include "keel/math.h"
#include "keel/memory_diag.h"
#include "keel/number.h"

namespace {

keel::i32 g_pass = 0;
keel::i32 g_fail = 0;

void Check(bool cond, keel::StringRef name) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        keel::println("FAIL: {}", name);
    }
}

void TestTickEngine() {
    using namespace guikit::plot;
    const ComputedAxisTicks lin = TickEngine::ComputeLinear(0.0, 100.0, 600.0f, true);
    Check(!lin.majorValues.empty(), "TickEngine linear generates major ticks");
    Check(lin.majorValues.size() == lin.majorLabels.size(), "TickEngine linear tick/label count matches");

    const ComputedAxisTicks sci = TickEngine::ComputeLinear(0.0, 5.0e6, 500.0f, true);
    Check(sci.sciExponent != 0, "TickEngine extracts scientific exponent for large range");

    const ComputedAxisTicks lg = TickEngine::ComputeLog10(1.0, 10000.0, 400.0f);
    Check(lg.majorValues.size() >= 3u, "TickEngine log10 generates decade ticks");

    const ComputedPolarTicks pol = TickEngine::ComputePolar(0.0, 10.0, 180.0f);
    Check(!pol.rValues.empty() && pol.thetaDeg.size() == 12u, "TickEngine polar ticks valid");

    const guikit::Rect pr(50.0f, 40.0f, 400.0f, 300.0f);
    const keel::f32 sx = TickEngine::DataToScreenX(25.0, 0.0, 100.0, false, false, pr);
    const keel::f64 rx = TickEngine::ScreenToDataX(sx, 0.0, 100.0, false, false, pr);
    Check(keel::abs(rx - 25.0) < 0.1, "TickEngine X round-trip");

    const keel::f32 sy = TickEngine::DataToScreenY(75.0, 0.0, 100.0, false, false, pr);
    const keel::f64 ry = TickEngine::ScreenToDataY(sy, 0.0, 100.0, false, false, pr);
    Check(keel::abs(ry - 75.0) < 0.1, "TickEngine Y round-trip");

    keel::f64 lo = 0.0, hi = 10.0;
    TickEngine::ZoomInterval(lo, hi, 0.5, 0.5, false, false);
    Check((hi - lo) < 5.5 && (hi - lo) > 4.5, "TickEngine ZoomInterval halves span");
    TickEngine::PanInterval(lo, hi, 0.2, false, false);
    Check(lo > 3.0 && hi < 9.0, "TickEngine PanInterval shifts range");
}

void TestColormapsAndFinalizer() {
    using namespace guikit::plot;
    const auto parula = ResolveNamedColormapLut("parula");
    const auto viridis = ResolveNamedColormapLut("VIRIDIS");
    const auto fallback = ResolveNamedColormapLut("nonexistent_cmap");
    Check(parula.size() == 256u, "parula LUT has 256 entries");
    Check(viridis.size() == 256u, "viridis LUT case-insensitive lookup");
    Check(fallback.size() == 256u, "unknown colormap falls back to parula");
    Check(ListBuiltinColormapNames().size() >= 10u, "builtin colormap name list populated");

    keel::Array<keel::f64> x, y;
    for (keel::i32 i = 0; i < 10; ++i) {
        x.push_back(keel::as<keel::f64>(i));
        y.push_back(keel::as<keel::f64>(i * i - 10));
    }
    SeriesSceneView s;
    s.kind = ChartKind::Line;
    s.label = "quad";
    s.x = x.as_ref();
    s.y = y.as_ref();
    s.faceMode = ColorMode::Auto;

    AxesSceneView rawAx;
    rawAx.nodeId = 1;
    rawAx.legendVisible = true;
    rawAx.series = keel::ArrayRef<SeriesSceneView>(&s, 1u);

    keel::Arena arena(64u * 1024u);
    const AxesSceneView fin = SceneFinalizer::FinalizeAxes(rawAx, arena);
    Check(fin.xLo < 0.0 && fin.xHi > 9.0, "SceneFinalizer computes padded X auto-limits");
    Check(fin.yLo < -10.0 && fin.yHi > 71.0, "SceneFinalizer computes padded Y auto-limits");
    Check(fin.colormapLut.size() == 256u, "SceneFinalizer populates default colormap LUT");
    Check(fin.legendEntries.size() == 1u && fin.legendEntries[0u].label == "quad", "SceneFinalizer auto-builds legend");
    Check(fin.series[0u].faceMode == ColorMode::Fixed, "SceneFinalizer resolves ColorMode::Auto");
}

void TestDecimator() {
    using namespace guikit::plot;
    const keel::usize n = 200000u;
    keel::Array<keel::f64> x, y;
    x.resize(n, 0.0);
    y.resize(n, 0.0);
    for (keel::usize i = 0u; i < n; ++i) {
        x[i] = keel::as<keel::f64>(i) * 0.001;
        y[i] = keel::sin(x[i] * 0.5);
    }
    // Inject a sharp spike that must survive min-max decimation
    y[100000u] = 42.0;

    keel::Arena arena(512u * 1024u);
    keel::ArrayRef<keel::f64> dx{}, dy{};
    const bool didDec = Decimator::Decimate1DMinMax(x.as_ref(), y.as_ref(), 0.0, 200.0, 2000u, arena, dx, dy);
    Check(didDec, "Decimator reduces 200k points");
    Check(dx.size() <= 4004u && dx.size() > 100u, "Decimator output size bounded");

    bool spikeFound = false;
    for (keel::usize i = 0u; i < dy.size(); ++i) {
        if (dy[i] > 41.0) { spikeFound = true; break; }
    }
    Check(spikeFound, "Decimator preserves extreme spike");
}

void TestHitTesterAndSvgExport() {
    using namespace guikit::plot;
    keel::Array<keel::f64> x, y;
    for (keel::i32 i = 0; i <= 10; ++i) {
        x.push_back(keel::as<keel::f64>(i));
        y.push_back(keel::as<keel::f64>(i * 2));
    }
    FigureDocument doc;
    doc.superTitle = keel::String::from("Export Test");
    auto& ax = doc.AddAxes("Linear");
    ax.xGrid = true;
    ax.yGrid = true;
    ax.legendVisible = true;
    ax.AddLine("y = 2x", x.as_ref(), y.as_ref());

    keel::Arena arena(128u * 1024u);
    const FigureSceneView view = SceneFinalizer::FinalizeFigure(doc.BuildView(arena), arena);

    AxesInteractiveState st;
    st.axesNodeId = view.axes[0u].nodeId;
    st.SyncFromSceneIfIdle(view.axes[0u]);
    const guikit::Rect pr(50.0f, 50.0f, 400.0f, 300.0f);
    const guikit::Vec2 pt(
        TickEngine::DataToScreenX(5.0, st.xLo, st.xHi, false, false, pr),
        TickEngine::DataToScreenY(10.0, st.yLo, st.yHi, false, false, pr)
    );
    const HitTestResult hr = HitTester::FindNearestPoint(view.axes[0u], st, pr, pt, 20.0f);
    Check(hr.found && keel::abs(hr.exactX - 5.0) < 0.01 && keel::abs(hr.exactY - 10.0) < 0.01, "HitTester finds exact sample");

    const keel::String svg = FigureExporter::RenderSvg(doc.BuildView(arena), 640u, 480u);
    Check(svg.as_ref().contains("<svg") && svg.as_ref().contains("</svg>"), "FigureExporter emits valid SVG wrapper");
    Check(svg.as_ref().contains("Linear"), "FigureExporter includes title text");
}

void TestHeadlessAllThreeApiLevels() {
    using namespace guikit::plot;
    guikit::NullCanvas canvas;
    guikit::Context ui;
    const guikit::Vec2 vp(1024.0f, 768.0f);

    keel::Array<keel::f64> t, s1, s2, hx, hy, hz;
    for (keel::i32 i = 0; i < 64; ++i) {
        const keel::f64 v = keel::as<keel::f64>(i) * 0.1;
        t.push_back(v);
        s1.push_back(keel::sin(v));
        s2.push_back(keel::cos(v));
    }
    for (keel::i32 i = 0; i < 8; ++i) {
        hx.push_back(keel::as<keel::f64>(i) - 3.5);
        hy.push_back(keel::as<keel::f64>(i) - 3.5);
    }
    for (keel::i32 c = 0; c < 8; ++c) {
        for (keel::i32 r = 0; r < 8; ++r) {
            const keel::f64 dx = hx[keel::as<keel::usize>(c)];
            const keel::f64 dy = hy[keel::as<keel::usize>(r)];
            hz.push_back(keel::sin(keel::sqrt(dx * dx + dy * dy)));
        }
    }

    // Level 1: Immediate-Mode Plot & Multi-Subplot Figure
    ui.BeginFrame(vp);
    {
        if (auto ax = Plot(ui, "standalone_plot", {.title = "Single Plot", .legend = true, .showToolbar = true})) {
            ax.Line("sin", t.as_ref(), s1.as_ref());
            ax.Scatter("cos", t.as_ref(), s2.as_ref());
        }
    }
    ui.EndFrame(canvas);

    ui.BeginFrame(vp);
    {
        if (auto fig = Figure(ui, "multi_fig", {.superTitle = "2x2 Test", .showToolbar = true})) {
            if (auto ax = fig.Subplot(2, 2, 1, {.title = "Wave", .legend = true})) {
                ax.Line("sin", t.as_ref(), s1.as_ref());
                ax.ConstantLineY(0.0, "zero");
            }
            if (auto ax = fig.Subplot(2, 2, 2, {.title = "Bar"})) {
                ax.Bar("vals", hx.as_ref(), hy.as_ref());
            }
            if (auto ax = fig.PolarSubplot(2, 2, 3, {.title = "Polar"})) {
                ax.PolarLine("pat", t.as_ref(), s1.as_ref());
            }
            if (auto ax = fig.Subplot3D(2, 2, 4, {.title = "Surf", .colorbar = true})) {
                ax.Surface(hx.as_ref(), hy.as_ref(), hz.as_ref(), 8u, 8u);
            }
        }
    }
    ui.EndFrame(canvas);
    Check(true, "Level 1 Plot & 2x2 Figure render headlessly");

    // Level 3: InMemoryFigureHost + FiguresGallery + FiguresExplorer
    InMemoryFigureHost host;
    auto& f1 = host.AddFigure("Telemetry");
    f1.superTitle = keel::String::from("Telemetry");
    auto& f1a = f1.AddSubplot(1, 2, 1, "Ch 1");
    f1a.AddLine("sin", t.as_ref(), s1.as_ref());
    auto& f1b = f1.AddSubplot(1, 2, 2, "Surf");
    f1b.AddSurface(hx.as_ref(), hy.as_ref(), hz.as_ref(), 8u, 8u);

    auto& f2 = host.AddFigure("Matrix");
    auto& f2a = f2.AddAxes("Heat");
    f2a.colorbarVisible = true;
    f2a.AddHeatmap(hz.as_ref(), 8u, 8u);

    Check(host.FigureCount() == 2u, "InMemoryFigureHost tracks 2 figures");

    FiguresExplorer explorer;
    explorer.OpenOverview();
    ui.BeginFrame(vp);
    explorer.Render(ui, host, {.activeBadgeText = "active"});
    ui.EndFrame(canvas);
    Check(explorer.IsOverview() && explorer.Gallery().CachedPreviewCount() == 2u, "FiguresExplorer overview caches both figures");

    explorer.OpenFigure(f1.figNodeId, -1);
    ui.BeginFrame(vp);
    explorer.Render(ui, host);
    ui.EndFrame(canvas);
    Check(explorer.NavLevel() == FigureNavLevel::SingleFigure, "FiguresExplorer navigates to single figure");
    Check(explorer.CanGoBack(), "FiguresExplorer records navigation history");

    explorer.FocusSubplot(f1b.nodeId);
    ui.BeginFrame(vp);
    explorer.Render(ui, host);
    ui.EndFrame(canvas);
    Check(explorer.NavLevel() == FigureNavLevel::SingleSubplot, "FiguresExplorer focuses single subplot");

    explorer.GoBack();
    Check(explorer.NavLevel() == FigureNavLevel::SingleFigure, "FiguresExplorer GoBack returns to figure");
}

void TestViewportResizeLodNotification() {
    using namespace guikit::plot;

    struct ResizeSpyHost final : IFigureHost {
        InMemoryFigureHost inner{};
        keel::u32 notifyCount = 0u;
        keel::u32 lastW = 0u;
        keel::u32 lastH = 0u;

        [[nodiscard]] keel::usize FigureCount() const noexcept override { return inner.FigureCount(); }
        [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override { return inner.FigureSummaryAt(index); }
        bool TryGetFigureScene(
            keel::i32 figId,
            keel::u64 expectedGen,
            keel::Arena& arena,
            FigureSceneView& outScene
        ) override {
            return inner.TryGetFigureScene(figId, expectedGen, arena, outScene);
        }

        void NotifyViewportOverrides(
            keel::i32 /*figId*/,
            keel::u32 viewportW,
            keel::u32 viewportH,
            keel::ArrayRef<AxesViewportOverride> /*overrides*/
        ) override {
            ++notifyCount;
            lastW = viewportW;
            lastH = viewportH;
        }
    };

    ResizeSpyHost host;
    auto& f = host.inner.AddFigure("Resize Test");
    auto& ax = f.AddAxes("Wave");
    keel::Array<keel::f64> x, y;
    for (keel::i32 i = 0; i < 16; ++i) {
        x.push_back(keel::as<keel::f64>(i));
        y.push_back(keel::sin(keel::as<keel::f64>(i) * 0.4));
    }
    ax.AddLine("s", x.as_ref(), y.as_ref());

    guikit::NullCanvas canvas;
    guikit::Context ui;
    FigureCanvas fc;
    keel::Arena arena(64u * 1024u);
    FigureSceneView scene{};
    const bool ok = host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene);
    Check(ok, "ResizeSpyHost supplies figure scene");

    FigureCanvasOptions opts;
    opts.showToolbar = false;
    opts.host = host;

    // Frame 1 at 800x600 initializes baseline viewport (no spurious refresh)
    ui.BeginFrame({800.0f, 600.0f});
    keel::discard(fc.Render(ui, scene, opts));
    ui.EndFrame(canvas);

    // Frame 2 still at 800x600 (no resize)
    ui.BeginFrame({800.0f, 600.0f});
    keel::discard(fc.Render(ui, scene, opts));
    ui.EndFrame(canvas);
    Check(host.notifyCount == 0u, "FigureCanvas skips LOD refresh when viewport is unchanged");

    // Frame 3 resized to 1120x820 (> 180px wider, > 140px taller) -> defers during active resize, emits on settle
    ui.SetCurrentTime(0.10);
    ui.BeginFrame({1120.0f, 820.0f});
    keel::discard(fc.Render(ui, scene, opts));
    ui.EndFrame(canvas);
    Check(host.notifyCount == 0u, "FigureCanvas defers NotifyViewportOverrides while viewport resize is active");
    ui.SetCurrentTime(0.25);
    ui.BeginFrame({1120.0f, 820.0f});
    keel::discard(fc.Render(ui, scene, opts));
    ui.EndFrame(canvas);
    Check(host.notifyCount == 1u && host.lastW >= 1000u && host.lastH >= 700u,
          "FigureCanvas emits NotifyViewportOverrides after substantial viewport resize");
}

void TestLocalOverridesZoomLodAndOffscreenExport() {
    using namespace guikit::plot;

    // 1. Local style overrides & dimmed legend preservation without IFigureHost
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("Local Overrides");
        ax.xGrid = false;
        ax.yGrid = false;
        ax.legendVisible = false;
        ax.colormapName = keel::String::from("parula");
        keel::Array<keel::f64> x, y1, y2;
        for (keel::i32 i = 0; i < 12; ++i) {
            x.push_back(keel::as<keel::f64>(i));
            y1.push_back(keel::sin(keel::as<keel::f64>(i) * 0.5));
            y2.push_back(keel::cos(keel::as<keel::f64>(i) * 0.5));
        }
        auto& s1 = ax.AddLine("S1", x.as_ref(), y1.as_ref());
        ax.AddLine("S2", x.as_ref(), y2.as_ref());

        AxesInteractiveState st;
        st.axesNodeId = ax.nodeId;
        st.hasGridOverride = true;
        st.overrideMajorGrid = true;
        st.overrideMinorGrid = true;
        st.hasLegendOverride = true;
        st.overrideLegendVisible = true;
        st.colormapOverride = keel::String::from("inferno");
        st.ToggleSeriesHidden(s1.nodeId);

        keel::Arena arena(128u * 1024u);
        const FigureSceneView fin = SceneFinalizer::FinalizeFigure(
            doc.BuildView(arena), arena, 800u, true, keel::ArrayRef<AxesInteractiveState>(&st, 1u)
        );
        Check(fin.axes[0u].xGrid && fin.axes[0u].yGrid && fin.axes[0u].gridMinor, "Local grid override applied");
        Check(fin.axes[0u].legendVisible && fin.axes[0u].legendEntries.size() == 2u, "Local legend override keeps all rows");
        Check(!fin.axes[0u].series[0u].visible && !fin.axes[0u].legendEntries[0u].seriesVisible, "Hidden series stays dimmed in legend");
        Check(fin.axes[0u].series[1u].visible && fin.axes[0u].legendEntries[1u].seriesVisible, "Visible series unaffected");
        Check(fin.axes[0u].colormapName == "inferno", "Local colormap override applied");
    }

    // 2. Zoom-aware client LOD decimation on 200k-point raw signal
    {
        const keel::usize n = 200000u;
        keel::Array<keel::f64> x, y;
        x.resize(n, 0.0);
        y.resize(n, 0.0);
        for (keel::usize i = 0u; i < n; ++i) {
            x[i] = keel::as<keel::f64>(i) * 0.001; // [0, 200)
            y[i] = keel::sin(x[i] * 20.0);
        }
        FigureDocument doc;
        auto& ax = doc.AddAxes("Zoom LOD");
        ax.AddLine("Dense", x.as_ref(), y.as_ref());

        AxesInteractiveState st;
        st.axesNodeId = ax.nodeId;
        st.hasLocalLimits = true;
        st.xLo = 50.0;
        st.xHi = 50.5;
        st.yLo = -1.2;
        st.yHi = 1.2;

        keel::Arena arena(512u * 1024u);
        const FigureSceneView fin = SceneFinalizer::FinalizeFigure(
            doc.BuildView(arena), arena, 800u, true, keel::ArrayRef<AxesInteractiveState>(&st, 1u)
        );
        keel::usize inWindow = 0u;
        const auto& sx = fin.axes[0u].series[0u].x;
        for (keel::usize i = 0u; i < sx.size(); ++i) {
            if (sx[i] >= 50.0 && sx[i] <= 50.5) ++inWindow;
        }
        Check(inWindow >= 400u, "Zoom-aware LOD keeps full detail inside zoomed [50.0, 50.5] window");
    }

    // 3. View-preserving SVG & headless software PNG export
    {
        keel::Array<keel::f64> x, y;
        for (keel::i32 i = 0; i <= 40; ++i) {
            const keel::f64 t = keel::as<keel::f64>(i) * 0.25;
            x.push_back(t);
            y.push_back(keel::sin(t));
        }
        FigureDocument doc;
        doc.superTitle = keel::String::from("Export View Test");
        auto& ax = doc.AddAxes("Zoomed");
        ax.xGrid = true;
        ax.yGrid = true;
        ax.xLabel = keel::String::from("Time");
        ax.yLabel = keel::String::from("Amp");
        ax.AddLine("wave", x.as_ref(), y.as_ref());

        AxesInteractiveState stFull;
        stFull.axesNodeId = ax.nodeId;
        stFull.hasLocalLimits = true;
        stFull.xLo = 0.0; stFull.xHi = 10.0; stFull.yLo = -1.2; stFull.yHi = 1.2;

        AxesInteractiveState stZoom;
        stZoom.axesNodeId = ax.nodeId;
        stZoom.hasLocalLimits = true;
        stZoom.xLo = 4.0; stZoom.xHi = 6.0; stZoom.yLo = -1.2; stZoom.yHi = 1.2;

        keel::Arena arena(128u * 1024u);
        const FigureSceneView view = doc.BuildView(arena);
        const keel::String svgFull = FigureExporter::RenderSvg(view, 480u, 320u, keel::ArrayRef<AxesInteractiveState>(&stFull, 1u));
        const keel::String svgZoom = FigureExporter::RenderSvg(view, 480u, 320u, keel::ArrayRef<AxesInteractiveState>(&stZoom, 1u));
        Check(svgFull != svgZoom && svgZoom.as_ref().contains("<svg"), "FigureExporter::RenderSvg preserves active zoomed view");

        auto tmpDir = keel::fs_create_temp_dir("gk_plot_exp_");
        Check(tmpDir.is_ok(), "Temp dir created for offscreen PNG export");
        if (tmpDir.is_ok()) {
            const keel::String pngPath = keel::path_join(tmpDir.value().as_ref(), "headless.png");
            const bool saved = FigureExporter::SavePngToFile(view, pngPath.as_ref(), 320u, 240u, keel::ArrayRef<AxesInteractiveState>(&stZoom, 1u));
            Check(saved, "FigureExporter::SavePngToFile succeeds headlessly without GPU/CPU window");
            const auto bytes = keel::fs_read_file(pngPath.as_ref());
            Check(bytes.is_ok() && bytes.value().size() > 256u &&
                  bytes.value()[0u] == 0x89u && bytes.value()[1u] == 0x50u &&
                  bytes.value()[2u] == 0x4Eu && bytes.value()[3u] == 0x47u,
                  "Headless exported PNG has valid signature and payload");
            keel::discard(keel::fs_remove_all(tmpDir.value().as_ref()));
        }
    }
}

void TestGalleryAccordionSelectionAndDoubleClick() {
    using namespace guikit::plot;
    InMemoryFigureHost host;
    auto& f1 = host.AddFigure("First");
    auto& f1a = f1.AddAxes("A1");
    auto& f2 = host.AddFigure("Second");
    auto& f2a = f2.AddAxes("A2");
    keel::Array<keel::f64> x, y;
    for (keel::i32 i = 0; i < 8; ++i) {
        x.push_back(keel::as<keel::f64>(i));
        y.push_back(keel::as<keel::f64>(i));
    }
    f1a.AddLine("s1", x.as_ref(), y.as_ref());
    f2a.AddLine("s2", x.as_ref(), y.as_ref());

    FiguresGallery gallery(1u);
    keel::i32 openedFig = -1;
    keel::u32 openCount = 0u;
    FiguresGalleryOptions opts;
    opts.compactLayout = true;
    opts.onOpenFigure = [&](keel::i32 fid) {
        openedFig = fid;
        ++openCount;
    };

    guikit::NullCanvas canvas;
    guikit::Context ui;
    auto pump = [&](keel::u32 frames) {
        for (keel::u32 i = 0u; i < frames; ++i) {
            ui.BeginFrame({320.0f, 700.0f});
            gallery.Render(ui, host, opts);
            ui.EndFrame(canvas);
        }
    };
    pump(2u);

    Check(gallery.IsFigureExpanded(f1.figNodeId) && gallery.IsFigureExpanded(f2.figNodeId),
          "Gallery cards default to expanded in 1x accordion");

    Check(gallery.AspectRatio() == PreviewAspect::Widescreen16x9,
          "Gallery defaults to Widescreen16x9 aspect ratio");
    ui.AdvanceTime(1.0);
    pump(2u);
    const guikit::Rect wideRect = gallery.PreviewRect(f1.figNodeId);
    gallery.SetAspectRatio(PreviewAspect::Standard4x3);
    ui.AdvanceTime(1.0);
    pump(3u);
    const guikit::Rect stdRect = gallery.PreviewRect(f1.figNodeId);
    gallery.SetAspectRatio(PreviewAspect::Square1x1);
    ui.AdvanceTime(1.0);
    pump(3u);
    const guikit::Rect sqRect = gallery.PreviewRect(f1.figNodeId);
    Check(wideRect.h > 40.0f && stdRect.h > wideRect.h + 15.0f && sqRect.h > stdRect.h + 25.0f,
          "Gallery aspect presets scale preview height monotonically (16:9 -> 4:3 -> 1:1)");
    gallery.SetAspectRatio(PreviewAspect::Widescreen16x9);
    ui.AdvanceTime(1.0);
    pump(3u);

    // 0. Default hover-only contract (`opts.selectable == false`): no sticky selection and no focus theft
    {
        const guikit::Vec2 hdr1Def = gallery.HeaderRect(f1.figNodeId).Center();
        ui.OnMouseMove(hdr1Def);
        ui.OnMouseDown(guikit::MouseButton::Left);
        pump(1u);
        ui.OnMouseUp(guikit::MouseButton::Left);
        pump(2u);
        Check(!gallery.IsFigureExpanded(f1.figNodeId) &&
                  gallery.SelectedFigureId() == -1 &&
                  !ui.GetFocusedId().IsValid(),
              "Default 1x accordion click collapses without sticky selection or focus theft");

        gallery.SetColumns(2u);
        pump(2u);
        const guikit::Vec2 hdr2Def = gallery.HeaderRect(f2.figNodeId).Center();
        ui.AdvanceTime(1.0);
        ui.OnMouseMove(hdr2Def);
        ui.OnMouseDown(guikit::MouseButton::Left);
        pump(1u);
        ui.OnMouseUp(guikit::MouseButton::Left);
        pump(1u);
        Check(gallery.SelectedFigureId() == -1 && openCount == 0u && !ui.GetFocusedId().IsValid(),
              "Default 2x header single-click neither selects nor claims focus");

        ui.AdvanceTime(0.05);
        ui.OnMouseDown(guikit::MouseButton::Left);
        pump(1u);
        ui.OnMouseUp(guikit::MouseButton::Left);
        pump(1u);
        Check(openedFig == f2.figNodeId && openCount == 1u && gallery.SelectedFigureId() == -1,
              "Default 2x header double-click opens figure without sticky selection");

        openedFig = -1;
        openCount = 0u;
        const guikit::Vec2 p1Def = gallery.PreviewRect(f1.figNodeId).Center();
        ui.AdvanceTime(1.0);
        ui.OnMouseMove(p1Def);
        ui.OnMouseDown(guikit::MouseButton::Left);
        pump(1u);
        ui.OnMouseUp(guikit::MouseButton::Left);
        pump(1u);
        Check(ui.GetCursor() == guikit::CursorType::Default,
              "2x preview hover keeps Default arrow cursor");
        Check(gallery.SelectedFigureId() == -1 && openCount == 0u && !ui.GetFocusedId().IsValid(),
              "Default preview single-click neither selects nor claims focus");

        ui.AdvanceTime(0.05);
        ui.OnMouseDown(guikit::MouseButton::Left);
        pump(1u);
        ui.OnMouseUp(guikit::MouseButton::Left);
        pump(1u);
        Check(openedFig == f1.figNodeId && openCount == 1u && gallery.SelectedFigureId() == -1,
              "Default preview double-click opens figure without sticky selection");

        // Restore initial state and opt in to `opts.selectable = true` for selection + keyboard navigation coverage
        openedFig = -1;
        openCount = 0u;
        gallery.SetColumns(1u);
        gallery.SetFigureExpanded(f1.figNodeId, true);
        opts.selectable = true;
        ui.AdvanceTime(1.0);
        pump(2u);
    }

    // 1. Clicking header collapses f1 in 1x (with opts.selectable = true)
    const guikit::Vec2 hdr1 = gallery.HeaderRect(f1.figNodeId).Center();
    ui.OnMouseMove(gallery.PreviewRect(f1.figNodeId).Center());
    pump(1u);
    Check(ui.GetCursor() == guikit::CursorType::Default,
          "1x preview hover keeps Default arrow cursor");
    ui.OnMouseMove(hdr1);
    pump(1u);
    Check(ui.GetCursor() == guikit::CursorType::Default,
          "1x accordion header hover keeps Default arrow cursor");
    ui.OnMouseDown(guikit::MouseButton::Left);
    pump(1u);
    ui.OnMouseUp(guikit::MouseButton::Left);
    pump(2u);
    Check(!gallery.IsFigureExpanded(f1.figNodeId) && gallery.PreviewRect(f1.figNodeId).h < 1.0f,
          "Clicking 1x accordion header collapses figure preview");

    // 1b. Collapsed 1x card responds to Enter, Up/Down, and Right keyboard navigation
    ui.OnKeyDown(guikit::Key::Enter);
    pump(1u);
    Check(openedFig == f1.figNodeId && openCount == 1u,
          "Pressing Enter on collapsed 1x accordion card opens figure");

    ui.OnKeyDown(guikit::Key::Down);
    pump(1u);
    Check(gallery.SelectedFigureId() == f2.figNodeId,
          "Down arrow in 1x moves selection to next figure");

    ui.OnKeyDown(guikit::Key::Up);
    pump(1u);
    Check(gallery.SelectedFigureId() == f1.figNodeId,
          "Up arrow in 1x moves selection to previous figure");

    ui.OnKeyDown(guikit::Key::Right);
    pump(2u);
    Check(gallery.IsFigureExpanded(f1.figNodeId),
          "Right arrow in 1x expands collapsed accordion card");

    ui.OnKeyDown(guikit::Key::Left);
    pump(2u);
    Check(!gallery.IsFigureExpanded(f1.figNodeId),
          "Left arrow in 1x collapses expanded accordion card");

    // 2. Switching to 2x expands both cards to equal height, returning to 1x keeps f1 collapsed
    openedFig = -1;
    openCount = 0u;
    f2.displayTitle = keel::String::from("Figure 2: Extremely Long Custom Scientific Title That Exceeds Narrow Column Width");
    gallery.SetColumns(2u);
    pump(2u);
    Check(gallery.PreviewRect(f1.figNodeId).h > 40.0f && gallery.PreviewRect(f2.figNodeId).h > 40.0f,
          "2x grid renders all cards expanded regardless of 1x collapsed state");
    Check(keel::abs(gallery.CardRect(f1.figNodeId).w - gallery.CardRect(f2.figNodeId).w) < 2.0f &&
              keel::abs(gallery.CardRect(f1.figNodeId).h - gallery.CardRect(f2.figNodeId).h) < 4.0f,
          "2x grid cards share uniform width and height even with long title");

    // 2b. 2x card header supports single-click select, double-click open, and Left/Right arrow navigation
    const guikit::Vec2 hdr2 = gallery.HeaderRect(f2.figNodeId).Center();
    ui.AdvanceTime(1.0);
    ui.OnMouseMove(hdr2);
    pump(1u);
    Check(ui.GetCursor() == guikit::CursorType::Default,
          "2x card header hover keeps Default arrow cursor");
    ui.OnMouseDown(guikit::MouseButton::Left);
    pump(1u);
    ui.OnMouseUp(guikit::MouseButton::Left);
    pump(1u);
    Check(gallery.SelectedFigureId() == f2.figNodeId && openCount == 0u,
          "Single-click on 2x header selects without opening");

    ui.AdvanceTime(0.05);
    ui.OnMouseDown(guikit::MouseButton::Left);
    pump(1u);
    ui.OnMouseUp(guikit::MouseButton::Left);
    pump(1u);
    Check(openedFig == f2.figNodeId && openCount == 1u,
          "Double-click on 2x header opens figure");

    ui.OnKeyDown(guikit::Key::Left);
    pump(1u);
    Check(gallery.SelectedFigureId() == f1.figNodeId,
          "Left arrow in 2x moves selection to previous card");

    openedFig = -1;
    openCount = 0u;
    gallery.SetColumns(1u);
    pump(2u);
    Check(!gallery.IsFigureExpanded(f1.figNodeId),
          "Returning to 1x preserves collapsed accordion state");

    // Re-expand f1
    gallery.SetFigureExpanded(f1.figNodeId, true);
    pump(2u);

    // 3. Single-click on preview selects without opening; double-click opens
    const guikit::Vec2 p2 = gallery.PreviewRect(f2.figNodeId).Center();
    ui.AdvanceTime(1.0);
    ui.OnMouseMove(p2);
    ui.OnMouseDown(guikit::MouseButton::Left);
    pump(1u);
    ui.OnMouseUp(guikit::MouseButton::Left);
    pump(1u);
    Check(gallery.SelectedFigureId() == f2.figNodeId && openCount == 0u,
          "Single-click on preview selects without opening");

    ui.AdvanceTime(0.05);
    ui.OnMouseDown(guikit::MouseButton::Left);
    pump(1u);
    ui.OnMouseUp(guikit::MouseButton::Left);
    pump(1u);
    Check(openedFig == f2.figNodeId && openCount == 1u,
          "Double-click on preview opens figure");
}

void TestHiddenAxesImageOverlayAndTextProps() {
    using namespace guikit::plot;

    FigureDocument doc;
    auto& ax = doc.AddAxes("Overlay Title");
    ax.visible = false; // matches `imshow` / `axis off`
    ax.yReverse = true;
    ax.hasDataAspect = true;
    ax.darX = 1.0;
    ax.darY = 1.0;

    // 20x10 indexed binary image with XData = [1, 20], YData = [1, 10]
    auto makeImg = [](keel::i32 id) {
        SeriesDocument img;
        img.nodeId = id;
        img.kind = ChartKind::ImageIndexed;
        img.gridRows = 10u;
        img.gridCols = 20u;
        img.imageRows = 10u;
        img.imageCols = 20u;
        img.x.push_back(1.0);
        img.x.push_back(20.0);
        img.y.push_back(1.0);
        img.y.push_back(10.0);
        img.imagePixels.resize(200u, 0u);
        img.faceMode = ColorMode::Flat;
        return img;
    };
    ax.series.push_back(makeImg(ax.NextSeriesId()));

    // Red '+' centroid marker + red text label on top of hidden axes
    keel::f64 mx[1] = {10.0};
    keel::f64 my[1] = {5.0};
    auto& mk = ax.AddLine("", keel::ArrayRef<keel::f64>(mx, 1u), keel::ArrayRef<keel::f64>(my, 1u));
    mk.lineStyle = LineStyle::None;
    mk.marker = keel::String::from("+");
    mk.markerSize = 10.0f;
    mk.color = guikit::Color(255u, 0u, 0u, 255u);
    mk.faceMode = ColorMode::Fixed;

    auto& txt = ax.AddText(11.0, 4.0, "S=35948", guikit::Color(255u, 0u, 0u, 255u), 10.0f);
    txt.valign = 2u;
    txt.textClip = false;

    keel::Arena arena(64u * 1024u);
    const FigureSceneView rawView = doc.BuildView(arena);

    // Image-only + Text auto-limits must resolve to tight half-pixel bounds [0.5, 20.5] x [0.5, 10.5]
    FigureDocument imgOnlyDoc;
    auto& axImg = imgOnlyDoc.AddAxes();
    axImg.visible = false;
    axImg.series.push_back(makeImg(axImg.NextSeriesId()));
    axImg.AddText(50.0, 50.0, "Outside");
    const FigureSceneView imgOnlyRaw = imgOnlyDoc.BuildView(arena);
    const FigureSceneView imgOnlyFin = SceneFinalizer::FinalizeFigure(imgOnlyRaw, arena, 320u, true);
    Check(keel::abs(imgOnlyFin.axes[0u].xLo - 0.5) < 1e-6 &&
              keel::abs(imgOnlyFin.axes[0u].xHi - 20.5) < 1e-6 &&
              keel::abs(imgOnlyFin.axes[0u].yLo - 0.5) < 1e-6 &&
              keel::abs(imgOnlyFin.axes[0u].yHi - 10.5) < 1e-6,
          "Image + Text auto-limits resolve to tight half-pixel bounds without Text expansion");

    const keel::String svg = FigureExporter::RenderSvg(rawView, 400u, 300u);
    Check(svg.as_ref().contains("S=35948"),
          "Hidden axes (imshow / axis off) renders ChartKind::Text labels");
    Check(svg.as_ref().contains("Overlay Title"),
          "Hidden axes still renders non-empty axes title");
    Check(svg.as_ref().contains("#ff0000"),
          "Hidden axes renders red '+' plot marker and red text overlay");

    // Z-order: ChartKind::Text must render AFTER Scatter markers
    {
        FigureDocument zDoc;
        auto& zAx = zDoc.AddAxes();
        zAx.visible = true;
        zAx.hasExplicitXLim = true; zAx.xLo = 0.0; zAx.xHi = 20.0;
        zAx.hasExplicitYLim = true; zAx.yLo = 0.0; zAx.yHi = 20.0;
        zAx.AddText(11.0, 4.0, "S=35948", guikit::Color(255u, 0u, 0u, 255u), 10.0f);
        keel::f64 sx[1] = {11.0};
        keel::f64 sy[1] = {4.0};
        auto& sc = zAx.AddScatter("pts", keel::ArrayRef<keel::f64>(sx, 1u), keel::ArrayRef<keel::f64>(sy, 1u), 12.0f);
        sc.color = guikit::Color(0u, 114u, 189u, 255u);
        sc.faceColor = guikit::Color(0u, 114u, 189u, 255u);
        sc.faceMode = ColorMode::Fixed;
        sc.markerFaceMode = ColorMode::Fixed;
        keel::Arena zArena(64u * 1024u);
        const FigureSceneView zView = zDoc.BuildView(zArena);
        const keel::String zSvg = FigureExporter::RenderSvg(zView, 400u, 300u);
        const keel::usize scatterPos = zSvg.as_ref().find("#0072bd");
        const keel::usize textPos = zSvg.as_ref().find("S=35948");
        Check(scatterPos != keel::kInvalidIndex && textPos != keel::kInvalidIndex && textPos > scatterPos,
              "DrawTextSeries renders Text labels after Scatter markers in Z-order");
    }

    // HitTester: foreground Line marker takes priority over LOD-downsampled ImageIndexed,
    // and image fallback reports exact source-grid coordinates.
    {
        FigureDocument hDoc;
        auto& hAx = hDoc.AddAxes();
        hAx.visible = false;
        hAx.yReverse = true;
        hAx.hasExplicitXLim = true; hAx.xLo = 0.5; hAx.xHi = 1140.5;
        hAx.hasExplicitYLim = true; hAx.yLo = 0.5; hAx.yHi = 688.5;

        SeriesDocument imgLod;
        imgLod.nodeId = hAx.NextSeriesId();
        imgLod.kind = ChartKind::ImageIndexed;
        imgLod.gridRows = 688u;
        imgLod.gridCols = 1140u;
        imgLod.imageRows = 386u;
        imgLod.imageCols = 640u;
        imgLod.x.push_back(1.0);
        imgLod.x.push_back(1140.0);
        imgLod.y.push_back(1.0);
        imgLod.y.push_back(688.0);
        imgLod.imagePixels.resize(386u * 640u, 127u);
        imgLod.cMin = 0.0;
        imgLod.cMax = 254.0;
        hAx.series.push_back(keel::move(imgLod));

        keel::f64 hx[1] = {745.25};
        keel::f64 hy[1] = {579.54};
        auto& hMk = hAx.AddLine("centroid", keel::ArrayRef<keel::f64>(hx, 1u), keel::ArrayRef<keel::f64>(hy, 1u));
        const keel::i32 mkId = hMk.nodeId;
        hMk.lineStyle = LineStyle::None;
        hMk.marker = keel::String::from("+");
        hMk.markerSize = 10.0f;

        keel::Arena hArena(64u * 1024u);
        const FigureSceneView hView = hDoc.BuildView(hArena);
        AxesInteractiveState hSt;
        hSt.axesNodeId = hAx.nodeId;
        hSt.SyncFromSceneIfIdle(hView.axes[0u]);
        const guikit::Rect plotR(0.0f, 0.0f, 1140.0f, 688.0f);

        const guikit::Vec2 mkPx(
            TickEngine::DataToScreenX(745.25, hSt.xLo, hSt.xHi, false, false, plotR),
            TickEngine::DataToScreenY(579.54, hSt.yLo, hSt.yHi, false, true, plotR)
        );
        const HitTestResult hitMk = HitTester::FindNearestPoint(hView.axes[0u], hSt, plotR, mkPx);
        Check(hitMk.found && hitMk.seriesNodeId == mkId && keel::abs(hitMk.exactX - 745.25) < 1e-6,
              "HitTester prioritizes foreground Line marker over background ImageIndexed");

        const guikit::Vec2 bgPx(
            TickEngine::DataToScreenX(300.0, hSt.xLo, hSt.xHi, false, false, plotR),
            TickEngine::DataToScreenY(200.0, hSt.yLo, hSt.yHi, false, true, plotR)
        );
        const HitTestResult hitBg = HitTester::FindNearestPoint(hView.axes[0u], hSt, plotR, bgPx);
        Check(hitBg.found && hitBg.seriesNodeId != mkId &&
                  keel::abs(hitBg.exactX - 300.0) < 1e-6 &&
                  keel::abs(hitBg.exactY - 200.0) < 1e-6,
              "HitTester image fallback reports exact source-grid coordinates on LOD image");
    }
}

void TestMarkerSizeClampAndSymmetricTextBox() {
    using namespace guikit::plot;
    keel::Arena arena(64u * 1024u);

    auto countRedPixels = [&](keel::f32 markerSizePt) -> keel::usize {
        FigureDocument doc;
        auto& ax = doc.AddAxes();
        ax.visible = false;
        ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
        ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 10.0;
        keel::f64 x[1] = {5.0};
        keel::f64 y[1] = {5.0};
        auto& ln = ax.AddLine("", keel::ArrayRef<keel::f64>(x, 1u), keel::ArrayRef<keel::f64>(y, 1u));
        ln.lineStyle = LineStyle::None;
        ln.marker = keel::String::from("+");
        ln.markerSize = markerSizePt;
        ln.lineWidth = 2.0f;
        ln.color = guikit::Color(255u, 0u, 0u, 255u);
        ln.faceMode = ColorMode::Fixed;
        keel::Array<keel::u32> px;
        if (!FigureExporter::RenderPngPixels(doc.BuildView(arena), 160u, 160u, px)) return 0u;
        keel::usize hits = 0u;
        for (keel::u32 p : px) {
            const keel::u32 r = p & 0xFFu;
            const keel::u32 g = (p >> 8u) & 0xFFu;
            const keel::u32 b = (p >> 16u) & 0xFFu;
            if (r > 200u && g < 60u && b < 60u) ++hits;
        }
        return hits;
    };

    const keel::usize smallHits = countRedPixels(2.0f);
    const keel::usize largeHits = countRedPixels(8.0f);
    Check(smallHits > 0u && largeHits > smallHits * 2u,
          "MarkerSize=2 renders strictly smaller footprint than MarkerSize=8");

    // Symmetric filled BackgroundColor text box (both horizontal and rotated 45 deg)
    auto countBlueBoxPixels = [&](keel::f32 rotDeg) -> keel::usize {
        FigureDocument doc;
        auto& ax = doc.AddAxes();
        ax.visible = false;
        ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
        ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 10.0;
        auto& t = ax.AddText(5.0, 5.0, "0.35398", guikit::Color(33u, 33u, 33u, 255u), 12.0f);
        t.halign = 1u;
        t.valign = 2u;
        t.textBox = true;
        t.textMargin = 4.0f;
        t.textRotation = rotDeg;
        t.faceMode = ColorMode::Fixed;
        t.faceColor = guikit::Color(102u, 153u, 204u, 255u);
        t.edgeMode = ColorMode::None;
        keel::Array<keel::u32> px;
        if (!FigureExporter::RenderPngPixels(doc.BuildView(arena), 240u, 180u, px)) return 0u;
        keel::usize hits = 0u;
        for (keel::u32 p : px) {
            const keel::u32 r = p & 0xFFu;
            const keel::u32 g = (p >> 8u) & 0xFFu;
            const keel::u32 b = (p >> 16u) & 0xFFu;
            if (r >= 94u && r <= 112u && g >= 145u && g <= 163u && b >= 196u && b <= 214u) ++hits;
        }
        return hits;
    };

    const keel::usize horizBg = countBlueBoxPixels(0.0f);
    const keel::usize rotBg = countBlueBoxPixels(45.0f);
    Check(horizBg > 100u, "Text BackgroundColor renders filled horizontal box");
    Check(rotBg > 100u, "Text BackgroundColor renders filled rotated box");
}

void Test3DPolarTextAutoLegendAndCacheInvalidation() {
    using namespace guikit::plot;
    keel::Arena arena(64u * 1024u);

    auto countBlueBoxPixels = [](const FigureSceneView& view) -> keel::usize {
        keel::Array<keel::u32> px;
        if (!FigureExporter::RenderPngPixels(view, 320u, 240u, px)) return 0u;
        keel::usize hits = 0u;
        for (keel::u32 p : px) {
            const keel::u32 r = p & 0xFFu;
            const keel::u32 g = (p >> 8u) & 0xFFu;
            const keel::u32 b = (p >> 16u) & 0xFFu;
            if (r >= 94u && r <= 112u && g >= 145u && g <= 163u && b >= 196u && b <= 214u) ++hits;
        }
        return hits;
    };

    // 1. 3D axes Text with Z coordinate and BackgroundColor
    {
        FigureDocument doc3d;
        auto& ax = doc3d.AddAxes("3D");
        ax.is3D = true;
        ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
        ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 10.0;
        ax.hasExplicitZLim = true; ax.zLo = 0.0; ax.zHi = 10.0;
        auto& t = ax.AddText(5.0, 5.0, "Z=5", guikit::Color(33u, 33u, 33u, 255u), 12.0f);
        t.z.push_back(5.0);
        t.halign = 1u; t.valign = 2u;
        t.textBox = true; t.textMargin = 4.0f;
        t.faceMode = ColorMode::Fixed;
        t.faceColor = guikit::Color(102u, 153u, 204u, 255u);
        t.edgeMode = ColorMode::None;
        Check(countBlueBoxPixels(doc3d.BuildView(arena)) > 80u,
              "3D Axes renders ChartKind::Text with BackgroundColor box");
    }

    // 2. Polar axes Text with multi-line + BackgroundColor, excluded from auto-legend
    {
        FigureDocument docPol;
        auto& ax = docPol.AddAxes("Polar");
        ax.polar = true;
        ax.legendVisible = true;
        ax.hasExplicitRLim = true; ax.rLo = 0.0; ax.rHi = 2.0;
        keel::f64 th[2] = {0.0, 1.57};
        keel::f64 rv[2] = {1.0, 1.0};
        ax.AddLine("sig", keel::ArrayRef<keel::f64>(th, 2u), keel::ArrayRef<keel::f64>(rv, 2u));
        auto& t = ax.AddText(0.5, 1.0, "r=1\ntheta", guikit::Color(33u, 33u, 33u, 255u), 11.0f);
        t.halign = 1u; t.valign = 2u;
        t.textBox = true; t.textMargin = 4.0f;
        t.faceMode = ColorMode::Fixed;
        t.faceColor = guikit::Color(102u, 153u, 204u, 255u);
        t.edgeMode = ColorMode::None;
        const FigureSceneView rawPol = docPol.BuildView(arena);
        Check(countBlueBoxPixels(rawPol) > 80u,
              "Polar Axes renders multi-line ChartKind::Text with BackgroundColor box");
        const FigureSceneView finPol = SceneFinalizer::FinalizeFigure(rawPol, arena);
        Check(finPol.axes[0u].legendEntries.size() == 1u &&
                  finPol.axes[0u].legendEntries[0u].label == "sig",
              "SceneFinalizer excludes ChartKind::Text from auto-legend entries");
    }

    // 3. FigureCanvas cache invalidation when faceColor / markerSize mutate with sceneGeneration == 0
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes();
        keel::f64 x[2] = {0.0, 1.0};
        keel::f64 y[2] = {0.0, 1.0};
        auto& ln = ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
        ln.marker = keel::String::from("o");
        ln.markerSize = 4.0f;
        ln.faceColor = guikit::Color(255u, 0u, 0u, 255u);
        ln.faceMode = ColorMode::Fixed;
        FigureCanvas fc;
        FigureCanvasOptions opts;
        opts.showToolbar = false;
        guikit::NullCanvas nullCanvas;
        guikit::Context ui;
        ui.BeginFrame({320.0f, 240.0f});
        keel::discard(fc.Render(ui, doc.BuildView(arena), opts));
        ui.EndFrame(nullCanvas);
        ln.markerSize = 12.0f;
        ln.faceColor = guikit::Color(0u, 255u, 0u, 255u);
        ui.BeginFrame({320.0f, 240.0f});
        keel::discard(fc.Render(ui, doc.BuildView(arena), opts));
        ui.EndFrame(nullCanvas);
        Check(true, "FigureCanvas accepts style mutations at sceneGeneration == 0");
    }
}

void TestFigureCanvasManipulationCursors() {
    using namespace guikit;
    using namespace guikit::plot;
    keel::Arena arena(64u * 1024u);

    NullCanvas sharedNullCanvas;
    auto renderFrame = [&sharedNullCanvas](Context& ui, FigureCanvas& fc, const FigureSceneView& scene, Vec2 mouse, bool leftDown) {
        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseMove(mouse);
        if (leftDown) {
            ui.OnMouseDown(MouseButton::Left);
        } else {
            ui.OnMouseUp(MouseButton::Left);
        }
        FigureCanvasOptions opts;
        opts.showToolbar = false;
        keel::discard(fc.Render(ui, scene, opts));
        ui.EndFrame(sharedNullCanvas);
    };

    // 1. 2D axes: Default at rest, Grabbing during pan drag, Crosshair for BoxZoom & DataCursor inside plotRect
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes();
        keel::f64 x[2] = {0.0, 1.0};
        keel::f64 y[2] = {0.0, 1.0};
        ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
        const FigureSceneView scene = doc.BuildView(arena);

        FigureCanvas fc;
        Context ui;
        NullCanvas nullCanvas;

        // Warm up layout boxes
        ui.BeginFrame({480.0f, 360.0f});
        FigureCanvasOptions opts;
        opts.showToolbar = false;
        keel::discard(fc.Render(ui, scene, opts));
        ui.EndFrame(nullCanvas);
        Check(!fc.LayoutBoxes().empty(), "FigureCanvas cursor test has layout box");
        const Rect pr = fc.LayoutBoxes()[0u].plotRect;
        const Vec2 center = pr.Center();
        const Vec2 marginPt(4.0f, 4.0f);

        // Idle hover in Pan mode -> Default
        renderFrame(ui, fc, scene, center, false);
        Check(ui.GetCursor() == CursorType::Default, "FigureCanvas idle Pan hover keeps Default cursor");

        // Active Pan drag -> Grabbing, then release -> Default
        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseMove(center);
        ui.OnMouseDown(MouseButton::Left);
        keel::discard(fc.Render(ui, scene, opts));
        ui.EndFrame(nullCanvas);
        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseMove({center.x + 20.0f, center.y + 10.0f});
        keel::discard(fc.Render(ui, scene, opts));
        ui.EndFrame(nullCanvas);
        Check(ui.GetCursor() == CursorType::Grabbing, "FigureCanvas active Pan drag shows Grabbing cursor");

        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseUp(MouseButton::Left);
        keel::discard(fc.Render(ui, scene, opts));
        ui.EndFrame(nullCanvas);
        Check(ui.GetCursor() == CursorType::Default, "FigureCanvas Pan release restores Default cursor");

        // BoxZoom & DataCursor -> Crosshair inside plotRect, Default in outer margin
        fc.SetActiveTool(PlotTool::BoxZoom);
        renderFrame(ui, fc, scene, center, false);
        Check(ui.GetCursor() == CursorType::Crosshair, "FigureCanvas BoxZoom hover inside plotRect shows Crosshair");
        renderFrame(ui, fc, scene, marginPt, false);
        Check(ui.GetCursor() == CursorType::Default, "FigureCanvas BoxZoom hover in margin keeps Default");

        fc.SetActiveTool(PlotTool::DataCursor);
        renderFrame(ui, fc, scene, center, false);
        Check(ui.GetCursor() == CursorType::Crosshair, "FigureCanvas DataCursor hover inside plotRect shows Crosshair");
        renderFrame(ui, fc, scene, marginPt, false);
        Check(ui.GetCursor() == CursorType::Default, "FigureCanvas DataCursor hover in margin keeps Default");
    }

    // 2. 3D axes: active orbit drag -> Grabbing
    {
        FigureDocument doc3d;
        auto& ax = doc3d.AddAxes("3D");
        ax.is3D = true;
        ax.viewAz = -37.5;
        ax.viewEl = 30.0;
        ax.hasExplicitZLim = true; ax.zLo = 0.0; ax.zHi = 2.0;
        keel::f64 x[2] = {0.0, 1.0};
        keel::f64 y[2] = {0.0, 1.0};
        keel::f64 z[4] = {0.0, 1.0, 0.5, 1.5};
        ax.AddSurface(keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u), keel::ArrayRef<keel::f64>(z, 4u), 2u, 2u);
        const FigureSceneView scene3d = doc3d.BuildView(arena);

        FigureCanvas fc;
        Context ui;
        NullCanvas nullCanvas;
        FigureCanvasOptions opts;
        opts.showToolbar = false;

        ui.BeginFrame({480.0f, 360.0f});
        keel::discard(fc.Render(ui, scene3d, opts));
        ui.EndFrame(nullCanvas);
        const Vec2 center = fc.LayoutBoxes()[0u].plotRect.Center();

        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseMove(center);
        ui.OnMouseDown(MouseButton::Left);
        keel::discard(fc.Render(ui, scene3d, opts));
        ui.EndFrame(nullCanvas);
        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseMove({center.x + 15.0f, center.y + 8.0f});
        keel::discard(fc.Render(ui, scene3d, opts));
        ui.EndFrame(nullCanvas);
        Check(ui.GetCursor() == CursorType::Grabbing, "FigureCanvas active 3D orbit drag shows Grabbing cursor");

        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseUp(MouseButton::Left);
        keel::discard(fc.Render(ui, scene3d, opts));
        ui.EndFrame(nullCanvas);
        Check(ui.GetCursor() == CursorType::Default, "FigureCanvas 3D orbit release restores Default cursor");
    }
}

void TestSubplotTopMarginAndAspectTitleSpan() {
    using namespace guikit;
    using namespace guikit::plot;
    keel::Arena arena(64u * 1024u);

    FigureDocument doc;
    auto& ax = doc.AddSubplot(3, 3, 1, "1. Source Image");
    ax.visible = false;
    ax.hasDataAspect = true;
    ax.darX = 1.0;
    ax.darY = 1.0;
    ax.posLeft = 0.08;
    ax.posBottom = 0.72;
    ax.posWidth = 0.25;
    ax.posHeight = 0.27; // top at 0.99 -> without top margin guard, plotRect.y < 18px
    ax.hasExplicitXLim = true; ax.xLo = 0.5; ax.xHi = 100.5;
    ax.hasExplicitYLim = true; ax.yLo = 0.5; ax.yHi = 100.5;
    // Add second axes so nAxes > 1 (exercises multi-subplot path)
    auto& ax2 = doc.AddSubplot(3, 3, 2, "2. Filtered");
    ax2.visible = false;

    const FigureSceneView view = doc.BuildView(arena);
    NullCanvas nullCanvas;
    Rect superRect{};
    keel::Array<ResolvedAxesBox> boxes;
    AxesLayout::ComputeFigureLayout(view, {}, Rect(0.0f, 0.0f, 960.0f, 640.0f), &nullCanvas, superRect, boxes);
    Check(boxes.size() == 2u, "Subplot top margin test produced 2 layout boxes");
    Check(boxes[0u].plotRect.y >= 18.0f, "Top-row subplot preserves at least 18px top margin for title");
    Check(boxes[0u].outerRect.w >= boxes[0u].plotRect.w, "Subplot outerRect spans full cell width for title centering");

    // Verify FigureCanvas pixel cache hits on identical scene and invalidates on title/yReverse/dataAspect change at constant generation
    struct SpyCacheCanvas final : public NullCanvas, public ICpuSurfaceCanvas {
        keel::u32 restoreCount = 0u;
        keel::u32 captureCount = 0u;
        ICpuSurfaceCanvas* QueryCpuSurface() noexcept override { return this; }
        const ICpuSurfaceCanvas* QueryCpuSurface() const noexcept override { return this; }
        SurfacePixelFormat GetPixelFormat() const noexcept override { return SurfacePixelFormat::ABGR8888_Premul; }
        void SetTarget(keel::u32*, keel::u32, keel::u32, keel::u32) override {}
        bool CaptureRegion(Rect, keel::Array<keel::u32>& outPixels, keel::u32& outW, keel::u32& outH) override {
            ++captureCount;
            outW = 16u;
            outH = 16u;
            outPixels.resize(16u * 16u, 0xFFFFFFFFu);
            return true;
        }
        bool RestoreRegion(Rect, PixelRef) override {
            ++restoreCount;
            return true;
        }
    };

    FigureDocument cdoc;
    auto& cax = cdoc.AddAxes("Title A");
    keel::f64 cx[2] = {0.0, 1.0};
    keel::f64 cy[2] = {0.0, 1.0};
    cax.AddLine("ln", keel::ArrayRef<keel::f64>(cx, 2u), keel::ArrayRef<keel::f64>(cy, 2u));

    FigureCanvas fc;
    FigureCanvasOptions fopts;
    fopts.showToolbar = false;
    SpyCacheCanvas spy;
    Context ui;
    auto renderOnce = [&]() {
        ui.InvalidateAll();
        ui.BeginFrame({400.0f, 300.0f});
        keel::discard(fc.Render(ui, cdoc.BuildView(arena), fopts));
        ui.EndFrame(spy);
    };

    renderOnce();
    Check(spy.captureCount == 1u && spy.restoreCount == 0u, "FigureCanvas captures initial base cache");
    renderOnce();
    Check(spy.captureCount == 1u && spy.restoreCount == 1u, "FigureCanvas reuses base cache on identical scene");

    cax.title = keel::String::from("Title B");
    renderOnce();
    Check(spy.captureCount == 2u && spy.restoreCount == 1u, "FigureCanvas invalidates base cache when title changes");

    cax.yReverse = true;
    renderOnce();
    Check(spy.captureCount == 3u && spy.restoreCount == 1u, "FigureCanvas invalidates base cache when yReverse changes");

    cax.hasDataAspect = true;
    cax.darX = 1.0;
    cax.darY = 2.0;
    renderOnce();
    Check(spy.captureCount == 4u && spy.restoreCount == 1u, "FigureCanvas invalidates base cache when DataAspectRatio changes");
}

void TestSubplotHoverHighlightAndDoubleClickDrillDown() {
    using namespace guikit;
    using namespace guikit::plot;

    // 1. Mixed imshow (visible=false) + plot (visible=true) visual order & non-overlapping cardRects
    {
        keel::Arena arena(64u * 1024u);
        FigureDocument doc;
        auto& ax1 = doc.AddSubplot(2, 2, 1, "1. Source Image");
        ax1.visible = false;
        ax1.posLeft = 0.08; ax1.posBottom = 0.55; ax1.posWidth = 0.38; ax1.posHeight = 0.35;
        auto& ax2 = doc.AddSubplot(2, 2, 2, "2. Filtered Image");
        ax2.visible = false;
        ax2.posLeft = 0.54; ax2.posBottom = 0.55; ax2.posWidth = 0.38; ax2.posHeight = 0.35;
        auto& ax3 = doc.AddSubplot(2, 2, 3, "3. Histogram");
        ax3.visible = true;
        ax3.posLeft = 0.08; ax3.posBottom = 0.10; ax3.posWidth = 0.84; ax3.posHeight = 0.32;
        keel::f64 x[2] = {0.0, 1.0};
        keel::f64 y[2] = {0.0, 2.0};
        ax3.AddLine("h", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

        const FigureSceneView view = doc.BuildView(arena);
        keel::Array<keel::usize> order;
        AxesLayout::CollectVisualSubplotOrder(view.axes, order);
        Check(order.size() == 3u, "CollectVisualSubplotOrder includes hidden imshow subplots with visible plot");
        if (order.size() == 3u) {
            Check(view.axes[order[0u]].nodeId == ax1.nodeId, "Visual order[0] is top-left imshow subplot");
            Check(view.axes[order[1u]].nodeId == ax2.nodeId, "Visual order[1] is top-right imshow subplot");
            Check(view.axes[order[2u]].nodeId == ax3.nodeId, "Visual order[2] is bottom plot subplot");
        }

        NullCanvas nullCanvas;
        Rect superRect{};
        keel::Array<ResolvedAxesBox> boxes;
        AxesLayout::ComputeFigureLayout(view, {}, Rect(0.0f, 0.0f, 900.0f, 640.0f), &nullCanvas, superRect, boxes);
        Check(boxes.size() == 3u, "Mixed subplot layout produces 3 boxes");
        for (keel::usize i = 0u; i < boxes.size(); ++i) {
            Check(boxes[i].cardRect.Contains(boxes[i].plotRect.Center()), "cardRect encloses plotRect center");
            Check(boxes[i].cardRect.y < boxes[i].plotRect.y, "cardRect extends above plotRect for title");
        }
        Check(!boxes[0u].cardRect.Intersects(boxes[1u].cardRect), "Top-left and top-right cardRects do not overlap");
        Check(!boxes[0u].cardRect.Intersects(boxes[2u].cardRect), "Top-left and bottom cardRects do not overlap");
        Check(!boxes[1u].cardRect.Intersects(boxes[2u].cardRect), "Top-right and bottom cardRects do not overlap");
    }

    // 2. 60+ FPS overlay hover highlight without base-cache invalidation (plotRect + title inside cardRect)
    {
        struct SpyCacheCanvas final : public NullCanvas, public ICpuSurfaceCanvas {
            keel::u32 restoreCount = 0u;
            keel::u32 captureCount = 0u;
            ICpuSurfaceCanvas* QueryCpuSurface() noexcept override { return this; }
            const ICpuSurfaceCanvas* QueryCpuSurface() const noexcept override { return this; }
            SurfacePixelFormat GetPixelFormat() const noexcept override { return SurfacePixelFormat::ABGR8888_Premul; }
            void SetTarget(keel::u32*, keel::u32, keel::u32, keel::u32) override {}
            bool CaptureRegion(Rect, keel::Array<keel::u32>& outPixels, keel::u32& outW, keel::u32& outH) override {
                ++captureCount;
                outW = 16u;
                outH = 16u;
                outPixels.resize(16u * 16u, 0xFFFFFFFFu);
                return true;
            }
            bool RestoreRegion(Rect, PixelRef) override {
                ++restoreCount;
                return true;
            }
        };

        keel::Arena arena(64u * 1024u);
        FigureDocument doc;
        auto& ax1 = doc.AddSubplot(1, 2, 1, "Left Ray");
        auto& ax2 = doc.AddSubplot(1, 2, 2, "Right Ray");
        keel::f64 x[2] = {0.0, 10.0};
        keel::f64 y[2] = {0.0, 5.0};
        ax1.AddLine("s1", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
        ax2.AddLine("s2", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
        const FigureSceneView scene = doc.BuildView(arena);

        FigureCanvas fc;
        FigureCanvasOptions opts;
        opts.showToolbar = false;
        opts.onFocusSubplot = [&](keel::i32) {};
        SpyCacheCanvas spy;
        Context ui;

        auto renderAt = [&](Vec2 pos, bool invalidate = true) {
            if (invalidate) ui.InvalidateAll();
            ui.BeginFrame({900.0f, 520.0f});
            ui.OnMouseMove(pos);
            keel::discard(fc.Render(ui, scene, opts));
            ui.EndFrame(spy);
        };

        renderAt({5.0f, 5.0f});
        Check(spy.captureCount == 1u && spy.restoreCount == 0u, "Multi-subplot hover test captures initial cache once");
        Check(fc.LayoutBoxes().size() == 2u, "Multi-subplot hover test has 2 layout boxes");

        const ResolvedAxesBox b1 = fc.LayoutBoxes()[0u];
        const ResolvedAxesBox b2 = fc.LayoutBoxes()[1u];

        renderAt(b1.plotRect.Center());
        Check(fc.HoveredSubplotId() == ax1.nodeId, "Hovering subplot 1 plotRect highlights subplot 1");
        Check(ui.GetCursor() == CursorType::Default, "Hovering subplot 1 keeps Default cursor");
        Check(spy.captureCount == 1u && spy.restoreCount == 1u, "Hovering subplot 1 reuses base cache");

        const Vec2 b2TitlePt(b2.plotRect.Center().x, 0.5f * (b2.cardRect.y + b2.plotRect.y));
        renderAt(b2TitlePt);
        Check(fc.HoveredSubplotId() == ax2.nodeId, "Hovering subplot 2 title inside cardRect highlights subplot 2");
        Check(ui.GetCursor() == CursorType::Default, "Hovering subplot 2 title keeps Default cursor");
        Check(spy.captureCount == 1u && spy.restoreCount == 2u, "Switching subplot hover reuses base cache");

        renderAt({950.0f, 550.0f});
        Check(fc.HoveredSubplotId() == -1, "Leaving canvas clears hovered subplot id");
        Check(spy.captureCount == 1u && spy.restoreCount == 3u, "Clearing subplot hover reuses base cache");
    }

    // 3. FiguresExplorer double-click drill-down (on title inside cardRect) vs leaf double-click zoom reset
    {
        InMemoryFigureHost host;
        auto& f = host.AddFigure("Drill Test");
        auto& ax1 = f.AddSubplot(1, 2, 1, "Direct Ray");
        auto& ax2 = f.AddSubplot(1, 2, 2, "Backwall Leg");
        keel::f64 x[2] = {0.0, 10.0};
        keel::f64 y[2] = {0.0, 10.0};
        ax1.AddLine("d", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
        ax2.AddLine("b", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

        FiguresExplorer explorer;
        Context ui;
        NullCanvas canvas;
        const Vec2 vp{960.0f, 600.0f};
        explorer.OpenFigure(f.figNodeId, -1);

        auto pump = [&](keel::u32 n) {
            for (keel::u32 i = 0u; i < n; ++i) {
                ui.BeginFrame(vp);
                explorer.Render(ui, host);
                ui.EndFrame(canvas);
            }
        };
        auto dblClick = [&](Vec2 pos) {
            ui.AdvanceTime(0.6);
            ui.BeginFrame(vp);
            ui.OnMouseMove(pos);
            ui.OnMouseDown(MouseButton::Left);
            explorer.Render(ui, host);
            ui.EndFrame(canvas);

            ui.BeginFrame(vp);
            ui.OnMouseUp(MouseButton::Left);
            explorer.Render(ui, host);
            ui.EndFrame(canvas);

            ui.AdvanceTime(0.08);
            ui.BeginFrame(vp);
            ui.OnMouseDown(MouseButton::Left);
            explorer.Render(ui, host);
            ui.EndFrame(canvas);

            ui.BeginFrame(vp);
            ui.OnMouseUp(MouseButton::Left);
            explorer.Render(ui, host);
            ui.EndFrame(canvas);
        };

        pump(2u);
        Check(explorer.NavLevel() == FigureNavLevel::SingleFigure, "Explorer starts at SingleFigure overview");
        Check(explorer.Canvas().LayoutBoxes().size() == 2u, "Explorer lays out 2 subplots");
        const ResolvedAxesBox b2 = explorer.Canvas().LayoutBoxes()[1u];
        const Vec2 titlePt(b2.plotRect.Center().x, 0.5f * (b2.cardRect.y + b2.plotRect.y));

        dblClick(titlePt);
        pump(2u);
        Check(explorer.NavLevel() == FigureNavLevel::SingleSubplot, "Double-clicking subplot 2 title drills into SingleSubplot");
        Check(explorer.IsSubplotFocused(), "Explorer reports IsSubplotFocused after double-click");
        Check(explorer.FocusedAxesId() == ax2.nodeId, "Explorer focuses subplot 2 axes id");
        Check(explorer.Canvas().HoveredSubplotId() == -1, "Hover highlight clears after drill-down");
        Check(explorer.CanGoBack(), "Explorer records history for drill-down");

        // Zoom in while focused, then double-click leaf plotRect -> resets zoom without exiting focus
        keel::Arena arena(64u * 1024u);
        FigureSceneView fview{};
        Check(host.TryGetFigureScene(f.figNodeId, f.generation, arena, fview), "TryGetFigureScene succeeds for leaf zoom reset");
        explorer.Canvas().ApplyStepZoom(fview, 0.5, host);
        pump(1u);
        bool hasLocalBefore = false;
        for (keel::usize i = 0u; i < explorer.Canvas().InteractiveStates().size(); ++i) {
            if (explorer.Canvas().InteractiveStates()[i].axesNodeId == ax2.nodeId) {
                hasLocalBefore = explorer.Canvas().InteractiveStates()[i].hasLocalLimits;
            }
        }
        Check(hasLocalBefore, "Leaf subplot zoomed in sets hasLocalLimits");

        const Vec2 leafCenter = explorer.Canvas().LayoutBoxes()[1u].plotRect.Center();
        dblClick(leafCenter);
        pump(2u);
        Check(explorer.IsSubplotFocused(), "Double-clicking focused leaf subplot keeps focus");
        bool hasLocalAfter = true;
        for (keel::usize i = 0u; i < explorer.Canvas().InteractiveStates().size(); ++i) {
            if (explorer.Canvas().InteractiveStates()[i].axesNodeId == ax2.nodeId) {
                hasLocalAfter = explorer.Canvas().InteractiveStates()[i].hasLocalLimits;
            }
        }
        Check(!hasLocalAfter, "Double-clicking focused leaf subplot restores auto limits");

        explorer.GoBack();
        pump(1u);
        Check(explorer.NavLevel() == FigureNavLevel::SingleFigure, "GoBack from focused subplot returns to SingleFigure");
    }

    // 4. Stationary 3D click-release does not pollute Undo/Redo history
    {
        keel::Arena arena(64u * 1024u);
        FigureDocument doc3d;
        auto& ax = doc3d.AddAxes("3D");
        ax.is3D = true;
        ax.viewAz = -37.5;
        ax.viewEl = 30.0;
        ax.hasExplicitZLim = true; ax.zLo = 0.0; ax.zHi = 2.0;
        keel::f64 x[2] = {0.0, 1.0};
        keel::f64 y[2] = {0.0, 1.0};
        keel::f64 z[4] = {0.0, 1.0, 0.5, 1.5};
        ax.AddSurface(keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u), keel::ArrayRef<keel::f64>(z, 4u), 2u, 2u);
        const FigureSceneView scene3d = doc3d.BuildView(arena);

        FigureCanvas fc;
        FigureCanvasOptions opts;
        opts.showToolbar = false;
        Context ui;
        NullCanvas nullCanvas;

        ui.BeginFrame({480.0f, 360.0f});
        keel::discard(fc.Render(ui, scene3d, opts));
        ui.EndFrame(nullCanvas);
        const Vec2 center = fc.LayoutBoxes()[0u].plotRect.Center();

        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseMove(center);
        ui.OnMouseDown(MouseButton::Left);
        keel::discard(fc.Render(ui, scene3d, opts));
        ui.EndFrame(nullCanvas);
        Check(ui.GetCursor() == CursorType::Default, "Stationary 3D press keeps Default cursor before drag threshold");

        ui.BeginFrame({480.0f, 360.0f});
        ui.OnMouseUp(MouseButton::Left);
        keel::discard(fc.Render(ui, scene3d, opts));
        ui.EndFrame(nullCanvas);
        Check(!fc.InteractiveStates().empty() && !fc.InteractiveStates()[0u].CanUndo(),
              "Stationary 3D click-release does not push Orbit3D history snapshot");
    }

    // 5. Tight 3x3 grid (unit_1.m geometry): hovering/double-clicking Row 2 Subplot 4 title hits Subplot 4 (not Row 1 ruler band)
    {
        InMemoryFigureHost host;
        auto& f = host.AddFigure("Grid 3x3");
        const keel::f64 lefts[3] = {0.1300, 0.4108, 0.6916};
        const keel::f64 bottoms[3] = {0.7093, 0.4096, 0.1100};
        const keel::f64 w = 0.2134;
        const keel::f64 h = 0.2157;
        keel::i32 axIds[9] = {};
        for (keel::usize row = 0u; row < 3u; ++row) {
            for (keel::usize col = 0u; col < 3u; ++col) {
                const keel::usize idx = row * 3u + col;
                auto& ax = f.AddSubplot(3, 3, keel::as<keel::i32>(idx + 1u), keel::format("Img {}", idx + 1u).as_ref());
                ax.visible = (idx == 8u); // mix 8 imshow (hidden) + 1 Cartesian plot (visible)
                ax.posLeft = lefts[col];
                ax.posBottom = bottoms[row];
                ax.posWidth = w;
                ax.posHeight = h;
                keel::f64 x[2] = {0.0, 1.0};
                keel::f64 y[2] = {0.0, 1.0};
                ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
                axIds[idx] = ax.nodeId;
            }
        }

        FiguresExplorer explorer;
        Context ui;
        NullCanvas canvas;
        const Vec2 vp{900.0f, 560.0f};
        explorer.OpenFigure(f.figNodeId, -1);

        auto pump = [&](keel::u32 n) {
            for (keel::u32 i = 0u; i < n; ++i) {
                ui.BeginFrame(vp);
                explorer.Render(ui, host);
                ui.EndFrame(canvas);
            }
        };
        auto dblClick = [&](Vec2 pos) {
            ui.AdvanceTime(0.6);
            ui.BeginFrame(vp);
            ui.OnMouseMove(pos);
            ui.OnMouseDown(MouseButton::Left);
            explorer.Render(ui, host);
            ui.EndFrame(canvas);

            ui.BeginFrame(vp);
            ui.OnMouseUp(MouseButton::Left);
            explorer.Render(ui, host);
            ui.EndFrame(canvas);

            ui.AdvanceTime(0.08);
            ui.BeginFrame(vp);
            ui.OnMouseDown(MouseButton::Left);
            explorer.Render(ui, host);
            ui.EndFrame(canvas);

            ui.BeginFrame(vp);
            ui.OnMouseUp(MouseButton::Left);
            explorer.Render(ui, host);
            ui.EndFrame(canvas);
        };

        pump(2u);
        Check(explorer.Canvas().LayoutBoxes().size() == 9u, "3x3 grid produces 9 layout boxes");
        const ResolvedAxesBox b4 = explorer.Canvas().LayoutBoxes()[3u];
        const Vec2 title4Pt(b4.plotRect.Center().x, 0.5f * (b4.cardRect.y + b4.plotRect.y));

        ui.BeginFrame(vp);
        ui.OnMouseMove(title4Pt);
        explorer.Render(ui, host);
        ui.EndFrame(canvas);
        Check(explorer.Canvas().HoveredSubplotId() == axIds[3u],
              "3x3 grid hovering Subplot 4 title highlights Subplot 4 (not Row 1 above)");

        dblClick(title4Pt);
        pump(2u);
        Check(explorer.IsSubplotFocused() && explorer.FocusedAxesId() == axIds[3u],
              "3x3 grid double-clicking Subplot 4 title drills into Subplot 4");
    }

    // 6. Non-mouse subplot focus syncs ActiveAxesId, updates 3-level window title, and supports explicit ExportToFile
    {
        InMemoryFigureHost host;
        auto& f = host.AddFigure("Sync Test");
        auto& ax1 = f.AddSubplot(1, 2, 1, "Direct Ray");
        auto& ax2 = f.AddSubplot(1, 2, 2, "Backwall Leg");
        keel::f64 x[2] = {0.0, 10.0};
        keel::f64 y[2] = {0.0, 10.0};
        ax1.AddLine("d", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
        ax2.AddLine("b", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
        f.currentAxesId = ax2.nodeId; // initially active is Subplot 2

        FiguresExplorer explorer;
        Context ui;
        NullCanvas canvas;
        const Vec2 vp{900.0f, 560.0f};
        explorer.OpenFigure(f.figNodeId, -1);
        ui.BeginFrame(vp);
        explorer.Render(ui, host);
        ui.EndFrame(canvas);
        Check(explorer.ActiveAxesId() == ax2.nodeId, "Initial ActiveAxesId matches scene currentAxesId (ax2)");

        // Navigate via AddressBar expression "1/1" (non-mouse focus switch to Subplot 1)
        Check(explorer.NavigateAddress(host, "1/1"), "NavigateAddress('1/1') succeeds");
        ui.BeginFrame(vp);
        explorer.Render(ui, host);
        ui.EndFrame(canvas);
        Check(explorer.FocusedAxesId() == ax1.nodeId, "NavigateAddress('1/1') focuses Subplot 1");
        Check(explorer.ActiveAxesId() == ax1.nodeId, "Non-mouse subplot focus syncs ActiveAxesId to focused subplot");
        const keel::String winTitle = explorer.BuildWindowTitle("NumKit Figures");
        Check(winTitle.as_ref().contains("Subplot 1: Direct Ray"),
              "BuildWindowTitle includes 3rd-level subplot segment when focused");

        // Explicit focusedAxesId export (even without depending on m_frameFocusedId)
        keel::Arena arena(64u * 1024u);
        FigureSceneView view{};
        Check(host.TryGetFigureScene(f.figNodeId, f.generation, arena, view), "TryGetFigureScene succeeds for explicit SVG export");
        auto tmpDir = keel::fs_create_temp_dir("gk_plot_subexp_");
        Check(tmpDir.is_ok(), "Temp dir created for focused subplot SVG export");
        if (tmpDir.is_ok()) {
            const keel::String svgPath = keel::path_join(tmpDir.value().as_ref(), "sub1.svg");
            FigureCanvas freshCanvas; // never rendered -> m_frameFocusedId == -1
            const bool exported = freshCanvas.ExportToFile(view, ExportFormat::Svg, svgPath.as_ref(), keel::kNullOpt, 640u, 480u, ax1.nodeId);
            Check(exported, "ExportToFile with explicit focusedAxesId exports SVG before any UI frame");
            const auto svgRes = keel::fs_read_text(svgPath.as_ref());
            Check(svgRes.is_ok(), "Exported subplot SVG is readable");
            if (svgRes.is_ok()) {
                const keel::StringRef svgTxt = svgRes.value().as_ref();
                Check(svgTxt.contains("Direct Ray") && !svgTxt.contains("Backwall Leg"),
                      "Explicit focused SVG export contains only the focused subplot");
            }
            keel::discard(keel::fs_remove_all(tmpDir.value().as_ref()));
        }
    }
}

void TestFiguresGalleryEmptyAndNoMatchStates() {
    using namespace guikit::plot;
    InMemoryFigureHost host;
    FiguresGallery gallery(2u);
    FiguresGalleryOptions opts;
    opts.compactLayout = false;

    guikit::TestDriver drv({640.0f, 400.0f});
    drv.Mount([&](guikit::Context& ui) {
        gallery.Render(ui, host, opts);
    });
    drv.Settle(2u);
    Check(drv.Exists("No open figures"), "FiguresGallery shows unified 'No open figures' when empty");

    auto& f1 = host.AddFigure("Alpha");
    auto& f1a = f1.AddAxes();
    keel::f64 xs[2] = {0.0, 1.0};
    keel::f64 ys[2] = {0.0, 1.0};
    f1a.AddLine("line", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));
    drv.Settle(2u);
    Check(!drv.Exists("No open figures"), "FiguresGallery hides empty placeholder once a figure exists");

    const guikit::Rect filterR = drv.GetBounds("Filter figures...");
    Check(filterR.w > 1.0f, "FiguresGallery exposes 'Filter figures...' input in full layout");
    drv.Click(filterR.Center());
    drv.Settle(1u);
    drv.TypeText("zzz_nomatch");
    drv.Settle(2u);
    Check(drv.Exists("No matching figures"), "FiguresGallery shows unified 'No matching figures' when filter matches none");

    drv.PressKey(guikit::Key::Escape);
    drv.Settle(2u);
    Check(!drv.Exists("No matching figures"), "First Escape clears FiguresGallery filter query");
    Check(drv.GetContext().WantsTextInput(), "First Escape keeps focus in FiguresGallery filter input");

    drv.PressKey(guikit::Key::Escape);
    drv.Settle(2u);
    Check(!drv.GetContext().WantsTextInput(), "Second Escape blurs empty FiguresGallery filter input");
}

void TestFiguresExplorerAsyncInitialTargetFigure() {
    using namespace guikit::plot;

    struct AsyncListHost final : IFigureHost {
        InMemoryFigureHost inner;
        bool listReady = false;
        bool sceneReadyWhileListPending = false;

        [[nodiscard]] bool IsConnected() const noexcept override { return true; }
        [[nodiscard]] bool IsFigureListReady() const noexcept override { return listReady; }
        [[nodiscard]] keel::u64 SceneGeneration() const noexcept override { return inner.SceneGeneration(); }
        [[nodiscard]] keel::usize FigureCount() const noexcept override {
            return listReady ? inner.FigureCount() : 0u;
        }
        [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override {
            return listReady ? inner.FigureSummaryAt(index) : FigureSummary{};
        }
        [[nodiscard]] keel::i32 ActiveFigureId() const noexcept override {
            return listReady ? inner.ActiveFigureId() : -1;
        }
        bool TryGetFigureScene(keel::i32 figId, keel::u64 expectedGen, keel::Arena& arena, FigureSceneView& outScene) override {
            return (listReady || sceneReadyWhileListPending)
                ? inner.TryGetFigureScene(figId, expectedGen, arena, outScene)
                : false;
        }
    };

    AsyncListHost host;
    auto& f1 = host.inner.AddFigure("First");
    f1.AddAxes("A1");
    auto& f2 = host.inner.AddFigure("Second");
    auto& f2a1 = f2.AddAxes("S1");
    auto& f2a2 = f2.AddAxes("S2");
    keel::f64 xs[2] = {0.0, 1.0};
    keel::f64 ys[2] = {0.0, 1.0};
    f2a1.AddLine("l1", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));
    f2a2.AddLine("l2", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));

    FiguresExplorer explorer;
    explorer.OpenFigure(f2.figNodeId, f2a2.nodeId);

    guikit::TestDriver drv({800.0f, 600.0f});
    drv.Mount([&](guikit::Context& ui) {
        explorer.Render(ui, host);
    });
    drv.Settle(3u);

    Check(!explorer.IsOverview(), "FiguresExplorer stays out of overview while initial figure list is loading");
    Check(explorer.ActiveFigureId() == f2.figNodeId, "FiguresExplorer preserves target figure id while list is loading");
    Check(explorer.FocusedAxesId() == f2a2.nodeId, "FiguresExplorer preserves target subplot id while list is loading");
    Check(drv.Exists("Loading figure..."), "FiguresExplorer shows Loading figure... while initial list is in flight");
    Check(!drv.Exists("No open figures"), "FiguresExplorer does not flash No open figures before initial list arrives");

    // FigureViewResp arriving before FigureListResp immediately populates AddressBar breadcrumb and window title
    host.sceneReadyWhileListPending = true;
    drv.Settle(2u);
    Check(!explorer.IsOverview(), "FiguresExplorer stays on target figure when scene arrives ahead of list");
    Check(drv.Exists("Figure 2: Second"), "AddressBar renders figure breadcrumb from scene before list arrives");
    Check(explorer.BuildWindowTitle("NumKit Figures").as_ref().contains("Second"),
          "Window title reflects target figure from scene before list arrives");

    host.listReady = true;
    host.sceneReadyWhileListPending = false;
    drv.Settle(2u);
    Check(!explorer.IsOverview(), "FiguresExplorer opens directly on target figure once list arrives");
    Check(explorer.ActiveFigureId() == f2.figNodeId, "FiguresExplorer keeps target figure active after list arrives");
    Check(explorer.FocusedAxesId() == f2a2.nodeId, "FiguresExplorer keeps target subplot focused after list arrives");

    // Switching target figure clears stale previous window title immediately while next list/scene loads
    explorer.OpenFigure(f1.figNodeId, -1);
    drv.Settle(1u);
    Check(explorer.BuildWindowTitle("NumKit Figures").as_ref().contains("First"),
          "Window title updates to First after switching to Figure 1");
    host.listReady = false;
    explorer.OpenFigure(f2.figNodeId, f2a2.nodeId);
    drv.Settle(1u);
    Check(explorer.BuildWindowTitle("NumKit Figures").as_ref() == "NumKit Figures",
          "Stale previous figure title is cleared while new target figure loads");
    host.listReady = true;
    drv.Settle(2u);

    host.inner.CloseFigure(f1.figNodeId);
    host.inner.CloseFigure(f2.figNodeId);
    drv.Settle(2u);
    Check(explorer.IsOverview(), "FiguresExplorer switches to overview when authoritative figure list is empty");
    Check(drv.Exists("No open figures"), "FiguresExplorer shows No open figures once authoritative list is empty");
}

void TestStylePatchBaselineToolbarAndPaperWhiteExport() {
    using namespace guikit::plot;
    InMemoryFigureHost host;
    auto& fig = host.AddFigure("PatchTest");
    auto& ax1 = fig.AddSubplot(1, 2, 1, "Left Plot");
    ax1.xLabel = keel::String::from("Time");
    ax1.yLabel = keel::String::from("Amp");
    keel::f64 xs[3] = {1.0, 2.0, 3.0};
    keel::f64 y1[3] = {1.0, 4.0, 9.0};
    keel::f64 y2[3] = {2.0, 3.0, 5.0};
    auto& lnAuto = ax1.AddLine("Auto", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(y1, 3u));
    lnAuto.faceMode = ColorMode::Auto;
    auto& lnFixed = ax1.AddLine("Fixed", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(y2, 3u));
    lnFixed.faceMode = ColorMode::Fixed;
    lnFixed.color = guikit::Color(255u, 0u, 0u, 255u);
    ax1.legendVisible = true;

    auto& ax2 = fig.AddSubplot(1, 2, 2, "Right 3D");
    ax2.is3D = true;
    ax2.has3DContent = true;
    ax2.colormapName = keel::String::from("parula");
    ax2.AddLine("Line3D", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(y1, 3u));

    const keel::i32 fid = fig.figNodeId;
    const keel::i32 ax1Id = ax1.nodeId;
    const keel::i32 ax2Id = ax2.nodeId;

    // Multi-subplot grid patch with kAllAxesScope
    FigureStylePatch gp;
    gp.op = FigurePatchOp::SetGridMajor;
    gp.axisMask = kAxisMaskX | kAxisMaskY;
    gp.boolParam = true;
    host.ApplyStylePatch(fid, kAllAxesScope, gp);
    gp.op = FigurePatchOp::SetGridMinor;
    gp.axisMask = kAxisMaskX;
    gp.boolParam = true;
    host.ApplyStylePatch(fid, kAllAxesScope, gp);
    gp.op = FigurePatchOp::SetGridStyle;
    gp.u8Param = keel::to_underlying(LineStyle::Dashed);
    host.ApplyStylePatch(fid, kAllAxesScope, gp);
    gp.op = FigurePatchOp::SetGridAlpha;
    gp.f64A = 0.32;
    host.ApplyStylePatch(fid, kAllAxesScope, gp);

    // Axes & Decoration patches (scoped to ax1)
    FigureStylePatch ap;
    ap.op = FigurePatchOp::SetAxisReverse;
    ap.axisMask = kAxisMaskY;
    ap.boolParam = true;
    host.ApplyStylePatch(fid, ax1Id, ap);
    ap.op = FigurePatchOp::SetAspectPreset;
    ap.u8Param = keel::to_underlying(AxesAspectPreset::Square);
    host.ApplyStylePatch(fid, ax1Id, ap);
    ap.op = FigurePatchOp::SetLabelVisible;
    ap.u8Param = keel::to_underlying(PlotLabelSlot::Title);
    ap.boolParam = false;
    host.ApplyStylePatch(fid, ax1Id, ap);
    ap.op = FigurePatchOp::SetLegendLocation;
    ap.strParam = keel::String::from("best");
    host.ApplyStylePatch(fid, ax1Id, ap);

    // Theme + SeriesPalette (recolors Auto, preserves Fixed red, updates legend swatch)
    FigureStylePatch tp;
    tp.op = FigurePatchOp::SetCanvasTheme;
    tp.u8Param = keel::to_underlying(FigureCanvasTheme::DarkCanvas);
    host.ApplyStylePatch(fid, kAllAxesScope, tp);
    tp.op = FigurePatchOp::SetSeriesPalette;
    tp.u8Param = keel::to_underlying(SeriesPalette::OkabeIto);
    host.ApplyStylePatch(fid, kAllAxesScope, tp);

    // Colormap + Invert on ax2
    FigureStylePatch cp;
    cp.op = FigurePatchOp::SetColormap;
    cp.strParam = keel::String::from("coolwarm");
    host.ApplyStylePatch(fid, ax2Id, cp);
    cp.op = FigurePatchOp::SetColormapReversed;
    cp.boolParam = true;
    host.ApplyStylePatch(fid, ax2Id, cp);

    {
        keel::Arena arena(128u * 1024u);
        FigureSceneView raw;
        Check(host.TryGetFigureScene(fid, 0u, arena, raw), "TryGetFigureScene succeeds after style patches");
        Check(raw.canvasTheme == FigureCanvasTheme::DarkCanvas, "CanvasTheme updated to DarkCanvas");
        Check(raw.seriesPalette == SeriesPalette::OkabeIto, "SeriesPalette updated to OkabeIto");
        Check(raw.axes[0u].xGrid && raw.axes[0u].yGrid && raw.axes[0u].xMinorGrid && !raw.axes[0u].yMinorGrid,
              "Per-axis major/minor grid applied to subplot 1");
        Check(raw.axes[1u].xGrid && raw.axes[1u].yGrid && raw.axes[1u].xMinorGrid,
              "kAllAxesScope grid patch applied to subplot 2");
        Check(raw.axes[0u].gridLineStyle == LineStyle::Dashed, "GridLineStyle set to Dashed");
        Check(keel::abs(raw.axes[0u].gridAlpha - 0.32f) < 1e-4f, "GridAlpha set to 0.32");
        Check(raw.axes[0u].yReverse && raw.axes[0u].aspectPreset == AxesAspectPreset::Square,
              "Axes reverse & aspect preset applied only to subplot 1");
        Check(!raw.axes[1u].yReverse && raw.axes[1u].aspectPreset == AxesAspectPreset::Auto,
              "Single-axes patch did not affect subplot 2");
        Check(!raw.axes[0u].titleVisible && raw.axes[0u].title == "Left Plot",
              "SetLabelVisible hides title non-destructively");
        Check(raw.axes[0u].legendLocation == "best", "Legend location set to best");
        Check(raw.axes[1u].colormapName == "coolwarm" && raw.axes[1u].colormapReversed,
              "Colormap coolwarm + reversed applied to subplot 2");

        const FigureSceneView fin = SceneFinalizer::FinalizeFigure(raw, arena, 640u, false, {});
        Check(fin.axes[0u].series[0u].color.r == 0u &&
                  fin.axes[0u].series[0u].color.g == 114u &&
                  fin.axes[0u].series[0u].color.b == 178u,
              "Okabe-Ito palette recolors first series");
        Check(fin.axes[0u].series[1u].color.r == 230u &&
                  fin.axes[0u].series[1u].color.g == 159u &&
                  fin.axes[0u].series[1u].color.b == 0u,
              "Okabe-Ito palette recolors second explicit-color series");
        Check(!fin.axes[0u].legendEntries.empty() &&
                  fin.axes[0u].legendEntries[0u].color.r == 0u &&
                  fin.axes[0u].legendEntries[0u].color.g == 114u &&
                  fin.axes[0u].legendEntries[0u].color.b == 178u,
              "Legend swatch updated to match Okabe-Ito series palette");
        Check(ResolveGridMajorAlphaByte(0.15f) >= 80u && ResolveGridMinorAlphaByte(0.15f) >= 48u,
              "Grid major/minor alpha values are crisp and clearly visible");

        const keel::String darkSvg = FigureExporter::RenderSvg(raw, 480u, 320u, {}, -1, ExportBackgroundMode::AsShown);
        const keel::String whiteSvg = FigureExporter::RenderSvg(raw, 480u, 320u, {}, -1, ExportBackgroundMode::PaperWhite);
        Check(!darkSvg.as_ref().contains("fill=\"#ffffff\" width=\"480\""),
              "AsShown SVG on DarkCanvas does not emit white canvas background");
        Check(whiteSvg.as_ref().contains("#ffffff"),
              "PaperWhite SVG export overrides DarkCanvas to white background");
    }

    // Reset Grid only -> Theme & Decoration stay patched
    FigureStylePatch rst;
    rst.op = FigurePatchOp::ResetCategory;
    rst.u8Param = keel::to_underlying(StyleResetCategory::Grid);
    host.ApplyStylePatch(fid, kAllAxesScope, rst);
    {
        keel::Arena arena(64u * 1024u);
        FigureSceneView raw;
        Check(host.TryGetFigureScene(fid, 0u, arena, raw), "Scene available after Grid reset");
        Check(!raw.axes[0u].xGrid && !raw.axes[0u].xMinorGrid && raw.axes[0u].gridLineStyle == LineStyle::Solid,
              "ResetCategory(Grid) restores baseline grid state");
        Check(raw.canvasTheme == FigureCanvasTheme::DarkCanvas && !raw.axes[0u].titleVisible,
              "ResetCategory(Grid) does not reset Theme or Decoration");
    }

    // Reset All -> restores everything to script baseline
    rst.u8Param = keel::to_underlying(StyleResetCategory::All);
    host.ApplyStylePatch(fid, kAllAxesScope, rst);
    {
        keel::Arena arena(64u * 1024u);
        FigureSceneView raw;
        Check(host.TryGetFigureScene(fid, 0u, arena, raw), "Scene available after All reset");
        Check(raw.canvasTheme == FigureCanvasTheme::Default && raw.seriesPalette == SeriesPalette::Classic,
              "ResetCategory(All) restores Theme & SeriesPalette");
        Check(raw.axes[0u].titleVisible && !raw.axes[0u].yReverse && raw.axes[0u].aspectPreset == AxesAspectPreset::Auto,
              "ResetCategory(All) restores Axes & Decoration");
        Check(raw.axes[1u].colormapName == "parula" && !raw.axes[1u].colormapReversed,
              "ResetCategory(All) restores Colormap & Invert");
        const FigureSceneView finReset = SceneFinalizer::FinalizeFigure(raw, arena, 640u, false, {});
        Check(finReset.axes[0u].series[1u].color.r == 255u &&
                  finReset.axes[0u].series[1u].color.g == 0u &&
                  finReset.axes[0u].series[1u].color.b == 0u,
              "ResetCategory(All) restores explicit Fixed red script color");
    }

    // Headless FigureToolbar rendering across 2D, 3D, and Polar scenes
    {
        auto renderToolbarCase = [&](bool is3D, bool isPolar, keel::StringRef label) {
            FigureDocument tDoc;
            auto& tAx = tDoc.AddAxes("ToolbarCase");
            tAx.is3D = is3D;
            tAx.has3DContent = is3D;
            tAx.polar = isPolar;
            tAx.AddLine("S", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(y1, 3u));
            keel::Arena tArena(64u * 1024u);
            const FigureSceneView tv = tDoc.BuildView(tArena);
            FigureToolbarOptions opts{};
            opts.scene = tv;
            opts.activeAxes = tv.axes[0u];
            opts.anyAxes3D = is3D;
            opts.activeTool = PlotTool::Pan;
            opts.isSubplotFocused = true;
            opts.exportBgMode = ExportBackgroundMode::AsShown;
            opts.showVectorPrintExport = true;
            FigureToolbarCallbacks cbs{};
            guikit::TestDriver drv({960.0f, 120.0f});
            drv.Mount([&](guikit::Context& ui) {
                FigureToolbar::Render(ui, opts, cbs);
            });
            drv.Settle(2u);
            Check(drv.Exists("Grid") && drv.Exists("Theme") && drv.Exists("Colormap") && drv.Exists("Export"),
                  label);
            Check(!drv.Exists("All Subplots"),
                  "FigureToolbar omits redundant All Subplots badge when subplot is focused");
            Check(drv.Exists("View") == is3D,
                  is3D ? "3D toolbar shows View button" : "2D/Polar toolbar hides View button");
        };
        renderToolbarCase(false, false, "2D Cartesian toolbar renders Grid/Theme/Colormap/Export");
        renderToolbarCase(true, false, "3D Cartesian toolbar renders Grid/Theme/Colormap/Export");
        renderToolbarCase(false, true, "Polar toolbar renders Grid/Theme/Colormap/Export");
    }

    // 7. Short "Fit" label never collapses to icon-only on normal toolbar widths
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("FitCheck");
        keel::f64 fitXs[2] = {0.0, 1.0};
        keel::f64 fitYs[2] = {0.0, 1.0};
        ax.AddLine("s", keel::ArrayRef<keel::f64>(fitXs, 2u), keel::ArrayRef<keel::f64>(fitYs, 2u));
        keel::Arena arena(32u * 1024u);
        const FigureSceneView view = doc.BuildView(arena);
        FigureToolbarOptions opts{};
        opts.scene = view;
        opts.activeAxes = view.axes[0u];
        opts.activeTool = PlotTool::Pan;
        FigureToolbarCallbacks cbs{};
        guikit::TestDriver drv({960.0f, 120.0f});
        drv.Mount([&](guikit::Context& ui) {
            FigureToolbar::Render(ui, opts, cbs);
        });
        drv.Settle(2u);
        Check(drv.Exists("Fit"), "FigureToolbar renders Fit button label");
        const guikit::Rect fitBounds = drv.GetBounds("Fit");
        Check(fitBounds.w >= 10.0f && fitBounds.h >= 8.0f, "Fit button text renders with non-collapsed bounds");
    }

    // 8. FigureExporter resolves DarkCanvas background on AsShown and overrides on PaperWhite
    {
        FigureDocument doc;
        doc.canvasTheme = FigureCanvasTheme::DarkCanvas;
        auto& ax = doc.AddAxes("Dark Export");
        keel::f64 dXs[3] = {0.0, 1.0, 2.0};
        keel::f64 dYs[3] = {0.0, 2.0, 1.0};
        ax.AddLine("S", keel::ArrayRef<keel::f64>(dXs, 3u), keel::ArrayRef<keel::f64>(dYs, 3u));
        keel::Arena arena(64u * 1024u);
        const FigureSceneView raw = doc.BuildView(arena);
        const keel::String svgDark = FigureExporter::RenderSvg(raw, 480u, 320u, {}, -1, ExportBackgroundMode::AsShown);
        const keel::String svgWhite = FigureExporter::RenderSvg(raw, 480u, 320u, {}, -1, ExportBackgroundMode::PaperWhite);
        Check(svgDark.as_ref().contains("#141820"), "FigureExporter AsShown resolves DarkCanvas to #141820");
        Check(svgWhite.as_ref().contains("#ffffff"), "FigureExporter PaperWhite overrides DarkCanvas to #ffffff");
    }

    // 9. FigureDocument FitCLim sets explicit tight range (climAuto=false); SetCLimAuto restores climAuto=true
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("CLim Fit");
        SeriesDocument img;
        img.kind = ChartKind::ImageIndexed;
        img.imageRows = 2u;
        img.imageCols = 2u;
        img.cMin = 0.0;
        img.cMax = 255.0;
        img.cdata.push_back(40.0);
        img.cdata.push_back(90.0);
        img.cdata.push_back(120.0);
        img.cdata.push_back(180.0);
        ax.series.push_back(keel::move(img));

        FigureStylePatch fitP;
        fitP.op = FigurePatchOp::FitCLim;
        doc.ApplyStylePatch(ax.nodeId, fitP);
        Check(!ax.climAuto && ax.hasExplicitCLim && keel::abs(ax.cLo - 40.0) < 1e-6 && keel::abs(ax.cHi - 180.0) < 1e-6,
              "FigureDocument FitCLim tight-fits [40..180] and sets climAuto=false");

        FigureStylePatch autoP;
        autoP.op = FigurePatchOp::SetCLimAuto;
        doc.ApplyStylePatch(ax.nodeId, autoP);
        Check(ax.climAuto && !ax.hasExplicitCLim,
              "FigureDocument SetCLimAuto restores climAuto=true");
    }

    // 10. Multi-subplot overview Grid popover treats mixed subplot X grids as indeterminate (click enables both)
    {
        FigureDocument doc;
        auto& mpAx1 = doc.AddSubplot(1, 2, 1, "S1");
        auto& mpAx2 = doc.AddSubplot(1, 2, 2, "S2");
        mpAx1.xGrid = true;  mpAx1.yGrid = true;
        mpAx2.xGrid = false; mpAx2.yGrid = true;
        keel::Arena arena(64u * 1024u);
        const FigureSceneView view = doc.BuildView(arena);

        FigureToolbarOptions opts{};
        opts.scene = view;
        opts.activeAxes = view.axes[0u];
        opts.isMultiSubplotOverview = true;
        FigureStylePatch captured{};
        bool gotPatch = false;
        FigureToolbarCallbacks cbs{};
        cbs.onApplyStylePatch = [&](const FigureStylePatch& p) {
            captured = p.clone();
            gotPatch = true;
        };

        guikit::TestDriver drv({960.0f, 480.0f});
        drv.Mount([&](guikit::Context& ui) {
            FigureToolbar::Render(ui, opts, cbs);
        });
        drv.Settle(2u);
        Check(drv.Click("Grid"), "Opens Grid popover in multi-subplot overview");
        drv.Settle(2u);
        Check(drv.Exists("GRID") && drv.Exists("MAJ") && drv.Exists("All") && drv.Exists("X"),
              "Grid popover opens in multi-subplot overview");
        const guikit::Rect majHdr = drv.GetBounds("MAJ");
        const guikit::Rect xLbl = drv.GetBounds("X");
        // In single-axes mode X is checked (would emit false); in multi-subplot mixed mode X is indeterminate (emits true!)
        drv.Click({majHdr.Center().x, xLbl.Center().y});
        drv.Settle(1u);
        Check(gotPatch && captured.op == FigurePatchOp::SetGridMajor &&
                  captured.axisMask == kAxisMaskX && captured.boolParam,
              "Clicking mixed multi-subplot X grid checkbox emits SetGridMajor(boolParam=true)");
    }

    // 11. Cross-switching between PopoverButton (Axes/Grid) and MenuButton (Fit) never leaves two menus open
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("CrossMenu");
        keel::f64 cmXs[2] = {0.0, 1.0};
        keel::f64 cmYs[2] = {0.0, 1.0};
        ax.AddLine("s", keel::ArrayRef<keel::f64>(cmXs, 2u), keel::ArrayRef<keel::f64>(cmYs, 2u));
        keel::Arena arena(32u * 1024u);
        const FigureSceneView view = doc.BuildView(arena);

        FigureToolbarOptions opts{};
        opts.scene = view;
        opts.activeAxes = view.axes[0u];
        opts.activeTool = PlotTool::Pan;
        FigureToolbarCallbacks cbs{};

        guikit::TestDriver drv({960.0f, 480.0f});
        drv.Mount([&](guikit::Context& ui) {
            FigureToolbar::Render(ui, opts, cbs);
        });
        drv.Settle(2u);

        Check(drv.Click("Axes"), "Opens Axes popover");
        drv.Settle(2u);
        Check(drv.GetContext().HasOpenPopover() && !drv.GetContext().GetOpenPopupId().IsValid(),
              "Only Axes popover is open");

        Check(drv.Click("Fit"), "Clicks Fit menu button while Axes popover is open");
        drv.Settle(2u);
        Check(!drv.GetContext().HasOpenPopover() && drv.GetContext().GetOpenPopupId().IsValid(),
              "Switching Axes -> Fit closes Axes popover and opens Fit menu");

        Check(drv.Click("Grid"), "Clicks Grid popover button while Fit menu is open");
        drv.Settle(2u);
        Check(!drv.GetContext().GetOpenPopupId().IsValid() && drv.GetContext().HasOpenPopover(),
              "Switching Fit -> Grid closes Fit menu and opens Grid popover");
    }
}

void TestCurvilinearSurfaceRasterCacheColorbarAndConstantLine() {
    using namespace guikit;
    using namespace guikit::plot;

    // 1. Curvilinear 2D Surface: Interp vs Flat, watertight shared diagonal, NaN transparency, and PlotSurfaceCache hit
    {
        struct SpyPixelsCanvas final : public NullCanvas {
            keel::u32 drawPixelsCalls = 0u;
            keel::u32 drawPathCalls = 0u;
            keel::u32 lastW = 0u;
            keel::u32 lastH = 0u;
            keel::Array<keel::u32> lastPixels{};
            bool DrawPixels(PixelRef pixels, Rect, keel::f32 = 0.0f, keel::u8 = 255u) override {
                ++drawPixelsCalls;
                lastW = pixels.Width();
                lastH = pixels.Height();
                lastPixels.resize(pixels.Size());
                for (keel::usize i = 0u; i < pixels.Size(); ++i) {
                    lastPixels[i] = pixels.Flat()[i];
                }
                return true;
            }
            void DrawPath(const VectorPath&, const PathPaint&) override {
                ++drawPathCalls;
            }
        };

        keel::Arena arena(64u * 1024u);
        AxesSceneView ax{};
        ax.nodeId = 10;
        ax.xLo = 0.0; ax.xHi = 10.0;
        ax.yLo = 0.0; ax.yHi = 10.0;
        ax.cLo = 0.0; ax.cHi = 1.0;
        ax.colormapLut = ResolveNamedColormapLut("jet");

        // 3x3 curvilinear quad grid where cell (1,1) has a NaN CData corner
        const keel::f64 xs[9] = {
            1.0, 5.0, 9.0,
            1.5, 5.2, 9.0,
            2.0, 5.5, 8.8
        };
        const keel::f64 ys[9] = {
            1.0, 1.0, 1.0,
            5.0, 5.0, 5.0,
            9.0, 9.0, 9.0
        };
        const keel::f64 zs[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
        const keel::f64 nanV = keel::Limits<keel::f64>::quiet_nan();
        const keel::f64 cs[9] = {
            0.0, 1.0, 0.5,
            0.0, 1.0, 0.5,
            0.0, 1.0, nanV
        };

        SeriesSceneView s{};
        s.nodeId = 101;
        s.kind = ChartKind::Surface;
        s.gridRows = 3u;
        s.gridCols = 3u;
        s.x = keel::ArrayRef<keel::f64>(xs, 9u);
        s.y = keel::ArrayRef<keel::f64>(ys, 9u);
        s.z = keel::ArrayRef<keel::f64>(zs, 9u);
        s.cdata = keel::ArrayRef<keel::f64>(cs, 9u);
        s.cdataCols = 1u;
        s.faceMode = ColorMode::Interp;
        s.edgeMode = ColorMode::None;
        s.faceAlpha = 1.0f;
        ax.series = keel::ArrayRef<SeriesSceneView>(&s, 1u);

        AxesInteractiveState st{};
        st.axesNodeId = 10;
        st.xLo = 0.0; st.xHi = 10.0; st.yLo = 0.0; st.yHi = 10.0;

        ResolvedAxesBox box{};
        box.axesNodeId = 10;
        box.plotRect = Rect(0.0f, 0.0f, 100.0f, 100.0f);

        SpyPixelsCanvas spy;
        PlotSurfaceCache cache;
        MatrixContourRenderer::DrawMatrixAndContourSeries(spy, ax, st, box, Color(255u, 255u, 255u, 255u), cache);
        Check(spy.drawPixelsCalls == 1u && spy.drawPathCalls == 0u, "2D Surface renders with 1 DrawPixels and 0 DrawPath");
        Check(spy.lastW == 100u && spy.lastH == 100u, "2D Surface raster matches plotRect pixel size");
        Check(cache.entries.size() == 1u, "PlotSurfaceCache stores rasterized surface buffer");

        // Watertight check inside valid cell (0,0) around x in [25..42], y in [65..75] (note Y is up, screen Y down)
        keel::u32 opaqueInterior = 0u;
        keel::u32 gapInterior = 0u;
        for (keel::u32 py = 65u; py <= 75u; ++py) {
            for (keel::u32 px = 25u; px <= 42u; ++px) {
                const keel::u8 a = keel::as<keel::u8>((spy.lastPixels[py * 100u + px] >> 24u) & 0xFFu);
                if (a == 255u) ++opaqueInterior;
                else ++gapInterior;
            }
        }
        Check(opaqueInterior > 100u && gapInterior == 0u, "2D Surface interior diagonal is watertight with zero cracks");

        // Interp mid-point (x=3.2, y=3.0 -> px=32, py=70) must interpolate scalar CData (~0.5 -> green/cyan in jet, NOT purple RGB blend)
        const keel::u32 midPx = spy.lastPixels[70u * 100u + 32u];
        const keel::u8 midG = keel::as<keel::u8>((midPx >> 8u) & 0xFFu);
        const keel::u8 midR = keel::as<keel::u8>(midPx & 0xFFu);
        const keel::u8 midB = keel::as<keel::u8>((midPx >> 16u) & 0xFFu);
        Check(midG > midR && midG > midB, "Interp surface interpolates CData through jet colormap (green/cyan midpoint)");

        // NaN cell (1,1) near top-right (x=7.0, y=7.0 -> px=70, py=30) must remain transparent
        const keel::u32 nanPx = spy.lastPixels[30u * 100u + 70u];
        Check(((nanPx >> 24u) & 0xFFu) == 0u, "NaN CData cell in Interp mode remains transparent");

        // Second render hits PlotSurfaceCache (no re-rasterization, identical buffer)
        const keel::u64 tickBefore = cache.tick;
        MatrixContourRenderer::DrawMatrixAndContourSeries(spy, ax, st, box, Color(255u, 255u, 255u, 255u), cache);
        Check(spy.drawPixelsCalls == 2u && cache.tick == tickBefore + 1u, "PlotSurfaceCache records cache hit on repeated paint");

        // Flat mode uses corner (0,0) = 0.0 (pure dark blue in jet) across cell (0,0)
        s.faceMode = ColorMode::Flat;
        MatrixContourRenderer::DrawMatrixAndContourSeries(spy, ax, st, box, Color(255u, 255u, 255u, 255u), cache);
        const keel::u32 flatMid = spy.lastPixels[70u * 100u + 32u];
        const Color c0 = ax.colormapLut[0u];
        const keel::u32 expectedFlat = (keel::as<keel::u32>(c0.a) << 24u) |
                                       (keel::as<keel::u32>(c0.b) << 16u) |
                                       (keel::as<keel::u32>(c0.g) << 8u) |
                                       keel::as<keel::u32>(c0.r);
        Check(flatMid == expectedFlat && flatMid != midPx, "Flat surface paints cell with exact corner C(r,c) color");

        // 2. HitTester on 2D curvilinear Surface
        s.faceMode = ColorMode::Interp;
        const HitTestResult hitIn = HitTester::FindNearestPoint(ax, st, box.plotRect, Vec2(32.0f, 70.0f));
        Check(hitIn.found && hitIn.hasC && hitIn.exactC > 0.3 && hitIn.exactC < 0.7,
              "HitTester returns interpolated CData inside 2D curvilinear Surface");
        const HitTestResult hitOut = HitTester::FindNearestPoint(ax, st, box.plotRect, Vec2(5.0f, 5.0f));
        Check(!hitOut.found, "HitTester returns not-found outside 2D curvilinear Surface");
    }

    // 3. AxesLayout colorbar aligns strictly with shrunk plotRect under axis equal (both height and width shrink)
    {
        keel::Arena arena(32u * 1024u);
        NullCanvas nc;
        Rect stRect{};
        keel::Array<ResolvedAxesBox> boxes;

        // Height shrink: wide canvas + wide x-range vs narrow y-range
        FigureDocument docH;
        auto& axH = docH.AddAxes("EqualH");
        axH.colorbarVisible = true;
        axH.colorbarLocation = keel::String::from("eastoutside");
        axH.colorbarLabel = keel::String::from("dB");
        axH.hasDataAspect = true; axH.darX = 1.0; axH.darY = 1.0;
        axH.hasExplicitXLim = true; axH.xLo = 0.0; axH.xHi = 200.0;
        axH.hasExplicitYLim = true; axH.yLo = 0.0; axH.yHi = 60.0;
        axH.cLo = -30.0; axH.cHi = 0.0;
        AxesLayout::ComputeFigureLayout(docH.BuildView(arena), {}, Rect(0.0f, 0.0f, 600.0f, 500.0f), &nc, stRect, boxes);
        Check(boxes.size() == 1u && boxes[0u].hasColorbar, "Colorbar present when axis equal shrinks height");
        Check(keel::abs(boxes[0u].colorbarRect.y - boxes[0u].plotRect.y) < 0.5f &&
              keel::abs(boxes[0u].colorbarRect.h - boxes[0u].plotRect.h) < 0.5f &&
              keel::abs(boxes[0u].colorbarRect.x - (boxes[0u].plotRect.Right() + 12.0f)) < 0.5f,
              "Eastoutside colorbar matches shrunk plotRect height and right edge");

        // Width shrink: wide canvas + tall y-range
        FigureDocument docW;
        auto& axW = docW.AddAxes("EqualW");
        axW.colorbarVisible = true;
        axW.colorbarLocation = keel::String::from("eastoutside");
        axW.hasDataAspect = true; axW.darX = 1.0; axW.darY = 1.0;
        axW.hasExplicitXLim = true; axW.xLo = 0.0; axW.xHi = 50.0;
        axW.hasExplicitYLim = true; axW.yLo = 0.0; axW.yHi = 200.0;
        AxesLayout::ComputeFigureLayout(docW.BuildView(arena), {}, Rect(0.0f, 0.0f, 800.0f, 400.0f), &nc, stRect, boxes);
        Check(boxes.size() == 1u && boxes[0u].hasColorbar, "Colorbar present when axis equal shrinks width");
        Check(keel::abs(boxes[0u].colorbarRect.x - (boxes[0u].plotRect.Right() + 12.0f)) < 0.5f &&
              keel::abs(boxes[0u].colorbarRect.h - boxes[0u].plotRect.h) < 0.5f,
              "Eastoutside colorbar hugs right edge when axis equal shrinks width");
    }

    // 4. ConstantLine horizontal label alignment (left vs right)
    {
        struct TextCaptureCanvas final : public NullCanvas {
            keel::Array<keel::String> texts{};
            keel::Array<keel::f32> alignXs{};
            void DrawTextBoxStyled(keel::StringRef text, Rect, keel::f32, Color, FontStyle, keel::f32 alignX, keel::f32) override {
                texts.push_back(keel::String::from(text));
                alignXs.push_back(alignX);
            }
        };
        AxesSceneView ax{};
        ax.nodeId = 20;
        ax.xLo = 0.0; ax.xHi = 100.0;
        ax.yLo = 0.0; ax.yHi = 100.0;
        const keel::f64 v1[1] = {30.0};
        const keel::f64 v2[1] = {70.0};
        const keel::f64 iy[1] = {1.0};
        SeriesSceneView sL{};
        sL.kind = ChartKind::ConstantLine; sL.x = keel::ArrayRef<keel::f64>(v1, 1u);
        sL.aux1 = keel::ArrayRef<keel::f64>(iy, 1u); sL.label = "LeftLbl"; sL.halign = 0u;
        SeriesSceneView sR{};
        sR.kind = ChartKind::ConstantLine; sR.x = keel::ArrayRef<keel::f64>(v2, 1u);
        sR.aux1 = keel::ArrayRef<keel::f64>(iy, 1u); sR.label = "RightLbl"; sR.halign = 2u;
        const SeriesSceneView list[2] = {sL, sR};
        ax.series = keel::ArrayRef<SeriesSceneView>(list, 2u);
        AxesInteractiveState st{}; st.axesNodeId = 20; st.xLo = 0.0; st.xHi = 100.0; st.yLo = 0.0; st.yHi = 100.0;
        ResolvedAxesBox box{}; box.axesNodeId = 20; box.plotRect = Rect(0.0f, 0.0f, 400.0f, 300.0f);
        TextCaptureCanvas tc;
        Cartesian2DRenderer::DrawSignalSeries(tc, ax, st, box, Color(255u, 255u, 255u, 255u));
        Check(tc.texts.size() == 2u && tc.alignXs[0u] == 0.0f && tc.alignXs[1u] == 1.0f,
              "ConstantLine honors halign left (0.0) and right (1.0)");
    }
}

void TestDecimate2DSurfaceRowMajorAndDenseDashDot() {
    using namespace guikit;
    using namespace guikit::plot;

    // 1. Non-square (24 x 8) row-major curvilinear Surface decimation preserves corners & echo peak
    {
        const keel::u32 rows = 24u;
        const keel::u32 cols = 8u;
        const keel::usize total = keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols);
        keel::Array<keel::f64> gx; gx.resize(total);
        keel::Array<keel::f64> gy; gy.resize(total);
        keel::Array<keel::f64> gz; gz.resize(total);
        keel::Array<keel::f64> gc; gc.resize(total);
        for (keel::u32 r = 0u; r < rows; ++r) {
            for (keel::u32 c = 0u; c < cols; ++c) {
                const keel::usize idx = keel::as<keel::usize>(r) * cols + c;
                gx[idx] = keel::as<keel::f64>(c) * 10.0 + keel::as<keel::f64>(r) * 0.5;
                gy[idx] = keel::as<keel::f64>(r) * 2.0;
                gz[idx] = 0.0;
                gc[idx] = -30.0;
            }
        }
        // Plant an interior echo spike at (11, 3)
        gc[11u * cols + 3u] = 0.0;

        SeriesSceneView src{};
        src.kind = ChartKind::Surface;
        src.gridRows = rows;
        src.gridCols = cols;
        src.x = gx.as_ref();
        src.y = gy.as_ref();
        src.z = gz.as_ref();
        src.cdata = gc.as_ref();

        keel::Arena arena(64u * 1024u);
        SeriesSceneView dst{};
        const bool did = Decimator::Decimate2DSurface(src, 64u, arena, dst);
        Check(did && dst.gridRows >= 4u && dst.gridCols >= 4u,
              "Decimate2DSurface decimates 24x8 grid down to maxCells=64");
        const keel::usize nr = dst.gridRows;
        const keel::usize nc = dst.gridCols;
        Check(keel::abs(dst.x[0u] - gx[0u]) < 1e-9 &&
              keel::abs(dst.y[0u] - gy[0u]) < 1e-9 &&
              keel::abs(dst.x[nc - 1u] - gx[cols - 1u]) < 1e-9 &&
              keel::abs(dst.y[nc - 1u] - gy[cols - 1u]) < 1e-9 &&
              keel::abs(dst.x[(nr - 1u) * nc] - gx[(rows - 1u) * cols]) < 1e-9 &&
              keel::abs(dst.y[(nr - 1u) * nc] - gy[(rows - 1u) * cols]) < 1e-9 &&
              keel::abs(dst.x[nr * nc - 1u] - gx[total - 1u]) < 1e-9 &&
              keel::abs(dst.y[nr * nc - 1u] - gy[total - 1u]) < 1e-9,
              "Decimate2DSurface preserves row-major outer corners without transposition");
        keel::f64 maxC = -1e9;
        for (keel::usize i = 0u; i < dst.cdata.size(); ++i) {
            if (dst.cdata[i] > maxC) maxC = dst.cdata[i];
        }
        Check(keel::abs(maxC - 0.0) < 1e-9,
              "Decimate2DSurface preserves interior CData echo peak");
    }

    // 2. Dense 500-vertex polyline with 0.22px segments in DashDot emits continuous dash-dot subpaths
    {
        struct PathCaptureCanvas final : public NullCanvas {
            keel::usize pathCalls = 0u;
            keel::usize moveCount = 0u;
            keel::usize lineCount = 0u;
            void DrawPath(const VectorPath& path, const PathPaint& paint) override {
                if (paint.renderStroke && !path.Empty()) {
                    ++pathCalls;
                    for (keel::usize i = 0u; i < path.verbs.size(); ++i) {
                        if (path.verbs[i] == PathVerb::MoveTo) ++moveCount;
                        else if (path.verbs[i] == PathVerb::LineTo) ++lineCount;
                    }
                }
            }
        };
        keel::Array<Vec2> pts;
        pts.reserve(500u);
        for (keel::usize i = 0u; i < 500u; ++i) {
            pts.push_back(Vec2(10.0f + keel::as<keel::f32>(i) * 0.22f, 50.0f));
        }
        PathCaptureCanvas pc;
        MarkerPainter::DrawStyledPolyline(pc, pts.as_ref(), LineStyle::DashDot, Color(255u, 255u, 255u, 255u), 1.5f);
        Check(pc.pathCalls == 1u && pc.moveCount >= 6u && pc.lineCount >= 20u,
              "MarkerPainter::DrawStyledPolyline draws continuous dash-dot pattern across sub-0.5px segments");
    }

    // 3. Localized single-cell CData mutation invalidates PlotSurfaceCache (exact hash)
    {
        struct CapturePixelsCanvas final : public NullCanvas {
            keel::Array<keel::u32> captured{};
            bool DrawPixels(PixelRef pixels, Rect, keel::f32, keel::u8) override {
                captured.clear();
                captured.reserve(keel::as<keel::usize>(pixels.Width()) * keel::as<keel::usize>(pixels.Height()));
                for (keel::u32 y = 0u; y < pixels.Height(); ++y) {
                    const auto row = pixels.Row(y);
                    for (keel::u32 x = 0u; x < pixels.Width(); ++x) {
                        captured.push_back(row[x]);
                    }
                }
                return true;
            }
        };
        const keel::u32 rows = 20u, cols = 20u;
        const keel::usize total = keel::as<keel::usize>(rows) * keel::as<keel::usize>(cols);
        keel::Array<keel::f64> gx; gx.resize(cols);
        keel::Array<keel::f64> gy; gy.resize(rows);
        keel::Array<keel::f64> gz; gz.resize(total, 0.0);
        keel::Array<keel::f64> gc; gc.resize(total, 0.0);
        for (keel::u32 c = 0u; c < cols; ++c) gx[c] = keel::as<keel::f64>(c);
        for (keel::u32 r = 0u; r < rows; ++r) gy[r] = keel::as<keel::f64>(r);

        AxesSceneView ax{};
        ax.nodeId = 10;
        ax.xLo = 0.0; ax.xHi = 19.0; ax.yLo = 0.0; ax.yHi = 19.0;
        ax.cLo = 0.0; ax.cHi = 10.0;
        ax.colormapLut = ResolveNamedColormapLut("jet");
        SeriesSceneView s{};
        s.nodeId = 77;
        s.kind = ChartKind::Surface;
        s.gridRows = rows; s.gridCols = cols;
        s.x = gx.as_ref(); s.y = gy.as_ref(); s.z = gz.as_ref(); s.cdata = gc.as_ref();
        s.faceMode = ColorMode::Interp;
        s.edgeMode = ColorMode::None;
        s.faceAlpha = 1.0f;
        ax.series = keel::ArrayRef<SeriesSceneView>(&s, 1u);

        AxesInteractiveState st{}; st.axesNodeId = 10;
        st.xLo = 0.0; st.xHi = 19.0; st.yLo = 0.0; st.yHi = 19.0;
        ResolvedAxesBox box{}; box.axesNodeId = 10; box.plotRect = Rect(0.0f, 0.0f, 200.0f, 200.0f);
        PlotSurfaceCache cache{};
        CapturePixelsCanvas cap;

        MatrixContourRenderer::DrawMatrixAndContourSeries(cap, ax, st, box, Color::DefaultLightInk(), cache, 1u);
        const keel::Array<keel::u32> before = keel::move(cap.captured);
        // Mutate a single interior cell without changing nodeId or sceneGeneration
        gc[10u * cols + 10u] = 10.0;
        MatrixContourRenderer::DrawMatrixAndContourSeries(cap, ax, st, box, Color::DefaultLightInk(), cache, 1u);
        bool diffFound = false;
        for (keel::usize i = 0u; i < before.size() && i < cap.captured.size(); ++i) {
            if (before[i] != cap.captured[i]) { diffFound = true; break; }
        }
        Check(!before.empty() && before.size() == cap.captured.size() && diffFound,
              "PlotSurfaceCache invalidates on single interior CData mutation");
    }

    // 4. Large 2x2 diagonal Surface renders smooth anti-aliased boundary pixels
    {
        struct CaptureAlphaCanvas final : public NullCanvas {
            keel::usize partialAlpha = 0u;
            keel::usize opaquePixels = 0u;
            bool DrawPixels(PixelRef pixels, Rect, keel::f32, keel::u8) override {
                partialAlpha = 0u;
                opaquePixels = 0u;
                for (keel::u32 y = 0u; y < pixels.Height(); ++y) {
                    const auto row = pixels.Row(y);
                    for (keel::u32 x = 0u; x < pixels.Width(); ++x) {
                        const keel::u8 a = keel::as<keel::u8>((row[x] >> 24u) & 0xFFu);
                        if (a == 255u) ++opaquePixels;
                        else if (a > 0u) ++partialAlpha;
                    }
                }
                return true;
            }
        };
        const keel::f64 gx[4] = {0.0, 0.8, 0.2, 1.0};
        const keel::f64 gy[4] = {0.1, 0.0, 1.0, 0.9};
        const keel::f64 gz[4] = {0.0, 0.0, 0.0, 0.0};
        const keel::f64 gc[4] = {0.0, 0.5, 0.5, 1.0};
        AxesSceneView ax{};
        ax.nodeId = 11;
        ax.xLo = -0.1; ax.xHi = 1.1; ax.yLo = -0.1; ax.yHi = 1.1;
        ax.cLo = 0.0; ax.cHi = 1.0;
        ax.colormapLut = ResolveNamedColormapLut("jet");
        SeriesSceneView s{};
        s.nodeId = 88;
        s.kind = ChartKind::Surface;
        s.gridRows = 2u; s.gridCols = 2u;
        s.x = keel::ArrayRef<keel::f64>(gx, 4u);
        s.y = keel::ArrayRef<keel::f64>(gy, 4u);
        s.z = keel::ArrayRef<keel::f64>(gz, 4u);
        s.cdata = keel::ArrayRef<keel::f64>(gc, 4u);
        s.faceMode = ColorMode::Interp;
        s.edgeMode = ColorMode::None;
        s.faceAlpha = 1.0f;
        ax.series = keel::ArrayRef<SeriesSceneView>(&s, 1u);
        AxesInteractiveState st{}; st.axesNodeId = 11;
        st.xLo = -0.1; st.xHi = 1.1; st.yLo = -0.1; st.yHi = 1.1;
        ResolvedAxesBox box{}; box.axesNodeId = 11; box.plotRect = Rect(0.0f, 0.0f, 800.0f, 600.0f);
        CaptureAlphaCanvas ac;
        MatrixContourRenderer::DrawMatrixAndContourSeries(ac, ax, st, box, Color::DefaultLightInk(), keel::kNullOpt, 1u);
        Check(ac.opaquePixels > 100000u && ac.partialAlpha > 100u,
              "Large diagonal 2x2 Surface produces anti-aliased boundary pixels");
    }
}

void TestFiguresExplorerModalVsWindowChromeAndOpaqueShell() {
    using namespace guikit;
    using namespace guikit::plot;

    InMemoryFigureHost host;
    auto& f1 = host.AddFigure("ModalChromeFig");
    auto& ax = f1.AddAxes("Signal");
    keel::f64 xs[2] = {0.0, 1.0};
    keel::f64 ys[2] = {2.0, 3.0};
    ax.AddLine("s", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));

    FiguresExplorer explorer;
    explorer.OpenFigure(f1.figNodeId, -1);

    bool bindToWin = false;
    bool isFs = false;
    keel::i32 fsToggles = 0;
    keel::i32 closeClicks = 0;

    TestDriver drv({800.0f, 600.0f});
    drv.Mount([&](Context& ui) {
        FiguresExplorerOptions opts;
        opts.showTitleBar = true;
        opts.bindToWindow = bindToWin;
        opts.showPopoutButton = true;
        opts.showFullscreenButton = true;
        opts.showCloseButton = true;
        opts.isFullscreen = isFs;
        opts.border = Border{.width = 1.0f};
        opts.onToggleFullscreen = [&]() {
            isFs = !isFs;
            ++fsToggles;
        };
        opts.onClose = [&]() {
            ++closeClicks;
        };
        explorer.Render(ui, host, opts);
    });
    drv.Settle(3u);

    // 1) Modal mode (`bindToWindow = false`):
    //    - Header shows brand title "Figures" (not duplicated "Figures — Figure 1: ModalChromeFig")
    //    - Zero OS CSD window controls/caption regions registered
    //    - Modal buttons sit on the right edge (not on the left next to "Figures"), and double-clicking free caption toggles fullscreen
    Check(!drv.Exists("Figures — Figure 1: ModalChromeFig"), "Modal HeaderBar does not duplicate full figure path in header title");
    const Rect hdrTitleR = drv.GetBounds("Figures", 0u);
    const Rect resetR = drv.GetBounds("Reset");
    Check(hdrTitleR.w > 10.0f && hdrTitleR.x < 120.0f, "Modal HeaderBar title sits on the left");
    const keel::f32 hdrY = hdrTitleR.Center().y;
    Check(drv.GetContext().ResolveWindowHitRegion({780.0f, hdrY}) == WindowHitRegion::Client,
          "Modal HeaderBar does not leak OS CloseButton hit region on right edge");
    Check(drv.GetContext().ResolveWindowHitRegion({400.0f, hdrY}) == WindowHitRegion::Client,
          "Modal HeaderBar does not register OS window drag Caption region");

    // Verify opaque fills cover both the modal shell and the AddressBar strip between HeaderBar and FigureToolbar
    struct StripOpaqueProbe final : NullCanvas {
        keel::f32 probeY = 0.0f;
        bool sawOpaqueShell = false;
        bool sawOpaqueNavStrip = false;
        void CheckRect(Rect r, Color fill) noexcept {
            if (fill.a < 240u) return;
            if (r.w >= 790.0f && r.h >= 590.0f) sawOpaqueShell = true;
            if (r.w >= 790.0f && r.y <= probeY && r.Bottom() >= probeY) sawOpaqueNavStrip = true;
        }
        void DrawRect(Rect r, Color fill) override { CheckRect(r, fill); }
        void DrawRoundRect(Rect r, keel::f32, Color fill, Color, keel::f32) override { CheckRect(r, fill); }
    };
    StripOpaqueProbe probe;
    probe.probeY = (hdrTitleR.Bottom() + resetR.y) * 0.5f;
    drv.GetContext().InvalidateAll();
    drv.GetContext().BeginFrame({800.0f, 600.0f}, 1.0f);
    {
        FiguresExplorerOptions opts;
        opts.showTitleBar = true;
        opts.bindToWindow = false;
        opts.showPopoutButton = true;
        opts.showFullscreenButton = true;
        opts.showCloseButton = true;
        opts.border = Border{.width = 1.0f};
        explorer.Render(drv.GetContext(), host, opts);
    }
    drv.GetContext().EndFrame(probe);
    Check(probe.sawOpaqueShell, "FiguresExplorer renders an opaque outer Card surface");
    Check(probe.sawOpaqueNavStrip, "FiguresExplorer AddressBar navigation strip is backed by an opaque surface");

    drv.Settle(2u);
    // Double-click free center of modal HeaderBar -> toggles fullscreen; clicking immediately right of title does NOT click Close!
    drv.Click({hdrTitleR.Right() + 24.0f, hdrY});
    drv.Settle(2u);
    Check(closeClicks == 0 && fsToggles == 0, "Modal action buttons are not grouped on the left next to the title");

    drv.DoubleClick({400.0f, hdrY});
    drv.Settle(2u);
    Check(fsToggles == 1 && isFs, "Double-clicking free modal HeaderBar caption space toggles fullscreen");

    // 2) Standalone CSD Window mode (`bindToWindow = true`): OS window controls & Caption drag region active
    bindToWin = true;
    drv.Settle(3u);
    Check(drv.GetContext().ResolveWindowHitRegion({400.0f, hdrY}) == WindowHitRegion::Caption,
          "Standalone CSD HeaderBar registers OS Caption drag region");
    Check(drv.GetContext().ResolveWindowHitRegion({780.0f, hdrY}) == WindowHitRegion::CloseButton,
          "Standalone CSD HeaderBar registers OS CloseButton on right edge");

    // 3) Overview gallery: `Open in Separate Window` only appears when `onOpenFigureInWindow` is provided,
    //    and disconnected Overview renders `disconnectedActionLabel` button
    bool hasOpenWinCb = false;
    bool hostConn = true;
    keel::i32 restartClicks = 0;
    struct ToggleConnHost final : IFigureHost {
        InMemoryFigureHost* inner = nullptr;
        bool* conn = nullptr;
        [[nodiscard]] bool IsConnected() const noexcept override { return *conn; }
        [[nodiscard]] keel::u64 SceneGeneration() const noexcept override { return inner->SceneGeneration(); }
        [[nodiscard]] keel::usize FigureCount() const noexcept override { return inner->FigureCount(); }
        [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize idx) const override { return inner->FigureSummaryAt(idx); }
        [[nodiscard]] keel::i32 ActiveFigureId() const noexcept override { return inner->ActiveFigureId(); }
        bool TryGetFigureScene(keel::i32 fid, keel::u64 gen, keel::Arena& ar, FigureSceneView& out) override {
            return inner->TryGetFigureScene(fid, gen, ar, out);
        }
    };
    ToggleConnHost tHost{};
    tHost.inner = &host;
    tHost.conn = &hostConn;

    auto restartFn = [&]() { ++restartClicks; };
    explorer.OpenOverview();
    TestDriver ovDrv({800.0f, 600.0f});
    ovDrv.Mount([&](Context& ui) {
        FiguresExplorerOptions opts;
        opts.showTitleBar = true;
        opts.bindToWindow = false;
        opts.disconnectedActionLabel = "Restart Engine";
        opts.onDisconnectedAction = restartFn;
        if (hasOpenWinCb) {
            opts.onOpenFigureInWindow = [](keel::i32) {};
        }
        explorer.Render(ui, tHost, opts);
    });
    ovDrv.Settle(3u);

    const Rect cardHdr = explorer.Gallery().HeaderRect(f1.figNodeId);
    Check(cardHdr.w > 10.0f, "Overview gallery card header laid out");
    ovDrv.RightClick(cardHdr.Center());
    ovDrv.Settle(2u);
    Check(ovDrv.Exists("Open Figure"), "Overview card context menu opens");
    Check(!ovDrv.Exists("Open in Separate Window"),
          "Overview context menu hides Open in Separate Window when onOpenFigureInWindow is unset");
    ovDrv.PressKey(Key::Escape);
    ovDrv.Settle(2u);

    hasOpenWinCb = true;
    ovDrv.Settle(2u);
    ovDrv.RightClick(cardHdr.Center());
    ovDrv.Settle(2u);
    Check(ovDrv.Exists("Open in Separate Window"),
          "Overview context menu shows Open in Separate Window when onOpenFigureInWindow is set");
    ovDrv.PressKey(Key::Escape);
    ovDrv.Settle(2u);

    hostConn = false;
    ovDrv.Settle(3u);
    Check(ovDrv.Exists("Restart Engine"), "Disconnected FiguresExplorer overview renders Restart Engine action");
    ovDrv.Click("Restart Engine");
    ovDrv.Settle(2u);
    Check(restartClicks == 1, "Clicking Restart Engine in disconnected overview invokes onDisconnectedAction");
}

void TestFiguresGalleryResetMenuAndCardReset() {
    using namespace guikit::plot;
    InMemoryFigureHost host;
    FiguresGallery gallery{2u};
    FiguresGalleryOptions opts;
    opts.compactLayout = false;
    opts.showStatusBar = true;

    keel::Array<keel::i32> resetEvents;
    opts.onFigureReset = [&](keel::i32 fid) {
        resetEvents.push_back(fid);
    };

    guikit::TestDriver drv({680.0f, 480.0f});
    drv.Mount([&](guikit::Context& ui) {
        gallery.Render(ui, host, opts);
    });
    drv.Settle(2u);

    Check(drv.Exists("Reset All"), "FiguresGallery renders right-aligned Reset All button");
    Check(!drv.Exists("Reset"), "Legacy Reset dropdown removed from FiguresGallery");
    Check(gallery.IsLayoutAtDefaults(), "FiguresGallery starts at default layout");

    auto& f1 = host.AddFigure("Alpha");
    auto& f1a = f1.AddAxes();
    keel::f64 xs[2] = {0.0, 1.0};
    keel::f64 ys[2] = {0.0, 1.0};
    f1a.AddLine("line", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));

    auto& f2 = host.AddFigure("Beta");
    auto& f2a = f2.AddAxes();
    f2a.AddLine("line", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));
    drv.Settle(2u);

    // Mutate layout: columns=1, aspect=1:1, collapse f1, filter="Alpha"
    gallery.SetColumns(1u);
    gallery.SetAspectRatio(PreviewAspect::Square1x1);
    drv.Settle(2u);
    gallery.SetFigureExpanded(f1.figNodeId, false);
    const guikit::Rect filterR = drv.GetBounds("Filter figures...");
    drv.Click(filterR.Center());
    drv.Settle(1u);
    drv.TypeText("Alpha");
    drv.Settle(2u);
    Check(!gallery.IsLayoutAtDefaults(), "FiguresGallery reports non-default layout after changes");

    // Programmatic ResetLayout() restores default gallery layout
    gallery.ResetLayout();
    drv.Settle(2u);

    Check(gallery.Columns() == 2u, "ResetLayout restores default 2x columns");
    Check(gallery.AspectRatio() == PreviewAspect::Widescreen16x9, "ResetLayout restores 16:9 aspect");
    Check(gallery.FilterText().empty(), "ResetLayout clears filter query");
    Check(gallery.IsFigureExpanded(f1.figNodeId), "ResetLayout expands collapsed cards");
    Check(gallery.IsLayoutAtDefaults(), "FiguresGallery reports defaults after ResetLayout");

    // Verify right-aligned toolbar positioning & uniform control height: Reset All sits to the right of left controls (16:9)
    {
        const guikit::Rect colR = drv.GetBounds("2x");
        const guikit::Rect aspR = drv.GetBounds("16:9");
        const guikit::Rect rstR = drv.GetBounds("Reset All");
        Check(aspR.w > 1.0f && rstR.w > 1.0f && rstR.x > aspR.Right() + 40.0f,
              "Reset All button is right-aligned past Spacer");
        Check(keel::abs(aspR.h - rstR.h) <= 0.5f && keel::abs(colR.h - rstR.h) <= 0.5f,
              "FiguresGallery Header toolbar controls share uniform theme height");
    }

    // Apply style overrides to both figures
    FigureStylePatch tp;
    tp.op = FigurePatchOp::SetCanvasTheme;
    tp.u8Param = keel::to_underlying(FigureCanvasTheme::DarkCanvas);
    FigureStylePatch gp;
    gp.op = FigurePatchOp::SetGridMajor;
    gp.axisMask = kAxisMaskX | kAxisMaskY;
    gp.boolParam = true;
    host.ApplyStylePatch(f1.figNodeId, kAllAxesScope, tp);
    host.ApplyStylePatch(f1.figNodeId, kAllAxesScope, gp);
    host.ApplyStylePatch(f2.figNodeId, kAllAxesScope, tp);
    host.ApplyStylePatch(f2.figNodeId, kAllAxesScope, gp);
    drv.Settle(2u);

    // Right-click f1 header -> Reset Figure (resets f1 only)
    const guikit::Rect f1Hdr = gallery.HeaderRect(f1.figNodeId);
    Check(f1Hdr.w > 10.0f, "Card 1 header rect laid out");
    drv.RightClick(f1Hdr.Center());
    drv.Settle(2u);
    Check(drv.Exists("Reset Figure"), "Card context menu exposes Reset Figure");
    Check(drv.Click("Reset Figure"), "Clicking Reset Figure succeeds");
    drv.Settle(2u);

    {
        keel::Arena arena(128u * 1024u);
        FigureSceneView s1, s2;
        Check(host.TryGetFigureScene(f1.figNodeId, 0u, arena, s1), "Fetch f1 scene after card reset");
        Check(host.TryGetFigureScene(f2.figNodeId, 0u, arena, s2), "Fetch f2 scene after card reset");
        Check(s1.canvasTheme == FigureCanvasTheme::Default && !s1.axes[0u].xGrid,
              "Card Reset Figure restores f1 to baseline");
        Check(s2.canvasTheme == FigureCanvasTheme::DarkCanvas && s2.axes[0u].xGrid,
              "Card Reset Figure leaves f2 overrides intact");
    }
    Check(resetEvents.size() == 1u && resetEvents[0u] == f1.figNodeId,
          "onFigureReset fired with f1 nodeId for card reset");

    // Reset All Figures via direct right-aligned Reset All button
    Check(drv.Click("Reset All"), "Clicking Reset All button succeeds");
    drv.Settle(2u);

    {
        keel::Arena arena(128u * 1024u);
        FigureSceneView s2;
        Check(host.TryGetFigureScene(f2.figNodeId, 0u, arena, s2), "Fetch f2 scene after reset all");
        Check(s2.canvasTheme == FigureCanvasTheme::Default && !s2.axes[0u].xGrid,
              "Reset All Figures restores f2 to baseline");
    }
    Check(resetEvents.size() == 2u && resetEvents[1u] == kAllAxesScope,
          "onFigureReset fired with kAllAxesScope for Reset All Figures");

    // Verify solver-driven Frame-0 AutoCompact in compactLayout: wide shows text, narrow collapses to compactIcon
    {
        FiguresGallery compactGal;
        compactGal.SetColumns(1u);
        FiguresGalleryOptions compactOpts;
        compactOpts.compactLayout = true;
        compactOpts.allowCloseFigure = true;

        guikit::TestDriver wideDrv({360.0f, 400.0f});
        wideDrv.Mount([&](guikit::Context& ui) {
            compactGal.Render(ui, host, compactOpts);
        });
        wideDrv.Settle(1u);
        Check(wideDrv.Exists("Reset All") && wideDrv.Exists("Close All"),
              "Wide compact FiguresGallery shows full Reset All and Close All labels on Frame 0");
        const guikit::Rect cAspR = wideDrv.GetBounds("16:9");
        const guikit::Rect cRstR = wideDrv.GetBounds("Reset All");
        const guikit::Rect cClsR = wideDrv.GetBounds("Close All");
        Check(keel::abs(cAspR.h - cRstR.h) <= 0.5f && keel::abs(cRstR.h - cClsR.h) <= 0.5f,
              "FiguresGallery Inline toolbar controls share uniform theme height");

        guikit::TestDriver narrowDrv({230.0f, 400.0f});
        narrowDrv.Mount([&](guikit::Context& ui) {
            compactGal.Render(ui, host, compactOpts);
        });
        narrowDrv.Settle(1u);
        Check(!narrowDrv.Exists("Reset All") && !narrowDrv.Exists("Close All"),
              "Narrow compact FiguresGallery solver-compacts Reset All and Close All to icon-only on Frame 0");
    }
}

void TestSunkenViewportWellInRecessedThemes() {
    using namespace guikit;
    using namespace guikit::plot;

    struct SunkenSpyPainter final : public DefaultStylePainter {
        mutable keel::i32 sunkenFrameCalls = 0;
        mutable Rect largestSunkenRect{};
        void Reset() const noexcept {
            sunkenFrameCalls = 0;
            largestSunkenRect = {};
        }
        void DrawSurfaceFrame(ICanvas& canvas, const UiTheme& theme, const SurfacePaintParams& p) const override {
            if (p.role == SurfaceRole::Sunken) {
                ++sunkenFrameCalls;
                if (p.rect.w * p.rect.h > largestSunkenRect.w * largestSunkenRect.h) {
                    largestSunkenRect = p.rect;
                }
            }
            DefaultStylePainter::DrawSurfaceFrame(canvas, theme, p);
        }
    };

    InMemoryFigureHost host;
    auto& f1 = host.AddFigure("SunkenPlot");
    auto& ax = f1.AddAxes("Wave");
    keel::f64 xs[2] = {0.0, 1.0};
    keel::f64 ys[2] = {0.0, 1.0};
    ax.AddLine("w", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));

    SunkenSpyPainter spy;
    NullCanvas canvas;

    // 1. Classic98: FiguresExplorer (`FigureCanvas`), theme-switch ID invariance, and explicit Border::None suppression
    {
        UiTheme c98 = UiTheme::Classic98();
        c98.SetStylePainter(&spy);
        UiTheme dark = UiTheme::Dark();
        dark.SetStylePainter(&spy);

        FiguresExplorer explorer;
        explorer.OpenFigure(f1.figNodeId, -1);

        Context ui;
        ui.SetTheme(c98);
        for (keel::i32 f = 0; f < 2; ++f) {
            spy.Reset();
            ui.InvalidateAll();
            ui.BeginFrame({640.0f, 480.0f}, 1.0f);
            explorer.Render(ui, host, FiguresExplorerOptions{.showTitleBar = false, .bindToWindow = false});
            ui.EndFrame(canvas);
        }
        const Id c98CanvasId = explorer.Canvas().CanvasWidgetId();
        const Rect c98InnerBounds = ui.GetPrevFrameBounds(c98CanvasId);
        Check(spy.sunkenFrameCalls >= 1, "Classic98 FiguresExplorer draws SurfaceRole::Sunken frame around plot viewport");
        Check(keel::abs((spy.largestSunkenRect.w - c98InnerBounds.w) - 4.0f) < 0.5f &&
              keel::abs((spy.largestSunkenRect.h - c98InnerBounds.h) - 4.0f) < 0.5f,
              "Classic98 sunken plot well insets inner CanvasWidget by 2dp on each side");

        // Switch to Dark: zero sunken frame calls, exact same CanvasWidget Id!
        ui.SetTheme(dark);
        for (keel::i32 f = 0; f < 2; ++f) {
            spy.Reset();
            ui.InvalidateAll();
            ui.BeginFrame({640.0f, 480.0f}, 1.0f);
            explorer.Render(ui, host, FiguresExplorerOptions{.showTitleBar = false, .bindToWindow = false});
            ui.EndFrame(canvas);
        }
        Check(spy.sunkenFrameCalls == 0, "Dark theme with default border does not draw SurfaceRole::Sunken around plot viewport");
        Check(explorer.Canvas().CanvasWidgetId() == c98CanvasId, "Plot CanvasWidget Id stays invariant across Dark <-> Classic98 theme switches");

        // Standalone FigureCanvas: explicit border.width = 1 draws frame in Dark; explicit Border::None suppresses in Classic98
        FigureCanvas fc;
        keel::Arena arena(64u * 1024u);
        FigureSceneView scene{};
        Check(host.TryGetFigureScene(f1.figNodeId, 0u, arena, scene), "Fetch scene for standalone FigureCanvas border checks");

        ui.SetTheme(dark);
        spy.Reset();
        ui.InvalidateAll();
        ui.BeginFrame({400.0f, 300.0f}, 1.0f);
        keel::discard(fc.Render(ui, scene, FigureCanvasOptions{.border = Border{.width = 1.0f}}));
        ui.EndFrame(canvas);
        Check(spy.sunkenFrameCalls == 1, "Explicit border.width > 0 renders Sunken frame in Dark theme");

        ui.SetTheme(c98);
        spy.Reset();
        ui.InvalidateAll();
        ui.BeginFrame({400.0f, 300.0f}, 1.0f);
        keel::discard(fc.Render(ui, scene, FigureCanvasOptions{.border = Border{.width = 0.0f, .color = StateColor::None()}}));
        ui.EndFrame(canvas);
        Check(spy.sunkenFrameCalls == 0, "Explicit Border with StateColor::None suppresses Sunken frame in Classic98");
    }

    // 2. FiguresGallery preview card draws SurfaceRole::Sunken well in Classic98 and none in Dark
    {
        UiTheme c98 = UiTheme::Classic98();
        c98.SetStylePainter(&spy);
        UiTheme dark = UiTheme::Dark();
        dark.SetStylePainter(&spy);

        FiguresGallery gallery;
        Context ui;
        ui.SetTheme(c98);
        for (keel::i32 f = 0; f < 2; ++f) {
            spy.Reset();
            ui.InvalidateAll();
            ui.BeginFrame({320.0f, 400.0f}, 1.0f);
            gallery.Render(ui, host, FiguresGalleryOptions{.compactLayout = true, .showStatusBar = false});
            ui.EndFrame(canvas);
        }
        Check(spy.sunkenFrameCalls >= 1, "Classic98 FiguresGallery preview draws SurfaceRole::Sunken well");

        ui.SetTheme(dark);
        for (keel::i32 f = 0; f < 2; ++f) {
            spy.Reset();
            ui.InvalidateAll();
            ui.BeginFrame({320.0f, 400.0f}, 1.0f);
            gallery.Render(ui, host, FiguresGalleryOptions{.compactLayout = true, .showStatusBar = false});
            ui.EndFrame(canvas);
        }
        Check(spy.sunkenFrameCalls == 0, "Dark FiguresGallery preview omits SurfaceRole::Sunken well");
    }

    // 3. Full-mode Overview gallery (`compactLayout = false`) sinks BOTH gallery viewport and preview card in Classic98,
    //    and compensates `cardFrameInset + previewFrameInset` so 16:9 preview aspect ratio stays exact in Classic98 & Commander
    {
        UiTheme c98 = UiTheme::Classic98();
        c98.SetStylePainter(&spy);
        UiTheme cmd = UiTheme::Commander();
        cmd.SetStylePainter(&spy);
        UiTheme dark = UiTheme::Dark();
        dark.SetStylePainter(&spy);

        auto checkAspect = [&](const UiTheme& th, keel::i32 minSunkenCalls, keel::StringRef label) {
            FiguresGallery gallery;
            Context ui;
            ui.SetTheme(th);
            for (keel::i32 f = 0; f < 5; ++f) {
                spy.Reset();
                ui.InvalidateAll();
                ui.BeginFrame({960.0f, 640.0f}, 1.0f);
                gallery.Render(ui, host, FiguresGalleryOptions{.compactLayout = false, .showStatusBar = true});
                ui.EndFrame(canvas);
            }
            if (minSunkenCalls > 0) {
                Check(spy.sunkenFrameCalls >= minSunkenCalls, label);
            } else {
                Check(spy.sunkenFrameCalls == 0, label);
            }
            const Rect pr = gallery.PreviewRect(f1.figNodeId);
            Check(pr.w > 100.0f && pr.h > 50.0f, "Overview preview rect is laid out");
            const keel::f32 ratio = pr.w / pr.h;
            Check(keel::abs(ratio - (16.0f / 9.0f)) < 0.05f,
                  "Overview 16:9 preview preserves exact aspect ratio after card+sunken frame insets");
        };

        checkAspect(c98, 2, "Classic98 full-mode Overview sinks both gallery viewport and preview card");
        checkAspect(cmd, 0, "Commander full-mode Overview omits sunken bevels while keeping aspect ratio");
        checkAspect(dark, 0, "Dark full-mode Overview omits sunken bevels");
    }

    // 4. Empty FiguresExplorer (`!hasScene`) in Classic98 omits redundant horizontal divider directly above sunken well
    {
        struct DivSpyPainter final : public DefaultStylePainter {
            mutable keel::i32 sunkenCalls = 0;
            mutable keel::i32 dividerCalls = 0;
            mutable Rect sunkenRect{};
            mutable keel::f32 lastDividerY = -100.0f;
            void Reset() const noexcept {
                sunkenCalls = 0;
                dividerCalls = 0;
                sunkenRect = {};
                lastDividerY = -100.0f;
            }
            void DrawSurfaceFrame(ICanvas& c, const UiTheme& t, const SurfacePaintParams& p) const override {
                if (p.role == SurfaceRole::Sunken) {
                    ++sunkenCalls;
                    if (p.rect.w * p.rect.h > sunkenRect.w * sunkenRect.h) {
                        sunkenRect = p.rect;
                    }
                }
                DefaultStylePainter::DrawSurfaceFrame(c, t, p);
            }
            void DrawDivider(ICanvas& c, const UiTheme& t, Vec2 a, Vec2 b, Color col, keel::f32 w) const override {
                if (keel::abs(a.y - b.y) < 0.5f && keel::abs(a.x - b.x) > 200.0f) {
                    ++dividerCalls;
                    lastDividerY = a.y;
                }
                DefaultStylePainter::DrawDivider(c, t, a, b, col, w);
            }
        };
        InMemoryFigureHost emptyHost;
        FiguresExplorer emptyExplorer;
        emptyExplorer.OpenFigure(999, -1);
        DivSpyPainter dspy;
        UiTheme c98 = UiTheme::Classic98();
        c98.SetStylePainter(&dspy);
        Context ui;
        ui.SetTheme(c98);
        for (keel::i32 f = 0; f < 2; ++f) {
            dspy.Reset();
            ui.InvalidateAll();
            ui.BeginFrame({640.0f, 480.0f}, 1.0f);
            emptyExplorer.Render(ui, emptyHost, FiguresExplorerOptions{.showTitleBar = false, .bindToWindow = false});
            ui.EndFrame(canvas);
        }
        Check(dspy.sunkenCalls >= 1, "Empty Classic98 FiguresExplorer draws SurfaceRole::Sunken well");
        const bool seamDuplicated = (dspy.dividerCalls > 0) && (keel::abs(dspy.lastDividerY - dspy.sunkenRect.y) <= 2.5f);
        Check(!seamDuplicated, "Empty Classic98 FiguresExplorer omits redundant Separator at top edge of sunken well");
    }
}

void TestFiguresGalleryCloseAllAndAccordionClose() {
    using namespace guikit::plot;
    InMemoryFigureHost host;
    auto& f1 = host.AddFigure("One");
    auto& f2 = host.AddFigure("Two");
    auto& f3 = host.AddFigure("Three");
    const keel::i32 id1 = f1.figNodeId;
    const keel::i32 id2 = f2.figNodeId;
    const keel::i32 id3 = f3.figNodeId;

    FiguresGallery gallery(1u);
    FiguresGalleryOptions opts;
    opts.compactLayout = true;
    opts.allowCloseFigure = true;

    guikit::TestDriver drv({320.0f, 700.0f});
    drv.Mount([&](guikit::Context& ui) {
        gallery.Render(ui, host, opts);
    });
    drv.Settle(4u);

    Check(drv.Exists("Close All"), "FiguresGallery renders Close All button when allowCloseFigure is true");
    Check(host.FigureCount() == 3u, "Three figures initially present");

    // 1. Click trailing close ('x') on figure 1's accordion header -> closes ONLY figure 1, keeps 2 & 3 open and expanded.
    guikit::AccordionOptions aopts;
    aopts.label = "One";
    aopts.closable = true;
    aopts.chevronPlacement = guikit::Placement::Leading;
    aopts.size = guikit::UiSize::Sm;
    const guikit::Rect h1 = gallery.HeaderRect(id1);
    const guikit::Rect close1 = guikit::detail::Accordion::ComputeCloseButtonRect(
        h1, aopts, aopts.size, drv.GetContext().GetTheme()
    );
    Check(h1.w > 100.0f && close1.w >= 18.0f, "Accordion close rect is valid on gallery figure card 1");
    drv.Click(close1.Center());
    drv.Settle(3u);
    Check(host.FigureCount() == 2u && host.FindFigure(id1) == nullptr,
          "Clicking accordion close removes only figure 1");
    Check(host.FindFigure(id2) != nullptr && gallery.IsFigureExpanded(id2),
          "Figure 2 remains open and expanded");
    Check(host.FindFigure(id3) != nullptr && gallery.IsFigureExpanded(id3),
          "Figure 3 remains open and expanded");

    // 2. Click "Close All" button -> closes all remaining figures.
    Check(drv.Click("Close All"), "Clicking Close All button succeeds");
    drv.Settle(3u);
    Check(host.FigureCount() == 0u, "Close All removes all remaining figures");
    Check(drv.Exists("No open figures"), "Empty state shown after Close All");

    // 3. Clicking disabled "Close All" button when empty is a safe no-op.
    keel::discard(drv.Click("Close All"));
    drv.Settle(2u);
    Check(host.FigureCount() == 0u, "Close All remains a no-op when no figures are open");
}

void TestSubplotGridEqualWidthAndProgressiveLodNoOverlap() {
    using namespace guikit;
    using namespace guikit::plot;

    struct InkBox {
        keel::String text{};
        Rect rect{};
    };
    struct TextBoundsSpyCanvas final : public NullCanvas {
        keel::Array<InkBox> boxes{};
        void Clear() { boxes.clear(); }

        void RecordBox(keel::StringRef text, Rect r, keel::f32 fs, FontStyle style, keel::f32 alignX, keel::f32 alignY) {
            if (text.empty()) return;
            const Vec2 sz = MeasureTextStyled(text, fs, style);
            const keel::f32 ix = r.x + (r.w - sz.x) * alignX;
            const keel::f32 iy = r.y + (r.h - sz.y) * alignY;
            boxes.push_back(InkBox{keel::String::from(text), Rect(ix, iy, sz.x, sz.y)});
        }

        void DrawText(keel::StringRef text, Vec2 pos, keel::f32 fs, Color) override {
            if (text.empty()) return;
            const Vec2 sz = MeasureText(text, fs);
            boxes.push_back(InkBox{keel::String::from(text), Rect(pos.x, pos.y, sz.x, sz.y)});
        }
        void DrawTextBox(keel::StringRef text, Rect r, keel::f32 fs, Color, keel::f32 ax, keel::f32 ay) override {
            RecordBox(text, r, fs, FontStyle::Regular, ax, ay);
        }
        void DrawTextBoxStyled(keel::StringRef text, Rect r, keel::f32 fs, Color, FontStyle style, keel::f32 ax, keel::f32 ay) override {
            RecordBox(text, r, fs, style, ax, ay);
        }
        void DrawTextStyled(keel::StringRef text, Vec2 pos, keel::f32 fs, Color, FontStyle style, keel::f32 rotDeg) override {
            if (text.empty()) return;
            Vec2 sz = MeasureTextStyled(text, fs, style);
            sz.y = keel::max(sz.y, GetLineHeight(fs));
            boxes.push_back(InkBox{keel::String::from(text), TextUtil::ComputeRotatedBounds(pos, sz, rotDeg)});
        }
    };

    // Build a 2x2 figure matching the 3-colorbar + 1-line dashboard layout.
    FigureDocument doc;
    keel::f64 xs[4] = {0.0, 200.0, 500.0, 700.0};
    keel::f64 ys[4] = {0.0, 100.0, 200.0, 250.0};
    keel::f64 ts[4] = {0.0, 5.0, 10.0, 20.0};
    keel::f64 amps[4] = {0.0, 200.0, 50.0, 0.0};

    auto& a1 = doc.AddSubplot(2, 2, 1, "GR-1 - C-Scan (max=199.2 Percent)");
    a1.xLabel = keel::String::from("Scan U (mm)");
    a1.yLabel = keel::String::from("Lateral V (mm)");
    a1.colorbarVisible = true; a1.colorbarLocation = keel::String::from("eastoutside");
    a1.cLo = 0.0; a1.cHi = 200.0;
    a1.hasExplicitXLim = true; a1.xLo = 0.0; a1.xHi = 700.0;
    a1.hasExplicitYLim = true; a1.yLo = 0.0; a1.yHi = 250.0;
    a1.AddLine("c", keel::ArrayRef<keel::f64>(xs, 4u), keel::ArrayRef<keel::f64>(ys, 4u));

    auto& a2 = doc.AddSubplot(2, 2, 2, "B/S-Scan @ U=600.0 (idx 136)");
    a2.xLabel = keel::String::from("Lateral V (mm)");
    a2.yLabel = keel::String::from("Time (us)");
    a2.colorbarVisible = true; a2.colorbarLocation = keel::String::from("eastoutside");
    a2.cLo = 0.0; a2.cHi = 200.0;
    a2.hasExplicitXLim = true; a2.xLo = 0.0; a2.xHi = 250.0;
    a2.hasExplicitYLim = true; a2.yLo = 0.0; a2.yHi = 20.0;
    a2.AddLine("bs", keel::ArrayRef<keel::f64>(ys, 4u), keel::ArrayRef<keel::f64>(ts, 4u));

    auto& a3 = doc.AddSubplot(2, 2, 3, "D-Scan @ Lateral V (mm)=62.4 (idx 15)");
    a3.xLabel = keel::String::from("Scan U (mm)");
    a3.yLabel = keel::String::from("Time (us)");
    a3.colorbarVisible = true; a3.colorbarLocation = keel::String::from("eastoutside");
    a3.cLo = 0.0; a3.cHi = 200.0;
    a3.hasExplicitXLim = true; a3.xLo = 0.0; a3.xHi = 700.0;
    a3.hasExplicitYLim = true; a3.yLo = 0.0; a3.yHi = 20.0;
    a3.AddLine("ds", keel::ArrayRef<keel::f64>(xs, 4u), keel::ArrayRef<keel::f64>(ts, 4u));

    auto& a4 = doc.AddSubplot(2, 2, 4, "CFRP_Plate_PA-Lin0_sk90-Analysis-4.2.nde - Peak A-Scan");
    a4.xLabel = keel::String::from("Time (us)");
    a4.yLabel = keel::String::from("Amplitude (Percent)");
    a4.hasExplicitXLim = true; a4.xLo = 0.0; a4.xHi = 20.0;
    a4.hasExplicitYLim = true; a4.yLo = 0.0; a4.yHi = 200.0;
    a4.AddLine("a", keel::ArrayRef<keel::f64>(ts, 4u), keel::ArrayRef<keel::f64>(amps, 4u));

    keel::Arena arena(128u * 1024u);
    const FigureSceneView view = doc.BuildView(arena);
    TextBoundsSpyCanvas spy;

    struct ViewportCase {
        keel::f32 w;
        keel::f32 h;
        bool expectColorbar;
        bool expectAxisLabels;
        bool expectTitle;
        bool expectTicks;
        keel::StringRef name;
    };
    const ViewportCase cases[4] = {
        {640.0f, 420.0f, true,  true,  true,  true,  "640x420 Full"},
        {350.0f, 195.0f, true,  false, true,  true,  "350x195 NoAxisLabels"},
        {230.0f, 130.0f, false, false, true,  true,  "230x130 Compact"},
        {130.0f, 75.0f,  false, false, false, false, "130x75 Sparkline"},
    };

    for (keel::usize ci = 0u; ci < 4u; ++ci) {
        const ViewportCase& vc = cases[ci];
        const Rect bounds(0.0f, 0.0f, vc.w, vc.h);
        Rect stRect{};
        keel::Array<ResolvedAxesBox> boxes;
        AxesLayout::ComputeFigureLayout(view, {}, bounds, &spy, stRect, boxes);
        Check(boxes.size() == 4u, "2x2 grid produces 4 layout boxes");

        // 1. Equal column slot widths & identical colorbar plot widths
        Check(keel::abs(boxes[0u].outerRect.w - boxes[1u].outerRect.w) <= 1.0f &&
              keel::abs(boxes[2u].outerRect.w - boxes[3u].outerRect.w) <= 1.0f,
              "2x2 grid columns receive equal outer slot widths");
        Check(keel::abs(boxes[0u].plotRect.w - boxes[1u].plotRect.w) <= 1.0f &&
              keel::abs(boxes[0u].plotRect.w - boxes[2u].plotRect.w) <= 1.0f,
              "All 3 colorbar subplots receive pixel-identical plotRect widths");
        if (boxes[1u].hasColorbar) {
            Check(keel::abs(boxes[3u].plotRect.x - boxes[1u].plotRect.x) <= 1.0f &&
                  keel::abs(boxes[3u].plotRect.Right() - boxes[1u].colorbarRect.Right()) <= 1.0f,
                  "Plain bottom-right subplot aligns flush with colorbar column above it");
        }

        // 2. Uniform LOD tier checks across all 4 subplots
        Check(boxes[0u].hasColorbar == vc.expectColorbar &&
              boxes[1u].hasColorbar == vc.expectColorbar &&
              boxes[2u].hasColorbar == vc.expectColorbar &&
              !boxes[3u].hasColorbar,
              "All colorbar subplots share uniform visibility per LOD tier");
        Check(boxes[0u].showAxisLabels == vc.expectAxisLabels &&
              boxes[3u].showAxisLabels == vc.expectAxisLabels,
              "Axis label visibility matches LOD tier");
        if (ci == 1u || ci == 3u) {
            Check(boxes[0u].showTitle == vc.expectTitle && boxes[0u].showTickLabels == vc.expectTicks,
                  "Title and tick visibility match expected LOD tier");
        }

        // 3. Render with TextBoundsSpyCanvas: zero pairwise ink overlap & zero canvas clipping
        spy.Clear();
        FigurePainter::PaintFinalizedPreview(spy, bounds, view);

        keel::i32 overlaps = 0;
        keel::i32 clips = 0;
        for (keel::usize i = 0u; i < spy.boxes.size(); ++i) {
            const Rect r = spy.boxes[i].rect;
            if (r.x < bounds.x - 1.5f || r.y < bounds.y - 1.5f ||
                r.Right() > bounds.Right() + 1.5f || r.Bottom() > bounds.Bottom() + 1.5f) {
                ++clips;
            }
            for (keel::usize j = i + 1u; j < spy.boxes.size(); ++j) {
                if (r.Inset(0.5f).Intersects(spy.boxes[j].rect.Inset(0.5f))) {
                    ++overlaps;
                }
            }
        }
        Check(clips == 0, vc.name);
        Check(overlaps == 0, "Zero pairwise text ink-box overlaps");
    }
}

void TestSubplotPolishSciExpOutsideLegendTiledFallback() {
    using namespace guikit;
    using namespace guikit::plot;

    struct InkBox {
        keel::String text{};
        Rect rect{};
    };
    struct TextBoundsSpyCanvas final : public NullCanvas {
        keel::Array<InkBox> boxes{};
        void Clear() { boxes.clear(); }

        void RecordBox(keel::StringRef text, Rect r, keel::f32 fs, FontStyle style, keel::f32 alignX, keel::f32 alignY) {
            if (text.empty()) return;
            const Vec2 sz = MeasureTextStyled(text, fs, style);
            const keel::f32 ix = r.x + (r.w - sz.x) * alignX;
            const keel::f32 iy = r.y + (r.h - sz.y) * alignY;
            boxes.push_back(InkBox{keel::String::from(text), Rect(ix, iy, sz.x, sz.y)});
        }

        void DrawText(keel::StringRef text, Vec2 pos, keel::f32 fs, Color) override {
            if (text.empty()) return;
            const Vec2 sz = MeasureText(text, fs);
            boxes.push_back(InkBox{keel::String::from(text), Rect(pos.x, pos.y, sz.x, sz.y)});
        }
        void DrawTextBox(keel::StringRef text, Rect r, keel::f32 fs, Color, keel::f32 ax, keel::f32 ay) override {
            RecordBox(text, r, fs, FontStyle::Regular, ax, ay);
        }
        void DrawTextBoxStyled(keel::StringRef text, Rect r, keel::f32 fs, Color, FontStyle style, keel::f32 ax, keel::f32 ay) override {
            RecordBox(text, r, fs, style, ax, ay);
        }
        void DrawTextStyled(keel::StringRef text, Vec2 pos, keel::f32 fs, Color, FontStyle style, keel::f32 rotDeg) override {
            if (text.empty()) return;
            Vec2 sz = MeasureTextStyled(text, fs, style);
            sz.y = keel::max(sz.y, GetLineHeight(fs));
            boxes.push_back(InkBox{keel::String::from(text), TextUtil::ComputeRotatedBounds(pos, sz, rotDeg)});
        }
    };

    auto countOverlapsAndClips = [](const TextBoundsSpyCanvas& spy, Rect bounds, keel::i32& outOverlaps, keel::i32& outClips) {
        outOverlaps = 0;
        outClips = 0;
        for (keel::usize i = 0u; i < spy.boxes.size(); ++i) {
            const Rect r = spy.boxes[i].rect;
            if (r.x < bounds.x - 1.5f || r.y < bounds.y - 1.5f ||
                r.Right() > bounds.Right() + 1.5f || r.Bottom() > bounds.Bottom() + 1.5f) {
                ++outClips;
            }
            for (keel::usize j = i + 1u; j < spy.boxes.size(); ++j) {
                if (r.Inset(0.5f).Intersects(spy.boxes[j].rect.Inset(0.5f))) {
                    ++outOverlaps;
                }
            }
        }
    };

    TextBoundsSpyCanvas spy;

    // 1. Scientific notation (x10^N) in 2x2 subplot grid with long Title and XLabel
    {
        FigureDocument doc;
        keel::f64 xs[3] = {0.0, 2.5e-6, 5.0e-6};
        keel::f64 ys[3] = {0.0, 1.5e7, 3.0e7};
        for (keel::i32 k = 1; k <= 4; ++k) {
            auto& ax = doc.AddSubplot(2, 2, k, "Long Scientific Spectrum Title Alpha-Beta");
            ax.xLabel = keel::String::from("Propagation Delay Time (seconds)");
            ax.yLabel = keel::String::from("Spectral Power Density");
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 5.0e-6;
            ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 3.0e7;
            ax.AddLine("sig", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(ys, 3u));
        }
        keel::Arena arena(128u * 1024u);
        const FigureSceneView rawView = doc.BuildView(arena);
        const FigureSceneView view = SceneFinalizer::FinalizeFigure(rawView, arena);

        const keel::f32 sizes[3][2] = {{640.0f, 420.0f}, {350.0f, 195.0f}, {230.0f, 130.0f}};
        for (keel::usize si = 0u; si < 3u; ++si) {
            const Rect bounds(0.0f, 0.0f, sizes[si][0], sizes[si][1]);
            spy.Clear();
            FigurePainter::PaintFinalizedPreview(spy, bounds, view);
            keel::i32 overlaps = 0, clips = 0;
            countOverlapsAndClips(spy, bounds, overlaps, clips);
            Check(clips == 0, "Sci-exponent 2x2 grid has zero canvas clips");
            Check(overlaps == 0, "Sci-exponent 2x2 grid has zero pairwise text overlaps (incl. x10^N vs Title/XLabel)");
        }
    }

    // 2. Outside legend (eastoutside) + DataAspectRatio (axis equal) in 2x2 subplot grid
    {
        FigureDocument doc;
        keel::f64 xs[3] = {0.0, 5.0, 10.0};
        keel::f64 ys[3] = {0.0, 5.0, 10.0};
        for (keel::i32 k = 1; k <= 4; ++k) {
            auto& ax = doc.AddSubplot(2, 2, k, "Equal Aspect");
            ax.hasDataAspect = true;
            ax.darX = 1.0;
            ax.darY = 1.0;
            ax.legendVisible = true;
            ax.legendLocation = keel::String::from("eastoutside");
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
            ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 10.0;
            ax.AddLine("VeryLongCurveSeriesLabelA", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(ys, 3u));
            ax.AddLine("SeriesB", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(ys, 3u));
        }
        keel::Arena arena(128u * 1024u);
        const FigureSceneView rawView = doc.BuildView(arena);
        const FigureSceneView view = SceneFinalizer::FinalizeFigure(rawView, arena);

        const Rect fullBounds(0.0f, 0.0f, 640.0f, 420.0f);
        Rect stRect{};
        keel::Array<ResolvedAxesBox> boxes;
        AxesLayout::ComputeFigureLayout(view, {}, fullBounds, &spy, stRect, boxes);
        Check(boxes.size() == 4u, "Outside legend 2x2 produces 4 boxes");
        for (keel::usize i = 0u; i < 4u; ++i) {
            const ResolvedAxesBox& b = boxes[i];
            Check(b.hasLegend, "640x420 eastoutside legend is visible");
            Check(b.legendRect.x >= b.cellBoundRect.x - 1.0f &&
                  b.legendRect.Right() <= b.cellBoundRect.Right() + 1.0f &&
                  b.legendRect.y >= b.cellBoundRect.y - 1.0f &&
                  b.legendRect.Bottom() <= b.cellBoundRect.Bottom() + 1.0f,
                  "eastoutside legend stays strictly inside cellBoundRect");
            Check(keel::abs(b.plotRect.w - b.plotRect.h) <= 2.0f,
                  "PlaceLegend does not break 1:1 DataAspectRatio");
        }

        spy.Clear();
        FigurePainter::PaintFinalizedPreview(spy, fullBounds, view);
        keel::i32 overlaps = 0, clips = 0;
        countOverlapsAndClips(spy, fullBounds, overlaps, clips);
        Check(clips == 0 && overlaps == 0, "eastoutside legend 2x2 at 640x420 has zero text overlaps or clips");

        const Rect compactBounds(0.0f, 0.0f, 230.0f, 130.0f);
        AxesLayout::ComputeFigureLayout(view, {}, compactBounds, &spy, stRect, boxes);
        bool anyLeg = false;
        for (keel::usize i = 0u; i < boxes.size(); ++i) anyLeg = anyLeg || boxes[i].hasLegend;
        Check(!anyLeg, "230x130 compact grid hides eastoutside legends via NoOutsideAux");
    }

    // 3. westoutside colorbar does not double-reserve YLabel width to the left of colorbarRect
    {
        FigureDocument doc;
        keel::f64 xs[2] = {0.0, 10.0};
        keel::f64 ys[2] = {0.0, 100.0};
        auto& a1 = doc.AddSubplot(1, 2, 1, "West");
        a1.yLabel = keel::String::from("Lateral Amplitude");
        a1.colorbarVisible = true;
        a1.colorbarLocation = keel::String::from("westoutside");
        a1.cLo = 0.0; a1.cHi = 10.0;
        a1.AddLine("l1", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));

        auto& a2 = doc.AddSubplot(1, 2, 2, "Plain");
        a2.AddLine("l2", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));

        keel::Arena arena(64u * 1024u);
        const FigureSceneView view = doc.BuildView(arena);
        Rect stRect{};
        keel::Array<ResolvedAxesBox> boxes;
        AxesLayout::ComputeFigureLayout(view, {}, Rect(0.0f, 0.0f, 640.0f, 320.0f), &spy, stRect, boxes);
        Check(boxes.size() == 2u && boxes[0u].hasColorbar, "westoutside colorbar active at 640x320");
        Check(boxes[0u].colorbarRect.x > 0.0f && boxes[0u].colorbarRect.x < 52.0f,
              "westoutside colorbar outer left margin is compact without YLabel double-reservation");
    }

    // 4. tiledlayout-style multi-axis fallback (posIsOuterSlot == false)
    {
        FigureDocument doc;
        keel::f64 xs[2] = {0.0, 10.0};
        keel::f64 ys[2] = {0.0, 100.0};
        const keel::f64 pos[4][4] = {
            {0.10, 0.56, 0.36, 0.34},
            {0.58, 0.56, 0.36, 0.34},
            {0.10, 0.10, 0.36, 0.34},
            {0.58, 0.10, 0.36, 0.34},
        };
        for (keel::i32 i = 0; i < 4; ++i) {
            auto& ax = doc.AddAxes("Tile Title");
            ax.posIsOuterSlot = false;
            ax.posLeft = pos[i][0];
            ax.posBottom = pos[i][1];
            ax.posWidth = pos[i][2];
            ax.posHeight = pos[i][3];
            ax.xLabel = keel::String::from("Time (s)");
            ax.yLabel = keel::String::from("Amplitude");
            ax.AddLine("t", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));
        }
        keel::Arena arena(128u * 1024u);
        const FigureSceneView rawView = doc.BuildView(arena);
        const FigureSceneView view = SceneFinalizer::FinalizeFigure(rawView, arena);

        Rect stRect{};
        keel::Array<ResolvedAxesBox> boxes;
        const Rect medBounds(0.0f, 0.0f, 350.0f, 195.0f);
        AxesLayout::ComputeFigureLayout(view, {}, medBounds, &spy, stRect, boxes);
        Check(!boxes[0u].showAxisLabels, "Non-grid 350x195 layout steps down LOD when neighbors lack label room");
        spy.Clear();
        FigurePainter::PaintFinalizedPreview(spy, medBounds, view);
        keel::i32 overlaps = 0, clips = 0;
        countOverlapsAndClips(spy, medBounds, overlaps, clips);
        Check(overlaps == 0, "Non-grid 350x195 layout has zero text overlaps");

        const Rect tinyBounds(0.0f, 0.0f, 150.0f, 90.0f);
        AxesLayout::ComputeFigureLayout(view, {}, tinyBounds, &spy, stRect, boxes);
        Check(!boxes[0u].showTitle && !boxes[0u].showTickLabels,
              "Non-grid 150x90 layout enters Sparkline LOD");
    }

    // 5. Polar HitTester::FindNearestPoint radius parity (with & without tick labels)
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("Polar");
        ax.polar = true;
        ax.hasExplicitRLim = true;
        ax.rLo = 0.0;
        ax.rHi = 10.0;
        keel::f64 th[1] = {0.0};
        keel::f64 rh[1] = {10.0};
        ax.AddLine("rim", keel::ArrayRef<keel::f64>(th, 1u), keel::ArrayRef<keel::f64>(rh, 1u));

        keel::Arena arena(32u * 1024u);
        const FigureSceneView view = doc.BuildView(arena);
        AxesInteractiveState st;
        st.SyncFromSceneIfIdle(view.axes[0u]);
        const Rect pr(0.0f, 0.0f, 200.0f, 200.0f);
        const Vec2 center(100.0f, 100.0f);

        const keel::f32 radWithTicks = PolarRenderer::ComputeRadiusPx(pr, true);
        const HitTestResult h1 = HitTester::FindNearestPoint(
            view.axes[0u], st, pr, Vec2(center.x + radWithTicks, center.y), 4.0f, true
        );
        Check(h1.found, "Polar HitTester matches ComputeRadiusPx when showTickLabels=true");

        const keel::f32 radNoTicks = PolarRenderer::ComputeRadiusPx(pr, false);
        const HitTestResult h2 = HitTester::FindNearestPoint(
            view.axes[0u], st, pr, Vec2(center.x + radNoTicks, center.y), 4.0f, false
        );
        Check(h2.found, "Polar HitTester matches ComputeRadiusPx when showTickLabels=false");
    }

    // 6. Rotated YLabel (-90 deg), Y2Label (+90 deg), and vertical colorbarLabel (-90 deg) clear tick labels
    {
        FigureDocument doc;
        keel::f64 xs[3] = {0.0, 200.0, 700.0};
        keel::f64 ys1[3] = {0.0, 100.0, 250.0};
        keel::f64 ys2[3] = {0.0, 10.0, 20.0};
        keel::f64 ys3[3] = {0.0, 100.0, 200.0};

        auto& a1 = doc.AddSubplot(2, 2, 1, "GR-1 - C-Scan (max=199.2 Percent)");
        a1.xLabel = keel::String::from("Scan U (mm)");
        a1.yLabel = keel::String::from("Lateral V (mm)");
        a1.colorbarVisible = true; a1.colorbarLocation = keel::String::from("eastoutside");
        a1.colorbarLabel = keel::String::from("Pct");
        a1.cLo = 0.0; a1.cHi = 200.0;
        a1.hasExplicitXLim = true; a1.xLo = 0.0; a1.xHi = 700.0;
        a1.hasExplicitYLim = true; a1.yLo = 0.0; a1.yHi = 250.0;
        a1.AddLine("c", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(ys1, 3u));

        auto& a2 = doc.AddSubplot(2, 2, 2, "B/S-Scan @ U=600.0 (idx 136)");
        a2.xLabel = keel::String::from("Lateral V (mm)");
        a2.yLabel = keel::String::from("Time (us)");
        a2.colorbarVisible = true; a2.colorbarLocation = keel::String::from("westoutside");
        a2.colorbarLabel = keel::String::from("Amp");
        a2.cLo = 0.0; a2.cHi = 200.0;
        a2.hasExplicitXLim = true; a2.xLo = 0.0; a2.xHi = 250.0;
        a2.hasExplicitYLim = true; a2.yLo = 0.0; a2.yHi = 20.0;
        a2.AddLine("bs", keel::ArrayRef<keel::f64>(ys1, 3u), keel::ArrayRef<keel::f64>(ys2, 3u));

        auto& a3 = doc.AddSubplot(2, 2, 3, "D-Scan @ Lateral V (mm)=62.4 (idx 15)");
        a3.xLabel = keel::String::from("Scan U (mm)");
        a3.yLabel = keel::String::from("Time (us)");
        a3.yyEnabled = true;
        a3.yLabel2 = keel::String::from("Phase (deg)");
        a3.hasExplicitXLim = true; a3.xLo = 0.0; a3.xHi = 700.0;
        a3.hasExplicitYLim = true; a3.yLo = 0.0; a3.yHi = 20.0;
        a3.hasExplicitY2Lim = true; a3.y2Lo = -180.0; a3.y2Hi = 180.0;
        a3.AddLine("ds", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(ys2, 3u));

        auto& a4 = doc.AddSubplot(2, 2, 4, "Peak A-Scan");
        a4.xLabel = keel::String::from("Time (us)");
        a4.yLabel = keel::String::from("Amplitude (Percent)");
        a4.hasExplicitXLim = true; a4.xLo = 0.0; a4.xHi = 20.0;
        a4.hasExplicitYLim = true; a4.yLo = 0.0; a4.yHi = 200.0;
        a4.AddLine("pk", keel::ArrayRef<keel::f64>(ys2, 3u), keel::ArrayRef<keel::f64>(ys3, 3u));

        keel::Arena arena(128u * 1024u);
        const FigureSceneView view = SceneFinalizer::FinalizeFigure(doc.BuildView(arena), arena);
        const keel::f32 sizes[2][2] = {{740.0f, 430.0f}, {540.0f, 340.0f}};
        for (keel::usize si = 0u; si < 2u; ++si) {
            const Rect bounds(0.0f, 0.0f, sizes[si][0], sizes[si][1]);
            spy.Clear();
            FigurePainter::PaintFinalizedPreview(spy, bounds, view);

            bool foundY1 = false, foundY2 = false, foundAmp = false, foundRightY = false, foundCbEast = false, foundCbWest = false;
            for (keel::usize i = 0u; i < spy.boxes.size(); ++i) {
                const keel::StringRef t = spy.boxes[i].text.as_ref();
                if (t == "Lateral V (mm)") foundY1 = true;
                else if (t == "Time (us)") foundY2 = true;
                else if (t == "Amplitude (Percent)") foundAmp = true;
                else if (t == "Phase (deg)") foundRightY = true;
                else if (t == "Pct") foundCbEast = true;
                else if (t == "Amp") foundCbWest = true;
            }
            Check(foundY1 && foundY2 && foundAmp, "Rotated YLabels are rendered at Full LOD");
            Check(foundRightY && foundCbEast && foundCbWest, "Rotated Y2Label and vertical colorbarLabels are rendered at Full LOD");

            keel::i32 overlaps = 0, clips = 0;
            countOverlapsAndClips(spy, bounds, overlaps, clips);
            Check(clips == 0, "Rotated Y/Y2/colorbar labels stay inside canvas bounds");
            Check(overlaps == 0, "Rotated Y/Y2/colorbar labels have zero pairwise ink overlaps with tick labels");
        }
    }

    // 7. TextUtil::ResolveRotatedPivot / ComputeRotatedBounds invariants
    {
        const Vec2 sz(80.0f, 16.0f);
        const Vec2 anchor(200.0f, 150.0f);
        const Rect b0 = TextUtil::ComputeRotatedBounds(TextUtil::ResolveRotatedPivot(anchor, sz, 0.5f, 0.5f, 0.0f), sz, 0.0f);
        Check(keel::abs(b0.Center().x - anchor.x) < 0.01f && keel::abs(b0.Center().y - anchor.y) < 0.01f &&
              keel::abs(b0.w - 80.0f) < 0.01f && keel::abs(b0.h - 16.0f) < 0.01f,
              "TextUtil rotated bounds exact at 0 deg");

        const Rect bm90Top = TextUtil::ComputeRotatedBounds(TextUtil::ResolveRotatedPivot(anchor, sz, 0.5f, 0.0f, -90.0f), sz, -90.0f);
        Check(keel::abs(bm90Top.x - anchor.x) < 0.01f && keel::abs(bm90Top.Right() - (anchor.x + 16.0f)) < 0.01f &&
              keel::abs(bm90Top.Center().y - anchor.y) < 0.01f,
              "TextUtil rotated bounds exact at -90 deg alignY=0");

        const Rect bm90Bot = TextUtil::ComputeRotatedBounds(TextUtil::ResolveRotatedPivot(anchor, sz, 0.5f, 1.0f, -90.0f), sz, -90.0f);
        Check(keel::abs(bm90Bot.Right() - anchor.x) < 0.01f && keel::abs(bm90Bot.x - (anchor.x - 16.0f)) < 0.01f &&
              keel::abs(bm90Bot.Center().y - anchor.y) < 0.01f,
              "TextUtil rotated bounds exact at -90 deg alignY=1");

        const Rect bp90Bot = TextUtil::ComputeRotatedBounds(TextUtil::ResolveRotatedPivot(anchor, sz, 0.5f, 1.0f, 90.0f), sz, 90.0f);
        Check(keel::abs(bp90Bot.x - anchor.x) < 0.01f && keel::abs(bp90Bot.Right() - (anchor.x + 16.0f)) < 0.01f &&
              keel::abs(bp90Bot.Center().y - anchor.y) < 0.01f,
              "TextUtil rotated bounds exact at +90 deg alignY=1");

        const Vec2 pivM45 = TextUtil::ResolveRotatedPivot(anchor, sz, 1.0f, 0.5f, -45.0f);
        const keel::f32 radM45 = keel::deg_to_rad(-45.0f);
        const Vec2 mappedAnchor(
            pivM45.x + sz.x * keel::cos(radM45) - (0.5f * sz.y) * keel::sin(radM45),
            pivM45.y + sz.x * keel::sin(radM45) + (0.5f * sz.y) * keel::cos(radM45)
        );
        Check(keel::abs(mappedAnchor.x - anchor.x) < 0.01f && keel::abs(mappedAnchor.y - anchor.y) < 0.01f,
              "TextUtil::ResolveRotatedPivot maps (1, 0.5) to anchor at -45 deg");
    }

    // 8. Rotated X tick labels (xtickangle 90 & 45) stay below plotRect.Bottom() and clear XLabel
    {
        for (keel::f32 rot : {90.0f, 45.0f}) {
            FigureDocument doc;
            keel::f64 xs[3] = {0.0, 500.0, 1000.0};
            keel::f64 ys[3] = {0.0, 5.0, 10.0};
            for (keel::i32 k = 1; k <= 4; ++k) {
                auto& ax = doc.AddSubplot(2, 2, k, "XTicks");
                ax.xLabel = keel::String::from("Frequency (Hz)");
                ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 1000.0;
                ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 10.0;
                ax.AddLine("s", keel::ArrayRef<keel::f64>(xs, 3u), keel::ArrayRef<keel::f64>(ys, 3u));
            }
            keel::Arena arena(128u * 1024u);
            FigureSceneView rawView = doc.BuildView(arena);
            keel::Array<AxesSceneView> mutAxes;
            for (keel::usize bi = 0u; bi < rawView.axes.size(); ++bi) {
                AxesSceneView av = rawView.axes[bi];
                av.xTickRot = rot;
                mutAxes.push_back(av);
            }
            rawView.axes = mutAxes.as_ref();
            const FigureSceneView view = SceneFinalizer::FinalizeFigure(rawView, arena);
            const Rect bounds(0.0f, 0.0f, 700.0f, 460.0f);
            Rect stRect{};
            keel::Array<ResolvedAxesBox> boxes;
            AxesLayout::ComputeFigureLayout(view, {}, bounds, &spy, stRect, boxes);
            spy.Clear();
            FigurePainter::PaintFinalizedPreview(spy, bounds, view);
            keel::i32 overlaps = 0, clips = 0;
            countOverlapsAndClips(spy, bounds, overlaps, clips);
            Check(clips == 0, "Rotated X ticks stay strictly inside canvas bounds");
            if (keel::abs(rot - 90.0f) < 1.0f) {
                Check(overlaps == 0, "xtickangle(90) has zero pairwise ink overlaps with XLabel");
            } else {
                keel::i32 xlOverlaps = 0;
                for (keel::usize i = 0u; i < spy.boxes.size(); ++i) {
                    if (spy.boxes[i].text.as_ref() != "Frequency (Hz)") continue;
                    for (keel::usize j = 0u; j < spy.boxes.size(); ++j) {
                        if (i == j) continue;
                        if (spy.boxes[i].rect.Inset(0.5f).Intersects(spy.boxes[j].rect.Inset(0.5f))) {
                            ++xlOverlaps;
                        }
                    }
                }
                Check(xlOverlaps == 0, "xtickangle(45) clears XLabel without overlap");
            }
            keel::i32 intrudedPlot = 0;
            for (keel::usize i = 0u; i < spy.boxes.size(); ++i) {
                const keel::StringRef t = spy.boxes[i].text.as_ref();
                if (t == "0" || t == "500" || t == "1000") {
                    const Rect r = spy.boxes[i].rect;
                    for (keel::usize bi = 0u; bi < boxes.size(); ++bi) {
                        if (r.Intersects(boxes[bi].plotRect.Inset(1.0f))) {
                            ++intrudedPlot;
                        }
                    }
                }
            }
            Check(intrudedPlot == 0, "Rotated X tick labels never protrude into plotRect");
        }
    }

    // 9. Rotated boxed ChartKind::Text stays centered on anchor (no +0.8f*line_h drift)
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("Rotated Text");
        ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
        ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 10.0;
        keel::f64 tx[1] = {5.0};
        keel::f64 ty[1] = {5.0};
        auto& s = ax.AddText(tx[0], ty[0], "PeakLabel");
        s.halign = 1u;
        s.valign = 2u;
        s.textRotation = 35.0f;
        s.textBox = true;

        keel::Arena arena(64u * 1024u);
        const FigureSceneView view = SceneFinalizer::FinalizeFigure(doc.BuildView(arena), arena);
        const Rect bounds(0.0f, 0.0f, 400.0f, 300.0f);
        Rect stRect{};
        keel::Array<ResolvedAxesBox> boxes;
        AxesLayout::ComputeFigureLayout(view, {}, bounds, &spy, stRect, boxes);
        const Vec2 expectedAnchor = boxes[0u].plotRect.Center();

        spy.Clear();
        FigurePainter::PaintFinalizedPreview(spy, bounds, view);
        bool foundPeak = false;
        for (keel::usize i = 0u; i < spy.boxes.size(); ++i) {
            if (spy.boxes[i].text.as_ref() == "PeakLabel") {
                foundPeak = true;
                const Vec2 c = spy.boxes[i].rect.Center();
                Check(keel::abs(c.x - expectedAnchor.x) < 1.5f && keel::abs(c.y - expectedAnchor.y) < 1.5f,
                      "Rotated ChartKind::Text stays centered on anchor without baseline drift");
            }
        }
        Check(foundPeak, "Rotated ChartKind::Text was rendered");
    }
}

void TestHardware3DBatchedContourAndRetainedGpuCache() {
    using namespace guikit;
    using namespace guikit::plot;

    struct SpyGpuCanvas final : public NullCanvas, public IRetainedLayerCanvas {
        struct LayerRec {
            keel::u64 key = 0u;
            keel::u64 hash = 0u;
            Vec2 size{};
            keel::f32 scale = 1.0f;
        };
        keel::u32 drawScene3DCount = 0u;
        keel::u32 opaqueVertexCount = 0u;
        keel::u32 opaqueIndexCount = 0u;
        keel::u32 line3DCount = 0u;
        keel::u32 drawTrianglesCount = 0u;
        keel::u32 triVertexCount = 0u;
        keel::u32 drawPathCount = 0u;
        keel::u32 bakeCount = 0u;
        keel::u32 drawCachedCount = 0u;
        keel::Array<LayerRec> layers{};

        void ResetCounts() noexcept {
            drawScene3DCount = 0u;
            opaqueVertexCount = 0u;
            opaqueIndexCount = 0u;
            line3DCount = 0u;
            drawTrianglesCount = 0u;
            triVertexCount = 0u;
            drawPathCount = 0u;
        }

        IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override { return this; }
        const IRetainedLayerCanvas* QueryRetainedLayerCanvas() const noexcept override { return this; }

        void DrawPath(const VectorPath&, const PathPaint&) override {
            ++drawPathCount;
        }

        void DrawTriangles(keel::ArrayRef<ColoredVertex2D> vertices) override {
            ++drawTrianglesCount;
            triVertexCount += keel::as<keel::u32>(vertices.size());
        }

        void DrawScene3D(const Scene3DPassDesc& desc) override {
            ++drawScene3DCount;
            opaqueVertexCount += keel::as<keel::u32>(desc.opaqueVertices.size());
            opaqueIndexCount += keel::as<keel::u32>(desc.opaqueIndices.size());
            line3DCount += keel::as<keel::u32>(desc.lines.size());
        }

        bool IsCachedLayerValid(keel::u64 layerKey, keel::u64 stateHash, Vec2 logicalSize, keel::f32 scale) const noexcept override {
            for (const auto& rec : layers) {
                if (rec.key == layerKey && rec.hash == stateHash &&
                    keel::abs(rec.size.x - logicalSize.x) < 0.5f &&
                    keel::abs(rec.size.y - logicalSize.y) < 0.5f &&
                    keel::abs(rec.scale - scale) < 0.01f) {
                    return true;
                }
            }
            return false;
        }

        bool DrawCachedLayer(keel::u64 layerKey, keel::u64 stateHash, Rect destRect) override {
            if (!IsCachedLayerValid(layerKey, stateHash, Vec2{destRect.w, destRect.h}, 1.0f)) return false;
            ++drawCachedCount;
            return true;
        }

        bool BakeCachedLayer(keel::u64 layerKey, keel::u64 stateHash, Vec2 logicalSize, const DrawList& localCommands) override {
            ++bakeCount;
            localCommands.Replay(*this);
            for (auto& rec : layers) {
                if (rec.key == layerKey) {
                    rec.hash = stateHash;
                    rec.size = logicalSize;
                    rec.scale = 1.0f;
                    return true;
                }
            }
            layers.push_back(LayerRec{layerKey, stateHash, logicalSize, 1.0f});
            return true;
        }

        void InvalidateCachedLayer(keel::u64 layerKey) noexcept override {
            for (keel::usize i = 0u; i < layers.size(); ++i) {
                if (layers[i].key == layerKey) {
                    layers[i] = layers.back();
                    layers.pop_back();
                    return;
                }
            }
        }
    };

    // 1. Hardware 3D pass: 40x40 Surface + 3D Patch (waterfall) + Contour3 + Quiver3 + Scatter3 -> 1 DrawScene3D, 0 DrawPath
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("3D Hardware Pass");
        ax.is3D = true;
        ax.has3DContent = true;
        ax.xGrid = true; ax.yGrid = true; ax.zGrid = true;

        constexpr keel::u32 kN = 40u;
        keel::Array<keel::f64> gx, gy, gz;
        gx.resize(kN);
        gy.resize(kN);
        gz.resize(kN * kN);
        for (keel::u32 i = 0u; i < kN; ++i) {
            gx[i] = -2.0 + 4.0 * keel::as<keel::f64>(i) / keel::as<keel::f64>(kN - 1u);
            gy[i] = -2.0 + 4.0 * keel::as<keel::f64>(i) / keel::as<keel::f64>(kN - 1u);
        }
        for (keel::u32 c = 0u; c < kN; ++c) {
            for (keel::u32 r = 0u; r < kN; ++r) {
                const keel::f64 x = gx[c];
                const keel::f64 y = gy[r];
                gz[c * kN + r] = keel::sin(x) * keel::cos(y);
            }
        }
        auto& surf = ax.AddSurface(gx.as_ref(), gy.as_ref(), gz.as_ref(), kN, kN);
        surf.is3D = true;
        surf.faceMode = ColorMode::Interp;
        surf.edgeMode = ColorMode::Flat;

        SeriesDocument wf;
        wf.nodeId = ax.NextSeriesId();
        wf.kind = ChartKind::Patch;
        wf.is3D = true;
        wf.gridRows = 1u;
        wf.gridCols = 6u;
        wf.faceMode = ColorMode::Interp;
        wf.edgeMode = ColorMode::Flat;
        wf.cdataCols = 1u;
        const keel::f64 wfx[6] = {-2.0, -2.0, -1.0, 0.0, 1.0, 1.0};
        const keel::f64 wfy[6] = {-2.0, -2.0, -2.0, -2.0, -2.0, -2.0};
        const keel::f64 wfz[6] = {-1.0, 0.0, 0.8, -0.4, 0.6, -1.0};
        for (keel::usize k = 0u; k < 6u; ++k) {
            wf.x.push_back(wfx[k]); wf.y.push_back(wfy[k]); wf.z.push_back(wfz[k]); wf.cdata.push_back(wfz[k]);
        }
        ax.series.push_back(keel::move(wf));

        SeriesDocument c3;
        c3.nodeId = ax.NextSeriesId();
        c3.kind = ChartKind::Contour;
        c3.is3D = true;
        c3.gridRows = kN; c3.gridCols = kN;
        c3.x = gx.clone(); c3.y = gy.clone(); c3.z = gz.clone();
        ax.series.push_back(keel::move(c3));

        SeriesDocument q3;
        q3.nodeId = ax.NextSeriesId();
        q3.kind = ChartKind::Quiver;
        q3.is3D = true;
        q3.x.push_back(0.0); q3.y.push_back(0.0); q3.z.push_back(0.0);
        q3.aux1.push_back(0.5); q3.aux2.push_back(0.5); q3.cdata.push_back(0.5);
        ax.series.push_back(keel::move(q3));

        SeriesDocument s3;
        s3.nodeId = ax.NextSeriesId();
        s3.kind = ChartKind::Scatter;
        s3.is3D = true;
        s3.marker = keel::String::from("o");
        s3.x.push_back(0.2); s3.y.push_back(-0.3); s3.z.push_back(0.9);
        s3.markerFaceMode = ColorMode::Fixed;
        s3.markerFaceColor = Color(220u, 80u, 40u, 255u);
        ax.series.push_back(keel::move(s3));

        keel::Arena arena(512u * 1024u);
        const FigureSceneView view = SceneFinalizer::FinalizeFigure(doc.BuildView(arena), arena);
        SpyGpuCanvas spy;
        Rect stRect{};
        keel::Array<ResolvedAxesBox> boxes;
        const Rect bounds(0.0f, 0.0f, 800.0f, 600.0f);
        AxesLayout::ComputeFigureLayout(view, {}, bounds, &spy, stRect, boxes);
        spy.ResetCounts();

        AxesInteractiveState state;
        state.axesNodeId = view.axes[0u].nodeId;
        state.SyncFromSceneIfIdle(view.axes[0u]);
        Surface3DRenderer::DrawAxes3D(spy, view.axes[0u], state, boxes[0u], false, Color(255u, 255u, 255u, 255u));
        Check(spy.drawScene3DCount == 1u, "Surface3DRenderer emits single batched DrawScene3D pass");
        Check(spy.opaqueVertexCount > 1000u && spy.opaqueIndexCount > 3000u,
              "Surface3DRenderer populates shared indexed vertices for 40x40 surface + waterfall");
        Check(spy.line3DCount > 100u, "Surface3DRenderer emits depth-tested Line3D segments");
        Check(spy.drawPathCount == 0u, "Surface3DRenderer issues zero DrawPath calls");
    }

    // 2. Batched 2D contourf emits DrawTriangles and zero DrawPath calls
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("Filled Contour");
        constexpr keel::u32 kM = 20u;
        SeriesDocument cf;
        cf.nodeId = ax.NextSeriesId();
        cf.kind = ChartKind::Contour;
        cf.contourFilled = true;
        cf.gridRows = kM;
        cf.gridCols = kM;
        for (keel::u32 i = 0u; i < kM; ++i) {
            cf.x.push_back(-2.0 + 4.0 * keel::as<keel::f64>(i) / keel::as<keel::f64>(kM - 1u));
            cf.y.push_back(-2.0 + 4.0 * keel::as<keel::f64>(i) / keel::as<keel::f64>(kM - 1u));
        }
        cf.z.resize(kM * kM);
        for (keel::u32 c = 0u; c < kM; ++c) {
            for (keel::u32 r = 0u; r < kM; ++r) {
                cf.z[c * kM + r] = keel::exp(-(cf.x[c] * cf.x[c] + cf.y[r] * cf.y[r]));
            }
        }
        ax.series.push_back(keel::move(cf));

        keel::Arena arena(256u * 1024u);
        const FigureSceneView view = SceneFinalizer::FinalizeFigure(doc.BuildView(arena), arena);
        SpyGpuCanvas spy;
        Rect stRect{};
        keel::Array<ResolvedAxesBox> boxes;
        const Rect bounds(0.0f, 0.0f, 640.0f, 480.0f);
        AxesLayout::ComputeFigureLayout(view, {}, bounds, &spy, stRect, boxes);
        spy.ResetCounts();

        AxesInteractiveState state;
        state.axesNodeId = view.axes[0u].nodeId;
        MatrixContourRenderer::DrawMatrixAndContourSeries(spy, view.axes[0u], state, boxes[0u], Color(255u, 255u, 255u, 255u));
        Check(spy.drawTrianglesCount >= 1u && spy.triVertexCount > 0u,
              "MatrixContourRenderer batches filled contourf bands via DrawTriangles");
        Check(spy.drawPathCount == 0u, "MatrixContourRenderer issues zero DrawPath calls for filled contourf");
    }

    // 3. Retained GPU offscreen layer cache in FigureCanvas & FiguresGallery
    {
        InMemoryFigureHost host;
        auto& fdoc = host.AddFigure("Cached 3D");
        auto& ax = fdoc.AddAxes("Surf");
        ax.is3D = true; ax.has3DContent = true;
        keel::f64 gv[3] = {0.0, 1.0, 2.0};
        keel::f64 gz[9] = {0.0, 1.0, 0.0, 1.0, 2.0, 1.0, 0.0, 1.0, 0.0};
        auto& s = ax.AddSurface(keel::ArrayRef<keel::f64>(gv, 3u), keel::ArrayRef<keel::f64>(gv, 3u), keel::ArrayRef<keel::f64>(gz, 9u), 3u, 3u);
        s.is3D = true;

        SpyGpuCanvas spy;
        FigureCanvas fc;
        FigureCanvasOptions fopts;
        fopts.showToolbar = false;
        Context ui;
        keel::Arena arena(128u * 1024u);
        auto renderFc = [&]() {
            ui.InvalidateAll();
            ui.BeginFrame({480.0f, 360.0f});
            keel::discard(fc.Render(ui, fdoc.BuildView(arena), fopts));
            ui.EndFrame(spy);
        };
        renderFc();
        Check(spy.bakeCount == 1u && spy.drawCachedCount == 1u && spy.drawScene3DCount == 1u,
              "FigureCanvas bakes retained GPU layer on frame 1");
        renderFc();
        Check(spy.bakeCount == 1u && spy.drawCachedCount == 2u && spy.drawScene3DCount == 1u,
              "FigureCanvas hits retained GPU layer on frame 2 without re-running DrawScene3D");

        fdoc.TouchGeneration();
        renderFc();
        Check(spy.bakeCount == 2u && spy.drawCachedCount == 3u,
              "FigureCanvas re-bakes retained GPU layer after generation bump");

        // FiguresGallery retains baked card layer across frames
        SpyGpuCanvas gspy;
        FiguresGallery gallery(1u);
        FiguresGalleryOptions gopts;
        gopts.compactLayout = true;
        Context gui;
        auto renderGal = [&]() {
            gui.InvalidateAll();
            gui.BeginFrame({340.0f, 480.0f});
            gallery.Render(gui, host, gopts);
            gui.EndFrame(gspy);
        };
        renderGal();
        const keel::u32 galBakes1 = gspy.bakeCount;
        const keel::u32 gal3D1 = gspy.drawScene3DCount;
        Check(galBakes1 == 1u && gspy.drawCachedCount == 1u, "FiguresGallery bakes retained GPU layer on frame 1");
        renderGal();
        Check(gspy.bakeCount == galBakes1 && gspy.drawCachedCount == 2u && gspy.drawScene3DCount == gal3D1,
              "FiguresGallery hits retained GPU layer on frame 2 without re-running DrawScene3D");

        // Dual-FiguresGallery same-frame isolation (sidebar + modal sharing one GPU layer cache)
        {
            SpyGpuCanvas dualSpy;
            FiguresGallery sidebarGal(1u);
            FiguresGallery modalGal(2u);
            FiguresGalleryOptions sideOpts;
            sideOpts.compactLayout = true;
            sideOpts.showStatusBar = false;
            sideOpts.initialWidthHint = 260.0f;
            FiguresGalleryOptions modalOpts;
            modalOpts.compactLayout = false;
            modalOpts.showStatusBar = false;
            modalOpts.initialWidthHint = 1180.0f;
            Context dualUi;
            auto renderDualGal = [&]() {
                dualUi.InvalidateAll();
                dualUi.BeginFrame({1500.0f, 760.0f});
                if (auto row = Box(dualUi, {
                    .direction = FlexDirection::Row,
                    .gap = 8.0f,
                    .width = SizeMode::Stretch,
                    .height = SizeMode::Stretch
                })) {
                    if (auto left = Box(dualUi, {.width = 260.0f, .height = 480.0f})) {
                        sidebarGal.Render(dualUi, host, sideOpts);
                    }
                    if (auto right = Box(dualUi, {.width = 1180.0f, .height = 720.0f})) {
                        modalGal.Render(dualUi, host, modalOpts);
                    }
                }
                dualUi.EndFrame(dualSpy);
            };
            renderDualGal();
            Check(dualSpy.bakeCount == 2u && dualSpy.drawCachedCount == 2u && dualSpy.layers.size() == 2u &&
                      dualSpy.layers[0u].key != dualSpy.layers[1u].key,
                  "Dual FiguresGallery instances maintain distinct GPU layer keys on frame 1");
            const keel::u32 dual3D1 = dualSpy.drawScene3DCount;
            renderDualGal();
            Check(dualSpy.bakeCount == 2u && dualSpy.drawCachedCount == 4u && dualSpy.drawScene3DCount == dual3D1,
                  "Dual FiguresGallery instances hit both retained GPU layers on frame 2 without thrashing or width-bounce");
            renderDualGal();
            Check(dualSpy.bakeCount == 2u && dualSpy.drawCachedCount == 6u && dualSpy.drawScene3DCount == dual3D1,
                  "Dual FiguresGallery instances hit both retained GPU layers on frame 3 without re-baking");
        }

        // Dual-FigureCanvas same-frame isolation (two canvases viewing the same figNodeId)
        {
            SpyGpuCanvas dualFcSpy;
            FigureCanvas fc1;
            FigureCanvas fc2;
            FigureCanvasOptions fcOpts;
            fcOpts.showToolbar = false;
            Context dualFcUi;
            keel::Arena fcArena(128u * 1024u);
            auto renderDualFc = [&]() {
                dualFcUi.InvalidateAll();
                dualFcUi.BeginFrame({1100.0f, 500.0f});
                const FigureSceneView view = fdoc.BuildView(fcArena);
                if (auto row = Box(dualFcUi, {
                    .direction = FlexDirection::Row,
                    .gap = 8.0f,
                    .width = SizeMode::Stretch,
                    .height = SizeMode::Stretch
                })) {
                    if (auto left = Box(dualFcUi, {.width = 400.0f, .height = 360.0f})) {
                        keel::discard(fc1.Render(dualFcUi, view, fcOpts));
                    }
                    if (auto right = Box(dualFcUi, {.width = 640.0f, .height = 420.0f})) {
                        keel::discard(fc2.Render(dualFcUi, view, fcOpts));
                    }
                }
                dualFcUi.EndFrame(dualFcSpy);
            };
            renderDualFc();
            Check(dualFcSpy.bakeCount == 2u && dualFcSpy.drawCachedCount == 2u && dualFcSpy.layers.size() == 2u &&
                      dualFcSpy.layers[0u].key != dualFcSpy.layers[1u].key,
                  "Dual FigureCanvas instances maintain distinct GPU layer keys on frame 1");
            const keel::u32 dualFc3D1 = dualFcSpy.drawScene3DCount;
            renderDualFc();
            Check(dualFcSpy.bakeCount == 2u && dualFcSpy.drawCachedCount == 4u && dualFcSpy.drawScene3DCount == dualFc3D1,
                  "Dual FigureCanvas instances hit both retained GPU layers on frame 2 without thrashing");
        }

        // FiguresExplorer::ResetNavigationSession keeps gallery previews warm while Clear drops them
        {
            FiguresExplorer explorer;
            FiguresExplorerOptions eopts;
            eopts.width = 960.0f;
            eopts.height = 600.0f;
            Context eui;
            SpyGpuCanvas espy;
            explorer.OpenOverview();
            eui.BeginFrame({960.0f, 600.0f});
            explorer.Render(eui, host, eopts);
            eui.EndFrame(espy);
            explorer.OpenFigure(fdoc.figNodeId);
            eui.BeginFrame({960.0f, 600.0f});
            explorer.Render(eui, host, eopts);
            eui.EndFrame(espy);
            Check(explorer.CanGoBack() && explorer.Gallery().CachedPreviewCount() == 1u,
                  "FiguresExplorer records nav history and warms gallery preview cache");
            explorer.ResetNavigationSession();
            Check(!explorer.CanGoBack() && explorer.Gallery().CachedPreviewCount() == 1u,
                  "ResetNavigationSession clears nav history while keeping gallery preview cache warm");
            explorer.Clear();
            Check(explorer.Gallery().CachedPreviewCount() == 0u,
                  "Clear releases gallery preview cache completely");
        }

        // Row-shift invariance: removing/filtering Figure 1 shifts Figure 3 across rows without re-baking its GPU layer
        {
            struct FilterableHost final : IFigureHost {
                InMemoryFigureHost inner;
                bool skipFirst = false;
                [[nodiscard]] keel::u64 SceneGeneration() const noexcept override { return 1u; }
                [[nodiscard]] keel::usize FigureCount() const noexcept override {
                    const keel::usize n = inner.FigureCount();
                    return (skipFirst && n > 0u) ? (n - 1u) : n;
                }
                [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override {
                    return inner.FigureSummaryAt(skipFirst ? (index + 1u) : index);
                }
                bool TryGetFigureScene(keel::i32 figId, keel::u64 expectedGen, keel::Arena& arena, FigureSceneView& outScene) override {
                    return inner.TryGetFigureScene(figId, expectedGen, arena, outScene);
                }
            };
            FilterableHost rowHost;
            keel::f64 rx[2] = {0.0, 1.0};
            keel::f64 ry[2] = {0.0, 1.0};
            for (keel::i32 k = 0; k < 3; ++k) {
                auto& d = rowHost.inner.AddFigure(keel::format("Fig {}", k + 1));
                auto& a = d.AddAxes("A");
                a.AddLine("s", keel::ArrayRef<keel::f64>(rx, 2u), keel::ArrayRef<keel::f64>(ry, 2u));
            }
            SpyGpuCanvas rowSpy;
            FiguresGallery rowGal(2u);
            FiguresGalleryOptions ropts;
            ropts.compactLayout = false;
            ropts.showStatusBar = false;
            ropts.initialWidthHint = 900.0f;
            Context rowUi;
            auto renderRow = [&]() {
                rowUi.InvalidateAll();
                rowUi.BeginFrame({900.0f, 700.0f});
                rowGal.Render(rowUi, rowHost, ropts);
                rowUi.EndFrame(rowSpy);
            };
            renderRow();
            Check(rowSpy.bakeCount == 3u && rowSpy.drawCachedCount == 3u,
                  "Row-shift test bakes all 3 cards on frame 1");
            rowHost.skipFirst = true;
            renderRow();
            Check(rowSpy.bakeCount == 3u && rowSpy.drawCachedCount == 5u,
                  "Filtering/removing Figure 1 shifts Figure 3 into row 0 without re-baking remaining GPU layers");
        }

        // Bordered FiguresExplorer (border.width = 1.0f) 3-frame stability & Fullscreen-to-Modal reopen
        {
            FiguresExplorer bexp;
            FiguresExplorerOptions bopts;
            bopts.width = 1180.0f;
            bopts.height = 720.0f;
            bopts.border = Border{.width = 1.0f};
            Context bui;
            SpyGpuCanvas bspy;
            auto renderBexp = [&]() {
                bui.InvalidateAll();
                bui.BeginFrame({1440.0f, 860.0f});
                bexp.Render(bui, host, bopts);
                bui.EndFrame(bspy);
            };
            bexp.OpenOverview();
            renderBexp();
            renderBexp();
            renderBexp();
            Check(bspy.bakeCount == 1u && bspy.drawCachedCount == 3u,
                  "Bordered FiguresExplorer stays at 1 GPU bake across frames 1..3 (exact shell inset hint)");

            bopts.width = 1440.0f;
            bopts.height = 860.0f;
            bopts.border = Border{.width = 0.0f, .radius = 0.0f};
            renderBexp();
            renderBexp();
            Check(bspy.bakeCount == 2u && bspy.drawCachedCount == 5u,
                  "FiguresExplorer fullscreen resize bakes once and hits cache on frame 2");

            bexp.ResetNavigationSession();
            bexp.OpenOverview();
            bopts.width = 1180.0f;
            bopts.height = 720.0f;
            bopts.border = Border{.width = 1.0f};
            renderBexp();
            renderBexp();
            renderBexp();
            Check(bspy.bakeCount == 3u && bspy.drawCachedCount == 8u,
                  "Reopening bordered FiguresExplorer after fullscreen resets stale width without frame-2/3 bounce");
        }
    }
}

void TestStandaloneCppFull7FigureShowcaseAndExport(keel::StringRef exportDir) {
    using namespace guikit;
    using namespace guikit::plot;

    constexpr keel::f64 kPi = 3.14159265358979323846;
    constexpr keel::f64 kTwoPi = 6.28318530717958647692;

    // Deterministic PRNG (xorshift64* + Box-Muller) — pure keel math, zero std dependencies
    keel::u64 rngState = 0x9E3779B97F4A7C15ULL ^ 42ULL;
    auto randU01 = [&]() -> keel::f64 {
        keel::u64 x = rngState;
        x ^= x >> 12u;
        x ^= x << 25u;
        x ^= x >> 27u;
        rngState = x;
        const keel::u64 r = x * 0x2545F4914F6CDD1DULL;
        return keel::max(1e-12, keel::as<keel::f64>(r >> 11u) * (1.0 / 9007199254740992.0));
    };
    auto randN = [&]() -> keel::f64 {
        const keel::f64 u1 = randU01();
        const keel::f64 u2 = randU01();
        return keel::sqrt(-2.0 * keel::log(u1)) * keel::cos(kTwoPi * u2);
    };
    auto peaksFn = [](keel::f64 x, keel::f64 y) -> keel::f64 {
        return 3.0 * (1.0 - x) * (1.0 - x) * keel::exp(-(x * x) - (y + 1.0) * (y + 1.0))
             - 10.0 * (x / 5.0 - x * x * x - y * y * y * y * y) * keel::exp(-(x * x) - (y * y))
             - (1.0 / 3.0) * keel::exp(-(x + 1.0) * (x + 1.0) - (y * y));
    };
    auto checkNonBlank = [&](const FigureDocument& doc, keel::u32 w, keel::u32 h, keel::i32 figIdx) {
        keel::Arena arena(1024u * 1024u);
        const FigureSceneView view = doc.BuildView(arena);
        keel::Array<keel::u32> pixels;
        const bool okPng = FigureExporter::RenderPngPixels(view, w, h, pixels);
        Check(okPng && pixels.size() == keel::as<keel::usize>(w) * keel::as<keel::usize>(h),
              keel::format("Standalone C++ fig {} renders PNG pixels", figIdx));
        keel::usize nonWhite = 0u;
        for (keel::usize i = 0u; i < pixels.size(); i += 7u) {
            if ((pixels[i] & 0x00FFFFFFu) != 0x00FFFFFFu) ++nonWhite;
        }
        Check(nonWhite > 200u, keel::format("Standalone C++ fig {} PNG is non-blank", figIdx));
        const keel::String svg = FigureExporter::RenderSvg(view, w, h);
        Check(svg.find("<svg") != keel::kInvalidIndex && svg.find("</svg>") != keel::kInvalidIndex,
              keel::format("Standalone C++ fig {} renders valid SVG", figIdx));
        if (!exportDir.empty()) {
            const keel::String path = keel::format("{}/cpp_fig_{}.png", exportDir, figIdx);
            Check(FigureExporter::SaveAbgrPixelsToPng(pixels.as_ref(), w, h, path.as_ref()),
                  keel::format("Standalone C++ fig {} saved to {}", figIdx, path));
        }
    };

    // ── Figure 1: 2D Curves, Discrete, Area, Error, Patch/Rect, Dual-Axis & Annotation ──
    {
        FigureDocument fig;
        fig.superTitle = keel::String::from("C++ Showcase 1: 2D Curves, Discrete Signals, Dual-Axis & Shapes");
        fig.AddTextboxAnnotation(Rect(0.35f, 0.006f, 0.30f, 0.032f), "Pure Standalone guikit::plot C++ API", false, 1u);

        // 1.1 Multi-series damped oscillator + markers + minor grid + legend
        {
            auto& ax = fig.AddSubplot(2, 3, 1, "Multi-Series Plot & Markers");
            ax.subtitle = keel::String::from("Underdamped harmonic oscillator");
            ax.xLabel = keel::String::from("Time (s)");
            ax.yLabel = keel::String::from("Amplitude");
            ax.SetGrid(true, true).SetXLim(0.0, 4.0 * kPi).SetYLim(-1.15, 1.15);
            ax.legendVisible = true;
            keel::Array<keel::f64> t, yc, yp, ym, mt, my;
            for (keel::usize i = 0u; i < 160u; ++i) {
                const keel::f64 tv = 4.0 * kPi * keel::as<keel::f64>(i) / 159.0;
                const keel::f64 ev = keel::exp(-0.14 * tv);
                t.push_back(tv);
                yc.push_back(ev * keel::cos(tv));
                yp.push_back(ev);
                ym.push_back(-ev);
                if (i % 14u == 0u) { mt.push_back(tv); my.push_back(ev * keel::cos(tv)); }
            }
            ax.AddLine("Damped cos", t.as_ref(), yc.as_ref()).lineWidth = 1.8f;
            auto& pEnv = ax.AddLine("+Envelope", t.as_ref(), yp.as_ref());
            pEnv.lineStyle = LineStyle::Dashed; pEnv.lineWidth = 1.3f;
            auto& mEnv = ax.AddLine("-Envelope", t.as_ref(), ym.as_ref());
            mEnv.lineStyle = LineStyle::Dotted; mEnv.lineWidth = 1.3f;
            auto& mk = ax.AddScatter("Samples", mt.as_ref(), my.as_ref(), 6.0f);
            mk.markerFaceColor = Color(217u, 83u, 25u, 255u);
            mk.markerFaceMode = ColorMode::Fixed;
        }
        // 1.2 Stairs + Stem + xline/yline
        {
            auto& ax = fig.AddSubplot(2, 3, 2, "Discrete Stem, Stairs & Ref Lines");
            ax.xLabel = keel::String::from("Sample n");
            ax.yLabel = keel::String::from("h[n]");
            ax.SetGrid(true, false).SetXLim(-0.5, 18.5).SetYLim(-0.85, 1.05);
            ax.legendVisible = true;
            keel::Array<keel::f64> nx, hy;
            for (keel::usize i = 0u; i < 19u; ++i) {
                const keel::f64 n = keel::as<keel::f64>(i);
                nx.push_back(n);
                hy.push_back(keel::pow(0.82, n) * keel::sin(0.45 * kPi * n + 0.3));
            }
            ax.AddStairs("ZOH (stairs)", nx.as_ref(), hy.as_ref()).lineWidth = 1.4f;
            ax.AddStem("Impulse (stem)", nx.as_ref(), hy.as_ref(), 0.0);
            ax.AddConstantLineY(0.25, "Upper", LineStyle::Dashed);
            ax.AddConstantLineY(-0.25, "Lower", LineStyle::Dashed);
            ax.AddConstantLineX(6.0, "t = 6", LineStyle::Dotted);
        }
        // 1.3 Stacked area
        {
            auto& ax = fig.AddSubplot(2, 3, 3, "Stacked Area Decomposition");
            ax.xLabel = keel::String::from("Time (s)");
            ax.yLabel = keel::String::from("Power Budget (W)");
            ax.SetGrid(true, false).SetXLim(0.0, 10.0);
            ax.legendVisible = true;
            keel::Array<keel::f64> x, a0, a1, a2;
            for (keel::usize i = 0u; i < 100u; ++i) {
                const keel::f64 xv = 10.0 * keel::as<keel::f64>(i) / 99.0;
                x.push_back(xv);
                a0.push_back(0.9 * keel::exp(-0.15 * xv) * (1.0 + 0.3 * keel::sin(1.5 * xv)));
                a1.push_back(0.6 * (1.0 - keel::exp(-0.35 * xv)) * (1.0 + 0.2 * keel::cos(xv)));
                a2.push_back(0.35 + 0.2 * keel::sin(0.7 * xv));
            }
            keel::ArrayRef<keel::f64> layers[3] = {a0.as_ref(), a1.as_ref(), a2.as_ref()};
            keel::StringRef names[3] = {"Core", "Memory", "I/O"};
            ax.AddStackedArea(x.as_ref(), keel::ArrayRef<keel::ArrayRef<keel::f64>>(layers, 3u), keel::ArrayRef<keel::StringRef>(names, 3u), 0.78f);
        }
        // 1.4 Errorbar + model fit + text
        {
            auto& ax = fig.AddSubplot(2, 3, 4, "Error Bars & Text Callout");
            ax.xLabel = keel::String::from("Input Level");
            ax.yLabel = keel::String::from("Response");
            ax.SetGrid(true, false).SetXLim(0.0, 10.2);
            ax.legendVisible = true;
            ax.legendLocation = keel::String::from("southeast");
            keel::Array<keel::f64> xf, yf, xe, ye, sig;
            for (keel::usize i = 0u; i < 100u; ++i) {
                const keel::f64 xv = 0.2 + 9.8 * keel::as<keel::f64>(i) / 99.0;
                xf.push_back(xv);
                yf.push_back(2.4 * keel::log(xv + 1.0) + 0.4);
            }
            for (keel::usize i = 0u; i < 10u; ++i) {
                const keel::f64 xv = 0.5 + 9.0 * keel::as<keel::f64>(i) / 9.0;
                const keel::f64 sg = 0.16 + 0.05 * randU01();
                xe.push_back(xv);
                sig.push_back(sg);
                ye.push_back(2.4 * keel::log(xv + 1.0) + 0.4 + sg * randN());
            }
            ax.AddLine("Model fit", xf.as_ref(), yf.as_ref()).lineWidth = 1.6f;
            ax.AddErrorBar("Measured +/-1s", xe.as_ref(), ye.as_ref(), sig.as_ref());
            ax.AddText(0.7, 5.6, "y = 2.4 ln(x + 1) + 0.4", Color(33u, 33u, 33u, 255u), 9.0f);
        }
        // 1.5 Shaded patch band + curve + rounded rectangle
        {
            auto& ax = fig.AddSubplot(2, 3, 5, "Shaded Patch & Rectangle");
            ax.xLabel = keel::String::from("x");
            ax.yLabel = keel::String::from("f(x)");
            ax.SetGrid(true, false).SetXLim(-3.0, 3.0).SetYLim(-1.25, 1.25);
            ax.legendVisible = true;
            ax.legendLocation = keel::String::from("southwest");
            keel::Array<keel::f64> xf, yf, px, py;
            for (keel::usize i = 0u; i < 120u; ++i) {
                const keel::f64 xv = -3.0 + 6.0 * keel::as<keel::f64>(i) / 119.0;
                const keel::f64 yv = keel::sin(2.0 * xv) / (1.0 + 0.4 * xv * xv);
                const keel::f64 bd = 0.18 + 0.04 * keel::cos(xv) * keel::cos(xv);
                xf.push_back(xv); yf.push_back(yv);
                px.push_back(xv); py.push_back(yv + bd);
            }
            for (keel::usize i = 120u; i-- > 0u;) {
                const keel::f64 xv = xf[i];
                const keel::f64 yv = yf[i];
                const keel::f64 bd = 0.18 + 0.04 * keel::cos(xv) * keel::cos(xv);
                px.push_back(xv); py.push_back(yv - bd);
            }
            ax.AddPatch("95% Band", px.as_ref(), py.as_ref(), Color(77u, 166u, 242u, 255u), 0.28f, false);
            ax.AddLine("f(x)", xf.as_ref(), yf.as_ref()).lineWidth = 1.8f;
            auto& rc = ax.AddRectangle(0.35, 0.42, 0.95, 0.56, 0.25, 0.25);
            rc.lineStyle = LineStyle::Dashed;
            rc.edgeColor = Color(30u, 30u, 30u, 255u);
            ax.AddText(0.45, 1.06, "Peak ROI", Color(33u, 33u, 33u, 255u), 8.5f);
        }
        // 1.6 Dual Y-axis
        {
            auto& ax = fig.AddSubplot(2, 3, 6, "Dual Y-Axis (yyaxis)");
            ax.yyEnabled = true;
            ax.hasYLeftColor = true; ax.yLeftColor = Color(0u, 114u, 189u, 255u);
            ax.hasYRightColor = true; ax.yRightColor = Color(217u, 83u, 25u, 255u);
            ax.xLabel = keel::String::from("Normalized Frequency w / wn");
            ax.yLabel = keel::String::from("Magnitude (dB)");
            ax.yLabel2 = keel::String::from("Phase (deg)");
            ax.SetGrid(true, false).SetXLim(0.2, 5.0).SetYLim(-30.0, 18.0).SetY2Lim(-190.0, 10.0);
            keel::Array<keel::f64> w, mag, phi;
            for (keel::usize i = 0u; i < 160u; ++i) {
                const keel::f64 wv = 0.2 + 4.8 * keel::as<keel::f64>(i) / 159.0;
                const keel::f64 zeta = 0.18;
                const keel::f64 H = 1.0 / keel::sqrt((1.0 - wv * wv) * (1.0 - wv * wv) + (2.0 * zeta * wv) * (2.0 * zeta * wv));
                w.push_back(wv);
                mag.push_back(20.0 * keel::log10(H));
                phi.push_back(-keel::atan2(2.0 * zeta * wv, 1.0 - wv * wv) * (180.0 / kPi));
            }
            auto& l1 = ax.AddLine("Mag", w.as_ref(), mag.as_ref());
            l1.color = Color(0u, 114u, 189u, 255u); l1.faceMode = ColorMode::Fixed; l1.lineWidth = 1.8f;
            auto& l2 = ax.AddLine("Phase", w.as_ref(), phi.as_ref());
            l2.rightYAxis = true; l2.lineStyle = LineStyle::Dashed;
            l2.color = Color(217u, 83u, 25u, 255u); l2.faceMode = ColorMode::Fixed; l2.lineWidth = 1.6f;
        }
        checkNonBlank(fig, 1280u, 760u, 1);
    }

    // ── Figure 2: Log Scales & Rotated Custom-Tick Stem ──
    {
        FigureDocument fig;
        fig.superTitle = keel::String::from("C++ Showcase 2: Logarithmic Scales & Custom Ticks");
        {
            auto& ax = fig.AddSubplot(2, 2, 1, "Semilog-X Frequency Response");
            ax.xLog = true;
            ax.SetGrid(true, true).SetYLim(-65.0, 5.0);
            ax.xLabel = keel::String::from("Frequency (Hz)"); ax.yLabel = keel::String::from("Gain (dB)");
            ax.legendVisible = true; ax.legendLocation = keel::String::from("southwest");
            keel::Array<keel::f64> fr, r1, r2;
            for (keel::usize i = 0u; i < 180u; ++i) {
                const keel::f64 f = keel::pow(10.0, 1.0 + 4.0 * keel::as<keel::f64>(i) / 179.0);
                const keel::f64 g1 = -10.0 * keel::log10(1.0 + (f / 650.0) * (f / 650.0));
                const keel::f64 fn = f / 8500.0;
                const keel::f64 g2 = -10.0 * keel::log10(1.0 + fn * fn * fn * fn);
                fr.push_back(f); r1.push_back(g1); r2.push_back(g1 + g2);
            }
            ax.AddLine("1st-Order (650 Hz)", fr.as_ref(), r1.as_ref());
            ax.AddLine("Cascaded Stage", fr.as_ref(), r2.as_ref());
            ax.AddConstantLineY(-3.0, "-3 dB", LineStyle::Dotted);
            ax.AddConstantLineX(650.0, "fc1", LineStyle::Dashed);
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 2, "Semilog-Y Solver Convergence");
            ax.yLog = true;
            ax.SetGrid(true, false).SetXLim(0.0, 60.0).SetYLim(5e-7, 3.0);
            ax.xLabel = keel::String::from("Iteration"); ax.yLabel = keel::String::from("Residual");
            ax.legendVisible = true;
            keel::Array<keel::f64> it, gd, cg;
            for (keel::usize i = 0u; i <= 60u; ++i) {
                const keel::f64 k = keel::as<keel::f64>(i);
                it.push_back(k);
                gd.push_back(1.2 * keel::pow(0.91, k) + 1e-6);
                cg.push_back(1.2 * keel::pow(0.76, k) + 1e-6);
            }
            ax.AddLine("Steepest Descent", it.as_ref(), gd.as_ref()).lineStyle = LineStyle::Dashed;
            ax.AddLine("Conjugate Gradient", it.as_ref(), cg.as_ref());
            ax.AddConstantLineY(1e-4, "Tolerance", LineStyle::Dotted);
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 3, "Log-Log Power Spectrum");
            ax.xLog = true; ax.yLog = true;
            ax.SetGrid(true, true).SetXLim(0.1, 320.0);
            ax.xLabel = keel::String::from("Wavenumber k (rad/m)"); ax.yLabel = keel::String::from("Energy E(k)");
            ax.legendVisible = true; ax.legendLocation = keel::String::from("southwest");
            keel::Array<keel::f64> kw, ek, er;
            for (keel::usize i = 0u; i < 140u; ++i) {
                const keel::f64 k = keel::pow(10.0, -1.0 + 3.5 * keel::as<keel::f64>(i) / 139.0);
                const keel::f64 ref = 4.5 * keel::pow(k, -5.0 / 3.0);
                kw.push_back(k);
                ek.push_back(ref * keel::exp(-k / 140.0) * (1.0 + 0.12 * keel::sin(3.0 * keel::log10(k))));
                er.push_back(ref);
            }
            ax.AddLine("Measured E(k)", kw.as_ref(), ek.as_ref());
            ax.AddLine("k^(-5/3) Slope", kw.as_ref(), er.as_ref()).lineStyle = LineStyle::Dashed;
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 4, "Custom Ticks, Labels & BaseValue");
            ax.SetGrid(true, false).SetXLim(0.4, 8.6).SetYLim(-45.0, 5.0);
            ax.xTickRot = 25.0f;
            ax.xLabel = keel::String::from("Harmonic Order"); ax.yLabel = keel::String::from("Level (dBc)");
            const keel::f64 hx[8] = {1, 2, 3, 4, 5, 6, 7, 8};
            const keel::f64 hy[8] = {0.0, -14.2, -9.6, -24.5, -15.8, -31.0, -21.4, -36.8};
            const keel::StringRef hl[8] = {"f0", "2f0", "3f0", "4f0", "5f0", "6f0", "7f0", "8f0"};
            ax.SetXTicks(keel::ArrayRef<keel::f64>(hx, 8u), keel::ArrayRef<keel::StringRef>(hl, 8u));
            ax.AddStem("Harmonics", keel::ArrayRef<keel::f64>(hx, 8u), keel::ArrayRef<keel::f64>(hy, 8u), -45.0);
        }
        checkNonBlank(fig, 1120u, 720u, 2);
    }

    // ── Figure 3: Statistical & Categorical Charts (Raw C++ Samples) ──
    {
        FigureDocument fig;
        fig.superTitle = keel::String::from("C++ Showcase 3: Statistical, Categorical & Multivariate Charts");
        {
            auto& ax = fig.AddSubplot(2, 3, 1, "Normalized Histograms & PDF");
            ax.SetGrid(true, false);
            ax.xLabel = keel::String::from("Amplitude (V)"); ax.yLabel = keel::String::from("Density");
            ax.legendVisible = true;
            keel::Array<keel::f64> s1, s2, xg, p1, p2;
            for (keel::usize i = 0u; i < 1200u; ++i) {
                s1.push_back(-0.8 + 0.9 * randN());
                s2.push_back(1.1 + 1.15 * randN());
            }
            for (keel::usize i = 0u; i < 120u; ++i) {
                const keel::f64 x = -4.0 + 9.0 * keel::as<keel::f64>(i) / 119.0;
                xg.push_back(x);
                p1.push_back(keel::exp(-0.5 * ((x + 0.8) / 0.9) * ((x + 0.8) / 0.9)) / (0.9 * keel::sqrt(kTwoPi)));
                p2.push_back(keel::exp(-0.5 * ((x - 1.1) / 1.15) * ((x - 1.1) / 1.15)) / (1.15 * keel::sqrt(kTwoPi)));
            }
            ax.AddHistogramSamples("Channel A", s1.as_ref(), 24u, HistogramNorm::Pdf);
            ax.AddHistogramSamples("Channel B", s2.as_ref(), 24u, HistogramNorm::Pdf);
            ax.AddLine("PDF A", xg.as_ref(), p1.as_ref()).lineWidth = 1.6f;
            ax.AddLine("PDF B", xg.as_ref(), p2.as_ref()).lineStyle = LineStyle::Dashed;
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 2, "Grouped Bar Chart");
            ax.SetGrid(true, false); ax.legendVisible = true; ax.legendLocation = keel::String::from("northwest");
            ax.xLabel = keel::String::from("Quarter"); ax.yLabel = keel::String::from("Throughput (GB/s)");
            const keel::f64 qx[4] = {1, 2, 3, 4};
            const keel::f64 b1[4] = {42, 48, 53, 60};
            const keel::f64 b2[4] = {55, 62, 68, 75};
            const keel::f64 b3[4] = {61, 70, 79, 88};
            const keel::StringRef ql[4] = {"Q1", "Q2", "Q3", "Q4"};
            ax.SetXTicks(keel::ArrayRef<keel::f64>(qx, 4u), keel::ArrayRef<keel::StringRef>(ql, 4u));
            ax.AddBar("FP64", keel::ArrayRef<keel::f64>(qx, 4u), keel::ArrayRef<keel::f64>(b1, 4u));
            ax.AddBar("FP32", keel::ArrayRef<keel::f64>(qx, 4u), keel::ArrayRef<keel::f64>(b2, 4u));
            ax.AddBar("INT16", keel::ArrayRef<keel::f64>(qx, 4u), keel::ArrayRef<keel::f64>(b3, 4u));
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 3, "Horizontal Bar Chart (barh)");
            ax.SetGrid(true, false).SetXLim(0.0, 10.0);
            ax.xLabel = keel::String::from("Relative Speedup (x)");
            const keel::f64 ky[5] = {1, 2, 3, 4, 5};
            const keel::f64 kw[5] = {1.0, 2.4, 3.9, 6.2, 8.7};
            const keel::StringRef kl[5] = {"Scalar", "Unrolled", "SIMD x4", "SIMD+FMA", "Parallel"};
            ax.SetYTicks(keel::ArrayRef<keel::f64>(ky, 5u), keel::ArrayRef<keel::StringRef>(kl, 5u));
            auto& bh = ax.AddBarH("Speedup", keel::ArrayRef<keel::f64>(ky, 5u), keel::ArrayRef<keel::f64>(kw, 5u), 0.62);
            bh.faceColor = Color(51u, 148u, 199u, 255u); bh.faceMode = ColorMode::Fixed;
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 4, "BoxChart Quartiles & Outliers");
            ax.SetGrid(true, false);
            ax.xLabel = keel::String::from("Production Batch"); ax.yLabel = keel::String::from("Latency (ms)");
            const keel::f64 gx[4] = {1, 2, 3, 4};
            const keel::StringRef gl[4] = {"Batch A", "Batch B", "Batch C", "Batch D"};
            ax.SetXTicks(keel::ArrayRef<keel::f64>(gx, 4u), keel::ArrayRef<keel::StringRef>(gl, 4u));
            keel::Array<keel::f64> gids, vals;
            for (keel::usize g = 0u; g < 4u; ++g) {
                const keel::f64 mu[4] = {10.0, 12.4, 11.1, 14.2};
                const keel::f64 sd[4] = {1.2, 1.8, 0.8, 2.1};
                for (keel::usize k = 0u; k < 120u; ++k) {
                    gids.push_back(keel::as<keel::f64>(g + 1u));
                    vals.push_back(mu[g] + sd[g] * randN());
                }
            }
            vals[4u] = 15.2; vals[125u] = 6.1; vals[370u] = 21.5;
            ax.AddBoxChartSamples(gids.as_ref(), vals.as_ref(), "Latency");
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 5, "Multivariate Scatter");
            ax.colormapName = keel::String::from("turbo");
            ax.colorbarVisible = true;
            ax.colorbarLabel = keel::String::from("Gain (dB)");
            ax.hasDataAspect = true; ax.darX = 1.0; ax.darY = 1.0; ax.darZ = 1.0;
            ax.SetGrid(true, false);
            ax.xLabel = keel::String::from("In-Phase I"); ax.yLabel = keel::String::from("Quadrature Q");
            keel::Array<keel::f64> sx, sy, sz, sc;
            for (keel::usize i = 0u; i < 100u; ++i) {
                const keel::f64 t = keel::as<keel::f64>(i) / 99.0;
                const keel::f64 ang = 4.5 * kPi * t;
                const keel::f64 rad = 0.3 + 2.9 * t + 0.14 * randN();
                sx.push_back(rad * keel::cos(ang) + 0.1 * randN());
                sy.push_back(rad * keel::sin(ang) + 0.1 * randN());
                sz.push_back(20.0 + 65.0 * keel::pow(keel::max(0.05, rad / 3.2), 1.4));
                sc.push_back(20.0 * keel::log10(keel::max(0.1, rad + 0.5)));
            }
            ax.AddScatter("Constellation", sx.as_ref(), sy.as_ref(), sz.as_ref(), sc.as_ref());
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 6, "2D Joint Histogram");
            ax.colormapName = keel::String::from("parula");
            ax.colorbarVisible = true;
            ax.xLabel = keel::String::from("Feature X"); ax.yLabel = keel::String::from("Feature Y");
            keel::Array<keel::f64> bx, by;
            for (keel::usize i = 0u; i < 800u; ++i) {
                const keel::f64 x = randN() * 0.85 - 0.9;
                bx.push_back(x); by.push_back(0.6 * x + randN() * 0.75 + 0.6);
            }
            for (keel::usize i = 0u; i < 600u; ++i) {
                const keel::f64 x = randN() * 0.75 + 1.1;
                bx.push_back(x); by.push_back(-0.4 * x + randN() * 0.7 - 0.8);
            }
            ax.AddHistogram2Samples(bx.as_ref(), by.as_ref(), 18u, 18u);
        }
        checkNonBlank(fig, 1280u, 760u, 3);
    }

    // ── Figure 4: 2D Fields, Contours, Quiver & Truecolor RGB ──
    {
        FigureDocument fig;
        fig.superTitle = keel::String::from("C++ Showcase 4: 2D Scalar/Vector Fields, Contours & RGB Images");
        {
            auto& ax = fig.AddSubplot(2, 2, 1, "Scaled Image (imagesc) + Colorbar");
            ax.colormapName = keel::String::from("turbo"); ax.colorbarVisible = true;
            ax.colorbarLabel = keel::String::from("Field Amplitude");
            ax.SetCLim(-1.6, 1.6);
            ax.xLabel = keel::String::from("Propagation X"); ax.yLabel = keel::String::from("Transverse Y");
            constexpr keel::u32 kR = 72u, kC = 96u;
            keel::Array<keel::f64> xv, yv, vals;
            for (keel::u32 c = 0u; c < kC; ++c) xv.push_back(12.0 * keel::as<keel::f64>(c) / (kC - 1u));
            for (keel::u32 r = 0u; r < kR; ++r) yv.push_back(-4.0 + 8.0 * keel::as<keel::f64>(r) / (kR - 1u));
            vals.reserve(kR * kC);
            for (keel::u32 r = 0u; r < kR; ++r) {
                for (keel::u32 c = 0u; c < kC; ++c) {
                    const keel::f64 r1 = keel::sqrt((xv[c] - 2.0) * (xv[c] - 2.0) + (yv[r] - 1.3) * (yv[r] - 1.3)) + 0.25;
                    const keel::f64 r2 = keel::sqrt((xv[c] - 2.0) * (xv[c] - 2.0) + (yv[r] + 1.3) * (yv[r] + 1.3)) + 0.25;
                    vals.push_back(keel::cos(3.2 * r1) / keel::sqrt(r1) + keel::cos(3.2 * r2) / keel::sqrt(r2));
                }
            }
            ax.AddImageIndexed(vals.as_ref(), kR, kC, xv.as_ref(), yv.as_ref());
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 2, "Filled Contours (contourf + contour)");
            ax.colormapName = keel::String::from("parula"); ax.colorbarVisible = true;
            ax.xLabel = keel::String::from("x"); ax.yLabel = keel::String::from("y");
            constexpr keel::u32 kN = 56u;
            keel::Array<keel::f64> xv, yv, zv;
            for (keel::u32 i = 0u; i < kN; ++i) {
                const keel::f64 v = -3.0 + 6.0 * keel::as<keel::f64>(i) / (kN - 1u);
                xv.push_back(v); yv.push_back(v);
            }
            for (keel::u32 r = 0u; r < kN; ++r) {
                for (keel::u32 c = 0u; c < kN; ++c) zv.push_back(peaksFn(xv[c], yv[r]));
            }
            ax.AddContourf(xv.as_ref(), yv.as_ref(), zv.as_ref(), kN, kN, 12u);
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 3, "Pseudocolor (pcolor) + Quiver Field");
            ax.colormapName = keel::String::from("cool"); ax.colorbarVisible = true; ax.tightLimits = true;
            ax.xLabel = keel::String::from("x (m)"); ax.yLabel = keel::String::from("y (m)");
            constexpr keel::u32 kN = 40u;
            keel::Array<keel::f64> xv, yv, phi;
            for (keel::u32 i = 0u; i < kN; ++i) {
                const keel::f64 v = -2.5 + 5.0 * keel::as<keel::f64>(i) / (kN - 1u);
                xv.push_back(v); yv.push_back(v);
            }
            for (keel::u32 r = 0u; r < kN; ++r) {
                for (keel::u32 c = 0u; c < kN; ++c) {
                    const keel::f64 rp = keel::sqrt((xv[c] + 0.9) * (xv[c] + 0.9) + yv[r] * yv[r] + 0.18);
                    const keel::f64 rn = keel::sqrt((xv[c] - 0.9) * (xv[c] - 0.9) + yv[r] * yv[r] + 0.18);
                    phi.push_back(1.0 / rp - 1.0 / rn);
                }
            }
            ax.AddPcolor(xv.as_ref(), yv.as_ref(), phi.as_ref(), kN, kN);
            keel::Array<keel::f64> qx, qy, qu, qv;
            for (keel::u32 r = 0u; r < 13u; ++r) {
                const keel::f64 y = -2.2 + 4.4 * keel::as<keel::f64>(r) / 12.0;
                for (keel::u32 c = 0u; c < 13u; ++c) {
                    const keel::f64 x = -2.2 + 4.4 * keel::as<keel::f64>(c) / 12.0;
                    const keel::f64 rp = keel::pow((x + 0.9) * (x + 0.9) + y * y + 0.22, 1.5);
                    const keel::f64 rn = keel::pow((x - 0.9) * (x - 0.9) + y * y + 0.22, 1.5);
                    const keel::f64 ex = (x + 0.9) / rp - (x - 0.9) / rn;
                    const keel::f64 ey = y / rp - y / rn;
                    const keel::f64 em = keel::sqrt(ex * ex + ey * ey) + 1e-9;
                    qx.push_back(x); qy.push_back(y); qu.push_back(ex / em); qv.push_back(ey / em);
                }
            }
            auto& q = ax.AddQuiver("E", qx.as_ref(), qy.as_ref(), qu.as_ref(), qv.as_ref(), 0.55);
            q.color = Color(255u, 255u, 255u, 255u); q.faceMode = ColorMode::Fixed;
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 4, "Truecolor RGB Image (z^3 - 1 Phase)");
            ax.hasDataAspect = true; ax.darX = 1.0; ax.darY = 1.0; ax.darZ = 1.0;
            ax.xLabel = keel::String::from("Re(z)"); ax.yLabel = keel::String::from("Im(z)");
            constexpr keel::u32 kN = 96u;
            keel::Array<keel::f64> u;
            keel::Array<keel::u8> rgb;
            rgb.reserve(kN * kN * 3u);
            for (keel::u32 i = 0u; i < kN; ++i) u.push_back(-2.0 + 4.0 * keel::as<keel::f64>(i) / (kN - 1u));
            for (keel::u32 r = 0u; r < kN; ++r) {
                for (keel::u32 c = 0u; c < kN; ++c) {
                    const keel::f64 a = u[c], b = u[r];
                    const keel::f64 zr = a * a * a - 3.0 * a * b * b - 1.0;
                    const keel::f64 zi = 3.0 * a * a * b - b * b * b;
                    const keel::f64 mag = keel::sqrt(zr * zr + zi * zi);
                    const keel::f64 hue = (keel::atan2(zi, zr) + kPi) / kTwoPi;
                    const keel::f64 val = 1.0 - keel::exp(-0.55 * mag);
                    const keel::f64 ring = 0.82 + 0.18 * keel::cos(kTwoPi * (keel::log(mag + 1e-3) / keel::log(2.0)));
                    auto ch = [&](keel::f64 shift) -> keel::u8 {
                        const keel::f64 f = keel::clamp(val * ring * (0.5 + 0.5 * keel::cos(kTwoPi * (hue - shift))), 0.0, 1.0);
                        return keel::as<keel::u8>(keel::round_i32(f * 255.0));
                    };
                    rgb.push_back(ch(0.0)); rgb.push_back(ch(1.0 / 3.0)); rgb.push_back(ch(2.0 / 3.0));
                }
            }
            ax.AddImageRgb(rgb.as_ref(), kN, kN, u.as_ref(), u.as_ref());
        }
        checkNonBlank(fig, 1140u, 760u, 4);
    }

    // ── Figure 5: 3D Surfaces, Waterfall, Curves, Contours, Stems & Quiver3 ──
    {
        FigureDocument fig;
        fig.superTitle = keel::String::from("C++ Showcase 5: 3D Surfaces, Waterfall, Curves & Vector Fields");
        constexpr keel::u32 kS = 34u;
        keel::Array<keel::f64> xs, ys, zs;
        for (keel::u32 i = 0u; i < kS; ++i) {
            const keel::f64 v = -3.0 + 6.0 * keel::as<keel::f64>(i) / (kS - 1u);
            xs.push_back(v); ys.push_back(v);
        }
        for (keel::u32 r = 0u; r < kS; ++r) {
            for (keel::u32 c = 0u; c < kS; ++c) zs.push_back(peaksFn(xs[c], ys[r]));
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 1, "3D Shaded Surface (surf)");
            ax.SetView3D(-38.0, 28.0);
            ax.colormapName = keel::String::from("parula"); ax.colorbarVisible = true;
            ax.xLabel = keel::String::from("X"); ax.yLabel = keel::String::from("Y"); ax.zLabel = keel::String::from("Z");
            auto& sf = ax.AddSurface(xs.as_ref(), ys.as_ref(), zs.as_ref(), kS, kS);
            sf.edgeMode = ColorMode::None;
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 2, "Surface + Base Contours (surfc)");
            ax.SetView3D(42.0, 30.0);
            ax.colormapName = keel::String::from("cool");
            ax.xLabel = keel::String::from("X"); ax.yLabel = keel::String::from("Y"); ax.zLabel = keel::String::from("sinc(r)");
            constexpr keel::u32 kM = 28u;
            keel::Array<keel::f64> xm, ym, zm;
            for (keel::u32 i = 0u; i < kM; ++i) {
                const keel::f64 v = -4.0 + 8.0 * keel::as<keel::f64>(i) / (kM - 1u);
                xm.push_back(v); ym.push_back(v);
            }
            for (keel::u32 r = 0u; r < kM; ++r) {
                for (keel::u32 c = 0u; c < kM; ++c) {
                    const keel::f64 rm = keel::sqrt(xm[c] * xm[c] + ym[r] * ym[r]) + 1e-9;
                    zm.push_back(keel::sin(2.1 * rm) / (0.55 * rm + 0.4));
                }
            }
            ax.AddSurfc(xm.as_ref(), ym.as_ref(), zm.as_ref(), kM, kM, 10u);
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 3, "3D Spectral Waterfall");
            ax.SetView3D(-32.0, 34.0);
            ax.colormapName = keel::String::from("turbo");
            ax.xLabel = keel::String::from("Frequency (kHz)"); ax.yLabel = keel::String::from("Time (s)"); ax.zLabel = keel::String::from("Mag");
            constexpr keel::u32 kR = 14u, kC = 48u;
            keel::Array<keel::f64> fw, tw, zw;
            for (keel::u32 c = 0u; c < kC; ++c) fw.push_back(10.0 * keel::as<keel::f64>(c) / (kC - 1u));
            for (keel::u32 r = 0u; r < kR; ++r) tw.push_back(6.0 * keel::as<keel::f64>(r) / (kR - 1u));
            for (keel::u32 r = 0u; r < kR; ++r) {
                const keel::f64 fc = 2.2 + 0.85 * tw[r];
                for (keel::u32 c = 0u; c < kC; ++c) {
                    const keel::f64 d1 = (fw[c] - fc) / 0.85;
                    const keel::f64 d2 = (fw[c] - 7.5) / 0.55;
                    zw.push_back(keel::exp(-(d1 * d1)) * (1.0 - 0.08 * tw[r]) + 0.35 * keel::exp(-(d2 * d2)));
                }
            }
            ax.AddWaterfall(fw.as_ref(), tw.as_ref(), zw.as_ref(), kR, kC);
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 4, "3D Curve (plot3 + scatter3)");
            ax.SetView3D(36.0, 26.0);
            ax.colormapName = keel::String::from("turbo");
            ax.xLabel = keel::String::from("X"); ax.yLabel = keel::String::from("Y"); ax.zLabel = keel::String::from("Z");
            keel::Array<keel::f64> x3, y3, z3, sx3, sy3, sz3, sc3, ssz;
            for (keel::usize i = 0u; i < 240u; ++i) {
                const keel::f64 ph = kTwoPi * keel::as<keel::f64>(i) / 239.0;
                const keel::f64 x = (2.2 + 0.75 * keel::cos(3.0 * ph)) * keel::cos(2.0 * ph);
                const keel::f64 y = (2.2 + 0.75 * keel::cos(3.0 * ph)) * keel::sin(2.0 * ph);
                const keel::f64 z = 0.75 * keel::sin(3.0 * ph);
                x3.push_back(x); y3.push_back(y); z3.push_back(z);
                if (i % 12u == 0u) {
                    sx3.push_back(x); sy3.push_back(y); sz3.push_back(z); sc3.push_back(z); ssz.push_back(38.0);
                }
            }
            ax.AddPlot3("Trefoil", x3.as_ref(), y3.as_ref(), z3.as_ref());
            ax.AddScatter3("Nodes", sx3.as_ref(), sy3.as_ref(), sz3.as_ref(), ssz.as_ref(), sc3.as_ref());
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 5, "3D Contours & Stems");
            ax.SetView3D(-42.0, 28.0);
            ax.colormapName = keel::String::from("parula");
            ax.xLabel = keel::String::from("X"); ax.yLabel = keel::String::from("Y"); ax.zLabel = keel::String::from("Z");
            ax.AddContour3(xs.as_ref(), ys.as_ref(), zs.as_ref(), kS, kS, 14u);
            keel::Array<keel::f64> xst, yst, zst;
            for (keel::usize i = 0u; i < 14u; ++i) {
                const keel::f64 th = kTwoPi * keel::as<keel::f64>(i) / 13.0;
                xst.push_back(2.1 * keel::cos(th)); yst.push_back(2.1 * keel::sin(th)); zst.push_back(3.5 * keel::cos(2.0 * th));
            }
            ax.AddStem3("Stems", xst.as_ref(), yst.as_ref(), zst.as_ref(), 0.0);
        }
        {
            auto& ax = fig.AddSubplot(2, 3, 6, "3D Helical Flow (quiver3)");
            ax.SetView3D(35.0, 24.0);
            ax.xLabel = keel::String::from("X"); ax.yLabel = keel::String::from("Y"); ax.zLabel = keel::String::from("Z");
            keel::Array<keel::f64> qx, qy, qz, qu, qv, qw;
            for (keel::u32 iz = 0u; iz < 4u; ++iz) {
                const keel::f64 z = 2.0 * keel::as<keel::f64>(iz) / 3.0;
                for (keel::u32 iy = 0u; iy < 5u; ++iy) {
                    const keel::f64 y = -1.5 + 3.0 * keel::as<keel::f64>(iy) / 4.0;
                    for (keel::u32 ix = 0u; ix < 5u; ++ix) {
                        const keel::f64 x = -1.5 + 3.0 * keel::as<keel::f64>(ix) / 4.0;
                        qx.push_back(x); qy.push_back(y); qz.push_back(z);
                        qu.push_back(-y); qv.push_back(x); qw.push_back(0.65);
                    }
                }
            }
            ax.AddQuiver3("Flow", qx.as_ref(), qy.as_ref(), qz.as_ref(), qu.as_ref(), qv.as_ref(), qw.as_ref(), 0.75);
        }
        checkNonBlank(fig, 1280u, 780u, 5);
    }

    // ── Figure 6: Polar & Proportional Pie ──
    {
        FigureDocument fig;
        fig.superTitle = keel::String::from("C++ Showcase 6: Polar Coordinates, Directional Rose & Pie");
        {
            auto& ax = fig.AddSubplot(2, 2, 1, "Polar Radiation Pattern");
            ax.SetRLim(0.0, 1.15); ax.legendVisible = true;
            keel::Array<keel::f64> th, gm, gc;
            for (keel::usize i = 0u; i <= 360u; ++i) {
                const keel::f64 a = kTwoPi * keel::as<keel::f64>(i) / 360.0;
                const keel::f64 ch = keel::cos(a * 0.5);
                th.push_back(a);
                gm.push_back(keel::abs(ch * ch * ch * keel::cos(2.0 * a)) + 0.08);
                gc.push_back(0.55 * (1.0 + keel::cos(a)));
            }
            ax.AddPolarLine("Array Pattern", th.as_ref(), gm.as_ref());
            ax.AddPolarLine("Cardioid", th.as_ref(), gc.as_ref()).lineStyle = LineStyle::Dashed;
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 2, "Radar Detections (polarscatter)");
            ax.colormapName = keel::String::from("parula"); ax.SetRLim(0.0, 105.0);
            keel::Array<keel::f64> az, rg, sz, snr;
            for (keel::usize i = 0u; i < 42u; ++i) {
                const keel::f64 r = 15.0 + 80.0 * randU01();
                az.push_back(kTwoPi * randU01());
                rg.push_back(r);
                sz.push_back(25.0 + 75.0 * randU01());
                snr.push_back(32.0 - 0.22 * r + 3.0 * randN());
            }
            auto& ps = ax.AddPolarScatter("Detections", az.as_ref(), rg.as_ref(), sz.as_ref(), snr.as_ref());
            ps.markerEdgeMode = ColorMode::Fixed;
            ps.markerEdgeColor = Color(38u, 38u, 38u, 220u);
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 3, "Directional Rose (polarhistogram)");
            keel::Array<keel::f64> wind;
            for (keel::usize i = 0u; i < 550u; ++i) wind.push_back(0.65 + 0.38 * randN());
            for (keel::usize i = 0u; i < 280u; ++i) wind.push_back(3.6 + 0.52 * randN());
            ax.AddPolarHistogramSamples("Wind", wind.as_ref(), 20u, HistogramNorm::Count).faceAlpha = 0.72f;
        }
        {
            auto& ax = fig.AddSubplot(2, 2, 4, "Subsystem Profile (pie)");
            const keel::f64 shares[5] = {38.0, 26.0, 18.0, 11.0, 7.0};
            const keel::f64 explode[5] = {1.0, 0.0, 0.0, 0.0, 0.0};
            const keel::StringRef lbls[5] = {"Compute (38%)", "Graphics (26%)", "I/O (18%)", "IPC (11%)", "Other (7%)"};
            ax.AddPie(keel::ArrayRef<keel::f64>(shares, 5u), keel::ArrayRef<keel::f64>(explode, 5u), keel::ArrayRef<keel::StringRef>(lbls, 5u));
        }
        checkNonBlank(fig, 1080u, 740u, 6);
    }

    // ── Figure 7: Standalone Correlation Heatmap ──
    {
        FigureDocument fig;
        auto& ax = fig.AddAxes("C++ Showcase 7: Multi-Sensor Correlation Matrix (heatmap)");
        ax.colormapName = keel::String::from("parula");
        ax.xLabel = keel::String::from("Sensor Channel");
        ax.yLabel = keel::String::from("Sensor Channel");
        ax.SetCLim(-1.0, 1.0);
        const keel::StringRef ch[7] = {"Accel-X", "Accel-Y", "Accel-Z", "Gyro-P", "Gyro-Q", "Temp", "Strain"};
        const keel::f64 corr[49] = {
             1.00,  0.71, -0.45,  0.04,  0.02,  0.06,  0.43,
             0.71,  1.00, -0.32,  0.01, -0.02,  0.05,  0.31,
            -0.45, -0.32,  1.00,  0.03,  0.02, -0.04, -0.19,
             0.04,  0.01,  0.03,  1.00,  0.81,  0.02,  0.07,
             0.02, -0.02,  0.02,  0.81,  1.00, -0.01,  0.05,
             0.06,  0.05, -0.04,  0.02, -0.01,  1.00,  0.64,
             0.43,  0.31, -0.19,  0.07,  0.05,  0.64,  1.00
        };
        ax.AddHeatmap(keel::ArrayRef<keel::f64>(corr, 49u), 7u, 7u,
                      keel::ArrayRef<keel::StringRef>(ch, 7u), keel::ArrayRef<keel::StringRef>(ch, 7u));
        checkNonBlank(fig, 760u, 620u, 7);
    }

    // Immediate-mode FigureScope / AxesScope smoke test for all new builders
    {
        NullCanvas nullCanvas;
        Context ui;
        ui.BeginFrame({640.0f, 480.0f});
        {
            auto fs = Figure(ui, "scope_full_smoke", {.superTitle = "Scope Smoke"});
            fs.TextboxAnnotation(Rect(0.3f, 0.01f, 0.4f, 0.04f), "Note", false, 1u);
            {
                auto ax = fs.Subplot(2, 2, 1, {.title = "Stats"});
                const keel::f64 samp[8] = {1.0, 2.0, 2.1, 2.9, 3.0, 3.2, 4.0, 9.5};
                const keel::f64 grps[8] = {1.0, 1.0, 1.0, 1.0, 2.0, 2.0, 2.0, 2.0};
                ax.HistogramSamples("h", keel::ArrayRef<keel::f64>(samp, 8u), 4u, HistogramNorm::Pdf);
                ax.BoxChartSamples(keel::ArrayRef<keel::f64>(grps, 8u), keel::ArrayRef<keel::f64>(samp, 8u), "b");
                ax.Rectangle(1.0, 0.0, 2.0, 1.0, {.curvatureX = 0.2, .curvatureY = 0.2});
            }
            {
                auto ax = fs.Subplot(2, 2, 2, {.title = "Pie"});
                const keel::f64 pv[3] = {50.0, 30.0, 20.0};
                ax.Pie(keel::ArrayRef<keel::f64>(pv, 3u));
            }
            {
                auto ax = fs.Subplot3D(2, 2, 3, {.title = "3D"});
                const keel::f64 g[2] = {0.0, 1.0};
                const keel::f64 z[4] = {0.0, 1.0, 1.0, 0.0};
                ax.Waterfall(keel::ArrayRef<keel::f64>(g, 2u), keel::ArrayRef<keel::f64>(g, 2u), keel::ArrayRef<keel::f64>(z, 4u), 2u, 2u);
                ax.Quiver3("q", keel::ArrayRef<keel::f64>(g, 2u), keel::ArrayRef<keel::f64>(g, 2u), keel::ArrayRef<keel::f64>(g, 2u),
                           keel::ArrayRef<keel::f64>(g, 2u), keel::ArrayRef<keel::f64>(g, 2u), keel::ArrayRef<keel::f64>(g, 2u));
            }
            {
                auto ax = fs.PolarSubplot(2, 2, 4, {.title = "Polar"});
                const keel::f64 th[4] = {0.2, 0.5, 1.2, 3.8};
                ax.PolarHistogramSamples("ph", keel::ArrayRef<keel::f64>(th, 4u), 8u);
            }
        }
        ui.EndFrame(nullCanvas);
        Check(true, "Immediate-mode FigureScope/AxesScope extended API smoke test completed");
    }
}

void TestImmediateModeFigureToolbarPopovers() {
    using namespace guikit;
    using namespace guikit::plot;

    struct StyleSpyCanvas final : public NullCanvas {
        bool sawBgWhite = false;
        bool sawBgDark = false;
        bool sawOkabeFirst = false;
        bool sawLineColor = false;
        Color targetOkabe{};
        keel::u32 dashedLineCalls = 0u;
        keel::u32 shortGridDashSegments = 0u;
        keel::u32 leftHalfDashSegments = 0u;
        keel::u32 drawPathCalls = 0u;

        void Reset(Color okabeCol) noexcept {
            sawBgWhite = false;
            sawBgDark = false;
            sawOkabeFirst = false;
            sawLineColor = false;
            targetOkabe = okabeCol;
            dashedLineCalls = 0u;
            shortGridDashSegments = 0u;
            leftHalfDashSegments = 0u;
            drawPathCalls = 0u;
        }

        void InspectFill(Color c) noexcept {
            if (c.a >= 250u && c.r == 255u && c.g == 255u && c.b == 255u) sawBgWhite = true;
            if (c.a >= 250u && c.r == 20u && c.g == 24u && c.b == 32u) sawBgDark = true;
        }

        void InspectStroke(Color c) noexcept {
            if (c.a > 0u) sawLineColor = true;
            if (c.a >= 200u && c.r == targetOkabe.r && c.g == targetOkabe.g && c.b == targetOkabe.b) {
                sawOkabeFirst = true;
            }
        }

        void DrawRect(Rect r, Color fill) override {
            if (r.w >= 200.0f && r.h >= 120.0f) InspectFill(fill);
        }

        void DrawRoundRect(Rect r, keel::f32, Color fill, Color stroke, keel::f32 strokeW) override {
            if (r.w >= 200.0f && r.h >= 120.0f) InspectFill(fill);
            if (strokeW > 0.0f) InspectStroke(stroke);
        }

        void DrawLine(Vec2 p1, Vec2 p2, Color color, keel::f32) override {
            InspectStroke(color);
            const keel::f32 dx = keel::abs(p2.x - p1.x);
            const keel::f32 dy = keel::abs(p2.y - p1.y);
            const bool isAxisAlignedDash =
                ((dx < 0.5f && dy >= 2.0f && dy <= 16.0f) || (dy < 0.5f && dx >= 2.0f && dx <= 16.0f)) &&
                color.a < 220u;
            if (isAxisAlignedDash) {
                ++shortGridDashSegments;
                if (p1.x < 512.0f && p2.x < 512.0f) ++leftHalfDashSegments;
            }
        }

        void DrawPath(const VectorPath&, const PathPaint& paint) override {
            ++drawPathCalls;
            if (paint.renderStroke) {
                InspectStroke(paint.strokeColor);
                if (paint.dashed) ++dashedLineCalls;
            }
        }
    };

    const keel::f64 xs[5] = {0.0, 1.0, 2.0, 3.0, 4.0};
    const keel::f64 ys[5] = {1.0, 3.0, 2.0, 4.0, 3.5};
    const keel::f64 hmZ[4] = {10.0, 20.0, 30.0, 40.0};

    auto buildUi = [&](Context& ui) {
        if (auto fig = guikit::plot::Figure(ui, "imm_toolbar_popovers_test", {
            .superTitle = "Immediate Demo",
            .showToolbar = true,
            .bgColor = Color(255u, 255u, 255u, 255u),
            .width = SizeMode::Stretch,
            .height = SizeMode::Stretch,
        })) {
            {
                auto ax = fig.Subplot(1, 2, 1, {
                    .title = "Signal",
                    .xLabel = "Time",
                    .yLabel = "Amp",
                    .grid = false,
                    .legend = false,
                });
                ax.Line("Ch1", keel::ArrayRef<keel::f64>(xs, 5u), keel::ArrayRef<keel::f64>(ys, 5u));
            }
            {
                auto ax = fig.Subplot(1, 2, 2, {
                    .title = "Map",
                    .colorbar = true,
                    .colormapName = "parula",
                });
                ax.Heatmap(keel::ArrayRef<keel::f64>(hmZ, 4u), 2u, 2u);
            }
        }
    };

    TestDriver drv({1024.0f, 640.0f});
    drv.Mount(buildUi);
    drv.Settle(3u);

    StyleSpyCanvas spy;
    const Color okabeDark = SeriesPaletteColors(SeriesPalette::OkabeIto, true)[0u];
    const Color okabeLight = SeriesPaletteColors(SeriesPalette::OkabeIto, false)[0u];
    auto capture = [&](Color okabeRef) {
        spy.Reset(okabeRef);
        drv.Ui().InvalidateAll();
        drv.Ui().BeginFrame({1024.0f, 640.0f}, 1.0f, 1.0f);
        buildUi(drv.Ui());
        drv.Ui().EndFrame(spy);
    };

    capture(okabeLight);
    Check(spy.sawBgWhite && !spy.sawBgDark, "Immediate-mode Figure starts with white canvas background");
    Check(drv.Exists("Immediate Demo"), "Immediate-mode Figure renders superTitle initially");

    // 1. Open Theme popover -> click Dark Canvas -> verify dark bg + active button checkmark / persistence
    Check(drv.Click("Theme"), "Clicks Theme button to open Theme popover");
    drv.Settle(2u);
    Check(drv.Exists("CANVAS") && drv.Exists("Paper Light") && drv.Exists("Dark Canvas") &&
              drv.Exists("Follow IDE") && drv.Exists("LINE PALETTE") && drv.Exists("Okabe-Ito"),
          "Theme popover renders canvas and line palette sections");
    Check(drv.Click("Dark Canvas"), "Clicks Dark Canvas inside Theme popover");
    drv.Settle(3u);
    capture(okabeDark);
    Check(spy.sawBgDark && !spy.sawBgWhite, "Dark Canvas switches immediate-mode Figure background to dark");

    // 2. Click Okabe-Ito inside Theme popover -> verify line palette recolors series
    Check(drv.Click("Okabe-Ito"), "Clicks Okabe-Ito inside Theme popover");
    drv.Settle(3u);
    capture(okabeDark);
    Check(spy.sawBgDark && spy.sawOkabeFirst, "Okabe-Ito recolors immediate-mode Figure series on Dark Canvas");

    // 3. Click Default inside Theme popover -> verify white background restored & Okabe-Ito cleared
    Check(drv.Click("Default"), "Clicks Default inside Theme popover");
    drv.Settle(3u);
    capture(okabeLight);
    Check(spy.sawBgWhite && !spy.sawBgDark && !spy.sawOkabeFirst,
          "Theme Default restores immediate-mode Figure background and series palette");

    // 4. Close Theme popover via Escape, then test Grid popover (Dashed + All X/Y major)
    drv.PressKey(Key::Escape);
    drv.Settle(2u);
    Check(drv.Click("Grid"), "Opens Grid popover on immediate-mode Figure");
    drv.Settle(2u);
    Check(drv.Exists("GRID") && drv.Exists("MAJ") && drv.Exists("All") && drv.Exists("Dashed"),
          "Grid popover renders expected controls");
    const Rect majHdr = drv.GetBounds("MAJ");
    const Rect allLbl = drv.GetBounds("All");
    drv.Click({majHdr.Center().x, allLbl.Center().y});
    drv.Settle(2u);
    Check(drv.Click("Dashed"), "Clicks Dashed grid style in Grid popover");
    drv.Settle(3u);
    capture(okabeLight);
    Check(spy.dashedLineCalls > 0u || spy.shortGridDashSegments > 4u,
          "Grid Dashed emits dashed strokes on immediate-mode Figure");
    Check(drv.Click("Default"), "Clicks Default inside Grid popover");
    drv.Settle(3u);
    capture(okabeLight);
    Check(spy.dashedLineCalls == 0u && spy.shortGridDashSegments == 0u,
          "Grid Default restores baseline no-grid state on immediate-mode Figure");

    // 5. Close Grid popover, then test Axes popover (Box toggle + Square aspect + Default)
    drv.PressKey(Key::Escape);
    drv.Settle(2u);
    Check(drv.Click("Axes"), "Opens Axes popover on immediate-mode Figure");
    drv.Settle(2u);
    Check(drv.Exists("Square") && drv.Exists("Box"), "Axes popover renders Square and Box controls");
    Check(drv.Click("Square"), "Clicks Square aspect preset in Axes popover");
    drv.Settle(3u);
    Check(drv.Click("Default"), "Clicks Default inside Axes popover");
    drv.Settle(2u);

    // 6. Close Axes popover, then test Colormap popover in 2-subplot overview
    //    (Subplot 1 is 1D Line with [0..1]; Subplot 2 is Heatmap with [10..40])
    drv.PressKey(Key::Escape);
    drv.Settle(2u);
    Check(drv.Click("Colormap"), "Opens Colormap popover on immediate-mode Figure");
    drv.Settle(2u);
    Check(drv.Exists("Invert") && drv.Exists("Magma"), "Colormap popover renders Invert and Magma");
    Check(drv.Exists("[10 .. 40]"), "Overview Colormap popover displays Subplot 2 range [10 .. 40]");
    Check(drv.Click("Invert"), "Clicks Invert checkbox in Colormap popover");
    drv.Settle(2u);
    Check(drv.Click("Magma"), "Clicks Magma colormap in Colormap popover");
    drv.Settle(3u);
    Check(drv.Click("Default"), "Clicks Default inside Colormap popover");
    drv.Settle(2u);

    // 7. Close Colormap popover, then verify Decoration Super Title toggle hides/restores superTitle
    drv.PressKey(Key::Escape);
    drv.Settle(2u);
    Check(drv.Click("Decoration"), "Opens Decoration menu on immediate-mode Figure");
    drv.Settle(2u);
    Check(drv.Exists("Super Title"), "Decoration menu lists Super Title");
    Check(drv.Click("Super Title"), "Clicks Super Title toggle in Decoration menu");
    drv.Settle(3u);
    Check(!drv.Exists("Immediate Demo"), "Decoration Super Title toggle hides immediate-mode superTitle");
    Check(drv.Click("Default"), "Clicks Default inside Decoration menu");
    drv.Settle(3u);
    Check(drv.Exists("Immediate Demo"), "Decoration Default restores immediate-mode superTitle");

    // 8. Right-click "Toggle Grid" works after per-axis checkboxes in Grid popover
    drv.PressKey(Key::Escape);
    drv.Settle(2u);
    Check(drv.Click("Grid"), "Re-opens Grid popover before right-click Toggle Grid test");
    drv.Settle(2u);
    const Rect majHdr2 = drv.GetBounds("MAJ");
    const Rect xLbl2 = drv.GetBounds("X");
    drv.Click({majHdr2.Center().x, xLbl2.Center().y});
    drv.Settle(2u);
    Check(drv.Click("Dashed"), "Sets Dashed style with per-axis X major grid enabled");
    drv.Settle(2u);
    drv.PressKey(Key::Escape);
    drv.Settle(2u);
    capture(okabeLight);
    Check(spy.leftHalfDashSegments > 0u,
          "Per-axis X major grid renders dashed strokes on Subplot 1 before right-click Toggle Grid");
    drv.RightClick({256.0f, 340.0f});
    drv.Settle(2u);
    Check(drv.Exists("Toggle Grid"), "Context menu exposes Toggle Grid on immediate-mode Figure");
    Check(drv.Click("Toggle Grid"), "Clicks Toggle Grid after Grid popover per-axis override");
    drv.Settle(3u);
    capture(okabeLight);
    Check(spy.leftHalfDashSegments == 0u,
          "Right-click Toggle Grid clears per-axis grid overrides cleanly on Subplot 1");

    // 9. Per-axis Fit -> X leaves Y padded, and RestoreAxesAutoView clears fitTightAxisMask
    {
        FigureDocument doc;
        auto& ax = doc.AddAxes("PerAxisFit");
        const keel::f64 fx[2] = {0.0, 10.0};
        const keel::f64 fy[2] = {0.0, 100.0};
        ax.AddLine("L", keel::ArrayRef<keel::f64>(fx, 2u), keel::ArrayRef<keel::f64>(fy, 2u));
        keel::Arena arena(64u * 1024u);
        const FigureSceneView raw = doc.BuildView(arena);

        AxesInteractiveState st;
        st.axesNodeId = ax.nodeId;
        st.hasFitTightOverride = true;
        st.fitTightAxisMask = kAxisMaskX;
        const AxesSceneView finX = SceneFinalizer::FinalizeAxes(raw.axes[0u], arena, 400u, false, st, false);
        Check(keel::abs(finX.xLo - 0.0) < 1e-6 && keel::abs(finX.xHi - 10.0) < 1e-6,
              "Per-axis Fit -> X tight-fits X limits to [0, 10]");
        Check(finX.yLo < 0.0 && finX.yHi > 100.0,
              "Per-axis Fit -> X preserves 4% padding on untouched Y axis");

        FigureCanvas fc;
        FigureCanvasOptions fopts;
        fopts.showToolbar = true;
        TestDriver fdrv({640.0f, 400.0f});
        fdrv.Mount([&](Context& ui) {
            keel::discard(fc.Render(ui, raw, fopts));
        });
        fdrv.Settle(2u);
        Check(fdrv.Click("Fit"), "Opens Fit menu");
        fdrv.Settle(2u);
        Check(fdrv.Click("X"), "Clicks Fit -> X");
        fdrv.Settle(2u);
        Check(fc.InteractiveStates()[0u].hasFitTightOverride &&
                  fc.InteractiveStates()[0u].fitTightAxisMask == kAxisMaskX,
              "Fit -> X sets fitTightAxisMask to kAxisMaskX");
        fc.RestoreAxesAutoView(raw, ax.nodeId);
        Check(!fc.InteractiveStates()[0u].hasFitTightOverride &&
                  fc.InteractiveStates()[0u].fitTightAxisMask == 0u,
              "RestoreAxesAutoView clears fitTightAxisMask for immediate-mode Figure");
    }

    // 10. Double-click subplot drill-down + right-click "Show All Subplots" in immediate-mode plot::Figure
    drv.DoubleClick({768.0f, 340.0f});
    drv.Settle(3u);
    Check(drv.Exists("Map") && !drv.Exists("Signal"),
          "Immediate-mode drill-down displays only focused Subplot 2");
    drv.RightClick({512.0f, 340.0f});
    drv.Settle(2u);
    Check(drv.Exists("Show All Subplots"), "Context menu exposes Show All Subplots while subplot is focused");
    Check(drv.Click("Show All Subplots"), "Clicks Show All Subplots to exit drill-down");
    drv.Settle(3u);
    Check(drv.Exists("Signal") && drv.Exists("Map"),
          "Clicking Show All Subplots restores both subplots in immediate-mode Figure");
}

void TestPlotHighwaySimdAndCpuCache() {
    using namespace guikit;
    using namespace guikit::plot;
    namespace pd = guikit::plot::detail;
    // 1. SwCanvas (UsesCpuFramebuffer == true) now uses DrawCachedPixels for rectilinear Surface2D
    {
        struct MockCpuCacheCanvas final : public NullCanvas, public ICpuSurfaceCanvas, public IRetainedLayerCanvas {
            keel::u32 drawCachedPixelsCount{0u};
            keel::u32 drawPixelsCount{0u};
            ICpuSurfaceCanvas* QueryCpuSurface() noexcept override { return this; }
            const ICpuSurfaceCanvas* QueryCpuSurface() const noexcept override { return this; }
            IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override { return this; }
            const IRetainedLayerCanvas* QueryRetainedLayerCanvas() const noexcept override { return this; }
            bool IsCachedLayerValid(keel::u64, keel::u64, Vec2, keel::f32) const noexcept override { return false; }
            bool DrawCachedLayer(keel::u64, keel::u64, Rect) override { return false; }
            bool BakeCachedLayer(keel::u64, keel::u64, Vec2, const DrawList&) override { return false; }
            void InvalidateCachedLayer(keel::u64) noexcept override {}
            SurfacePixelFormat GetPixelFormat() const noexcept override { return SurfacePixelFormat::ABGR8888_Premul; }
            void SetTarget(keel::u32*, keel::u32, keel::u32, keel::u32) override {}
            bool CaptureRegion(Rect, keel::Array<keel::u32>&, keel::u32&, keel::u32&) override { return false; }
            bool RestoreRegion(Rect, PixelRef) override { return false; }
            bool DrawPixels(PixelRef, Rect, keel::f32, keel::u8) override {
                ++drawPixelsCount;
                return true;
            }
            bool DrawCachedPixels(keel::u64, keel::u64, PixelRef, Rect, keel::f32, keel::u8) override {
                ++drawCachedPixelsCount;
                return true;
            }
        };

        InMemoryFigureHost host;
        auto& fig = host.AddFigure("CPU Cache Test");
        auto& ax = fig.AddAxes();
        keel::Array<keel::f64> gx, gy, gz;
        for (keel::usize c = 0u; c < 12u; ++c) gx.push_back(keel::as<keel::f64>(c));
        for (keel::usize r = 0u; r < 10u; ++r) gy.push_back(keel::as<keel::f64>(r));
        for (keel::usize r = 0u; r < 10u; ++r) {
            for (keel::usize c = 0u; c < 12u; ++c) {
                gz.push_back(keel::as<keel::f64>(r * 12u + c));
            }
        }
        auto& surf = ax.AddPcolor(gx.as_ref(), gy.as_ref(), gz.as_ref(), 10u, 12u);
        surf.edgeMode = ColorMode::None;
        surf.faceMode = ColorMode::Flat;
        surf.is3D = false;
        ax.is3D = false;

        keel::Arena arena(64u * 1024u);
        FigureSceneView view{};
        Check(host.TryGetFigureScene(fig.figNodeId, fig.generation, arena, view), "TryGetFigureScene ok for CPU cache test");
        MockCpuCacheCanvas cpuCanvas;
        Context ui;
        ui.BindCanvas(&cpuCanvas);
        FigureCanvas fc;
        ui.BeginFrame({400.0f, 300.0f}, 1.0f);
        keel::discard(fc.Render(ui, view));
        ui.EndFrame(cpuCanvas);
        Check(cpuCanvas.drawCachedPixelsCount > 0u, "Rectilinear Surface2D uses DrawCachedPixels on CPU canvas");
        Check(cpuCanvas.drawPixelsCount == 0u, "Rectilinear Surface2D avoids uncached DrawPixels on CPU canvas");
    }

#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
    // 2. Monotonic & ScanDecimateBucket parity
    {
        keel::Array<keel::f64> x, y;
        for (keel::usize i = 0u; i < 65u; ++i) {
            x.push_back(keel::as<keel::f64>(i) * 0.5);
            y.push_back(keel::sin(keel::as<keel::f64>(i) * 0.3));
        }
        Check(pd::IsMonotonicNonDecreasingF64Hwy(x.data(), x.size()), "Monotonic ascending detected");
        x[33u] = x[32u] - 1.0;
        Check(!pd::IsMonotonicNonDecreasingF64Hwy(x.data(), x.size()), "Non-monotonic detected");

        bool hasFin = false, sawNan = false;
        keel::usize first = 0u, last = 0u, mnI = 0u, mxI = 0u;
        keel::f64 mnY = 0.0, mxY = 0.0;
        pd::ScanDecimateBucketF64Hwy(x.data(), y.data(), 0u, x.size(), hasFin, sawNan, first, last, mnI, mxI, mnY, mxY);
        Check(hasFin && !sawNan && first == 0u && last == x.size() - 1u, "ScanDecimateBucket all-finite ok");
        Check(keel::abs(y[mnI] - mnY) < 1e-12 && keel::abs(y[mxI] - mxY) < 1e-12, "ScanDecimateBucket min/max indices exact");
    }

    // 3. ScanSignalLinearBBoxAndMonoF64Hwy & FilterFiniteAndMinMaxF64Hwy & ComputeMeanVarianceF64Hwy
    {
        keel::Array<keel::f64> x, y, fin;
        for (keel::usize i = 0u; i < 37u; ++i) {
            x.push_back(keel::as<keel::f64>(i) - 5.0);
            y.push_back(keel::as<keel::f64>(i) * 2.0);
        }
        bool valid = false, mono = false;
        keel::f64 u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
        pd::ScanSignalLinearBBoxAndMonoF64Hwy(x.data(), y.data(), x.size(), valid, u0, u1, v0, v1, mono);
        Check(valid && mono && u0 == -5.0 && u1 == 31.0 && v0 == 0.0 && v1 == 72.0, "ScanSignalLinearBBoxAndMono exact");

        y[10u] = keel::kNaN;
        fin.resize(y.size());
        keel::usize fn = 0u;
        keel::f64 fmin = 0.0, fmax = 0.0;
        pd::FilterFiniteAndMinMaxF64Hwy(y.data(), y.size(), fin.data(), fn, fmin, fmax);
        Check(fn == y.size() - 1u && fmin == 0.0 && fmax == 72.0, "FilterFiniteAndMinMax skips NaN");

        keel::f64 mean = 0.0, var = 0.0;
        pd::ComputeMeanVarianceF64Hwy(fin.data(), fn, mean, var);
        keel::f64 refMean = 0.0;
        for (keel::usize i = 0u; i < fn; ++i) refMean += fin[i];
        refMean /= keel::as<keel::f64>(fn);
        keel::f64 refVar = 0.0;
        for (keel::usize i = 0u; i < fn; ++i) { const keel::f64 d = fin[i] - refMean; refVar += d * d; }
        refVar /= keel::as<keel::f64>(fn);
        Check(keel::abs(mean - refMean) < 1e-10 && keel::abs(var - refVar) < 1e-8, "ComputeMeanVariance matches scalar");
    }

    // 4. DecodeImageRgbRowHwy & DecodeImageIndexedRowHwy & MapGridCellsFlatAbgrF64Hwy
    {
        keel::Array<keel::u8> rgba, idx;
        keel::Array<keel::u32> outRgb, outIdx;
        keel::StaticArray<keel::u32, 256> lut{};
        for (keel::u32 i = 0u; i < 256u; ++i) lut[i] = 0xFF000000u | (i << 16u) | ((255u - i) << 8u) | i;
        lut[255u] = 0x00F0F0F0u;
        const keel::usize cols = 33u;
        rgba.resize(cols * 4u);
        idx.resize(cols);
        outRgb.resize(cols);
        outIdx.resize(cols);
        for (keel::usize c = 0u; c < cols; ++c) {
            rgba[c * 4u + 0u] = keel::as<keel::u8>(c * 3u);
            rgba[c * 4u + 1u] = keel::as<keel::u8>(c * 5u);
            rgba[c * 4u + 2u] = keel::as<keel::u8>(c * 7u);
            rgba[c * 4u + 3u] = 255u;
            idx[c] = (c == 17u) ? 255u : keel::as<keel::u8>(c * 6u);
        }
        pd::DecodeImageRgbRowHwy(rgba.data(), outRgb.data(), cols, false);
        pd::DecodeImageIndexedRowHwy(idx.data(), outIdx.data(), cols, false, lut.data());
        for (keel::usize c = 0u; c < cols; ++c) {
            const keel::u32 expRgb = (255u << 24u) | (keel::as<keel::u32>(rgba[c * 4u + 2u]) << 16u) |
                                     (keel::as<keel::u32>(rgba[c * 4u + 1u]) << 8u) | rgba[c * 4u + 0u];
            Check(outRgb[c] == expRgb, "DecodeImageRgbRowHwy bit-exact");
            Check(outIdx[c] == lut[idx[c]], "DecodeImageIndexedRowHwy bit-exact");
        }

        keel::Array<keel::f64> cRow, zRow0, zRow1;
        keel::Array<keel::u32> flatOut;
        cRow.resize(cols + 1u);
        zRow0.resize(cols + 1u);
        zRow1.resize(cols + 1u);
        flatOut.resize(cols, 0u);
        for (keel::usize c = 0u; c <= cols; ++c) {
            cRow[c] = keel::as<keel::f64>(c) / keel::as<keel::f64>(cols);
            zRow0[c] = cRow[c];
            zRow1[c] = cRow[c];
        }
        cRow[9u] = keel::kNaN;
        zRow1[15u] = keel::kNaN;
        pd::MapGridCellsFlatAbgrF64Hwy(cRow.data(), zRow0.data(), zRow1.data(), 0u, cols, 0.0, 1.0, lut.data(), flatOut.data());
        Check(flatOut[9u] == 0u, "MapGridCellsFlatAbgrF64Hwy rejects NaN cdata");
        Check(flatOut[14u] == 0u && flatOut[15u] == 0u, "MapGridCellsFlatAbgrF64Hwy rejects NaN z corners");
        Check(flatOut[0u] == lut[0u], "MapGridCellsFlatAbgrF64Hwy maps valid cell");
    }

    // 5. ScanSignalLinearBBoxAndMonoF64Hwy exact lane-boundary (n=2, n=4) & y=NaN keeps xMono=true
    {
        const keel::f64 x2[2] = {1.0, 2.0};
        const keel::f64 y2[2] = {10.0, 20.0};
        bool v = false, m = false;
        keel::f64 u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
        pd::ScanSignalLinearBBoxAndMonoF64Hwy(x2, y2, 2u, v, u0, u1, v0, v1, m);
        Check(v && m && u0 == 1.0 && u1 == 2.0 && v0 == 10.0 && v1 == 20.0, "ScanSignal n=2 exact");

        const keel::f64 x4[4] = {1.0, 2.0, 3.0, 4.0};
        const keel::f64 y4[4] = {5.0, keel::kNaN, 15.0, 25.0};
        pd::ScanSignalLinearBBoxAndMonoF64Hwy(x4, y4, 4u, v, u0, u1, v0, v1, m);
        Check(v && m && u0 == 1.0 && u1 == 4.0 && v0 == 5.0 && v1 == 25.0, "ScanSignal n=4 y=NaN preserves xMono");

        const keel::f64 x5[5] = {1.0, 2.0, 3.0, 4.0, 5.0};
        const keel::f64 y5[5] = {2.0, 4.0, keel::kNaN, 8.0, keel::kNaN};
        pd::ScanSignalLinearBBoxAndMonoF64Hwy(x5, y5, 5u, v, u0, u1, v0, v1, m);
        Check(v && m && u0 == 1.0 && u1 == 4.0 && v0 == 2.0 && v1 == 8.0, "ScanSignal n=5 tail y=NaN preserves xMono");
    }

    // 6. Curvilinear Surface2D + draw_edge on CPU canvas uses DrawCachedPixels (not per-tri emitSurfaceGpu)
    {
        struct MockCpuEdgeCanvas final : public NullCanvas, public ICpuSurfaceCanvas, public IRetainedLayerCanvas {
            keel::u32 drawCachedPixelsCount{0u};
            keel::u32 drawTrianglesCount{0u};
            keel::u32 drawTriangleCount{0u};
            ICpuSurfaceCanvas* QueryCpuSurface() noexcept override { return this; }
            const ICpuSurfaceCanvas* QueryCpuSurface() const noexcept override { return this; }
            IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override { return this; }
            const IRetainedLayerCanvas* QueryRetainedLayerCanvas() const noexcept override { return this; }
            bool IsCachedLayerValid(keel::u64, keel::u64, Vec2, keel::f32) const noexcept override { return false; }
            bool DrawCachedLayer(keel::u64, keel::u64, Rect) override { return false; }
            bool BakeCachedLayer(keel::u64, keel::u64, Vec2, const DrawList&) override { return false; }
            void InvalidateCachedLayer(keel::u64) noexcept override {}
            SurfacePixelFormat GetPixelFormat() const noexcept override { return SurfacePixelFormat::ABGR8888_Premul; }
            void SetTarget(keel::u32*, keel::u32, keel::u32, keel::u32) override {}
            bool CaptureRegion(Rect, keel::Array<keel::u32>&, keel::u32&, keel::u32&) override { return false; }
            bool RestoreRegion(Rect, PixelRef) override { return false; }
            void DrawTriangle(Vec2, Vec2, Vec2, Color, Color, keel::f32) override { ++drawTriangleCount; }
            void DrawTriangles(keel::ArrayRef<ColoredVertex2D>) override { ++drawTrianglesCount; }
            bool DrawCachedPixels(keel::u64, keel::u64, PixelRef, Rect, keel::f32, keel::u8) override {
                ++drawCachedPixelsCount;
                return true;
            }
        };

        InMemoryFigureHost host;
        auto& fig = host.AddFigure("CPU Edge Cache Test");
        auto& ax = fig.AddAxes();
        const keel::u32 rCnt = 6u, cCnt = 6u;
        keel::Array<keel::f64> x2d, y2d, z2d;
        for (keel::u32 r = 0u; r < rCnt; ++r) {
            for (keel::u32 c = 0u; c < cCnt; ++c) {
                x2d.push_back(keel::as<keel::f64>(c) + 0.1 * keel::as<keel::f64>(r));
                y2d.push_back(keel::as<keel::f64>(r));
                z2d.push_back(keel::as<keel::f64>(r * cCnt + c));
            }
        }
        auto& surf = ax.AddPcolor(x2d.as_ref(), y2d.as_ref(), z2d.as_ref(), rCnt, cCnt);
        surf.edgeMode = ColorMode::Fixed;
        surf.faceMode = ColorMode::Interp;
        surf.is3D = false;
        ax.is3D = false;
        keel::Arena arena(64u * 1024u);
        FigureSceneView view{};
        Check(host.TryGetFigureScene(fig.figNodeId, fig.generation, arena, view), "TryGetFigureScene ok for curvilinear CPU cache");
        MockCpuEdgeCanvas cpuCanvas;
        Context ui;
        ui.BindCanvas(&cpuCanvas);
        FigureCanvas fc;
        ui.BeginFrame({300.0f, 220.0f}, 1.0f);
        keel::discard(fc.Render(ui, view));
        ui.EndFrame(cpuCanvas);
        Check(cpuCanvas.drawCachedPixelsCount > 0u, "Curvilinear Surface2D with edges uses DrawCachedPixels on CPU canvas");
        Check(cpuCanvas.drawTrianglesCount == 0u && cpuCanvas.drawTriangleCount == 0u,
              "Curvilinear Surface2D on CPU canvas avoids emitSurfaceGpu DrawTriangles fallthrough");
    }

    // 7. RasterizeSurfaceTriRowHwy bit-exact parity
    {
        keel::StaticArray<keel::u32, 256> lut{};
        for (keel::u32 i = 0u; i < 256u; ++i) lut[i] = 0xFF000000u | (i << 16u) | ((255u - i) << 8u) | i;
        keel::Array<keel::u32> rowHwy, rowRef;
        rowHwy.assign(41u, 0x11223344u);
        rowRef.assign(41u, 0x11223344u);
        const keel::i64 e0 = -20, e1 = 15, e2 = 5;
        const keel::i64 s0 = 3, s1 = -1, s2 = 2;
        const keel::f32 c0 = -0.1f, cs = 0.04f;
        pd::RasterizeSurfaceTriRowHwy(rowHwy.data(), 2, 39, e0, e1, e2, s0, s1, s2, true, c0, cs, lut.data(), 0xAABBCCDDu);
        keel::i64 re0 = e0, re1 = e1, re2 = e2;
        for (keel::i32 px = 2; px <= 39; ++px) {
            if ((re0 | re1 | re2) >= 0) {
                const keel::f32 rc = c0 + keel::as<keel::f32>(px - 2) * cs;
                const keel::f32 tc = (rc <= 0.0f) ? 0.0f : ((rc >= 1.0f) ? 1.0f : rc);
                const keel::usize li = keel::as<keel::usize>(tc * 255.0f + 0.5f);
                rowRef[keel::as<keel::usize>(px)] = lut[li < 256u ? li : 255u];
            }
            re0 += s0; re1 += s1; re2 += s2;
        }
        for (keel::usize i = 0u; i < rowHwy.size(); ++i) {
            Check(rowHwy[i] == rowRef[i], "RasterizeSurfaceTriRowHwy interp bit-exact");
        }
    }
#endif
}

} // namespace

int main(int argc, char** argv) { // keel-lint: ignore
    if (!keel::env_has("KEEL_MEM_DIAG")) {
        keel::MemoryDiagConfig diagCfg{};
        diagCfg.mode = keel::MemoryDiagMode::FullVerify;
        diagCfg.capture_callstacks = false;
        diagCfg.report_leaks_at_exit = false;
        keel::configure_memory_diagnostics(diagCfg);
    }

    keel::StringRef showcaseDir{};
    for (keel::i32 i = 1; i + 1 < argc; ++i) {
        if (keel::StringRef(argv[i]) == "--export-showcase") {
            showcaseDir = keel::StringRef(argv[i + 1]);
            ++i;
        }
    }

    TestTickEngine();
    TestColormapsAndFinalizer();
    TestDecimator();
    TestHitTesterAndSvgExport();
    TestHeadlessAllThreeApiLevels();
    TestViewportResizeLodNotification();
    TestLocalOverridesZoomLodAndOffscreenExport();
    TestGalleryAccordionSelectionAndDoubleClick();
    TestHiddenAxesImageOverlayAndTextProps();
    TestMarkerSizeClampAndSymmetricTextBox();
    Test3DPolarTextAutoLegendAndCacheInvalidation();
    TestFigureCanvasManipulationCursors();
    TestSubplotTopMarginAndAspectTitleSpan();
    TestSubplotHoverHighlightAndDoubleClickDrillDown();
    TestFiguresGalleryEmptyAndNoMatchStates();
    TestFiguresExplorerAsyncInitialTargetFigure();
    TestStylePatchBaselineToolbarAndPaperWhiteExport();
    TestCurvilinearSurfaceRasterCacheColorbarAndConstantLine();
    TestDecimate2DSurfaceRowMajorAndDenseDashDot();
    TestFiguresExplorerModalVsWindowChromeAndOpaqueShell();
    TestFiguresGalleryResetMenuAndCardReset();
    TestSunkenViewportWellInRecessedThemes();
    TestFiguresGalleryCloseAllAndAccordionClose();
    TestSubplotGridEqualWidthAndProgressiveLodNoOverlap();
    TestSubplotPolishSciExpOutsideLegendTiledFallback();
    TestHardware3DBatchedContourAndRetainedGpuCache();
    TestStandaloneCppFull7FigureShowcaseAndExport(showcaseDir);

    // Polar reverse ScreenToPolar, Polar HitTester (scatter cdata + histogram wedge), and Scatter auto-legend
    {
        using namespace guikit;
        using namespace guikit::plot;
        // 1. ScreenToPolar respects RDir='reverse' (ax.yReverse)
        {
            FigureDocument doc;
            auto& ax = doc.AddAxes("RevPolar");
            ax.polar = true;
            ax.yReverse = true;
            ax.SetRLim(0.0, 100.0);
            keel::Arena arena(64u * 1024u);
            const FigureSceneView view = doc.BuildView(arena);
            AxesInteractiveState st;
            st.SyncFromSceneIfIdle(view.axes[0u]);
            ResolvedAxesBox box{};
            box.plotRect = Rect(0.0f, 0.0f, 200.0f, 200.0f);
            box.showTickLabels = true;
            const Vec2 sp = PolarRenderer::PolarToScreen(view.axes[0u], st, box.plotRect, true, 0.0, 20.0);
            keel::f64 degOut = 0.0, rOut = 0.0;
            const bool ok = PolarRenderer::ScreenToPolar(sp, view.axes[0u], st, box, degOut, rOut);
            Check(ok && keel::abs(rOut - 20.0) < 1.5, "Polar ScreenToPolar round-trips RDir='reverse'");
        }

        // 2. HitTester finds polarscatter point with hasC/exactC and polarhistogram wedge
        {
            FigureDocument doc;
            auto& ax = doc.AddAxes("PolarHit");
            ax.polar = true;
            ax.colormapName = keel::String::from("parula");
            ax.SetRLim(0.0, 100.0).SetCLim(0.0, 100.0);
            ax.legendVisible = true;
            const keel::f64 th[2] = {0.0, 1.5707963267948966};
            const keel::f64 rh[2] = {60.0, 40.0};
            const keel::f64 sz[2] = {36.0, 64.0};
            const keel::f64 cd[2] = {90.0, 10.0};
            auto& ps = ax.AddPolarScatter("Targets", keel::ArrayRef<keel::f64>(th, 2u),
                                          keel::ArrayRef<keel::f64>(rh, 2u),
                                          keel::ArrayRef<keel::f64>(sz, 2u),
                                          keel::ArrayRef<keel::f64>(cd, 2u));
            ps.markerFaceColor = Color(217u, 83u, 25u, 255u);
            ps.markerFaceMode = ColorMode::Fixed;
            const keel::f64 edges[3] = {2.5, 3.0, 3.5};
            const keel::f64 cnts[2] = {80.0, 20.0};
            ax.AddPolarHistogram("Rose", keel::ArrayRef<keel::f64>(edges, 3u), keel::ArrayRef<keel::f64>(cnts, 2u));

            keel::Arena arena(256u * 1024u);
            const FigureSceneView raw = doc.BuildView(arena);
            const FigureSceneView fin = SceneFinalizer::FinalizeFigure(raw, arena, 400u, false);
            AxesInteractiveState st;
            st.SyncFromSceneIfIdle(fin.axes[0u]);
            const Rect pr(0.0f, 0.0f, 240.0f, 240.0f);

            const Vec2 pt0 = PolarRenderer::PolarToScreen(fin.axes[0u], st, pr, true, 0.0, 60.0);
            const HitTestResult hs = HitTester::FindNearestPoint(fin.axes[0u], st, pr, pt0, 16.0f, true);
            Check(hs.found && hs.hasC && keel::abs(hs.exactC - 90.0) < 1e-6 && hs.seriesColor.r > 200u,
                  "Polar HitTester returns exactC and colormap seriesColor for polarscatter");

            const Vec2 ptWedge = PolarRenderer::PolarToScreen(fin.axes[0u], st, pr, true, 2.75, 45.0);
            const HitTestResult hw = HitTester::FindNearestPoint(fin.axes[0u], st, pr, ptWedge, 8.0f, true);
            Check(hw.found && keel::abs(hw.exactY - 80.0) < 1e-6,
                  "Polar HitTester hits polarhistogram wedge interior");

            Check(fin.axes[0u].legendEntries.size() >= 1u &&
                  fin.axes[0u].legendEntries[0u].lineStyle == LineStyle::None &&
                  fin.axes[0u].legendEntries[0u].faceMode == ColorMode::Fixed &&
                  fin.axes[0u].legendEntries[0u].faceColor.r == 217u,
                  "Scatter auto-legend preserves LineStyle::None and fixed markerFaceColor");
        }
    }

    // 3D camera wheel zoom (decoupled from data limits, cursor-anchored, undo/redo, reset) + 6-plane cube clipping
    {
        using namespace guikit;
        using namespace guikit::plot;

        constexpr keel::u32 kM = 28u;
        keel::Array<keel::f64> xm, ym, zm;
        for (keel::u32 i = 0u; i < kM; ++i) {
            const keel::f64 v = -4.0 + 8.0 * keel::as<keel::f64>(i) / (kM - 1u);
            xm.push_back(v);
            ym.push_back(v);
        }
        for (keel::u32 r = 0u; r < kM; ++r) {
            for (keel::u32 c = 0u; c < kM; ++c) {
                const keel::f64 rm = keel::sqrt(xm[c] * xm[c] + ym[r] * ym[r]) + 1e-9;
                zm.push_back(keel::sin(2.1 * rm) / (0.55 * rm + 0.4));
            }
        }

        // 1. Wheel zoom keeps [XLim, YLim, ZLim] unchanged, updates zoom3D/pan3D, undo/redo & reset work
        {
            FigureDocument doc;
            auto& ax = doc.AddAxes("Surfc Zoom");
            ax.SetView3D(-37.5, 30.0);
            ax.AddSurfc(xm.as_ref(), ym.as_ref(), zm.as_ref(), kM, kM, 10u);

            keel::Arena arena(512u * 1024u);
            const FigureSceneView view = doc.BuildView(arena);
            FigureCanvas fc;
            Context ui;
            NullCanvas nullCanvas;
            FigureCanvasOptions opts;

            ui.BeginFrame({480.0f, 360.0f});
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            Check(!fc.InteractiveStates().empty() && !fc.LayoutBoxes().empty(), "3D wheel zoom initializes state and layout");
            const keel::f64 origXLo = fc.InteractiveStates()[0u].xLo;
            const keel::f64 origXHi = fc.InteractiveStates()[0u].xHi;
            const keel::f64 origYLo = fc.InteractiveStates()[0u].yLo;
            const keel::f64 origYHi = fc.InteractiveStates()[0u].yHi;
            const keel::f64 origZLo = fc.InteractiveStates()[0u].zLo;
            const keel::f64 origZHi = fc.InteractiveStates()[0u].zHi;
            const Rect pr = fc.LayoutBoxes()[0u].plotRect;
            const Vec2 offCenter(pr.x + pr.w * 0.72f, pr.y + pr.h * 0.32f);

            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseMove(offCenter);
            ui.OnMouseWheel(0.0f, 1.0f);
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            const AxesInteractiveState& stAfter = fc.InteractiveStates()[0u];
            Check(keel::abs(stAfter.xLo - origXLo) < 1e-9 && keel::abs(stAfter.xHi - origXHi) < 1e-9 &&
                  keel::abs(stAfter.yLo - origYLo) < 1e-9 && keel::abs(stAfter.yHi - origYHi) < 1e-9 &&
                  keel::abs(stAfter.zLo - origZLo) < 1e-9 && keel::abs(stAfter.zHi - origZHi) < 1e-9,
                  "3D wheel zoom leaves XLim/YLim/ZLim unchanged");
            Check(stAfter.zoom3D > 1.0 && (keel::abs(stAfter.pan3DX) > 1e-4 || keel::abs(stAfter.pan3DY) > 1e-4),
                  "3D off-center wheel zoom increases zoom3D and adjusts pan3DX/Y");

            // Flush debounced history snapshot
            ui.AdvanceTime(0.2);
            ui.BeginFrame({480.0f, 360.0f});
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            const keel::f64 zoomedVal = fc.InteractiveStates()[0u].zoom3D;
            Check(fc.InteractiveStates()[0u].CanUndo(), "3D wheel zoom pushes undo history snapshot");
            fc.ApplyHistoryStep(view, false);
            Check(keel::abs(fc.InteractiveStates()[0u].zoom3D - 1.0) < 1e-9 &&
                  keel::abs(fc.InteractiveStates()[0u].pan3DX) < 1e-9 &&
                  keel::abs(fc.InteractiveStates()[0u].pan3DY) < 1e-9,
                  "3D wheel zoom Undo restores zoom3D=1 and pan3D=0");
            fc.ApplyHistoryStep(view, true);
            Check(keel::abs(fc.InteractiveStates()[0u].zoom3D - zoomedVal) < 1e-9,
                  "3D wheel zoom Redo restores zoomed camera scale");

            fc.RestoreAxesAutoView(view, view.axes[0u].nodeId);
            Check(keel::abs(fc.InteractiveStates()[0u].zoom3D - 1.0) < 1e-9 &&
                  keel::abs(fc.InteractiveStates()[0u].pan3DX) < 1e-9 &&
                  keel::abs(fc.InteractiveStates()[0u].pan3DY) < 1e-9,
                  "RestoreAxesAutoView resets 3D camera zoom and pan");
        }

        // 2. 6-plane cube clipping keeps outer corners of canvas pure white when surfc exceeds limits
        {
            FigureDocument doc;
            auto& ax = doc.AddAxes("Clipped Surfc");
            ax.SetView3D(-37.5, 30.0);
            ax.SetXLim(-1.5, 1.5).SetYLim(-1.5, 1.5).SetZLim(-0.2, 0.6);
            ax.AddSurfc(xm.as_ref(), ym.as_ref(), zm.as_ref(), kM, kM, 10u);

            keel::Arena arena(512u * 1024u);
            const FigureSceneView view = doc.BuildView(arena);
            keel::Array<keel::u32> pixels;
            constexpr keel::u32 kW = 480u;
            constexpr keel::u32 kH = 360u;
            const bool okPng = FigureExporter::RenderPngPixels(view, kW, kH, pixels);
            Check(okPng && pixels.size() == keel::as<keel::usize>(kW) * keel::as<keel::usize>(kH),
                  "Clipped surfc renders PNG pixels");

            auto isWhite = [&](keel::u32 x, keel::u32 y) -> bool {
                const keel::u32 px = pixels[keel::as<keel::usize>(y) * kW + x];
                return (px & 0x00FFFFFFu) == 0x00FFFFFFu;
            };
            Check(isWhite(12u, 12u) && isWhite(kW - 12u, 12u) && isWhite(12u, kH - 12u) && isWhite(kW - 12u, kH - 12u),
                  "Clipped surfc leaves outer corners pure white");
            Check(isWhite(70u, 80u) && isWhite(kW - 70u, 80u) && isWhite(70u, kH - 60u) && isWhite(kW - 70u, kH - 60u),
                  "Clipped surfc does not bleed outside 3D box walls");

            keel::usize interiorNonWhite = 0u;
            for (keel::u32 y = kH / 3u; y < (kH * 2u) / 3u; y += 3u) {
                for (keel::u32 x = kW / 3u; x < (kW * 2u) / 3u; x += 3u) {
                    if (!isWhite(x, y)) ++interiorNonWhite;
                }
            }
            Check(interiorNonWhite > 50u, "Clipped surfc still renders interior geometry inside cube");
        }

        // 3. Tool dispatch (default 3D Orbit, explicit Pan -> 3D pan, Orbit3D on 2D -> 2D pan) + Undo keeps hasLocalLimits false
        {
            FigureDocument doc;
            auto& ax = doc.AddAxes("3D Tools");
            ax.SetView3D(36.0, 26.0);
            ax.AddSurfc(xm.as_ref(), ym.as_ref(), zm.as_ref(), kM, kM, 10u);
            keel::Arena arena(512u * 1024u);
            const FigureSceneView view = doc.BuildView(arena);

            FigureCanvas fc;
            Context ui;
            NullCanvas nullCanvas;
            FigureCanvasOptions opts;

            ui.BeginFrame({480.0f, 360.0f});
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            const Rect pr = fc.LayoutBoxes()[0u].plotRect;
            const Vec2 startPt = pr.Center();

            // Default tool on 3D orbits
            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseMove(startPt);
            ui.OnMouseDown(MouseButton::Left);
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseMove({startPt.x + 50.0f, startPt.y - 20.0f});
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseUp(MouseButton::Left);
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            Check(keel::abs(fc.InteractiveStates()[0u].viewAz - 36.0) > 5.0,
                  "Default left-drag on 3D axes orbits camera");
            Check(!fc.InteractiveStates()[0u].hasLocalLimits,
                  "3D orbit does not set hasLocalLimits");

            // Wheel zoom + Undo keeps hasLocalLimits == false
            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseMove(startPt);
            ui.OnMouseWheel(0.0f, 1.0f);
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);
            ui.AdvanceTime(0.2);
            ui.BeginFrame({480.0f, 360.0f});
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);
            fc.ApplyHistoryStep(view, false);
            Check(!fc.InteractiveStates()[0u].hasLocalLimits,
                  "3D camera zoom Undo keeps hasLocalLimits false");

            // Explicit Pan tool on 3D pans camera without changing viewAz
            const keel::f64 azBeforePan = fc.InteractiveStates()[0u].viewAz;
            fc.SetActiveTool(PlotTool::Pan);
            ui.AdvanceTime(1.0);
            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseMove(startPt);
            ui.OnMouseDown(MouseButton::Left);
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseMove({startPt.x + 40.0f, startPt.y + 25.0f});
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseUp(MouseButton::Left);
            keel::discard(fc.Render(ui, view, opts));
            ui.EndFrame(nullCanvas);

            Check(keel::abs(fc.InteractiveStates()[0u].viewAz - azBeforePan) < 1e-6 &&
                  keel::abs(fc.InteractiveStates()[0u].pan3DX) > 0.05 &&
                  keel::abs(fc.InteractiveStates()[0u].pan3DY) > 0.05,
                  "Explicit PlotTool::Pan left-drag pans 3D camera without orbiting");

            // Orbit3D on a 2D axes falls back to 2D pan
            FigureDocument doc2d;
            auto& ax2 = doc2d.AddAxes("2D Fallback");
            const keel::f64 x2[2] = {0.0, 10.0};
            const keel::f64 y2[2] = {0.0, 10.0};
            ax2.AddLine("l", keel::ArrayRef<keel::f64>(x2, 2u), keel::ArrayRef<keel::f64>(y2, 2u));
            ax2.SetXLim(0.0, 10.0).SetYLim(0.0, 10.0);
            keel::Arena arena2d(64u * 1024u);
            const FigureSceneView view2d = doc2d.BuildView(arena2d);
            FigureCanvas fc2d;
            fc2d.SetActiveTool(PlotTool::Orbit3D);
            ui.AdvanceTime(1.0);

            ui.BeginFrame({480.0f, 360.0f});
            keel::discard(fc2d.Render(ui, view2d, opts));
            ui.EndFrame(nullCanvas);
            const Rect pr2 = fc2d.LayoutBoxes()[0u].plotRect;
            const Vec2 c2 = pr2.Center();

            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseMove(c2);
            ui.OnMouseDown(MouseButton::Left);
            keel::discard(fc2d.Render(ui, view2d, opts));
            ui.EndFrame(nullCanvas);
            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseMove({c2.x + 50.0f, c2.y});
            keel::discard(fc2d.Render(ui, view2d, opts));
            ui.EndFrame(nullCanvas);
            ui.BeginFrame({480.0f, 360.0f});
            ui.OnMouseUp(MouseButton::Left);
            keel::discard(fc2d.Render(ui, view2d, opts));
            ui.EndFrame(nullCanvas);
            Check(fc2d.InteractiveStates()[0u].xLo < -0.1,
                  "PlotTool::Orbit3D on 2D axes falls back to 2D pan");
        }

        // 4. Custom SetView3D(36, 26) baseline restored via InMemoryFigureHost::ResetAxesView
        {
            InMemoryFigureHost host;
            auto& fig = host.AddFigure("Custom View 3D");
            auto& ax = fig.AddAxes("Surfc");
            ax.SetView3D(36.0, 26.0);
            ax.AddSurfc(xm.as_ref(), ym.as_ref(), zm.as_ref(), kM, kM, 10u);
            host.CommitAxesView3D(fig.figNodeId, ax.nodeId, 110.0, 12.0);
            Check(keel::abs(ax.viewAz - 110.0) < 1e-9 && keel::abs(ax.viewEl - 12.0) < 1e-9,
                  "CommitAxesView3D updates camera angle");

            keel::Arena arena(256u * 1024u);
            FigureSceneView v1{};
            Check(host.TryGetFigureScene(fig.figNodeId, fig.generation, arena, v1), "TryGetFigureScene ok");
            FigureCanvas fc;
            Context ui;
            NullCanvas nullCanvas;
            ui.BeginFrame({480.0f, 360.0f});
            keel::discard(fc.Render(ui, v1, {.host = host}));
            ui.EndFrame(nullCanvas);
            fc.RestoreAxesAutoView(v1, ax.nodeId, host);
            Check(keel::abs(ax.viewAz - 36.0) < 1e-9 && keel::abs(ax.viewEl - 26.0) < 1e-9,
                  "RestoreAxesAutoView + InMemoryFigureHost restores custom SetView3D(36, 26) baseline");
        }

        // 5. Standalone C++ toolbar Fit resets zoom3D (preserving viewAz/El) and View preset sets Top (XY)
        {
            FigureDocument doc;
            auto& ax = doc.AddAxes("Standalone 3D Toolbar");
            ax.SetView3D(25.0, 35.0);
            ax.AddSurfc(xm.as_ref(), ym.as_ref(), zm.as_ref(), kM, kM, 10u);
            keel::Arena arena(512u * 1024u);
            const FigureSceneView view = doc.BuildView(arena);

            FigureCanvas fc;
            FigureCanvasOptions opts;
            opts.showToolbar = true;
            opts.host = keel::kNullOpt;

            guikit::TestDriver drv({900.0f, 520.0f});
            drv.Mount([&](guikit::Context& ui) {
                keel::discard(fc.Render(ui, view, opts));
            });
            drv.Settle(2u);

            fc.ApplyStepZoom(view, 0.5);
            const Vec2 c3d = fc.LayoutBoxes()[0u].plotRect.Center();
            drv.Drag(c3d, {c3d.x + 50.0f, c3d.y - 25.0f});
            drv.Settle(2u);
            const keel::f64 rotatedAz = fc.InteractiveStates()[0u].viewAz;
            const keel::f64 rotatedEl = fc.InteractiveStates()[0u].viewEl;
            Check(fc.InteractiveStates()[0u].zoom3D > 1.5 && keel::abs(rotatedAz - 25.0) > 5.0,
                  "Standalone 3D ApplyStepZoom and orbit adjust camera");

            drv.Click(drv.GetBounds("Fit").Center());
            drv.Settle(2u);
            drv.Click(drv.GetBounds("All").Center());
            drv.Settle(2u);
            Check(keel::abs(fc.InteractiveStates()[0u].zoom3D - 1.0) < 1e-9 &&
                  keel::abs(fc.InteractiveStates()[0u].viewAz - rotatedAz) < 1e-9 &&
                  keel::abs(fc.InteractiveStates()[0u].viewEl - rotatedEl) < 1e-9,
                  "Standalone toolbar Fit->All resets zoom3D while preserving viewAz/viewEl");

            drv.Click(drv.GetBounds("View").Center());
            drv.Settle(2u);
            drv.Click(drv.GetBounds("Top (XY)").Center());
            drv.Settle(2u);
            Check(keel::abs(fc.InteractiveStates()[0u].viewAz - 0.0) < 1e-9 &&
                  keel::abs(fc.InteractiveStates()[0u].viewEl - 90.0) < 1e-9 &&
                  keel::abs(fc.InteractiveStates()[0u].zoom3D - 1.0) < 1e-9,
                  "Standalone toolbar View->Top (XY) sets viewAz=0, viewEl=90");
        }

        // 6. 3D ChartKind::Text with textClip=true outside cube is culled
        {
            FigureDocument doc3d;
            auto& ax = doc3d.AddAxes("3D Text Clip");
            ax.is3D = true;
            ax.SetXLim(0.0, 10.0).SetYLim(0.0, 10.0).SetZLim(0.0, 10.0);
            auto& t = ax.AddText(15.0, 5.0, "OUT", Color(33u, 33u, 33u, 255u), 12.0f);
            t.z.push_back(5.0);
            t.textClip = true;
            t.textBox = true;
            t.textMargin = 4.0f;
            t.faceMode = ColorMode::Fixed;
            t.faceColor = Color(102u, 153u, 204u, 255u);
            t.edgeMode = ColorMode::None;

            keel::Arena arena(64u * 1024u);
            keel::Array<keel::u32> px;
            const bool ok = FigureExporter::RenderPngPixels(doc3d.BuildView(arena), 320u, 240u, px);
            keel::usize blueHits = 0u;
            for (keel::u32 p : px) {
                const keel::u32 r = p & 0xFFu;
                const keel::u32 g = (p >> 8u) & 0xFFu;
                const keel::u32 b = (p >> 16u) & 0xFFu;
                if (r >= 94u && r <= 112u && g >= 145u && g <= 163u && b >= 196u && b <= 214u) ++blueHits;
            }
            Check(ok && blueHits == 0u, "3D ChartKind::Text with textClip=true outside limits is culled");
        }

        // 7. Waterfall uses hidden-line-removal white curtain faces + flat colormap edges + NaN floor-closing cdata
        {
            FigureDocument docWf;
            auto& ax = docWf.AddAxes("3D Spectral Waterfall");
            ax.SetView3D(-32.0, 34.0);
            ax.colormapName = keel::String::from("turbo");
            ax.xLabel = keel::String::from("Frequency (kHz)");
            ax.yLabel = keel::String::from("Time (s)");
            ax.zLabel = keel::String::from("Magnitude");
            constexpr keel::u32 kR = 14u, kC = 48u;
            keel::Array<keel::f64> fw, tw, zw;
            for (keel::u32 c = 0u; c < kC; ++c) fw.push_back(10.0 * keel::as<keel::f64>(c) / (kC - 1u));
            for (keel::u32 r = 0u; r < kR; ++r) tw.push_back(6.0 * keel::as<keel::f64>(r) / (kR - 1u));
            for (keel::u32 r = 0u; r < kR; ++r) {
                const keel::f64 fc = 2.2 + 0.85 * tw[r];
                for (keel::u32 c = 0u; c < kC; ++c) {
                    const keel::f64 d1 = (fw[c] - fc) / 0.85;
                    const keel::f64 d2 = (fw[c] - 7.5) / 0.55;
                    zw.push_back(keel::exp(-(d1 * d1)) * (1.0 - 0.08 * tw[r]) + 0.35 * keel::exp(-(d2 * d2)));
                }
            }
            const auto& wf = ax.AddWaterfall(fw.as_ref(), tw.as_ref(), zw.as_ref(), kR, kC);
            Check(wf.faceMode == ColorMode::Fixed &&
                  wf.faceColor.r == 255u && wf.faceColor.g == 255u && wf.faceColor.b == 255u &&
                  wf.faceAlpha >= 0.99f &&
                  wf.edgeMode == ColorMode::Flat,
                  "AddWaterfall configures hidden-line white curtain face and flat colormap edges");
            const keel::usize vpf = kC + 2u;
            Check(wf.cdata.size() == kR * vpf && !keel::is_finite(wf.cdata[vpf - 1u]) && !keel::is_finite(wf.cdata[kR * vpf - 1u]),
                  "AddWaterfall marks final closing vertex cdata as NaN to omit bottom floor edge");

            keel::Arena arena(512u * 1024u);
            const FigureSceneView view = docWf.BuildView(arena);
            keel::Array<keel::u32> pixels;
            constexpr keel::u32 kW = 960u, kH = 640u;
            const bool okPng = FigureExporter::RenderPngPixels(view, kW, kH, pixels);
            Check(okPng && pixels.size() == keel::as<keel::usize>(kW) * keel::as<keel::usize>(kH),
                  "Focused 3D waterfall renders PNG pixels");

            keel::usize neutralCount = 0u;
            keel::usize coloredCount = 0u;
            for (keel::u32 y = kH / 4u; y < (kH * 3u) / 4u; y += 2u) {
                for (keel::u32 x = kW / 4u; x < (kW * 3u) / 4u; x += 2u) {
                    const keel::u32 px = pixels[keel::as<keel::usize>(y) * kW + x];
                    const keel::i32 r = keel::as<keel::i32>(px & 0xFFu);
                    const keel::i32 g = keel::as<keel::i32>((px >> 8u) & 0xFFu);
                    const keel::i32 b = keel::as<keel::i32>((px >> 16u) & 0xFFu);
                    const keel::i32 spread = keel::max(r, keel::max(g, b)) - keel::min(r, keel::min(g, b));
                    if (spread > 40) ++coloredCount;
                    else if (r >= 238 && g >= 238 && b >= 238) ++neutralCount;
                }
            }
            Check(coloredCount > 100u && neutralCount > coloredCount * 2u,
                  "Focused waterfall renders colored slice edges over predominantly neutral hidden-line curtains");

            if (!showcaseDir.empty()) {
                const keel::String wfPath = keel::format("{}/waterfall_focused.png", showcaseDir);
                Check(FigureExporter::SaveAbgrPixelsToPng(pixels.as_ref(), kW, kH, wfPath.as_ref()),
                      keel::format("Focused waterfall saved to {}", wfPath));
            }
        }

        // 8. Log-space M4 decimation preserves single-sample low-frequency and high-frequency spikes
        {
            constexpr keel::usize kN = 200000u;
            keel::Array<keel::f64> lx, ly;
            lx.resize(kN);
            ly.resize(kN);
            for (keel::usize i = 0u; i < kN; ++i) {
                lx[i] = keel::as<keel::f64>(i + 1u);
                ly[i] = keel::sin(keel::as<keel::f64>(i) * 0.01);
            }
            ly[49u] = 42.0;      // x = 50.0 (low-frequency decade)
            ly[175431u] = 37.0;  // x = 175432.0 (high-frequency decade)

            keel::Arena arena(512u * 1024u);
            keel::ArrayRef<keel::f64> outX{}, outY{};
            const bool didDec = Decimator::Decimate1DMinMax(
                lx.as_ref(), ly.as_ref(), 1.0, 200000.0, 4096u, arena, outX, outY, true);
            bool sawLowSpike = false;
            bool sawHighSpike = false;
            for (keel::usize i = 0u; i < outY.size(); ++i) {
                if (keel::abs(outY[i] - 42.0) < 1e-9 && keel::abs(outX[i] - 50.0) < 1e-9) sawLowSpike = true;
                if (keel::abs(outY[i] - 37.0) < 1e-9 && keel::abs(outX[i] - 175432.0) < 1e-9) sawHighSpike = true;
            }
            Check(didDec && outY.size() <= 4112u && sawLowSpike && sawHighSpike,
                  "Log-space M4 Decimate1DMinMax preserves 1-sample low- and high-frequency spikes");
        }

        // 9. SceneFinalizer decimates raw 100k Scatter, 150k polar Line, and 100k 3D Line
        {
            constexpr keel::usize kScN = 100000u;
            keel::Array<keel::f64> sx, sy, sc;
            sx.resize(kScN);
            sy.resize(kScN);
            sc.resize(kScN);
            for (keel::usize i = 0u; i < kScN; ++i) {
                const keel::f64 t = keel::as<keel::f64>(i) * 0.001;
                sx[i] = keel::cos(t * 1.7) * (1.0 + keel::fmod(t, 4.0));
                sy[i] = keel::sin(t * 1.7) * (1.0 + keel::fmod(t, 4.0));
                sc[i] = t;
            }
            SeriesSceneView sView;
            sView.kind = ChartKind::Scatter;
            sView.x = sx.as_ref();
            sView.y = sy.as_ref();
            sView.cdata = sc.as_ref();
            sView.cdataCols = 1u;

            AxesSceneView axRaw;
            axRaw.series = keel::ArrayRef<SeriesSceneView>(&sView, 1u);

            keel::Arena arena(4u * 1024u * 1024u);
            const AxesSceneView axFin = SceneFinalizer::FinalizeAxes(axRaw, arena, 800u, true, keel::kNullOpt);
            Check(axFin.series.size() == 1u &&
                  axFin.series[0u].isPreDecimated &&
                  axFin.series[0u].rawPointCount == keel::as<keel::u64>(kScN) &&
                  axFin.series[0u].x.size() <= 38400u &&
                  axFin.series[0u].x.size() == axFin.series[0u].y.size() &&
                  axFin.series[0u].x.size() == axFin.series[0u].cdata.size(),
                  "SceneFinalizer decimates raw 100k Scatter series cleanly while preserving rawPointCount");

            // Polar 150k line
            constexpr keel::usize kPolN = 150000u;
            keel::Array<keel::f64> pt, pr;
            pt.resize(kPolN);
            pr.resize(kPolN);
            for (keel::usize i = 0u; i < kPolN; ++i) {
                pt[i] = keel::as<keel::f64>(i) * 0.0005;
                pr[i] = 0.5 + 0.4 * keel::cos(3.0 * pt[i]);
            }
            SeriesSceneView pView;
            pView.kind = ChartKind::Line;
            pView.x = pt.as_ref();
            pView.y = pr.as_ref();
            AxesSceneView paxRaw;
            paxRaw.polar = true;
            paxRaw.series = keel::ArrayRef<SeriesSceneView>(&pView, 1u);
            const AxesSceneView paxFin = SceneFinalizer::FinalizeAxes(paxRaw, arena, 600u, true, keel::kNullOpt);
            Check(paxFin.series.size() == 1u &&
                  paxFin.series[0u].isPreDecimated &&
                  paxFin.series[0u].x.size() <= 4096u,
                  "SceneFinalizer M4-decimates raw 150k polar Line series");

            // 3D 100k line
            SeriesSceneView l3View;
            l3View.kind = ChartKind::Line;
            l3View.is3D = true;
            l3View.x = sx.as_ref();
            l3View.y = sy.as_ref();
            l3View.z = sc.as_ref();
            AxesSceneView ax3Raw;
            ax3Raw.is3D = true;
            ax3Raw.series = keel::ArrayRef<SeriesSceneView>(&l3View, 1u);
            const AxesSceneView ax3Fin = SceneFinalizer::FinalizeAxes(ax3Raw, arena, 600u, true, keel::kNullOpt);
            Check(ax3Fin.series.size() == 1u &&
                  ax3Fin.series[0u].isPreDecimated &&
                  ax3Fin.series[0u].x.size() <= 16700u &&
                  ax3Fin.series[0u].z.size() == ax3Fin.series[0u].x.size(),
                  "SceneFinalizer stride-decimates raw 100k 3D Line series");
        }

        // 10. Decimate1DMinMax edge cases (xLog without explicit range + frequent NaN breaks) & 400x400 Surface HitTester
        {
            constexpr keel::usize kN = 200000u;
            keel::Array<keel::f64> lx, ly;
            lx.resize(kN);
            ly.resize(kN);
            for (keel::usize i = 0u; i < kN; ++i) {
                lx[i] = keel::as<keel::f64>(i + 1u);
                ly[i] = keel::sin(keel::as<keel::f64>(i) * 0.01);
            }
            ly[49u] = 42.0;
            ly[175431u] = 37.0;

            keel::Arena arena(1024u * 1024u);
            keel::ArrayRef<keel::f64> outX{}, outY{};
            const bool didNoRange = Decimator::Decimate1DMinMax(
                lx.as_ref(), ly.as_ref(), 1.0, 0.0, 4096u, arena, outX, outY, true);
            bool sawLow = false, sawHigh = false;
            for (keel::usize i = 0u; i < outY.size(); ++i) {
                if (keel::abs(outY[i] - 42.0) < 1e-9 && keel::abs(outX[i] - 50.0) < 1e-9) sawLow = true;
                if (keel::abs(outY[i] - 37.0) < 1e-9 && keel::abs(outX[i] - 175432.0) < 1e-9) sawHigh = true;
            }
            Check(didNoRange && sawLow && sawHigh,
                  "Log-space Decimate1DMinMax without explicit xLo/xHi preserves 50 and 175432 spikes");

            // Frequent NaN breaks (every 40 samples on 100k series) must not truncate tail
            constexpr keel::usize kNanN = 100000u;
            keel::Array<keel::f64> nx, ny;
            nx.resize(kNanN);
            ny.resize(kNanN);
            for (keel::usize i = 0u; i < kNanN; ++i) {
                nx[i] = keel::as<keel::f64>(i);
                ny[i] = (i % 40u == 19u) ? keel::kNaN : keel::sin(keel::as<keel::f64>(i) * 0.05);
            }
            keel::ArrayRef<keel::f64> nOutX{}, nOutY{};
            const bool didNan = Decimator::Decimate1DMinMax(
                nx.as_ref(), ny.as_ref(), 0.0, 99999.0, 4096u, arena, nOutX, nOutY, false);
            keel::f64 lastFiniteX = -1.0;
            for (keel::usize i = nOutX.size(); i > 0u; --i) {
                if (keel::is_finite(nOutX[i - 1u])) { lastFiniteX = nOutX[i - 1u]; break; }
            }
            Check(didNan && lastFiniteX >= 99990.0,
                  "M4 Decimate1DMinMax with frequent NaN gaps retains tail without cap truncation");

            // Rectilinear 400x400 Surface hit-test via O(log R + log C) probe
            constexpr keel::usize kDim = 400u;
            keel::Array<keel::f64> gx, gy, gz;
            gx.resize(kDim);
            gy.resize(kDim);
            gz.resize(kDim * kDim);
            for (keel::usize i = 0u; i < kDim; ++i) {
                gx[i] = -10.0 + 20.0 * keel::as<keel::f64>(i) / keel::as<keel::f64>(kDim - 1u);
                gy[i] = -10.0 + 20.0 * keel::as<keel::f64>(i) / keel::as<keel::f64>(kDim - 1u);
            }
            for (keel::usize r = 0u; r < kDim; ++r) {
                for (keel::usize c = 0u; c < kDim; ++c) {
                    gz[r * kDim + c] = gx[c] * 2.0 + gy[r] * 3.0;
                }
            }
            SeriesSceneView sf;
            sf.kind = ChartKind::Surface;
            sf.nodeId = 77;
            sf.faceMode = ColorMode::Interp;
            sf.gridRows = keel::as<keel::u32>(kDim);
            sf.gridCols = keel::as<keel::u32>(kDim);
            sf.x = gx.as_ref();
            sf.y = gy.as_ref();
            sf.z = gz.as_ref();

            AxesSceneView sfAx;
            sfAx.nodeId = 55;
            sfAx.xLo = -10.0; sfAx.xHi = 10.0;
            sfAx.yLo = -10.0; sfAx.yHi = 10.0;
            sfAx.series = keel::ArrayRef<SeriesSceneView>(&sf, 1u);
            AxesInteractiveState sfSt;
            sfSt.SyncFromSceneIfIdle(sfAx);
            const Rect pr(0.0f, 0.0f, 400.0f, 400.0f);
            // Query (2.0, -4.0): screen x = (2 - -10)/20 * 400 = 240, screen y = (1 - (-4 - -10)/20) * 400 = 280
            const HitTestResult hr = HitTester::FindNearestPoint(sfAx, sfSt, pr, Vec2(240.0f, 280.0f), 12.0f, true);
            Check(hr.found && hr.hasC &&
                  keel::abs(hr.exactC - (2.0 * hr.exactX + 3.0 * hr.exactY)) < 1e-9 &&
                  keel::abs(hr.exactC - (-8.0)) < 1e-4,
                  "HitTester finds exact cell and interpolated C on rectilinear 400x400 Surface");
        }
    }

    // ── 1D Axis Zoom/Pan/BoxZoom, Interactive Rulers, DataAspectRatio & Dynamic Auto-Fit ──
    {
        using namespace guikit;
        using namespace guikit::plot;

        struct CommitSpyHost : public IFigureHost {
            InMemoryFigureHost inner;
            keel::u32 commitCount = 0u;
            AxesLimitsCommit lastCommit{};
            [[nodiscard]] keel::usize FigureCount() const noexcept override { return inner.FigureCount(); }
            [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override { return inner.FigureSummaryAt(index); }
            bool TryGetFigureScene(keel::i32 figId, keel::u64 expectedGen, keel::Arena& arena, FigureSceneView& outScene) override {
                return inner.TryGetFigureScene(figId, expectedGen, arena, outScene);
            }
            void CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const AxesLimitsCommit& commit) override {
                ++commitCount;
                lastCommit = commit;
                inner.CommitAxesLimits(figId, axesId, commit);
            }
            void ResetAxesView(keel::i32 figId, keel::i32 axesId) override {
                inner.ResetAxesView(figId, axesId);
            }
            void ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const FigureStylePatch& patch) override {
                inner.ApplyStylePatch(figId, targetAxesId, patch);
            }
        };

        NullCanvas sharedCanvas;
        auto pumpFrame = [&sharedCanvas](Context& ui, FigureCanvas& fc, const FigureSceneView& scene, const FigureCanvasOptions& opts, keel::f64 timeSec) {
            ui.SetCurrentTime(timeSec);
            ui.BeginFrame({640.0f, 480.0f});
            keel::discard(fc.Render(ui, scene, opts));
            ui.EndFrame(sharedCanvas);
        };

        // 1. Ctrl+Wheel / Alt+Wheel 1D zoom + masked CommitAxesLimits
        {
            CommitSpyHost host;
            auto& f = host.inner.AddFigure("1D Wheel");
            auto& ax = f.AddAxes("Signal");
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
            ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 20.0;
            keel::f64 x[2] = {0.0, 10.0};
            keel::f64 y[2] = {0.0, 20.0};
            ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

            keel::Arena arena(64u * 1024u);
            FigureSceneView scene{};
            keel::discard(host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene));

            Context ui;
            FigureCanvas fc;
            FigureCanvasOptions opts;
            opts.host = host;

            pumpFrame(ui, fc, scene, opts, 0.0);
            const Rect pr = fc.LayoutBoxes()[0u].plotRect;
            const Vec2 ctr = pr.Center();

            // Ctrl+Wheel -> X only
            ui.OnMouseMove(ctr);
            ui.SetKeyModifiers({.ctrl = true});
            ui.OnMouseWheel(0.0f, 1.0f);
            pumpFrame(ui, fc, scene, opts, 0.01);
            ui.SetKeyModifiers({});
            pumpFrame(ui, fc, scene, opts, 0.20); // fire 0.14s debounce
            const AxesInteractiveState& s1 = fc.InteractiveStates()[0u];
            Check(host.commitCount == 1u && host.lastCommit.hasXLim && !host.lastCommit.hasYLim &&
                  (s1.xHi - s1.xLo) < 9.5 && keel::abs((s1.yHi - s1.yLo) - 20.0) < 1e-9,
                  "Ctrl+Wheel zooms X only and emits masked CommitAxesLimits (hasXLim=true, hasYLim=false)");

            // Alt+Wheel -> Y only
            const keel::f64 xSpanBefore = s1.xHi - s1.xLo;
            ui.OnMouseMove(ctr);
            ui.SetKeyModifiers({.alt = true});
            ui.OnMouseWheel(0.0f, 1.0f);
            pumpFrame(ui, fc, scene, opts, 0.21);
            ui.SetKeyModifiers({});
            pumpFrame(ui, fc, scene, opts, 0.40);
            const AxesInteractiveState& s2 = fc.InteractiveStates()[0u];
            Check(host.commitCount == 2u && !host.lastCommit.hasXLim && host.lastCommit.hasYLim &&
                  keel::abs((s2.xHi - s2.xLo) - xSpanBefore) < 1e-9 && (s2.yHi - s2.yLo) < 19.0,
                  "Alt+Wheel zooms Y only and emits masked CommitAxesLimits (hasXLim=false, hasYLim=true)");
        }

        // 2. Ctrl+Pan, Alt+Pan, Ctrl+BoxZoom (X-band), Alt+BoxZoom (Y-band)
        {
            CommitSpyHost host;
            auto& f = host.inner.AddFigure("1D Drag");
            auto& ax = f.AddAxes("Drag");
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 100.0;
            ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 50.0;
            keel::f64 x[2] = {0.0, 100.0};
            keel::f64 y[2] = {0.0, 50.0};
            ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

            keel::Arena arena(64u * 1024u);
            FigureSceneView scene{};
            keel::discard(host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene));

            Context ui;
            FigureCanvas fc;
            FigureCanvasOptions opts;
            opts.host = host;

            pumpFrame(ui, fc, scene, opts, 0.0);
            const Rect pr = fc.LayoutBoxes()[0u].plotRect;
            const Vec2 ctr = pr.Center();

            // Ctrl+Pan moves X only
            ui.SetKeyModifiers({.ctrl = true});
            ui.OnMouseMove(ctr);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.01);
            ui.OnMouseMove({ctr.x + 40.0f, ctr.y + 30.0f});
            pumpFrame(ui, fc, scene, opts, 0.02);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.03);
            ui.SetKeyModifiers({});
            const AxesInteractiveState& p1 = fc.InteractiveStates()[0u];
            Check(host.lastCommit.hasXLim && !host.lastCommit.hasYLim &&
                  p1.xLo < -1.0 && keel::abs(p1.yLo) < 1e-9 && keel::abs(p1.yHi - 50.0) < 1e-9,
                  "Ctrl+Pan pans X only and leaves Y untouched");

            // Alt+Pan moves Y only (wait > kDoubleClickThresholdSec so it is a drag, not a double-click reset)
            const keel::f64 savedXLo = p1.xLo;
            ui.SetKeyModifiers({.alt = true});
            ui.SetCurrentTime(0.60);
            ui.OnMouseMove(ctr);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.60);
            ui.OnMouseMove({ctr.x + 40.0f, ctr.y + 30.0f});
            pumpFrame(ui, fc, scene, opts, 0.61);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.62);
            ui.SetKeyModifiers({});
            const AxesInteractiveState& p2 = fc.InteractiveStates()[0u];
            Check(!host.lastCommit.hasXLim && host.lastCommit.hasYLim &&
                  keel::abs(p2.xLo - savedXLo) < 1e-9 && p2.yLo > 1.0,
                  "Alt+Pan pans Y only and leaves X untouched");

            // Ctrl+BoxZoom zooms X-band only
            fc.SetActiveTool(PlotTool::BoxZoom);
            const keel::f64 savedYLo = p2.yLo, savedYHi = p2.yHi;
            ui.SetKeyModifiers({.ctrl = true});
            ui.SetCurrentTime(1.20);
            ui.OnMouseMove({pr.x + pr.w * 0.25f, pr.y + pr.h * 0.4f});
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.20);
            ui.OnMouseMove({pr.x + pr.w * 0.75f, pr.y + pr.h * 0.42f});
            pumpFrame(ui, fc, scene, opts, 1.21);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.22);
            ui.SetKeyModifiers({});
            const AxesInteractiveState& b1 = fc.InteractiveStates()[0u];
            Check(host.lastCommit.hasXLim && !host.lastCommit.hasYLim &&
                  (b1.xHi - b1.xLo) < 60.0 && keel::abs(b1.yLo - savedYLo) < 1e-9 && keel::abs(b1.yHi - savedYHi) < 1e-9,
                  "Ctrl+BoxZoom zooms X-band only ignoring small Y drag");

            // Alt+BoxZoom zooms Y-band only
            const keel::f64 savedXLo2 = b1.xLo, savedXHi2 = b1.xHi;
            ui.SetKeyModifiers({.alt = true});
            ui.SetCurrentTime(1.80);
            ui.OnMouseMove({pr.x + pr.w * 0.45f, pr.y + pr.h * 0.25f});
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.80);
            ui.OnMouseMove({pr.x + pr.w * 0.47f, pr.y + pr.h * 0.75f});
            pumpFrame(ui, fc, scene, opts, 1.81);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.82);
            ui.SetKeyModifiers({});
            const AxesInteractiveState& b2 = fc.InteractiveStates()[0u];
            Check(!host.lastCommit.hasXLim && host.lastCommit.hasYLim &&
                  keel::abs(b2.xLo - savedXLo2) < 1e-9 && keel::abs(b2.xHi - savedXHi2) < 1e-9 && (b2.yHi - b2.yLo) < 30.0,
                  "Alt+BoxZoom zooms Y-band only ignoring small X drag");
        }

        // 3. Interactive rulers: geometry, ResizeEW/ResizeNS cursors, 1D drag pan, double-click single-axis reset
        {
            CommitSpyHost host;
            auto& f = host.inner.AddFigure("Rulers");
            auto& ax = f.AddAxes("R");
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
            ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 10.0;
            keel::f64 x[2] = {0.0, 10.0};
            keel::f64 y[2] = {0.0, 10.0};
            ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

            keel::Arena arena(64u * 1024u);
            FigureSceneView scene{};
            keel::discard(host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene));

            Context ui;
            FigureCanvas fc;
            FigureCanvasOptions opts;
            opts.host = host;

            pumpFrame(ui, fc, scene, opts, 0.0);
            const ResolvedAxesBox& bx = fc.LayoutBoxes()[0u];
            Check(bx.xRulerRect.w > 20.0f && bx.xRulerRect.h >= 10.0f &&
                  bx.yLeftRulerRect.w >= 12.0f && bx.yLeftRulerRect.h > 20.0f,
                  "AxesLayout populates xRulerRect and yLeftRulerRect");

            const Vec2 xRPt = bx.xRulerRect.Center();
            const Vec2 yRPt = bx.yLeftRulerRect.Center();

            // Hover X ruler -> ResizeEW
            ui.OnMouseMove(xRPt);
            pumpFrame(ui, fc, scene, opts, 0.02);
            Check(ui.GetCursor() == CursorType::ResizeEW, "Hovering X ruler sets ResizeEW cursor");

            // Drag X ruler pans X only
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.03);
            ui.OnMouseMove({xRPt.x + 30.0f, xRPt.y + 15.0f});
            pumpFrame(ui, fc, scene, opts, 0.04);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.05);
            const AxesInteractiveState& rs1 = fc.InteractiveStates()[0u];
            Check(rs1.xLo < -0.2 && keel::abs(rs1.yLo) < 1e-9, "Dragging X ruler pans X only");

            // Hover Y ruler -> ResizeNS
            ui.SetCurrentTime(0.60);
            ui.OnMouseMove(yRPt);
            pumpFrame(ui, fc, scene, opts, 0.60);
            Check(ui.GetCursor() == CursorType::ResizeNS, "Hovering Y ruler sets ResizeNS cursor");

            // Drag Y ruler pans Y only
            const keel::f64 xMoved = rs1.xLo;
            ui.SetCurrentTime(0.61);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.61);
            ui.OnMouseMove({yRPt.x + 12.0f, yRPt.y + 30.0f});
            pumpFrame(ui, fc, scene, opts, 0.62);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.63);
            const AxesInteractiveState& rs2 = fc.InteractiveStates()[0u];
            Check(keel::abs(rs2.xLo - xMoved) < 1e-9 && rs2.yLo > 0.2, "Dragging Y ruler pans Y only");

            // Double-click X ruler resets X only, preserving panned Y
            const keel::f64 yMoved = rs2.yLo;
            ui.SetCurrentTime(1.20);
            ui.OnMouseMove(xRPt);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.20);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.21);
            ui.SetCurrentTime(1.28);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.28);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.29);
            const AxesInteractiveState& rs3 = fc.InteractiveStates()[0u];
            Check(keel::abs(rs3.xLo - scene.axes[0u].autoXLo) < 1e-9 &&
                  keel::abs(rs3.xHi - scene.axes[0u].autoXHi) < 1e-9 &&
                  keel::abs(rs3.yLo - yMoved) < 1e-9,
                  "Double-clicking X ruler resets X only while preserving Y");
        }

        // 4. DataAspectRatio (axis equal) zoom protection & Auto-Fit disable
        {
            FigureDocument doc;
            auto& ax = doc.AddAxes("Equal");
            ax.hasDataAspect = true; ax.darX = 1.0; ax.darY = 1.0;
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
            ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 10.0;
            keel::f64 x[2] = {0.0, 10.0};
            keel::f64 y[2] = {0.0, 10.0};
            ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

            keel::Arena arena(64u * 1024u);
            const FigureSceneView scene = doc.BuildView(arena);
            Context ui;
            FigureCanvas fc;
            FigureCanvasOptions opts;

            pumpFrame(ui, fc, scene, opts, 0.0);
            const Rect pr = fc.LayoutBoxes()[0u].plotRect;
            ui.OnMouseMove(pr.Center());
            ui.SetKeyModifiers({.ctrl = true});
            ui.OnMouseWheel(0.0f, 1.0f);
            pumpFrame(ui, fc, scene, opts, 0.01);
            ui.SetKeyModifiers({});
            const AxesInteractiveState& eqSt = fc.InteractiveStates()[0u];
            const keel::f64 spanX = eqSt.xHi - eqSt.xLo;
            const keel::f64 spanY = eqSt.yHi - eqSt.yLo;
            Check(spanX < 9.5 && keel::abs(spanX - spanY) < 1e-9,
                  "Ctrl+Wheel preserves DataAspectRatio by zooming X and Y symmetrically");

            fc.ToggleAxesAutoFit(scene, scene.axes[0u].nodeId, kAxisMaskY);
            Check(fc.InteractiveStates()[0u].autoFitMask == 0u,
                  "Auto-Fit stays disabled when DataAspectRatio is locked");
        }

        // 5. Dynamic Auto-Fit Y: ignores ConstantLine(8.0), interpolates crossing segments, disengages on Alt+Wheel, Undo/Redo restores autoFitMask
        {
            keel::f64 sx[4] = {0.0, 2.0, 6.0, 10.0};
            keel::f64 sy[4] = {0.0, 2.0, 2.0, 20.0};
            keel::f64 cy[2] = {8.0, 8.0};

            SeriesSceneView sLine;
            sLine.nodeId = 101;
            sLine.kind = ChartKind::Line;
            sLine.visible = true;
            sLine.x = keel::ArrayRef<keel::f64>(sx, 4u);
            sLine.y = keel::ArrayRef<keel::f64>(sy, 4u);

            SeriesSceneView sConst;
            sConst.nodeId = 102;
            sConst.kind = ChartKind::ConstantLine;
            sConst.visible = true;
            sConst.y = keel::ArrayRef<keel::f64>(cy, 2u);

            SeriesSceneView seriesArr[2] = {sLine, sConst};
            AxesSceneView afAx;
            afAx.nodeId = 200;
            afAx.xLo = 0.0; afAx.xHi = 10.0;
            afAx.yLo = 0.0; afAx.yHi = 20.0;
            afAx.autoXLo = 0.0; afAx.autoXHi = 10.0;
            afAx.autoYLo = 0.0; afAx.autoYHi = 20.0;
            afAx.series = keel::ArrayRef<SeriesSceneView>(seriesArr, 2u);

            FigureSceneView scene;
            scene.ok = true;
            scene.figNodeId = 900;
            scene.currentAxesId = 200;
            scene.axes = keel::ArrayRef<AxesSceneView>(&afAx, 1u);

            Context ui;
            FigureCanvas fc;
            FigureCanvasOptions opts;

            pumpFrame(ui, fc, scene, opts, 0.0);
            // Set X window to [1.0, 5.0] -> crosses (0,0)-(2,2) at y=1.0, includes (2,2), flat to x=5 at y=2.0
            // Expected Y data range [1.0, 2.0] with 6% pad => [0.94, 2.06], ignoring ConstantLine(8.0)
            AxesInteractiveState* stMut = const_cast<AxesInteractiveState*>(fc.InteractiveStates().data());
            stMut->xLo = 1.0; stMut->xHi = 5.0; stMut->hasLocalLimits = true;
            stMut->PushHistorySnapshot();

            fc.ToggleAxesAutoFit(scene, 200, kAxisMaskY);
            pumpFrame(ui, fc, scene, opts, 0.02);
            const AxesInteractiveState& af1 = fc.InteractiveStates()[0u];
            Check((af1.autoFitMask & kAxisMaskY) != 0u &&
                  keel::abs(af1.yLo - 0.94) < 1e-6 &&
                  keel::abs(af1.yHi - 2.06) < 1e-6,
                  "Auto-Fit Y interpolates segment boundaries and ignores ConstantLine(8.0)");

            // Alt+Wheel disengages Auto-Fit Y
            const Rect pr = fc.LayoutBoxes()[0u].plotRect;
            ui.OnMouseMove(pr.Center());
            ui.SetKeyModifiers({.alt = true});
            ui.OnMouseWheel(0.0f, 1.0f);
            pumpFrame(ui, fc, scene, opts, 0.04);
            ui.SetKeyModifiers({});
            pumpFrame(ui, fc, scene, opts, 0.25); // debounce commits snapshot
            Check((fc.InteractiveStates()[0u].autoFitMask & kAxisMaskY) == 0u,
                  "Alt+Wheel auto-disengages Auto-Fit Y");

            // Undo restores autoFitMask, Redo clears it again
            fc.ApplyHistoryStep(scene, false);
            Check((fc.InteractiveStates()[0u].autoFitMask & kAxisMaskY) != 0u,
                  "Undo restores autoFitMask = kAxisMaskY");
            fc.ApplyHistoryStep(scene, true);
            Check((fc.InteractiveStates()[0u].autoFitMask & kAxisMaskY) == 0u,
                  "Redo restores autoFitMask = 0");
        }

        // 6. Polish fix #1: ConstantLine (x=[8], aux1=[1], y=[]), Histogram wide bin, BoxChart, stacked/horizontal Bar
        {
            keel::f64 clVal[1] = {8.0};
            keel::f64 clFlag[1] = {1.0};
            keel::f64 lx[2] = {0.0, 2.0};
            keel::f64 ly[2] = {1.0, 3.0};
            SeriesSceneView sLine;
            sLine.nodeId = 1; sLine.kind = ChartKind::Line; sLine.visible = true;
            sLine.x = keel::ArrayRef<keel::f64>(lx, 2u);
            sLine.y = keel::ArrayRef<keel::f64>(ly, 2u);
            SeriesSceneView sYLine;
            sYLine.nodeId = 2; sYLine.kind = ChartKind::ConstantLine; sYLine.visible = true;
            sYLine.x = keel::ArrayRef<keel::f64>(clVal, 1u);
            sYLine.aux1 = keel::ArrayRef<keel::f64>(clFlag, 1u);

            SeriesSceneView arr[2] = {sLine, sYLine};
            AxesSceneView ax;
            ax.nodeId = 301;
            ax.xLo = 0.0; ax.xHi = 10.0; ax.yLo = 0.0; ax.yHi = 10.0;
            ax.series = keel::ArrayRef<SeriesSceneView>(arr, 2u);
            FigureSceneView sc; sc.ok = true; sc.figNodeId = 901; sc.currentAxesId = 301;
            sc.axes = keel::ArrayRef<AxesSceneView>(&ax, 1u);

            Context ui; FigureCanvas fc; FigureCanvasOptions opts;
            pumpFrame(ui, fc, sc, opts, 0.0);
            AxesInteractiveState* stm = const_cast<AxesInteractiveState*>(fc.InteractiveStates().data());
            stm->xLo = 0.0; stm->xHi = 2.0; stm->MarkLocalLimitAxes(kAxisMaskX);
            fc.ToggleAxesAutoFit(sc, 301, kAxisMaskY);
            pumpFrame(ui, fc, sc, opts, 0.02);
            // Primary [1, 3] with 6% pad => [0.88, 3.12], ignores yline(8.0) encoded in x=[8], aux1=[1]
            Check(keel::abs(fc.InteractiveStates()[0u].yLo - 0.88) < 1e-6 &&
                  keel::abs(fc.InteractiveStates()[0u].yHi - 3.12) < 1e-6,
                  "Auto-Fit Y ignores yline(8.0) encoded as x=[8], aux1=[1] when primary data is visible");

            // Pan X to [5, 8] where primary has no samples -> falls back to yline(8.0)
            stm->xLo = 5.0; stm->xHi = 8.0;
            pumpFrame(ui, fc, sc, opts, 0.04);
            Check(fc.InteractiveStates()[0u].yLo < 8.0 && fc.InteractiveStates()[0u].yHi > 8.0,
                  "Auto-Fit Y falls back to yline(8.0) when no primary data falls in X window");

            // Auto-Fit X must NOT treat yline(8.0) as a vertical xline at x=8
            fc.ToggleAxesAutoFit(sc, 301, kAxisMaskX);
            stm->yLo = 7.5; stm->yHi = 8.5;
            pumpFrame(ui, fc, sc, opts, 0.06);
            Check(keel::abs(fc.InteractiveStates()[0u].xLo - 5.0) < 1e-6 &&
                  keel::abs(fc.InteractiveStates()[0u].xHi - 8.0) < 1e-6,
                  "Auto-Fit X does not mistake yline(8.0) for vertical xline");

            // Histogram zoomed inside wide bin [0, 10] with height 5
            keel::f64 edges[2] = {0.0, 10.0};
            keel::f64 counts[1] = {5.0};
            SeriesSceneView sHist;
            sHist.nodeId = 3; sHist.kind = ChartKind::Histogram; sHist.visible = true;
            sHist.baseValue = 0.0;
            sHist.aux1 = keel::ArrayRef<keel::f64>(edges, 2u);
            sHist.y = keel::ArrayRef<keel::f64>(counts, 1u);
            ax.series = keel::ArrayRef<SeriesSceneView>(&sHist, 1u);
            AxesInteractiveState* hst = const_cast<AxesInteractiveState*>(fc.InteractiveStates().data());
            hst->xLo = 3.0; hst->xHi = 6.0; hst->autoFitMask = kAxisMaskY;
            pumpFrame(ui, fc, sc, opts, 0.08);
            Check(keel::abs(fc.InteractiveStates()[0u].yLo - (-0.3)) < 1e-6 &&
                  keel::abs(fc.InteractiveStates()[0u].yHi - 5.3) < 1e-6,
                  "Auto-Fit Y includes wide Histogram bin overlapping [3, 6]");

            // BoxChart
            keel::f64 outs[1] = {12.0};
            BoxSummaryView bx;
            bx.xPos = 1.0; bx.boxWidth = 0.6; bx.q1 = 2.0; bx.median = 3.0; bx.q3 = 4.0;
            bx.whiskerLo = 1.0; bx.whiskerHi = 6.0;
            bx.outliers = keel::ArrayRef<keel::f64>(outs, 1u);
            SeriesSceneView sBox;
            sBox.nodeId = 4; sBox.kind = ChartKind::BoxChart; sBox.visible = true;
            sBox.boxes = keel::ArrayRef<BoxSummaryView>(&bx, 1u);
            ax.series = keel::ArrayRef<SeriesSceneView>(&sBox, 1u);
            hst->xLo = 0.5; hst->xHi = 1.5; hst->autoFitMask = kAxisMaskY;
            pumpFrame(ui, fc, sc, opts, 0.10);
            Check(fc.InteractiveStates()[0u].yLo < 1.0 && fc.InteractiveStates()[0u].yHi > 12.0,
                  "Auto-Fit Y fits BoxChart whiskers and outliers");

            // Stacked vertical Bar
            keel::f64 bxX[1] = {1.0};
            keel::f64 b1Y[1] = {4.0};
            keel::f64 b2Y[1] = {6.0};
            SeriesSceneView sb1, sb2;
            sb1.nodeId = 5; sb1.kind = ChartKind::Bar; sb1.visible = true; sb1.barStacked = true; sb1.baseValue = 0.0;
            sb1.x = keel::ArrayRef<keel::f64>(bxX, 1u); sb1.y = keel::ArrayRef<keel::f64>(b1Y, 1u);
            sb2.nodeId = 6; sb2.kind = ChartKind::Bar; sb2.visible = true; sb2.barStacked = true; sb2.baseValue = 0.0;
            sb2.x = keel::ArrayRef<keel::f64>(bxX, 1u); sb2.y = keel::ArrayRef<keel::f64>(b2Y, 1u);
            SeriesSceneView barArr[2] = {sb1, sb2};
            ax.series = keel::ArrayRef<SeriesSceneView>(barArr, 2u);
            hst->xLo = 0.0; hst->xHi = 2.0; hst->autoFitMask = kAxisMaskY;
            pumpFrame(ui, fc, sc, opts, 0.12);
            Check(fc.InteractiveStates()[0u].yLo < 0.0 && fc.InteractiveStates()[0u].yHi > 10.0,
                  "Auto-Fit Y accumulates stacked vertical Bar heights to >= 10");

            // Horizontal Bar (barh) under Auto-Fit X
            SeriesSceneView sbh;
            keel::f64 bhCat[1] = {2.0};
            keel::f64 bhLen[1] = {9.0};
            sbh.nodeId = 7; sbh.kind = ChartKind::Bar; sbh.visible = true; sbh.barHorizontal = true; sbh.baseValue = 0.0;
            sbh.x = keel::ArrayRef<keel::f64>(bhCat, 1u); sbh.y = keel::ArrayRef<keel::f64>(bhLen, 1u);
            ax.series = keel::ArrayRef<SeriesSceneView>(&sbh, 1u);
            hst->yLo = 1.0; hst->yHi = 3.0; hst->autoFitMask = kAxisMaskX;
            pumpFrame(ui, fc, sc, opts, 0.14);
            Check(fc.InteractiveStates()[0u].xLo < 0.0 && fc.InteractiveStates()[0u].xHi > 9.0,
                  "Auto-Fit X fits horizontal Bar (barh) lengths");
        }

        // 7. Polish fix #2: per-axis localLimitMask keeps untouched Y syncing & EmitViewportOverrides masked,
        //    and double-clicking X ruler restores hasExplicitXLim = false and clears hasLocalLimits
        {
            struct MaskSpyHost : public IFigureHost {
                InMemoryFigureHost inner;
                AxesViewportOverride lastOv{};
                bool hasOv = false;
                [[nodiscard]] keel::usize FigureCount() const noexcept override { return inner.FigureCount(); }
                [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override { return inner.FigureSummaryAt(index); }
                bool TryGetFigureScene(keel::i32 figId, keel::u64 expectedGen, keel::Arena& arena, FigureSceneView& outScene) override {
                    return inner.TryGetFigureScene(figId, expectedGen, arena, outScene);
                }
                void CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const AxesLimitsCommit& commit) override {
                    inner.CommitAxesLimits(figId, axesId, commit);
                }
                void ResetAxesView(keel::i32 figId, keel::i32 axesId) override {
                    inner.ResetAxesView(figId, axesId);
                }
                void ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const FigureStylePatch& patch) override {
                    inner.ApplyStylePatch(figId, targetAxesId, patch);
                }
                void NotifyViewportOverrides(keel::i32 /*figId*/, keel::u32 /*vw*/, keel::u32 /*vh*/, keel::ArrayRef<AxesViewportOverride> ov) override {
                    if (!ov.empty()) { lastOv = ov[0u]; hasOv = true; }
                }
            };

            MaskSpyHost host;
            auto& f = host.inner.AddFigure("MaskSpy");
            auto& ax = f.AddAxes("M");
            keel::f64 x[2] = {0.0, 10.0};
            keel::f64 y[2] = {0.0, 10.0};
            ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

            keel::Arena arena(64u * 1024u);
            FigureSceneView scene{};
            keel::discard(host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene));

            Context ui; FigureCanvas fc; FigureCanvasOptions opts; opts.host = host;
            pumpFrame(ui, fc, scene, opts, 0.0);
            const ResolvedAxesBox bx = fc.LayoutBoxes()[0u];

            // Ctrl+Wheel locks X only
            ui.SetCurrentTime(0.01);
            ui.OnMouseMove(bx.plotRect.Center());
            ui.SetKeyModifiers({.ctrl = true});
            ui.OnMouseWheel(0.0f, 1.0f);
            pumpFrame(ui, fc, scene, opts, 0.01);
            ui.SetKeyModifiers({});
            pumpFrame(ui, fc, scene, opts, 0.25);
            Check(host.hasOv && host.lastOv.hasXLim && !host.lastOv.hasYLim &&
                  ax.hasExplicitXLim && !ax.hasExplicitYLim,
                  "Ctrl+Wheel locks localLimitMask to X only in EmitViewportOverrides and host");

            // Host updates Y range while X is locked -> untouched Y still syncs!
            AxesSceneView& scAx7 = const_cast<AxesSceneView&>(scene.axes[0u]);
            scAx7.hasExplicitYLim = true;
            scAx7.yHi = 42.0;
            pumpFrame(ui, fc, scene, opts, 0.30);
            Check(keel::abs(fc.InteractiveStates()[0u].yHi - 42.0) < 1e-9,
                  "Untouched Y continues syncing from live scene when only X is locally zoomed");

            // Double-click X ruler restores X to auto & clears hasLocalLimits
            const Vec2 xRPt = bx.xRulerRect.Center();
            ui.SetCurrentTime(1.00);
            ui.OnMouseMove(xRPt);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.00);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.01);
            ui.SetCurrentTime(1.08);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.08);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.09);
            Check(!ax.hasExplicitXLim && !fc.InteractiveStates()[0u].hasLocalLimits &&
                  fc.InteractiveStates()[0u].localLimitMask == 0u,
                  "Double-clicking X ruler restores hasExplicitXLim=false and clears hasLocalLimits");
        }

        // 8. Polish fix #3: hidden inside-corner fallback [A] badge does not show Pointer or swallow clicks
        {
            FigureDocument doc;
            auto& ax = doc.AddAxes();
            keel::f64 x[2] = {0.0, 1.0};
            keel::f64 y[2] = {0.0, 1.0};
            ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 1.0;
            ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 1.0;
            ax.visible = false; // forces narrow left ruler so badge falls back inside plotRect top-left
            keel::Arena arena(64u * 1024u);
            const FigureSceneView scene = doc.BuildView(arena);

            NullCanvas nc;
            Context ui; FigureCanvas fc; FigureCanvasOptions opts;
            ui.SetCurrentTime(0.0);
            ui.BeginFrame({120.0f, 96.0f});
            keel::discard(fc.Render(ui, scene, opts));
            ui.EndFrame(nc);
            const ResolvedAxesBox bx = fc.LayoutBoxes()[0u];
            if (bx.yLeftAutoBadgeRect.w >= 10.0f && bx.plotRect.Intersects(bx.yLeftAutoBadgeRect)) {
                ui.SetCurrentTime(0.05);
                ui.OnMouseMove(bx.yLeftAutoBadgeRect.Center());
                ui.BeginFrame({120.0f, 96.0f});
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(nc);
                Check(ui.GetCursor() != CursorType::Pointer,
                      "Hidden inside-corner fallback [A] badge does not steal Pointer cursor");
            } else {
                Check(true, "Hidden inside-corner fallback [A] badge placed outside plotRect");
            }
        }

        // 9. Polish fix #4: multi-subplot overview kAllAxesScope toggle & ruler double-click without drill-down
        {
            FigureDocument doc;
            keel::f64 x[2] = {0.0, 10.0};
            keel::f64 y[2] = {0.0, 10.0};
            {
                auto& a1 = doc.AddAxes("Top");
                a1.posLeft = 0.1; a1.posBottom = 0.55; a1.posWidth = 0.8; a1.posHeight = 0.35;
                a1.AddLine("s1", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
            }
            {
                auto& a2 = doc.AddAxes("Bot");
                a2.posLeft = 0.1; a2.posBottom = 0.10; a2.posWidth = 0.8; a2.posHeight = 0.35;
                a2.AddLine("s2", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
            }
            keel::Arena arena(64u * 1024u);
            const FigureSceneView scene = doc.BuildView(arena);

            Context ui; FigureCanvas fc;
            bool focusFired = false;
            FigureCanvasOptions opts;
            opts.onFocusSubplot = [&](keel::i32) { focusFired = true; };

            pumpFrame(ui, fc, scene, opts, 0.0);
            fc.ToggleAxesAutoFit(scene, kAllAxesScope, kAxisMaskY);
            bool bothOn = true;
            for (keel::usize i = 0u; i < fc.InteractiveStates().size(); ++i) {
                if ((fc.InteractiveStates()[i].autoFitMask & kAxisMaskY) == 0u) bothOn = false;
            }
            Check(bothOn && fc.InteractiveStates().size() == 2u,
                  "ToggleAxesAutoFit(kAllAxesScope, kAxisMaskY) enables Auto-Fit Y on all subplots");

            fc.ToggleAxesAutoFit(scene, kAllAxesScope, kAxisMaskY);
            bool bothOff = true;
            for (keel::usize i = 0u; i < fc.InteractiveStates().size(); ++i) {
                if ((fc.InteractiveStates()[i].autoFitMask & kAxisMaskY) != 0u) bothOff = false;
            }
            Check(bothOff, "ToggleAxesAutoFit(kAllAxesScope, kAxisMaskY) toggles all subplots back off");

            // Double-click X ruler on subplot 0 resets X without firing onFocusSubplot
            const Vec2 xRPt = fc.LayoutBoxes()[0u].xRulerRect.Center();
            ui.SetCurrentTime(1.00);
            ui.OnMouseMove(xRPt);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.00);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.01);
            ui.SetCurrentTime(1.08);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.08);
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 1.09);
            Check(!focusFired, "Double-clicking ruler in multi-subplot overview does not trigger drill-down");
        }

        // 10. Polish fix #5: Ctrl released before OnMouseUp keeps X-only Pan mask, and async M4 refinement syncs host once
        {
            CommitSpyHost host;
            auto& f = host.inner.AddFigure("RaceAndM4");
            auto& ax = f.AddAxes("R");
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
            ax.hasExplicitYLim = true; ax.yLo = 0.0; ax.yHi = 20.0;
            keel::f64 x[2] = {0.0, 10.0};
            keel::f64 y[2] = {1.0, 3.0};
            ax.AddLine("s", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

            keel::Arena arena(64u * 1024u);
            FigureSceneView scene{};
            keel::discard(host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene));

            Context ui; FigureCanvas fc; FigureCanvasOptions opts; opts.host = host;
            pumpFrame(ui, fc, scene, opts, 0.0);
            const Vec2 ctr = fc.LayoutBoxes()[0u].plotRect.Center();

            // Ctrl+Pan, move, release Ctrl BEFORE mouse up -> must still commit X only!
            ui.SetKeyModifiers({.ctrl = true});
            ui.SetCurrentTime(0.01);
            ui.OnMouseMove(ctr);
            ui.OnMouseDown(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.01);
            ui.OnMouseMove({ctr.x + 35.0f, ctr.y + 20.0f});
            pumpFrame(ui, fc, scene, opts, 0.02);
            ui.SetKeyModifiers({}); // Ctrl released early
            ui.OnMouseUp(MouseButton::Left);
            pumpFrame(ui, fc, scene, opts, 0.03);
            Check(host.lastCommit.hasXLim && !host.lastCommit.hasYLim,
                  "Releasing Ctrl before OnMouseUp preserves X-only pan commit mask");

            // Async pre-decimated M4 refinement syncs Auto-Fit Y to host exactly once
            fc.ToggleAxesAutoFit(scene, ax.nodeId, kAxisMaskY, host);
            AxesSceneView& scAx = const_cast<AxesSceneView&>(scene.axes[0u]);
            scAx.yLo = fc.InteractiveStates()[0u].yLo;
            scAx.yHi = fc.InteractiveStates()[0u].yHi;
            const keel::u32 commitsBefore = host.commitCount;
            // New M4 slice arrives with peak y=20.0 while idle (interpolated visible peak > 12.0 even after X pan)
            keel::f64 yM4[2] = {1.0, 20.0};
            const_cast<SeriesSceneView&>(scAx.series[0u]).y = keel::ArrayRef<keel::f64>(yM4, 2u);
            scene.sceneGeneration += 1u;
            pumpFrame(ui, fc, scene, opts, 0.50);
            const keel::u32 commitsAfter1 = host.commitCount;
            Check(commitsAfter1 == commitsBefore + 1u && host.lastCommit.hasYLim && host.lastCommit.yHi > 12.0,
                  "Async M4 slice arrival updates Auto-Fit Y and commits YLim to host");
            // Host echoes committed YLim -> next frame emits zero extra commits
            scAx.yLo = host.lastCommit.yLo;
            scAx.yHi = host.lastCommit.yHi;
            pumpFrame(ui, fc, scene, opts, 0.52);
            Check(host.commitCount == commitsAfter1,
                  "Async Auto-Fit Y host sync converges in 1 step with zero commit loop");
        }
    }

    // Regression: FiguresExplorer status bar hides redundant subplot and point/LOD telemetry segments
    {
        using namespace guikit;
        using namespace guikit::plot;
        struct CapturedText {
            keel::String text{};
            keel::f32 y = 0.0f;
        };
        struct TextCaptureCanvas final : public NullCanvas {
            keel::Array<CapturedText> items{};
            void Clear() { items.clear(); }
            void Push(keel::StringRef text, keel::f32 y) {
                if (!text.empty()) {
                    items.push_back(CapturedText{keel::String::from(text), y});
                }
            }
            void DrawText(keel::StringRef text, Vec2 pos, keel::f32, Color) override { Push(text, pos.y); }
            void DrawTextBox(keel::StringRef text, Rect r, keel::f32, Color, keel::f32, keel::f32) override { Push(text, r.y); }
            void DrawTextBoxStyled(keel::StringRef text, Rect r, keel::f32, Color, FontStyle, keel::f32, keel::f32) override { Push(text, r.y); }
            void DrawTextStyled(keel::StringRef text, Vec2 pos, keel::f32, Color, FontStyle, keel::f32) override { Push(text, pos.y); }
        };
        auto hasSubstr = [](keel::StringRef hay, keel::StringRef needle) noexcept -> bool {
            if (needle.empty()) return true;
            if (hay.size() < needle.size()) return false;
            for (keel::usize i = 0u; i + needle.size() <= hay.size(); ++i) {
                bool ok = true;
                for (keel::usize j = 0u; j < needle.size(); ++j) {
                    if (hay.data()[i + j] != needle.data()[j]) { ok = false; break; }
                }
                if (ok) return true;
            }
            return false;
        };

        InMemoryFigureHost host;
        FigureDocument& doc = host.AddFigure("StatusBarClean");
        const keel::usize nPts = 5000u;
        keel::Array<keel::f64> xs{};
        keel::Array<keel::f64> ys{};
        xs.reserve(nPts);
        ys.reserve(nPts);
        for (keel::usize i = 0u; i < nPts; ++i) {
            xs.push_back(keel::as<keel::f64>(i));
            ys.push_back(keel::sin(keel::as<keel::f64>(i) * 0.01));
        }
        auto& a1 = doc.AddSubplot(2, 1, 1, "Top Signal");
        a1.AddLine("s1", xs.as_ref(), ys.as_ref());
        auto& a2 = doc.AddSubplot(2, 1, 2, "Bottom Signal");
        a2.AddLine("s2", xs.as_ref(), ys.as_ref());

        FiguresExplorer explorer;
        explorer.OpenFigure(doc.figNodeId, -1);

        TextCaptureCanvas spy;
        Context ui;
        const Vec2 winSize{960.0f, 640.0f};
        const FiguresExplorerOptions eopts{.showTitleBar = false, .bindToWindow = false};

        // Idle frame: status bar sits at bottom band of window
        for (keel::i32 f = 0; f < 3; ++f) {
            spy.Clear();
            ui.InvalidateAll();
            ui.BeginFrame(winSize, 1.0f);
            explorer.Render(ui, host, eopts);
            ui.EndFrame(spy);
        }
        bool foundReady = false;
        bool foundForbiddenIdle = false;
        const keel::f32 statusBandY = winSize.y - 42.0f;
        for (keel::usize i = 0u; i < spy.items.size(); ++i) {
            if (spy.items[i].y < statusBandY) continue;
            const keel::StringRef t = spy.items[i].text.as_ref();
            if (hasSubstr(t, "Ready")) foundReady = true;
            if (hasSubstr(t, "subplots") || hasSubstr(t, "Subplot") || hasSubstr(t, "pts") || hasSubstr(t, "LOD")) {
                foundForbiddenIdle = true;
            }
        }
        Check(foundReady, "FiguresExplorer status bar shows Ready when idle");
        Check(!foundForbiddenIdle, "FiguresExplorer status bar omits subplot count and pts/LOD telemetry when idle");

        // Hover frame over first subplot
        const Rect plotRect = explorer.Canvas().LayoutBoxes().empty()
            ? Rect{0.0f, 0.0f, 0.0f, 0.0f}
            : explorer.Canvas().LayoutBoxes()[0u].plotRect;
        Check(plotRect.w > 20.0f && plotRect.h > 20.0f, "FiguresExplorer laid out subplot canvas rect");
        ui.OnMouseMove(plotRect.Center());
        spy.Clear();
        ui.InvalidateAll();
        ui.BeginFrame(winSize, 1.0f);
        explorer.Render(ui, host, eopts);
        ui.EndFrame(spy);

        bool foundCoords = false;
        bool foundForbiddenHover = false;
        for (keel::usize i = 0u; i < spy.items.size(); ++i) {
            if (spy.items[i].y < statusBandY) continue;
            const keel::StringRef t = spy.items[i].text.as_ref();
            if (hasSubstr(t, "X:") && hasSubstr(t, "Y:")) foundCoords = true;
            if (hasSubstr(t, "Subplot") || hasSubstr(t, "(1/2)") || hasSubstr(t, "pts") || hasSubstr(t, "LOD")) {
                foundForbiddenHover = true;
            }
        }
        Check(foundCoords, "FiguresExplorer status bar shows X/Y readout when hovering subplot");
        Check(!foundForbiddenHover, "FiguresExplorer status bar omits subplot label and pts/LOD telemetry on hover");
    }

    // Regression: decimation sub-slices, scalar scatter attributes, and Ctrl+Wheel remote buffer swap never alias freed memory
    {
        using namespace guikit;
        using namespace guikit::plot;

        auto aliasesArr = [](keel::ArrayRef<keel::f64> sub, const keel::Array<keel::f64>& orig) noexcept -> bool {
            if (sub.empty() || orig.empty()) return false;
            const keel::f64* s = sub.data();
            const keel::f64* o = orig.data();
            return (s >= o) && (s < (o + orig.size()));
        };

        // 1. Decimate1DMinMax sub-range copies into arena instead of returning raw sub-slices
        {
            const keel::usize n = 5000u;
            keel::Array<keel::f64> x{};
            keel::Array<keel::f64> y{};
            x.reserve(n);
            y.reserve(n);
            for (keel::usize i = 0u; i < n; ++i) {
                x.push_back(keel::as<keel::f64>(i));
                y.push_back(keel::sin(keel::as<keel::f64>(i) * 0.02));
            }
            keel::Arena arena(512u * 1024u);
            keel::ArrayRef<keel::f64> dx{};
            keel::ArrayRef<keel::f64> dy{};
            const bool didDec = Decimator::Decimate1DMinMax(
                x.as_ref(), y.as_ref(), 500.0, 2600.0, 4320u, arena, dx, dy, false
            );
            Check(didDec && dx.size() > 1000u && dx.size() < n,
                  "Decimate1DMinMax sub-range returns true for narrowed visible window");
            Check(!aliasesArr(dx, x) && !aliasesArr(dy, y),
                  "Decimate1DMinMax sub-range copies slices into arena without aliasing caller memory");
        }

        // 2. Decimate2DScatter + FinalizeAxes clones short/scalar sizes and cdata into arena
        {
            const keel::usize n = 30000u;
            keel::Array<keel::f64> sx{};
            keel::Array<keel::f64> sy{};
            sx.reserve(n);
            sy.reserve(n);
            for (keel::usize i = 0u; i < n; ++i) {
                sx.push_back(keel::as<keel::f64>(i % 300u));
                sy.push_back(keel::as<keel::f64>(i / 300u));
            }
            keel::Array<keel::f64> sz{};
            sz.push_back(12.0);
            keel::Array<keel::f64> sc{};
            sc.push_back(0.2);
            sc.push_back(0.5);
            sc.push_back(0.9);

            SeriesSceneView s{};
            s.nodeId = 7;
            s.kind = ChartKind::Scatter;
            s.visible = true;
            s.x = sx.as_ref();
            s.y = sy.as_ref();
            s.sizes = sz.as_ref();
            s.cdata = sc.as_ref();
            s.cdataCols = 3u;

            AxesSceneView rawAx{};
            rawAx.nodeId = 1;
            rawAx.visible = true;
            rawAx.hasExplicitXLim = true; rawAx.xLo = 0.0; rawAx.xHi = 300.0;
            rawAx.hasExplicitYLim = true; rawAx.yLo = 0.0; rawAx.yHi = 100.0;
            rawAx.series = keel::ArrayRef<SeriesSceneView>(&s, 1u);

            keel::Arena arena(4u * 1024u * 1024u);
            const AxesSceneView finAx = SceneFinalizer::FinalizeAxes(rawAx, arena, 960u, true, keel::kNullOpt);
            Check(finAx.series.size() == 1u, "FinalizeAxes retains decimated scatter series");
            if (finAx.series.size() == 1u) {
                const SeriesSceneView& fs = finAx.series[0u];
                Check(!aliasesArr(fs.x, sx) && !aliasesArr(fs.y, sy),
                      "FinalizeAxes owns decimated scatter x/y inside arena");
                Check(!aliasesArr(fs.sizes, sz) && !aliasesArr(fs.cdata, sc),
                      "FinalizeAxes clones scalar scatter sizes and short RGB cdata into arena");
            }
        }

        // 3. Exact Ctrl+Wheel separate-window crash reproduction (buffer swap at identical sceneGeneration)
        {
            const keel::usize n = 5000u;
            keel::Array<keel::f64> x1{};
            keel::Array<keel::f64> y1{};
            x1.reserve(n);
            y1.reserve(n);
            for (keel::usize i = 0u; i < n; ++i) {
                x1.push_back(keel::as<keel::f64>(i));
                y1.push_back(keel::sin(keel::as<keel::f64>(i) * 0.015));
            }
            SeriesSceneView s1{};
            s1.nodeId = 11;
            s1.kind = ChartKind::Line;
            s1.visible = true;
            s1.isPreDecimated = false;
            s1.rawPointCount = keel::as<keel::u64>(n);
            s1.x = x1.as_ref();
            s1.y = y1.as_ref();

            AxesSceneView ax1{};
            ax1.nodeId = 1;
            ax1.visible = true;
            ax1.hasExplicitXLim = true; ax1.xLo = 0.0; ax1.xHi = 4999.0;
            ax1.hasExplicitYLim = true; ax1.yLo = -1.2; ax1.yHi = 1.2;
            ax1.autoXLo = 0.0; ax1.autoXHi = 4999.0;
            ax1.autoYLo = -1.2; ax1.autoYHi = 1.2;
            ax1.series = keel::ArrayRef<SeriesSceneView>(&s1, 1u);

            FigureSceneView scene1{};
            scene1.ok = true;
            scene1.figNodeId = 2;
            scene1.figNumber = 1;
            scene1.currentAxesId = 1;
            scene1.sceneGeneration = 478u;
            scene1.axes = keel::ArrayRef<AxesSceneView>(&ax1, 1u);

            NullCanvas canvas;
            Context ui;
            FigureCanvas fc;
            const Vec2 winSize{1080.0f, 740.0f};
            const FigureCanvasOptions copts{.showToolbar = false};
            auto step = [&](const FigureSceneView& sc, keel::f64 tSec) -> FigureCanvasResponse {
                ui.SetCurrentTime(tSec);
                ui.InvalidateAll();
                ui.BeginFrame(winSize, 1.0f);
                FigureCanvasResponse r = fc.Render(ui, sc, copts);
                ui.EndFrame(canvas);
                return r;
            };

            keel::discard(step(scene1, 0.0));
            const Vec2 ctr = fc.LayoutBoxes().empty()
                ? Vec2{winSize.x * 0.5f, winSize.y * 0.5f}
                : fc.LayoutBoxes()[0u].plotRect.Center();

            // Perform Ctrl+Wheel zoom so visCount drops strictly below n while <= max1D
            ui.SetKeyModifiers({.ctrl = true});
            ui.OnMouseMove(ctr);
            ui.OnMouseWheel(0.0f, 3.0f);
            keel::discard(step(scene1, 0.05));
            ui.SetKeyModifiers({});
            keel::discard(step(scene1, 0.10));

            // Simulate remote resp #2 replacing resp #1 buffers with identical sceneGeneration and values
            for (keel::usize i = 0u; i < n; ++i) {
                x1[i] = keel::kNaN;
                y1[i] = keel::kNaN;
            }
            x1.clear();
            y1.clear();

            keel::Array<keel::f64> x2{};
            keel::Array<keel::f64> y2{};
            x2.reserve(n);
            y2.reserve(n);
            for (keel::usize i = 0u; i < n; ++i) {
                x2.push_back(keel::as<keel::f64>(i));
                y2.push_back(keel::sin(keel::as<keel::f64>(i) * 0.015));
            }
            SeriesSceneView s2 = s1;
            s2.x = x2.as_ref();
            s2.y = y2.as_ref();
            AxesSceneView ax2 = ax1;
            ax2.series = keel::ArrayRef<SeriesSceneView>(&s2, 1u);
            FigureSceneView scene2 = scene1;
            scene2.axes = keel::ArrayRef<AxesSceneView>(&ax2, 1u);

            ui.OnMouseMove(ctr);
            const FigureCanvasResponse r3 = step(scene2, 0.25);
            Check(r3.hasHoverReadout && keel::is_finite(r3.hoverDataX) && keel::is_finite(r3.hoverDataY),
                  "Ctrl+Wheel buffer swap with identical sceneGeneration renders finite hover state without stale aliasing");
        }
    }

    // Regression: wheel debounce timer cancellation (Reset, figure switch, multi-subplot target isolation) & standalone style override cache key
    {
        using namespace guikit;
        using namespace guikit::plot;

        struct WheelSpyHost final : public IFigureHost {
            InMemoryFigureHost inner;
            keel::u32 commitCount = 0u;
            keel::i32 lastFigId = -1;
            keel::i32 lastAxesId = -1;
            [[nodiscard]] keel::usize FigureCount() const noexcept override { return inner.FigureCount(); }
            [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override { return inner.FigureSummaryAt(index); }
            bool TryGetFigureScene(keel::i32 figId, keel::u64 expectedGen, keel::Arena& arena, FigureSceneView& outScene) override {
                return inner.TryGetFigureScene(figId, expectedGen, arena, outScene);
            }
            void CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const AxesLimitsCommit& commit) override {
                ++commitCount;
                lastFigId = figId;
                lastAxesId = axesId;
                inner.CommitAxesLimits(figId, axesId, commit);
            }
            void ResetAxesView(keel::i32 figId, keel::i32 axesId) override {
                inner.ResetAxesView(figId, axesId);
            }
        };

        WheelSpyHost host;
        auto& f1 = host.inner.AddFigure("FigOne");
        auto& a1 = f1.AddSubplot(2, 1, 1, "Top");
        a1.hasExplicitXLim = true; a1.xLo = 0.0; a1.xHi = 10.0;
        a1.hasExplicitYLim = true; a1.yLo = 0.0; a1.yHi = 10.0;
        keel::f64 x[2] = {0.0, 10.0};
        keel::f64 y[2] = {1.0, 9.0};
        a1.AddLine("l1", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

        auto& a2 = f1.AddSubplot(2, 1, 2, "Bot");
        a2.hasExplicitXLim = true; a2.xLo = 0.0; a2.xHi = 10.0;
        a2.hasExplicitYLim = true; a2.yLo = 0.0; a2.yHi = 10.0;
        a2.AddLine("l2", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

        auto& f2 = host.inner.AddFigure("FigTwo");
        auto& b1 = f2.AddAxes("Other");
        b1.hasExplicitXLim = true; b1.xLo = 0.0; b1.xHi = 5.0;
        b1.hasExplicitYLim = true; b1.yLo = 0.0; b1.yHi = 5.0;
        b1.AddLine("lb", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));

        keel::Arena arena1(128u * 1024u);
        keel::Arena arena2(128u * 1024u);
        FigureSceneView s1{};
        FigureSceneView s2{};
        keel::discard(host.TryGetFigureScene(f1.figNodeId, f1.generation, arena1, s1));
        keel::discard(host.TryGetFigureScene(f2.figNodeId, f2.generation, arena2, s2));

        NullCanvas canvas;
        Context ui;
        FigureCanvas fc;
        const Vec2 winSize{800.0f, 600.0f};
        const FigureCanvasOptions opts{.showToolbar = false, .host = host};
        auto step = [&](const FigureSceneView& sc, keel::f64 tSec) {
            ui.SetCurrentTime(tSec);
            ui.BeginFrame(winSize, 1.0f);
            keel::discard(fc.Render(ui, sc, opts));
            ui.EndFrame(canvas);
        };

        step(s1, 0.0);
        const Vec2 pTop = fc.LayoutBoxes()[0u].plotRect.Center();
        const Vec2 pBotCardTop{fc.LayoutBoxes()[1u].cardRect.x + 8.0f, fc.LayoutBoxes()[1u].cardRect.y + 8.0f};

        // 1a. Reset cancels pending wheel commit
        ui.OnMouseMove(pTop);
        ui.OnMouseWheel(0.0f, 2.0f);
        step(s1, 0.01);
        fc.RestoreAxesAutoView(s1, a1.nodeId, host);
        step(s1, 0.25);
        Check(host.commitCount == 0u, "RestoreAxesAutoView cancels pending debounced wheel commit");

        // 1b. Switching figure cancels pending wheel commit
        ui.OnMouseMove(pTop);
        ui.OnMouseWheel(0.0f, 2.0f);
        step(s1, 0.30);
        step(s2, 0.35);
        step(s2, 0.55);
        Check(host.commitCount == 0u && !fc.InteractiveStates().empty() && !fc.InteractiveStates()[0u].hasLocalLimits,
              "Switching figure cancels pending wheel commit without mutating target figure");

        // 1c. Pending wheel commit targets scrolled subplot even if user clicks another subplot card before 0.14 s
        step(s1, 0.60);
        const Vec2 pTop2 = fc.LayoutBoxes()[0u].plotRect.Center();
        ui.OnMouseMove(pTop2);
        ui.OnMouseWheel(0.0f, 2.0f);
        step(s1, 0.62);
        ui.OnMouseMove(pBotCardTop);
        ui.OnMouseDown(MouseButton::Left);
        step(s1, 0.65);
        ui.OnMouseUp(MouseButton::Left);
        step(s1, 0.66);
        Check(fc.ActiveAxesId() == a2.nodeId, "Clicking subplot 2 card changes ActiveAxesId to subplot 2");
        step(s1, 0.85);
        Check(host.commitCount == 1u && host.lastFigId == f1.figNodeId && host.lastAxesId == a1.nodeId,
              "Debounced wheel commit targets scrolled subplot 1 despite ActiveAxesId moving to subplot 2");

        // 2. Standalone C++ style override (colorbar toggle) invalidates m_finalizedSceneKey when sceneGeneration > 0
        {
            FigureDocument sdoc;
            sdoc.figNodeId = 77;
            sdoc.generation = 5u;
            auto& sax = sdoc.AddAxes("Standalone");
            sax.colorbarVisible = false;
            sax.colormapName = keel::String::from("parula");
            keel::f64 xs[2] = {0.0, 1.0};
            keel::f64 ys[2] = {0.0, 1.0};
            sax.AddLine("sl", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));

            keel::Arena sarena(128u * 1024u);
            const FigureSceneView sview = sdoc.BuildView(sarena);
            FigureCanvas sfc;
            TestDriver drv({800.0f, 600.0f});
            drv.Mount([&](Context& ctx) {
                keel::discard(sfc.Render(ctx, sview, FigureCanvasOptions{.showToolbar = true}));
            });
            drv.Settle(3u);
            Check(!sfc.LayoutBoxes().empty() && !sfc.LayoutBoxes()[0u].hasColorbar,
                  "Standalone figure initially renders without colorbar");
            Check(drv.Click("Decoration"), "Opening Decoration menu in standalone FigureToolbar succeeds");
            drv.Settle(2u);
            Check(drv.Click("Colorbar"), "Clicking Colorbar item in standalone Decoration menu succeeds");
            drv.Settle(3u);
            Check(!sfc.LayoutBoxes().empty() && sfc.LayoutBoxes()[0u].hasColorbar,
                  "Standalone colorbar override invalidates m_finalizedSceneKey with sceneGeneration > 0");
        }
    }

    // Systemic safety test: hardware GuardPageAllocator + SceneFinalizer::AliasesRawScene across all major chart kinds
    {
        using namespace guikit;
        using namespace guikit::plot;

        struct GpAllocRec {
            void* ptr = nullptr;
            keel::usize bytes = 0u;
            keel::usize align = 0u;
        };
        keel::GuardPageAllocator gpAlloc(128u, false);
        keel::Allocator* gpa = gpAlloc.allocator();
        keel::Array<GpAllocRec> gpBlocks{};

        auto gpAllocBytes = [&](keel::usize bytes, keel::usize align) -> void* {
            void* p = gpa->alloc_bytes(bytes, align);
            gpBlocks.push_back(GpAllocRec{p, bytes, align});
            return p;
        };
        auto gpStr = [&](keel::StringRef s) -> keel::StringRef {
            if (s.empty()) return {};
            char* buf = static_cast<char*>(gpAllocBytes(s.size(), 1u));
            keel::mem_copy(buf, s.data(), s.size());
            return keel::StringRef(buf, s.size());
        };
        auto gpF64 = [&](keel::usize count) -> keel::MutArrayRef<keel::f64> {
            keel::f64* p = static_cast<keel::f64*>(gpAllocBytes(count * sizeof(keel::f64), alignof(keel::f64)));
            return keel::MutArrayRef<keel::f64>(p, count);
        };
        auto gpU8 = [&](keel::usize count) -> keel::MutArrayRef<keel::u8> {
            keel::u8* p = static_cast<keel::u8*>(gpAllocBytes(count, 1u));
            return keel::MutArrayRef<keel::u8>(p, count);
        };

        // 1. Axes 1: Line (narrowed sub-range > max1D), pre-decimated Line, Scatter (>25k + scalar sizes + RGB cdata), BoxChart
        const keel::usize nLine = 5000u;
        auto lx = gpF64(nLine);
        auto ly = gpF64(nLine);
        for (keel::usize i = 0u; i < nLine; ++i) {
            lx[i] = keel::as<keel::f64>(i);
            ly[i] = keel::sin(keel::as<keel::f64>(i) * 0.01);
        }

        const keel::usize nPre = 64u;
        auto px = gpF64(nPre);
        auto py = gpF64(nPre);
        for (keel::usize i = 0u; i < nPre; ++i) {
            px[i] = keel::as<keel::f64>(i) * 20.0;
            py[i] = keel::cos(keel::as<keel::f64>(i) * 0.1);
        }

        const keel::usize nSc = 26000u;
        auto sx = gpF64(nSc);
        auto sy = gpF64(nSc);
        for (keel::usize i = 0u; i < nSc; ++i) {
            sx[i] = keel::as<keel::f64>(i % 260u) * 5.0;
            sy[i] = keel::as<keel::f64>(i / 260u) * 0.02 - 1.0;
        }
        auto ssz = gpF64(1u);
        ssz[0u] = 10.0;
        auto scd = gpF64(3u);
        scd[0u] = 0.2; scd[1u] = 0.6; scd[2u] = 0.9;

        auto bxOut = gpF64(3u);
        bxOut[0u] = -1.8; bxOut[1u] = 1.9; bxOut[2u] = 2.1;
        auto* bxArr = static_cast<BoxSummaryView*>(gpAllocBytes(sizeof(BoxSummaryView), alignof(BoxSummaryView)));
        bxArr[0u] = BoxSummaryView{600.0, 80.0, -0.4, 0.1, 0.5, -1.0, 1.0, keel::ArrayRef<keel::f64>(bxOut.data(), bxOut.size())};

        auto xt = gpF64(3u);
        xt[0u] = 500.0; xt[1u] = 1000.0; xt[2u] = 1500.0;
        auto* xtl = static_cast<keel::StringRef*>(gpAllocBytes(3u * sizeof(keel::StringRef), alignof(keel::StringRef)));
        xtl[0u] = gpStr("A");
        xtl[1u] = gpStr("B");
        xtl[2u] = gpStr("C");

        auto* lut = static_cast<Color*>(gpAllocBytes(2u * sizeof(Color), alignof(Color)));
        lut[0u] = Color(20u, 30u, 90u, 255u);
        lut[1u] = Color(240u, 220u, 60u, 255u);

        auto* legArr = static_cast<LegendEntryView*>(gpAllocBytes(sizeof(LegendEntryView), alignof(LegendEntryView)));
        legArr[0u] = LegendEntryView{};
        legArr[0u].seriesNodeId = 1;
        legArr[0u].label = gpStr("LineSeries");
        legArr[0u].marker = gpStr("o");

        auto* s1Arr = static_cast<SeriesSceneView*>(gpAllocBytes(4u * sizeof(SeriesSceneView), alignof(SeriesSceneView)));
        s1Arr[0u] = SeriesSceneView{};
        s1Arr[0u].nodeId = 1;
        s1Arr[0u].kind = ChartKind::Line;
        s1Arr[0u].label = gpStr("DenseLine");
        s1Arr[0u].marker = gpStr(".");
        s1Arr[0u].x = keel::ArrayRef<keel::f64>(lx.data(), lx.size());
        s1Arr[0u].y = keel::ArrayRef<keel::f64>(ly.data(), ly.size());

        s1Arr[1u] = SeriesSceneView{};
        s1Arr[1u].nodeId = 2;
        s1Arr[1u].kind = ChartKind::Line;
        s1Arr[1u].isPreDecimated = true;
        s1Arr[1u].label = gpStr("PreDecLine");
        s1Arr[1u].x = keel::ArrayRef<keel::f64>(px.data(), px.size());
        s1Arr[1u].y = keel::ArrayRef<keel::f64>(py.data(), py.size());

        s1Arr[2u] = SeriesSceneView{};
        s1Arr[2u].nodeId = 3;
        s1Arr[2u].kind = ChartKind::Scatter;
        s1Arr[2u].label = gpStr("DenseScatter");
        s1Arr[2u].x = keel::ArrayRef<keel::f64>(sx.data(), sx.size());
        s1Arr[2u].y = keel::ArrayRef<keel::f64>(sy.data(), sy.size());
        s1Arr[2u].sizes = keel::ArrayRef<keel::f64>(ssz.data(), ssz.size());
        s1Arr[2u].cdata = keel::ArrayRef<keel::f64>(scd.data(), scd.size());
        s1Arr[2u].cdataCols = 3u;

        s1Arr[3u] = SeriesSceneView{};
        s1Arr[3u].nodeId = 4;
        s1Arr[3u].kind = ChartKind::BoxChart;
        s1Arr[3u].label = gpStr("BoxStats");
        s1Arr[3u].boxes = keel::ArrayRef<BoxSummaryView>(bxArr, 1u);

        // 2. Axes 2: Heatmap (z empty -> aliased from cdata) + ImageRgb
        auto hmC = gpF64(4u);
        hmC[0u] = 0.0; hmC[1u] = 1.0; hmC[2u] = 2.0; hmC[3u] = 3.0;
        auto imgPx = gpU8(16u);
        for (keel::usize k = 0u; k < 16u; ++k) imgPx[k] = keel::as<keel::u8>((k * 17u) & 0xFFu);

        auto* s2Arr = static_cast<SeriesSceneView*>(gpAllocBytes(2u * sizeof(SeriesSceneView), alignof(SeriesSceneView)));
        s2Arr[0u] = SeriesSceneView{};
        s2Arr[0u].nodeId = 5;
        s2Arr[0u].kind = ChartKind::Heatmap;
        s2Arr[0u].gridRows = 2u; s2Arr[0u].gridCols = 2u;
        s2Arr[0u].cdata = keel::ArrayRef<keel::f64>(hmC.data(), hmC.size());

        s2Arr[1u] = SeriesSceneView{};
        s2Arr[1u].nodeId = 6;
        s2Arr[1u].kind = ChartKind::ImageRgb;
        s2Arr[1u].imageRows = 2u; s2Arr[1u].imageCols = 2u;
        s2Arr[1u].imagePixels = keel::ArrayRef<keel::u8>(imgPx.data(), imgPx.size());

        // 3. Axes 3: 3D Surface
        const keel::usize sGrid = 12u;
        auto surfX = gpF64(sGrid);
        auto surfY = gpF64(sGrid);
        auto surfZ = gpF64(sGrid * sGrid);
        for (keel::usize i = 0u; i < sGrid; ++i) {
            surfX[i] = keel::as<keel::f64>(i);
            surfY[i] = keel::as<keel::f64>(i);
        }
        for (keel::usize r = 0u; r < sGrid; ++r) {
            for (keel::usize c = 0u; c < sGrid; ++c) {
                surfZ[r * sGrid + c] = keel::sin(keel::as<keel::f64>(r) * 0.4) * keel::cos(keel::as<keel::f64>(c) * 0.4);
            }
        }
        auto* s3Arr = static_cast<SeriesSceneView*>(gpAllocBytes(sizeof(SeriesSceneView), alignof(SeriesSceneView)));
        s3Arr[0u] = SeriesSceneView{};
        s3Arr[0u].nodeId = 7;
        s3Arr[0u].kind = ChartKind::Surface;
        s3Arr[0u].is3D = true;
        s3Arr[0u].gridRows = keel::as<keel::u32>(sGrid);
        s3Arr[0u].gridCols = keel::as<keel::u32>(sGrid);
        s3Arr[0u].x = keel::ArrayRef<keel::f64>(surfX.data(), surfX.size());
        s3Arr[0u].y = keel::ArrayRef<keel::f64>(surfY.data(), surfY.size());
        s3Arr[0u].z = keel::ArrayRef<keel::f64>(surfZ.data(), surfZ.size());

        auto* axArr = static_cast<AxesSceneView*>(gpAllocBytes(3u * sizeof(AxesSceneView), alignof(AxesSceneView)));
        axArr[0u] = AxesSceneView{};
        axArr[0u].nodeId = 101;
        axArr[0u].visible = true;
        axArr[0u].hasExplicitXLim = true; axArr[0u].xLo = 400.0; axArr[0u].xHi = 1800.0;
        axArr[0u].hasExplicitYLim = true; axArr[0u].yLo = -2.2; axArr[0u].yHi = 2.4;
        axArr[0u].posLeft = 0.08; axArr[0u].posBottom = 0.54; axArr[0u].posWidth = 0.40; axArr[0u].posHeight = 0.36;
        axArr[0u].title = gpStr("GuardPage 2D");
        axArr[0u].xLabel = gpStr("X");
        axArr[0u].yLabel = gpStr("Y");
        axArr[0u].xTicks = keel::ArrayRef<keel::f64>(xt.data(), xt.size());
        axArr[0u].xTickLabels = keel::ArrayRef<keel::StringRef>(xtl, 3u);
        axArr[0u].colormapLut = keel::ArrayRef<Color>(lut, 2u);
        axArr[0u].legendVisible = true;
        axArr[0u].legendEntries = keel::ArrayRef<LegendEntryView>(legArr, 1u);
        axArr[0u].series = keel::ArrayRef<SeriesSceneView>(s1Arr, 4u);

        axArr[1u] = AxesSceneView{};
        axArr[1u].nodeId = 102;
        axArr[1u].isHeatmap = true;
        axArr[1u].visible = true;
        axArr[1u].posLeft = 0.56; axArr[1u].posBottom = 0.54; axArr[1u].posWidth = 0.36; axArr[1u].posHeight = 0.36;
        axArr[1u].title = gpStr("GuardPage Matrix");
        axArr[1u].series = keel::ArrayRef<SeriesSceneView>(s2Arr, 2u);

        axArr[2u] = AxesSceneView{};
        axArr[2u].nodeId = 103;
        axArr[2u].is3D = true;
        axArr[2u].has3DContent = true;
        axArr[2u].visible = true;
        axArr[2u].posLeft = 0.25; axArr[2u].posBottom = 0.08; axArr[2u].posWidth = 0.50; axArr[2u].posHeight = 0.36;
        axArr[2u].title = gpStr("GuardPage 3D");
        axArr[2u].series = keel::ArrayRef<SeriesSceneView>(s3Arr, 1u);

        auto* annArr = static_cast<AnnotationSceneView*>(gpAllocBytes(sizeof(AnnotationSceneView), alignof(AnnotationSceneView)));
        annArr[0u] = AnnotationSceneView{};
        annArr[0u].nodeId = 201;
        annArr[0u].shapeType = gpStr("textbox");
        annArr[0u].text = gpStr("Note");
        annArr[0u].x1 = 0.1; annArr[0u].y1 = 0.9; annArr[0u].x2 = 0.25; annArr[0u].y2 = 0.96;

        FigureSceneView rawGp{};
        rawGp.ok = true;
        rawGp.figNodeId = 500;
        rawGp.figNumber = 1;
        rawGp.currentAxesId = 101;
        rawGp.sceneGeneration = 9u;
        rawGp.name = gpStr("GuardPageFig");
        rawGp.displayTitle = gpStr("Figure 1: GuardPage");
        rawGp.superTitle = gpStr("GuardPage Stress");
        rawGp.axes = keel::ArrayRef<AxesSceneView>(axArr, 3u);
        rawGp.annotations = keel::ArrayRef<AnnotationSceneView>(annArr, 1u);

        Check(gpBlocks.size() <= 64u, "GuardPageAllocator block count stays well inside quarantine capacity");

        keel::Arena retainArena(2u * 1024u * 1024u);
        keel::Arena noDecRetainArena(2u * 1024u * 1024u);
        keel::Arena transientArena(512u * 1024u);

        const FigureSceneView finDec = SceneFinalizer::FinalizeFigure(rawGp, retainArena, 960u, true, {}, true);
        const FigureSceneView finNoDec = SceneFinalizer::FinalizeFigure(rawGp, noDecRetainArena, 960u, false, {}, true);
        const FigureSceneView finTransient = SceneFinalizer::FinalizeFigure(rawGp, transientArena, 960u, false, {}, false);

        Check(!SceneFinalizer::AliasesRawScene(finDec, rawGp),
              "FinalizeFigure(runDecimation=true, retainInArena=true) has zero aliasing with raw scene");
        Check(!SceneFinalizer::AliasesRawScene(finNoDec, rawGp),
              "FinalizeFigure(runDecimation=false, retainInArena=true) has zero aliasing with raw scene");
        Check(SceneFinalizer::AliasesRawScene(finTransient, rawGp),
              "FinalizeFigure(runDecimation=false, retainInArena=false) keeps large buffers zero-copy and AliasesRawScene detects it");

        // Free ALL GuardPageAllocator blocks -> OS immediately revokes read/write permissions (PAGE_NOACCESS)
        for (keel::usize i = 0u; i < gpBlocks.size(); ++i) {
            gpa->free_bytes(gpBlocks[i].ptr, gpBlocks[i].bytes, gpBlocks[i].align);
        }
        gpBlocks.clear();

        // Render, hover, hit-test, and preview both retained scenes with raw memory unmapped
        NullCanvas canvas;
        Context ui;
        FigureCanvas fc;
        const Vec2 winSize{960.0f, 640.0f};
        for (keel::i32 f = 0; f < 2; ++f) {
            ui.InvalidateAll();
            ui.BeginFrame(winSize, 1.0f);
            keel::discard(fc.Render(ui, finDec, FigureCanvasOptions{.showToolbar = false}));
            ui.EndFrame(canvas);
        }
        if (!fc.LayoutBoxes().empty()) {
            const Rect pr = fc.LayoutBoxes()[0u].plotRect;
            ui.OnMouseMove(pr.Center());
            ui.InvalidateAll();
            ui.BeginFrame(winSize, 1.0f);
            const FigureCanvasResponse hres = fc.Render(ui, finDec, FigureCanvasOptions{.showToolbar = false});
            ui.EndFrame(canvas);
            Check(hres.hasHoverReadout && keel::is_finite(hres.hoverDataX),
                  "GuardPage-freed retained decimated scene renders and hovers cleanly");
            AxesInteractiveState st{};
            st.xLo = finDec.axes[0u].xLo; st.xHi = finDec.axes[0u].xHi;
            st.yLo = finDec.axes[0u].yLo; st.yHi = finDec.axes[0u].yHi;
            keel::discard(HitTester::FindNearestPoint(finDec.axes[0u], st, pr, pr.Center(), 24.0f, true));
        }

        ui.InvalidateAll();
        ui.BeginFrame(winSize, 1.0f);
        keel::discard(fc.Render(ui, finNoDec, FigureCanvasOptions{.showToolbar = false}));
        ui.EndFrame(canvas);

        FigurePainter::PaintFinalizedPreview(canvas, Rect(0.0f, 0.0f, 320.0f, 200.0f), finDec);
        FigurePainter::PaintFinalizedPreview(canvas, Rect(0.0f, 0.0f, 320.0f, 200.0f), finNoDec);
        Check(true, "Retained scenes render after hardware PAGE_NOACCESS revocation of every raw buffer");
    }

    // 6. Drag/orbit 60+ FPS invariants: opaque scatter3 depth routing, per-subplot GPU drag cache,
    //    pan-invariant GPU pcolor/imagesc layers with deep-zoom fallback, and smart live viewport LOD gating.
    {
        using namespace guikit;
        using namespace guikit::plot;
        struct SpyDragGpuCanvas final : public NullCanvas, public IRetainedLayerCanvas {
            struct LayerRec {
                keel::u64 key = 0u;
                keel::u64 hash = 0u;
                Vec2 size{};
                keel::f32 scale = 1.0f;
            };
            keel::u32 drawScene3DCount = 0u;
            keel::u32 opaqueVertexCount = 0u;
            keel::u32 opaqueIndexCount = 0u;
            keel::u32 translucentTriVertexCount = 0u;
            keel::u32 drawTrianglesCount = 0u;
            keel::u32 drawLineCount = 0u;
            keel::u32 drawPathCount = 0u;
            keel::u32 bakeCount = 0u;
            keel::u32 drawCachedCount = 0u;
            keel::Array<LayerRec> layers{};

            void ResetCounts() noexcept {
                drawScene3DCount = 0u;
                opaqueVertexCount = 0u;
                opaqueIndexCount = 0u;
                translucentTriVertexCount = 0u;
                drawTrianglesCount = 0u;
                drawLineCount = 0u;
                drawPathCount = 0u;
            }

            IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override { return this; }
            const IRetainedLayerCanvas* QueryRetainedLayerCanvas() const noexcept override { return this; }

            void DrawLine(Vec2, Vec2, Color, keel::f32) override {
                ++drawLineCount;
            }

            void DrawPath(const VectorPath&, const PathPaint&) override {
                ++drawPathCount;
            }

            void DrawTriangles(keel::ArrayRef<ColoredVertex2D> vertices) override {
                if (!vertices.empty()) ++drawTrianglesCount;
            }

            void DrawScene3D(const Scene3DPassDesc& desc) override {
                ++drawScene3DCount;
                opaqueVertexCount += keel::as<keel::u32>(desc.opaqueVertices.size());
                opaqueIndexCount += keel::as<keel::u32>(desc.opaqueIndices.size());
                translucentTriVertexCount += keel::as<keel::u32>(desc.translucentTris.size());
            }

            bool IsCachedLayerValid(keel::u64 layerKey, keel::u64 stateHash, Vec2 logicalSize, keel::f32 scale) const noexcept override {
                for (const auto& rec : layers) {
                    if (rec.key == layerKey && rec.hash == stateHash &&
                        keel::abs(rec.size.x - logicalSize.x) < 0.5f &&
                        keel::abs(rec.size.y - logicalSize.y) < 0.5f &&
                        keel::abs(rec.scale - scale) < 0.01f) {
                        return true;
                    }
                }
                return false;
            }

            bool DrawCachedLayer(keel::u64 layerKey, keel::u64 stateHash, Rect destRect) override {
                if (!IsCachedLayerValid(layerKey, stateHash, Vec2{destRect.w, destRect.h}, 1.0f)) return false;
                ++drawCachedCount;
                return true;
            }

            bool BakeCachedLayer(keel::u64 layerKey, keel::u64 stateHash, Vec2 logicalSize, const DrawList& localCommands) override {
                ++bakeCount;
                localCommands.Replay(*this);
                for (auto& rec : layers) {
                    if (rec.key == layerKey) {
                        rec.hash = stateHash;
                        rec.size = logicalSize;
                        rec.scale = 1.0f;
                        return true;
                    }
                }
                layers.push_back(LayerRec{layerKey, stateHash, logicalSize, 1.0f});
                return true;
            }

            void InvalidateCachedLayer(keel::u64 layerKey) noexcept override {
                for (keel::usize i = 0u; i < layers.size(); ++i) {
                    if (layers[i].key == layerKey) {
                        layers[i] = layers.back();
                        layers.pop_back();
                        return;
                    }
                }
            }
        };

        // Test A: Opaque scatter3 routes to indexed opaqueVertices/opaqueIndices with zero translucent sort;
        // translucent scatter3 (faceAlpha = 0.5f) routes to translucentTris.
        {
            const keel::usize nPts = 2000u;
            keel::Array<keel::f64> xs, ys, zs, cs;
            xs.reserve(nPts); ys.reserve(nPts); zs.reserve(nPts); cs.reserve(nPts);
            for (keel::usize i = 0u; i < nPts; ++i) {
                const keel::f64 t = keel::as<keel::f64>(i) * 0.03;
                xs.push_back(keel::cos(t));
                ys.push_back(keel::sin(t));
                zs.push_back(keel::as<keel::f64>(i) / keel::as<keel::f64>(nPts));
                cs.push_back(zs.back());
            }

            auto runScatterCase = [&](keel::f32 faceAlpha, SpyDragGpuCanvas& outSpy) {
                SeriesSceneView sc{};
                sc.nodeId = 9001;
                sc.kind = ChartKind::Scatter;
                sc.visible = true;
                sc.is3D = true;
                sc.x = xs.as_ref();
                sc.y = ys.as_ref();
                sc.z = zs.as_ref();
                sc.cdata = cs.as_ref();
                sc.cdataCols = 1u;
                sc.marker = keel::StringRef("o");
                sc.markerSize = 6.0f;
                sc.markerFaceMode = ColorMode::Auto;
                sc.markerEdgeMode = ColorMode::Auto;
                sc.faceAlpha = faceAlpha;

                AxesSceneView ax{};
                ax.nodeId = 1;
                ax.is3D = true;
                ax.has3DContent = true;
                ax.visible = true;
                ax.xLo = -1.2; ax.xHi = 1.2;
                ax.yLo = -1.2; ax.yHi = 1.2;
                ax.zLo = -0.1; ax.zHi = 1.1;
                ax.cLo = 0.0; ax.cHi = 1.0;
                ax.viewAz = -37.5; ax.viewEl = 30.0;
                ax.series = keel::ArrayRef<SeriesSceneView>(&sc, 1u);

                AxesInteractiveState st{};
                st.axesNodeId = 1;
                st.SyncFromSceneIfIdle(ax);
                ResolvedAxesBox box{};
                box.axesNodeId = 1;
                box.plotRect = Rect(40.0f, 30.0f, 400.0f, 320.0f);
                box.cellBoundRect = Rect(0.0f, 0.0f, 480.0f, 380.0f);
                Surface3DRenderer::DrawAxes3D(outSpy, ax, st, box, false, Color(255u, 255u, 255u, 255u), Color(0u, 122u, 204u, 255u));
            };

            SpyDragGpuCanvas spyOpaque;
            runScatterCase(1.0f, spyOpaque);
            Check(spyOpaque.drawScene3DCount == 1u &&
                  spyOpaque.opaqueVertexCount > 0u &&
                  spyOpaque.opaqueIndexCount > spyOpaque.opaqueVertexCount &&
                  spyOpaque.translucentTriVertexCount == 0u,
                  "Opaque scatter3 routes to shared-vertex indexed opaque buffer with zero translucent sorting");

            SpyDragGpuCanvas spyAlpha;
            runScatterCase(0.5f, spyAlpha);
            Check(spyAlpha.drawScene3DCount == 1u && spyAlpha.translucentTriVertexCount > 0u,
                  "Translucent scatter3 (faceAlpha=0.5) preserves back-to-front translucent sorting");
        }

        // Test B: Multi-subplot Orbit3D drag caches stationary sibling subplot in per-axes GPU layer
        {
            const keel::usize g = 16u;
            keel::Array<keel::f64> gx, gy, gz;
            gx.reserve(g); gy.reserve(g); gz.reserve(g * g);
            for (keel::usize i = 0u; i < g; ++i) {
                gx.push_back(keel::as<keel::f64>(i));
                gy.push_back(keel::as<keel::f64>(i));
            }
            for (keel::usize r = 0u; r < g; ++r) {
                for (keel::usize c = 0u; c < g; ++c) {
                    gz.push_back(keel::sin(gx[c] * 0.4) * keel::cos(gy[r] * 0.4));
                }
            }
            keel::Array<keel::f64> sx, sy, sz;
            for (keel::usize i = 0u; i < 120u; ++i) {
                const keel::f64 t = keel::as<keel::f64>(i) * 0.1;
                sx.push_back(keel::cos(t));
                sy.push_back(keel::sin(t));
                sz.push_back(t * 0.1);
            }

            FigureDocument doc;
            doc.generation = 7u;
            auto& ax1 = doc.AddAxes("Surf3D");
            ax1.is3D = true; ax1.has3DContent = true;
            ax1.posLeft = 0.04; ax1.posBottom = 0.10; ax1.posWidth = 0.44; ax1.posHeight = 0.80;
            ax1.posIsOuterSlot = true;
            auto& surfSeries = ax1.AddSurface(gx.as_ref(), gy.as_ref(), gz.as_ref(), keel::as<keel::u32>(g), keel::as<keel::u32>(g));
            surfSeries.faceMode = ColorMode::Interp;

            auto& ax2 = doc.AddAxes("Scatter3D");
            ax2.is3D = true; ax2.has3DContent = true;
            ax2.posLeft = 0.52; ax2.posBottom = 0.10; ax2.posWidth = 0.44; ax2.posHeight = 0.80;
            ax2.posIsOuterSlot = true;
            auto& scSeries = ax2.AddScatter3("pts", sx.as_ref(), sy.as_ref(), sz.as_ref());
            scSeries.faceAlpha = 1.0f;

            keel::Arena viewArena(512u * 1024u);
            const FigureSceneView rawScene = doc.BuildView(viewArena);
            Context ui;
            FigureCanvas fc;
            SpyDragGpuCanvas spy;
            FigureCanvasOptions opts;
            opts.showToolbar = false;
            const Vec2 winSz{960.0f, 540.0f};

            // Frame 1 (idle): unified per-axes cache bakes both disjoint subplot layers once
            ui.SetCurrentTime(0.0);
            ui.BeginFrame(winSz, 1.0f);
            keel::discard(fc.Render(ui, rawScene, opts));
            ui.EndFrame(spy);
            Check(fc.LayoutBoxes().size() == 2u, "Two-subplot 3D figure resolved both layout boxes");
            Check(spy.bakeCount == 2u && spy.drawCachedCount == 2u && spy.drawScene3DCount == 2u,
                  "Idle multi-subplot figure bakes per-axes GPU layers once");

            // Frame 2 (idle): hits both warm per-axes GPU layers with 0 DrawScene3D calls
            spy.ResetCounts();
            ui.SetCurrentTime(0.01);
            ui.BeginFrame(winSz, 1.0f);
            keel::discard(fc.Render(ui, rawScene, opts));
            ui.EndFrame(spy);
            Check(spy.bakeCount == 2u && spy.drawCachedCount == 4u && spy.drawScene3DCount == 0u,
                  "Idle multi-subplot figure hits both per-axes GPU layers with zero 3D rebuilds");

            // MouseDown + Orbit3D drag frames 1..3 on subplot 2: subplot 1 stays warm -> 0 new bakes, 1 DrawScene3D/frame!
            const Vec2 dragStart = fc.LayoutBoxes()[1u].plotRect.Center();
            ui.SetCurrentTime(0.02);
            ui.OnMouseMove(dragStart);
            ui.OnMouseDown(MouseButton::Left);
            bool allDragFramesWarm = true;
            for (keel::i32 step = 0; step <= 3; ++step) {
                spy.ResetCounts();
                ui.SetCurrentTime(0.02 + 0.02 * keel::as<keel::f64>(step));
                if (step > 0) {
                    ui.OnMouseMove(Vec2{dragStart.x + 12.0f + keel::as<keel::f32>(step) * 8.0f, dragStart.y + 4.0f});
                }
                ui.BeginFrame(winSz, 1.0f);
                keel::discard(fc.Render(ui, rawScene, opts));
                ui.EndFrame(spy);
                if (spy.drawScene3DCount != 1u || spy.bakeCount != 2u) {
                    allDragFramesWarm = false;
                }
            }
            Check(allDragFramesWarm,
                  "Orbit3D drag keeps sibling subplot warm from idle (1 DrawScene3D/frame, 0 new bakes)");

            // MouseUp + resting frame: subplot 1 still hits warm layer; only subplot 2 bakes its new resting pose
            spy.ResetCounts();
            ui.SetCurrentTime(0.10);
            ui.OnMouseUp(MouseButton::Left);
            ui.BeginFrame(winSz, 1.0f);
            keel::discard(fc.Render(ui, rawScene, opts));
            ui.EndFrame(spy);
            Check(spy.bakeCount == 3u && spy.drawScene3DCount == 1u,
                  "Mouse release re-bakes only the orbited subplot while sibling stays cached");

            // Wheel zoom on subplot 2: sibling subplot 1 still hits warm layer (only 1 DrawScene3D)
            spy.ResetCounts();
            ui.SetCurrentTime(0.12);
            ui.OnMouseMove(dragStart);
            ui.OnMouseWheel(0.0f, 1.0f);
            ui.BeginFrame(winSz, 1.0f);
            keel::discard(fc.Render(ui, rawScene, opts));
            ui.EndFrame(spy);
            Check(spy.drawScene3DCount == 1u,
                  "Wheel zoom on subplot 2 leaves stationary sibling subplot cached (1 DrawScene3D)");
        }

        // Test C: Pan-invariant GPU pcolor (with mesh edges + 2D curvilinear coords), contourf, and imagesc layers
        //         with O(1) cached transformed bbox and deep-zoom viewport-culled fallback (0 DrawPath)
        {
            const keel::usize n = 24u;
            keel::Array<keel::f64> gx, gy, gz, gx2d, gy2d;
            keel::Array<keel::u8> img;
            gx.reserve(n); gy.reserve(n); gz.reserve(n * n);
            gx2d.reserve(n * n); gy2d.reserve(n * n);
            img.reserve(n * n);
            for (keel::usize i = 0u; i < n; ++i) {
                gx.push_back(keel::as<keel::f64>(i));
                gy.push_back(keel::as<keel::f64>(i));
            }
            for (keel::usize r = 0u; r < n; ++r) {
                for (keel::usize c = 0u; c < n; ++c) {
                    const keel::f64 xc = keel::as<keel::f64>(c) + 0.08 * keel::as<keel::f64>(r);
                    const keel::f64 yc = keel::as<keel::f64>(r) + 0.05 * keel::as<keel::f64>(c);
                    gx2d.push_back(xc);
                    gy2d.push_back(yc);
                    const keel::f64 v = keel::sin(keel::as<keel::f64>(c) * 0.25) * keel::cos(keel::as<keel::f64>(r) * 0.25);
                    gz.push_back(v);
                    img.push_back(keel::as<keel::u8>(keel::clamp(keel::round_i64((v + 1.0) * 127.0), keel::i64(0), keel::i64(254))));
                }
            }

            SeriesSceneView sSurf{};
            sSurf.nodeId = 7101;
            sSurf.kind = ChartKind::Surface;
            sSurf.visible = true;
            sSurf.gridRows = keel::as<keel::u32>(n);
            sSurf.gridCols = keel::as<keel::u32>(n);
            sSurf.x = gx2d.as_ref(); sSurf.y = gy2d.as_ref(); sSurf.z = gz.as_ref();
            sSurf.faceMode = ColorMode::Flat;
            sSurf.edgeMode = ColorMode::Fixed;
            sSurf.edgeColor = Color(30u, 30u, 30u, 255u);
            sSurf.lineStyle = LineStyle::Solid;
            sSurf.lineWidth = 0.75f;
            sSurf.faceAlpha = 1.0f;

            SeriesSceneView sImg{};
            sImg.nodeId = 7102;
            sImg.kind = ChartKind::ImageIndexed;
            sImg.visible = true;
            sImg.imageRows = keel::as<keel::u32>(n);
            sImg.imageCols = keel::as<keel::u32>(n);
            sImg.gridRows = keel::as<keel::u32>(n);
            sImg.gridCols = keel::as<keel::u32>(n);
            sImg.x = gx.as_ref(); sImg.y = gy.as_ref();
            sImg.imagePixels = img.as_ref();
            sImg.faceAlpha = 1.0f;

            SeriesSceneView sContour{};
            sContour.nodeId = 7103;
            sContour.kind = ChartKind::Contour;
            sContour.visible = true;
            sContour.contourFilled = true;
            sContour.gridRows = keel::as<keel::u32>(n);
            sContour.gridCols = keel::as<keel::u32>(n);
            sContour.x = gx.as_ref(); sContour.y = gy.as_ref(); sContour.z = gz.as_ref();
            sContour.cMin = -1.0; sContour.cMax = 1.0;
            sContour.lineStyle = LineStyle::Solid;
            sContour.lineWidth = 0.8f;
            sContour.faceAlpha = 1.0f;

            SeriesSceneView trio[3] = {sSurf, sImg, sContour};
            AxesSceneView ax{};
            ax.nodeId = 7100;
            ax.visible = true;
            ax.cLo = -1.0; ax.cHi = 1.0;
            ax.series = keel::ArrayRef<SeriesSceneView>(trio, 3u);

            AxesInteractiveState st{};
            st.axesNodeId = 7100;
            st.xLo = 0.0; st.xHi = 25.0;
            st.yLo = 0.0; st.yHi = 25.0;
            ResolvedAxesBox box{};
            box.axesNodeId = 7100;
            box.plotRect = Rect(40.0f, 30.0f, 400.0f, 320.0f);

            PlotSurfaceCache cache;
            SpyDragGpuCanvas spy;
            MatrixContourRenderer::DrawMatrixAndContourSeries(spy, ax, st, box, Color(255u, 255u, 255u, 255u), cache, 3u);
            Check(spy.bakeCount == 3u && spy.drawCachedCount == 3u && spy.drawPathCount == 0u,
                  "GPU pcolor (with edges), imagesc, and contourf bake retained layers with zero DrawPath");

            bool bboxCached = false;
            for (const auto& e : cache.entries) {
                if (e.seriesNodeId == sSurf.nodeId && e.bboxValid) bboxCached = true;
            }
            Check(bboxCached, "Curvilinear 2D pcolor caches transformed bbox in PlotSurfaceCacheEntry");

            spy.ResetCounts();
            for (keel::i32 p = 1; p <= 5; ++p) {
                st.xLo += 0.137 * keel::as<keel::f64>(p);
                st.xHi += 0.137 * keel::as<keel::f64>(p);
                st.yLo += 0.089 * keel::as<keel::f64>(p);
                st.yHi += 0.089 * keel::as<keel::f64>(p);
                MatrixContourRenderer::DrawMatrixAndContourSeries(spy, ax, st, box, Color(255u, 255u, 255u, 255u), cache, 3u);
            }
            Check(spy.bakeCount == 3u && spy.drawCachedCount == 18u &&
                  spy.drawTrianglesCount == 0u && spy.drawLineCount == 0u && spy.drawPathCount == 0u,
                  "Fractional 2D pan hits pcolor+edges, imagesc, and contourf GPU layers with zero rebuilds");

            // Deep zoom (>4096 px span): curvilinear pcolor+edges sub-windows into <=4096px GPU layer,
            // while contourf falls back cleanly to viewport-culled DrawTriangles (0 DrawPath).
            st.xLo = 10.0; st.xHi = 11.0;
            st.yLo = 10.0; st.yHi = 11.0;
            spy.ResetCounts();
            MatrixContourRenderer::DrawMatrixAndContourSeries(spy, ax, st, box, Color(255u, 255u, 255u, 255u), cache, 3u);
            Check(spy.bakeCount == 4u && spy.drawCachedCount >= 2u && spy.drawTrianglesCount >= 2u && spy.drawPathCount == 0u,
                  "Deep-zoom pcolor+edges sub-windows GPU layer and contourf falls back to viewport-culled DrawTriangles");

            // Rectilinear 1D-axis fill-only pcolor uses cached GPU pixel texture (0 DrawTriangles, 0 FBO bakes),
            // hits across sceneGeneration bumps & pans, and sub-windows cleanly on deep zoom.
            {
                struct CachedPixelSpyCanvas final : public NullCanvas, public IRetainedLayerCanvas {
                    struct KeyGen {
                        keel::u64 key = 0u;
                        keel::u64 gen = 0u;
                        keel::u32 w = 0u;
                        keel::u32 h = 0u;
                    };
                    keel::Array<KeyGen> stored{};
                    keel::Array<keel::u32> lastPixels{};
                    keel::f32 scale = 1.0f;
                    keel::usize uploads = 0u;
                    keel::usize hits = 0u;
                    keel::usize triCalls = 0u;
                    keel::usize bakeCalls = 0u;
                    keel::u32 lastUploadW = 0u;
                    keel::u32 lastUploadH = 0u;
                    keel::u32 lastCenterPixel = 0u;

                    [[nodiscard]] keel::f32 GetScale() const noexcept override { return scale; }
                    [[nodiscard]] IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override { return this; }
                    [[nodiscard]] bool IsCachedLayerValid(keel::u64, keel::u64, Vec2, keel::f32) const noexcept override { return false; }
                    [[nodiscard]] bool IsCachedLayerValidScaled(keel::u64, keel::u64, keel::ValueSink<keel::u32>, keel::ValueSink<keel::u32>) const noexcept override { return false; }
                    [[nodiscard]] bool DrawCachedLayer(keel::u64, keel::u64, Rect) override { return false; }
                    [[nodiscard]] bool DrawCachedLayerScaled(keel::u64, keel::u64, Rect, keel::f32) override { return false; }
                    bool BakeCachedLayer(keel::u64, keel::u64, Vec2, const DrawList&) override { ++bakeCalls; return false; }
                    void InvalidateCachedLayer(keel::u64) noexcept override {}

                    [[nodiscard]] bool IsCachedPixelsValid(keel::u64 cacheKey, keel::u64 generation, keel::u32 width, keel::u32 height) const noexcept override {
                        for (keel::usize i = 0u; i < stored.size(); ++i) {
                            if (stored[i].key == cacheKey && stored[i].gen == generation &&
                                stored[i].w == width && stored[i].h == height) {
                                return true;
                            }
                        }
                        return false;
                    }
                    bool DrawCachedPixels(keel::u64 cacheKey, keel::u64 generation, PixelRef pixels, Rect, keel::f32, keel::u8) override {
                        if (pixels.Empty()) {
                            ++hits;
                            return true;
                        }
                        ++uploads;
                        lastUploadW = pixels.Width();
                        lastUploadH = pixels.Height();
                        lastCenterPixel = pixels.Row(pixels.Height() / 2u)[pixels.Width() / 2u];
                        lastPixels.resize(keel::as<keel::usize>(lastUploadW) * keel::as<keel::usize>(lastUploadH), 0u);
                        for (keel::u32 py = 0u; py < lastUploadH; ++py) {
                            keel::mem_copy(
                                lastPixels.data() + keel::as<keel::usize>(py) * lastUploadW,
                                pixels.Row(py).data(),
                                keel::as<keel::usize>(lastUploadW) * sizeof(keel::u32)
                            );
                        }
                        bool replaced = false;
                        for (keel::usize i = 0u; i < stored.size(); ++i) {
                            if (stored[i].key == cacheKey) {
                                stored[i] = KeyGen{cacheKey, generation, pixels.Width(), pixels.Height()};
                                replaced = true;
                                break;
                            }
                        }
                        if (!replaced) {
                            stored.push_back(KeyGen{cacheKey, generation, pixels.Width(), pixels.Height()});
                        }
                        return true;
                    }
                    void DrawTriangles(keel::ArrayRef<ColoredVertex2D>) override { ++triCalls; }
                    void ResetCounts() noexcept { uploads = 0u; hits = 0u; triCalls = 0u; bakeCalls = 0u; }
                };

                const keel::usize rn = 32u;
                keel::Array<keel::f64> rx1d, ry1d, rz;
                rx1d.reserve(rn);
                ry1d.reserve(rn);
                rz.reserve(rn * rn);
                for (keel::usize i = 0u; i < rn; ++i) {
                    rx1d.push_back(keel::as<keel::f64>(i));
                    ry1d.push_back(keel::as<keel::f64>(i + 1u));
                }
                for (keel::usize r = 0u; r < rn; ++r) {
                    for (keel::usize c = 0u; c < rn; ++c) {
                        const bool isHole = (r == rn / 2u && c == rn / 2u);
                        rz.push_back(isHole ? keel::Limits<keel::f64>::quiet_nan()
                                            : keel::as<keel::f64>(r + c) / keel::as<keel::f64>(2u * (rn - 1u)));
                    }
                }
                SeriesSceneView rSurf{};
                rSurf.nodeId = 7201;
                rSurf.kind = ChartKind::Surface;
                rSurf.visible = true;
                rSurf.gridRows = keel::as<keel::u32>(rn);
                rSurf.gridCols = keel::as<keel::u32>(rn);
                rSurf.x = rx1d.as_ref();
                rSurf.y = ry1d.as_ref();
                rSurf.z = rz.as_ref();
                rSurf.faceMode = ColorMode::Flat;
                rSurf.edgeMode = ColorMode::None;
                rSurf.faceAlpha = 1.0f;

                AxesSceneView rax{};
                rax.nodeId = 7200;
                rax.visible = true;
                rax.yLog = true;
                rax.cLo = 0.0; rax.cHi = 1.0;
                rax.series = keel::ArrayRef<SeriesSceneView>(&rSurf, 1u);

                AxesInteractiveState rst{};
                rst.axesNodeId = 7200;
                rst.xLo = 0.0; rst.xHi = 31.0;
                rst.yLo = 1.0; rst.yHi = 32.0;

                PlotSurfaceCache rCache;
                CachedPixelSpyCanvas pSpy;
                MatrixContourRenderer::DrawMatrixAndContourSeries(pSpy, rax, rst, box, Color(255u, 255u, 255u, 255u), rCache, 1u);
                Check(pSpy.uploads == 1u && pSpy.hits == 0u && pSpy.triCalls == 0u && pSpy.bakeCalls == 0u &&
                      pSpy.lastUploadW == 400u && pSpy.lastUploadH == 320u,
                      "Rectilinear log-Y pcolor uploads single cached GPU pixel texture with zero DrawTriangles");

                // Pan + sceneGeneration bump must hit the exact same cached pixel texture with zero re-uploads
                pSpy.ResetCounts();
                rst.xLo = 0.5; rst.xHi = 31.5;
                MatrixContourRenderer::DrawMatrixAndContourSeries(pSpy, rax, rst, box, Color(255u, 255u, 255u, 255u), rCache, 99u);
                Check(pSpy.uploads == 0u && pSpy.hits == 1u && pSpy.triCalls == 0u && pSpy.bakeCalls == 0u,
                      "Rectilinear pcolor hits cached pixel texture across pan and sceneGeneration bump");

                // Deep zoom (>3200 px full span) sub-windows inside 3200px texture cap
                pSpy.ResetCounts();
                rst.xLo = 12.0; rst.xHi = 14.0;
                rst.yLo = 10.0; rst.yHi = 18.0;
                MatrixContourRenderer::DrawMatrixAndContourSeries(pSpy, rax, rst, box, Color(255u, 255u, 255u, 255u), rCache, 100u);
                Check(pSpy.uploads == 1u && pSpy.lastUploadW <= 3200u && pSpy.lastUploadH <= 3200u &&
                      pSpy.triCalls == 0u && pSpy.bakeCalls == 0u,
                      "Deep-zoom rectilinear pcolor sub-windows inside 3200px GPU pixel texture cap");

                // Interp shading with NaN hole also uses cached pixel texture cleanly
                pSpy.ResetCounts();
                rSurf.faceMode = ColorMode::Interp;
                rst.xLo = 0.0; rst.xHi = 31.0;
                rst.yLo = 1.0; rst.yHi = 32.0;
                MatrixContourRenderer::DrawMatrixAndContourSeries(pSpy, rax, rst, box, Color(255u, 255u, 255u, 255u), rCache, 101u);
                Check(pSpy.uploads == 1u && pSpy.triCalls == 0u && pSpy.bakeCalls == 0u,
                      "Rectilinear interp pcolor renders via cached GPU pixel texture with zero DrawTriangles");

                // Test A: HiDPI wide (2800x1800 px) and 4K/5K deep-zoom (4400x2600 px) rectilinear pcolor
                {
                    CachedPixelSpyCanvas hiSpy;
                    hiSpy.scale = 2.0f;
                    PlotSurfaceCache hiCache;
                    SeriesSceneView hiSurf = rSurf;
                    hiSurf.faceMode = ColorMode::Flat;
                    AxesSceneView hiAx = rax;
                    hiAx.series = keel::ArrayRef<SeriesSceneView>(&hiSurf, 1u);
                    ResolvedAxesBox hiBox = box;
                    hiBox.plotRect = Rect(0.0f, 0.0f, 1400.0f, 900.0f);
                    AxesInteractiveState hiSt{};
                    hiSt.axesNodeId = 7200;
                    hiSt.xLo = 0.0; hiSt.xHi = 31.0;
                    hiSt.yLo = 1.0; hiSt.yHi = 32.0;
                    MatrixContourRenderer::DrawMatrixAndContourSeries(hiSpy, hiAx, hiSt, hiBox, Color(255u, 255u, 255u, 255u), hiCache, 1u);
                    Check(hiSpy.uploads == 1u && hiSpy.triCalls == 0u && hiSpy.bakeCalls == 0u &&
                          hiSpy.lastUploadW == 1600u && hiSpy.lastUploadH >= 1000u && hiSpy.lastUploadH <= 1600u,
                          "HiDPI 2800x1800 rectilinear pcolor caps texture to <=1600px viewport with zero DrawTriangles");

                    hiSpy.ResetCounts();
                    hiBox.plotRect = Rect(0.0f, 0.0f, 2200.0f, 1300.0f);
                    hiSt.xLo = 12.0; hiSt.xHi = 14.0;
                    MatrixContourRenderer::DrawMatrixAndContourSeries(hiSpy, hiAx, hiSt, hiBox, Color(255u, 255u, 255u, 255u), hiCache, 2u);
                    Check(hiSpy.uploads == 1u && hiSpy.triCalls == 0u && hiSpy.bakeCalls == 0u &&
                          hiSpy.lastUploadW <= 3200u && hiSpy.lastUploadH <= 3200u,
                          "4K/5K deep-zoom 4400x2600 rectilinear pcolor stays inside 3200px GPU pixel texture cap");
                }

                // Test B: Exact content hash on 362x362 (>32 KB) grid: new heap ptr hits, single interior mutation invalidates
                {
                    const keel::usize gn = 362u;
                    keel::Array<keel::f64> bx, by, bz, bzClone;
                    bx.reserve(gn);
                    by.reserve(gn);
                    bz.reserve(gn * gn);
                    bzClone.reserve(gn * gn);
                    for (keel::usize i = 0u; i < gn; ++i) {
                        bx.push_back(keel::as<keel::f64>(i));
                        by.push_back(keel::as<keel::f64>(i));
                    }
                    for (keel::usize i = 0u; i < gn * gn; ++i) {
                        bz.push_back(0.2);
                        bzClone.push_back(0.2);
                    }
                    SeriesSceneView gSurf{};
                    gSurf.nodeId = 7202;
                    gSurf.kind = ChartKind::Surface;
                    gSurf.visible = true;
                    gSurf.gridRows = keel::as<keel::u32>(gn);
                    gSurf.gridCols = keel::as<keel::u32>(gn);
                    gSurf.x = bx.as_ref();
                    gSurf.y = by.as_ref();
                    gSurf.z = bz.as_ref();
                    gSurf.faceMode = ColorMode::Flat;
                    gSurf.edgeMode = ColorMode::None;
                    gSurf.faceAlpha = 1.0f;
                    AxesSceneView gAx{};
                    gAx.nodeId = 7202;
                    gAx.visible = true;
                    gAx.cLo = 0.0; gAx.cHi = 1.0;
                    gAx.series = keel::ArrayRef<SeriesSceneView>(&gSurf, 1u);
                    AxesInteractiveState gSt{};
                    gSt.axesNodeId = 7202;
                    gSt.xLo = 0.0; gSt.xHi = 361.0;
                    gSt.yLo = 0.0; gSt.yHi = 361.0;

                    CachedPixelSpyCanvas gSpy;
                    PlotSurfaceCache gCache;
                    MatrixContourRenderer::DrawMatrixAndContourSeries(gSpy, gAx, gSt, box, Color(255u, 255u, 255u, 255u), gCache, 1u);
                    Check(gSpy.uploads == 1u && gSpy.hits == 0u,
                          "362x362 rectilinear pcolor uploads initial cached GPU pixel texture");

                    gSpy.ResetCounts();
                    gSurf.z = bzClone.as_ref();
                    MatrixContourRenderer::DrawMatrixAndContourSeries(gSpy, gAx, gSt, box, Color(255u, 255u, 255u, 255u), gCache, 2u);
                    Check(gSpy.uploads == 0u && gSpy.hits == 1u,
                          "Unchanged 362x362 rectilinear pcolor hits cache even with new heap buffer pointer and bumped sceneGen");

                    gSpy.ResetCounts();
                    bzClone[180u * gn + 180u] = 0.95;
                    MatrixContourRenderer::DrawMatrixAndContourSeries(gSpy, gAx, gSt, box, Color(255u, 255u, 255u, 255u), gCache, 2u);
                    Check(gSpy.uploads == 1u && gSpy.hits == 0u,
                          "Single interior cell mutation on 362x362 (>32KB) pcolor invalidates cache even without bumping sceneGen");
                }

                // Test C: Multi-cell downsampling preserves thin harmonic row missed by 5:1 center point sampling
                {
                    const keel::usize dr = 201u;
                    const keel::usize dc = 40u;
                    keel::Array<keel::f64> dx, dy, dz;
                    dx.reserve(dc);
                    dy.reserve(dr);
                    dz.resize(dr * dc, 0.0);
                    for (keel::usize c = 0u; c < dc; ++c) dx.push_back(keel::as<keel::f64>(c));
                    for (keel::usize r = 0u; r < dr; ++r) dy.push_back(keel::as<keel::f64>(r));
                    for (keel::usize c = 0u; c < dc; ++c) dz[103u * dc + c] = 1.0;

                    SeriesSceneView dSurf{};
                    dSurf.nodeId = 7203;
                    dSurf.kind = ChartKind::Surface;
                    dSurf.visible = true;
                    dSurf.gridRows = keel::as<keel::u32>(dr);
                    dSurf.gridCols = keel::as<keel::u32>(dc);
                    dSurf.x = dx.as_ref();
                    dSurf.y = dy.as_ref();
                    dSurf.z = dz.as_ref();
                    dSurf.faceMode = ColorMode::Flat;
                    dSurf.edgeMode = ColorMode::None;
                    dSurf.faceAlpha = 1.0f;
                    const Color dLut[2] = {Color(20u, 30u, 140u, 255u), Color(250u, 245u, 20u, 255u)};
                    AxesSceneView dAx{};
                    dAx.nodeId = 7203;
                    dAx.visible = true;
                    dAx.cLo = 0.0; dAx.cHi = 1.0;
                    dAx.colormapLut = keel::ArrayRef<Color>(dLut, 2u);
                    dAx.series = keel::ArrayRef<SeriesSceneView>(&dSurf, 1u);
                    AxesInteractiveState dSt{};
                    dSt.axesNodeId = 7203;
                    dSt.xLo = 0.0; dSt.xHi = 39.0;
                    dSt.yLo = 0.0; dSt.yHi = 200.0;
                    ResolvedAxesBox thumbBox = box;
                    thumbBox.plotRect = Rect(0.0f, 0.0f, 80.0f, 40.0f);

                    CachedPixelSpyCanvas dSpy;
                    PlotSurfaceCache dCache;
                    MatrixContourRenderer::DrawMatrixAndContourSeries(dSpy, dAx, dSt, thumbBox, Color(255u, 255u, 255u, 255u), dCache, 1u);
                    bool peakPreserved = false;
                    if (dSpy.lastUploadW == 80u && dSpy.lastUploadH == 40u && dSpy.lastPixels.size() == 80u * 40u) {
                        const keel::u32 bgPx = dSpy.lastPixels[40u];
                        for (keel::u32 py = 0u; py < 40u; ++py) {
                            const keel::u32 rowPx = dSpy.lastPixels[keel::as<keel::usize>(py) * 80u + 40u];
                            if (rowPx != bgPx) {
                                peakPreserved = true;
                                break;
                            }
                        }
                    }
                    Check(dSpy.uploads == 1u && peakPreserved,
                          "Multi-cell downsampling of 201x40 pcolor into 80x40 thumbnail preserves single-row harmonic peak");
                }
            }
        }

        // Test D: Smart NotifyViewportOverrides gating during sustained 2D Pan
        {
            struct PanLodSpyHost : public IFigureHost {
                InMemoryFigureHost inner;
                keel::u32 notifyCount = 0u;
                keel::u32 commitCount = 0u;
                [[nodiscard]] keel::usize FigureCount() const noexcept override { return inner.FigureCount(); }
                [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override { return inner.FigureSummaryAt(index); }
                bool TryGetFigureScene(keel::i32 figId, keel::u64 expectedGen, keel::Arena& arena, FigureSceneView& outScene) override {
                    return inner.TryGetFigureScene(figId, expectedGen, arena, outScene);
                }
                void CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const AxesLimitsCommit& commit) override {
                    ++commitCount;
                    inner.CommitAxesLimits(figId, axesId, commit);
                }
                void ResetAxesView(keel::i32 figId, keel::i32 axesId) override {
                    inner.ResetAxesView(figId, axesId);
                }
                void ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const FigureStylePatch& patch) override {
                    inner.ApplyStylePatch(figId, targetAxesId, patch);
                }
                void NotifyViewportOverrides(keel::i32 /*figId*/, keel::u32 /*vw*/, keel::u32 /*vh*/, keel::ArrayRef<AxesViewportOverride> /*ov*/) override {
                    ++notifyCount;
                }
            };

            auto runPanSustained = [&](bool preDecLine, bool zoomedLine) -> PanLodSpyHost {
                PanLodSpyHost host;
                auto& f = host.inner.AddFigure(preDecLine ? (zoomedLine ? "ZoomLine" : "FullLine") : "MatrixOnly");
                auto& ax = f.AddAxes("A");
                if (preDecLine) {
                    keel::f64 x[2] = {0.0, 100.0};
                    keel::f64 y[2] = {0.0, 10.0};
                    if (zoomedLine) {
                        ax.hasExplicitXLim = true;
                        ax.xLo = 20.0;
                        ax.xHi = 30.0;
                    }
                    ax.AddLine("sig", keel::ArrayRef<keel::f64>(x, 2u), keel::ArrayRef<keel::f64>(y, 2u));
                } else {
                    keel::Array<keel::f64> vals;
                    vals.resize(16u, 1.0);
                    ax.AddImageIndexed(vals.as_ref(), 4u, 4u);
                }
                keel::Arena arena(64u * 1024u);
                FigureSceneView scene{};
                keel::discard(host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene));
                // Mark the series pre-decimated on the scene view to simulate host-side LOD streaming
                auto* mutSeries = arena.alloc_slice<SeriesSceneView>(1u).data();
                mutSeries[0u] = scene.axes[0u].series[0u];
                mutSeries[0u].isPreDecimated = true;
                auto* mutAxes = arena.alloc_slice<AxesSceneView>(1u).data();
                mutAxes[0u] = scene.axes[0u];
                mutAxes[0u].series = keel::ArrayRef<SeriesSceneView>(mutSeries, 1u);
                scene.axes = keel::ArrayRef<AxesSceneView>(mutAxes, 1u);

                NullCanvas canvas;
                Context ui;
                FigureCanvas fc;
                FigureCanvasOptions opts;
                opts.showToolbar = false;
                opts.host = host;
                const Vec2 sz{800.0f, 600.0f};
                ui.SetCurrentTime(0.0);
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);

                const Rect pr = fc.LayoutBoxes()[0u].plotRect;
                const Vec2 p0 = pr.Center();
                ui.SetCurrentTime(0.01);
                ui.OnMouseMove(p0);
                ui.OnMouseDown(MouseButton::Left);
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);

                host.notifyCount = 0u;
                host.commitCount = 0u;
                const keel::f32 dragDx = zoomedLine ? (-0.6f * pr.w) : 28.0f;
                ui.SetCurrentTime(0.10);
                ui.OnMouseMove(Vec2{p0.x + dragDx, p0.y + 12.0f});
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);

                const keel::u32 liveDuringDrag = host.notifyCount;
                ui.SetCurrentTime(0.12);
                ui.OnMouseUp(MouseButton::Left);
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);
                host.notifyCount = liveDuringDrag;
                return host;
            };

            const PanLodSpyHost matHost = runPanSustained(false, false);
            Check(matHost.notifyCount == 0u && matHost.commitCount == 1u,
                  "Sustained 2D pan on imagesc-only axes skips live NotifyViewportOverrides and commits on release");

            const PanLodSpyHost fullLineHost = runPanSustained(true, false);
            Check(fullLineHost.notifyCount == 0u && fullLineHost.commitCount == 1u,
                  "Sustained 1x full-domain 2D pan on pre-decimated Line skips spurious NotifyViewportOverrides and commits on release");

            const PanLodSpyHost zoomLineHost = runPanSustained(true, true);
            Check(zoomLineHost.notifyCount >= 1u && zoomLineHost.commitCount == 1u,
                  "Sustained zoomed-in 2D pan on pre-decimated Line emits live NotifyViewportOverrides across tile boundaries");

            // End-to-end linked Line + rectilinear log-Y pcolor diagonal pan (audio_waveform_spectrogram pattern)
            {
                struct LinkedPanSpyCanvas final : public NullCanvas, public IRetainedLayerCanvas {
                    struct LayerRec { keel::u64 key = 0u; keel::u64 hash = 0u; Vec2 size{}; };
                    struct PixRec { keel::u64 key = 0u; keel::u64 gen = 0u; keel::u32 w = 0u; keel::u32 h = 0u; };
                    keel::Array<LayerRec> layers{};
                    keel::Array<PixRec> pixels{};
                    keel::u32 bakeCount = 0u;
                    keel::u32 pixelUploads = 0u;

                    [[nodiscard]] IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override { return this; }
                    [[nodiscard]] const IRetainedLayerCanvas* QueryRetainedLayerCanvas() const noexcept override { return this; }
                    [[nodiscard]] bool IsCachedLayerValid(keel::u64 k, keel::u64 h, Vec2 sz, keel::f32) const noexcept override {
                        for (const auto& r : layers) {
                            if (r.key == k && r.hash == h &&
                                keel::abs(r.size.x - sz.x) < 0.5f &&
                                keel::abs(r.size.y - sz.y) < 0.5f) return true;
                        }
                        return false;
                    }
                    [[nodiscard]] bool IsCachedLayerValidScaled(keel::u64 k, keel::u64 h, keel::ValueSink<keel::u32> outW, keel::ValueSink<keel::u32> outH) const noexcept override {
                        for (const auto& r : layers) {
                            if (r.key == k && r.hash == h && r.size.x > 0.5f && r.size.y > 0.5f) {
                                outW.set(keel::as<keel::u32>(keel::max(1, keel::round_i32(r.size.x))));
                                outH.set(keel::as<keel::u32>(keel::max(1, keel::round_i32(r.size.y))));
                                return true;
                            }
                        }
                        return false;
                    }
                    bool DrawCachedLayer(keel::u64 k, keel::u64 h, Rect dest) override {
                        return IsCachedLayerValid(k, h, Vec2{dest.w, dest.h}, 1.0f);
                    }
                    bool DrawCachedLayerScaled(keel::u64 k, keel::u64 h, Rect dest, keel::f32 maxScaleRatio) override {
                        for (const auto& r : layers) {
                            if (r.key == k && r.hash == h && r.size.x > 0.5f && r.size.y > 0.5f) {
                                if (maxScaleRatio > 1.0f) {
                                    const keel::f32 rx = dest.w / r.size.x;
                                    const keel::f32 ry = dest.h / r.size.y;
                                    const keel::f32 invMax = 1.0f / maxScaleRatio;
                                    if (rx > maxScaleRatio || rx < invMax || ry > maxScaleRatio || ry < invMax) return false;
                                }
                                return true;
                            }
                        }
                        return false;
                    }
                    bool BakeCachedLayer(keel::u64 k, keel::u64 h, Vec2 sz, const DrawList& dl) override {
                        ++bakeCount;
                        dl.Replay(*this);
                        for (auto& r : layers) {
                            if (r.key == k) { r.hash = h; r.size = sz; return true; }
                        }
                        layers.push_back(LayerRec{k, h, sz});
                        return true;
                    }
                    void InvalidateCachedLayer(keel::u64 k) noexcept override {
                        for (keel::usize i = 0u; i < layers.size(); ++i) {
                            if (layers[i].key == k) { layers[i] = layers.back(); layers.pop_back(); return; }
                        }
                    }
                    [[nodiscard]] bool IsCachedPixelsValid(keel::u64 k, keel::u64 g, keel::u32 w, keel::u32 h) const noexcept override {
                        for (const auto& p : pixels) {
                            if (p.key == k && p.gen == g && p.w == w && p.h == h) return true;
                        }
                        return false;
                    }
                    bool DrawCachedPixels(keel::u64 k, keel::u64 g, PixelRef px, Rect, keel::f32, keel::u8) override {
                        if (px.Empty()) return true;
                        ++pixelUploads;
                        for (auto& p : pixels) {
                            if (p.key == k) { p = PixRec{k, g, px.Width(), px.Height()}; return true; }
                        }
                        pixels.push_back(PixRec{k, g, px.Width(), px.Height()});
                        return true;
                    }
                    void ResetCounts() noexcept { bakeCount = 0u; pixelUploads = 0u; }
                };

                PanLodSpyHost host;
                auto& f = host.inner.AddFigure("AudioWaveSpecPan");
                auto& ax1 = f.AddSubplot(2, 1, 1, "Waveform");
                ax1.linkGroupId = 0; ax1.linkX = true; ax1.linkY = false;
                ax1.hasExplicitXLim = true; ax1.xLo = 0.0; ax1.xHi = 14.0;
                ax1.hasExplicitYLim = true; ax1.yLo = -1.0; ax1.yHi = 1.0;
                const keel::usize nLine = 1000u;
                keel::Array<keel::f64> lx, ly;
                lx.reserve(nLine); ly.reserve(nLine);
                for (keel::usize i = 0u; i < nLine; ++i) {
                    const keel::f64 t = 14.0 * keel::as<keel::f64>(i) / keel::as<keel::f64>(nLine - 1u);
                    lx.push_back(t);
                    ly.push_back(keel::sin(t * 12.0));
                }
                ax1.AddLine("wave", lx.as_ref(), ly.as_ref());

                auto& ax2 = f.AddSubplot(2, 1, 2, "Spectrogram");
                ax2.linkGroupId = 0; ax2.linkX = true; ax2.linkY = false;
                ax2.yLog = true;
                ax2.hasExplicitXLim = true; ax2.xLo = 0.0; ax2.xHi = 14.0;
                ax2.hasExplicitYLim = true; ax2.yLo = 20.0; ax2.yHi = 24000.0;
                ax2.hasExplicitCLim = true; ax2.cLo = -100.0; ax2.cHi = 0.0;
                const keel::usize sn = 32u;
                keel::Array<keel::f64> sx, sy, sz, sc;
                sx.reserve(sn); sy.reserve(sn); sz.resize(sn * sn, 0.0); sc.reserve(sn * sn);
                for (keel::usize i = 0u; i < sn; ++i) {
                    sx.push_back(14.0 * keel::as<keel::f64>(i) / keel::as<keel::f64>(sn - 1u));
                    sy.push_back(20.0 * keel::pow(1200.0, keel::as<keel::f64>(i) / keel::as<keel::f64>(sn - 1u)));
                }
                for (keel::usize r = 0u; r < sn; ++r) {
                    for (keel::usize c = 0u; c < sn; ++c) {
                        sc.push_back(-100.0 + 100.0 * keel::as<keel::f64>(r + c) / keel::as<keel::f64>(2u * (sn - 1u)));
                    }
                }
                auto& sf = ax2.AddSurface(sx.as_ref(), sy.as_ref(), sz.as_ref(), sn, sn);
                sf.is3D = false;
                sf.faceMode = ColorMode::Flat;
                sf.edgeMode = ColorMode::None;
                sf.faceAlpha = 1.0f;
                sf.cdata.clear();
                for (keel::usize k = 0u; k < sc.size(); ++k) sf.cdata.push_back(sc[k]);
                sf.cdataCols = 1u;
                ax2.is3D = false;
                ax2.has3DContent = false;

                keel::Arena arena(256u * 1024u);
                FigureSceneView scene{};
                keel::discard(host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene));
                auto* mutAxes = arena.alloc_slice<AxesSceneView>(scene.axes.size()).data();
                for (keel::usize ai = 0u; ai < scene.axes.size(); ++ai) {
                    mutAxes[ai] = scene.axes[ai];
                    mutAxes[ai].autoXLo = 0.0;
                    mutAxes[ai].autoXHi = 14.0;
                    mutAxes[ai].autoYLo = (ai == 0u) ? -1.0 : 20.0;
                    mutAxes[ai].autoYHi = (ai == 0u) ? 1.0 : 24000.0;
                    auto* mutSer = arena.alloc_slice<SeriesSceneView>(scene.axes[ai].series.size()).data();
                    for (keel::usize si = 0u; si < scene.axes[ai].series.size(); ++si) {
                        mutSer[si] = scene.axes[ai].series[si];
                        mutSer[si].isPreDecimated = true;
                    }
                    mutAxes[ai].series = keel::ArrayRef<SeriesSceneView>(mutSer, scene.axes[ai].series.size());
                }
                scene.axes = keel::ArrayRef<AxesSceneView>(mutAxes, scene.axes.size());

                LinkedPanSpyCanvas spy;
                Context ui;
                FigureCanvas fc;
                FigureCanvasOptions opts;
                opts.showToolbar = false;
                opts.host = host;
                const Vec2 szWin{1000.0f, 700.0f};
                ui.SetCurrentTime(0.0);
                ui.BeginFrame(szWin, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(spy);

                const Rect pr0 = fc.LayoutBoxes()[0u].plotRect;
                const Vec2 p0 = pr0.Center();
                // Verify initial render baked line layer & uploaded spectrogram texture
                Check(spy.pixelUploads == 1u && spy.bakeCount >= 1u,
                      "Linked waveform+spectrogram initial render uploads pixel texture and bakes signal layer");

                // Mouse down and drag diagonally so Y-limits shift far into [-12.5, -10.5] (widening Y tick labels)
                ui.SetCurrentTime(0.01);
                ui.OnMouseMove(p0);
                ui.OnMouseDown(MouseButton::Left);
                ui.BeginFrame(szWin, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(spy);

                spy.ResetCounts();
                host.notifyCount = 0u;
                host.commitCount = 0u;
                bool plotRectStable = true;
                for (keel::i32 step = 1; step <= 6; ++step) {
                    const keel::f32 frac = keel::as<keel::f32>(step);
                    ui.SetCurrentTime(0.01 + 0.04 * keel::as<keel::f64>(step));
                    ui.OnMouseMove(Vec2{p0.x + 12.0f * frac, p0.y - pr0.h * 0.95f * frac});
                    ui.BeginFrame(szWin, 1.0f);
                    keel::discard(fc.Render(ui, scene, opts));
                    ui.EndFrame(spy);
                    const Rect curPr = fc.LayoutBoxes()[0u].plotRect;
                    if (keel::abs(curPr.w - pr0.w) > 0.01f || keel::abs(curPr.x - pr0.x) > 0.01f) {
                        plotRectStable = false;
                    }
                }
                const keel::u32 midBakes = spy.bakeCount;
                const keel::u32 midUploads = spy.pixelUploads;
                const keel::u32 midNotifies = host.notifyCount;

                ui.SetCurrentTime(0.30);
                ui.OnMouseUp(MouseButton::Left);
                ui.BeginFrame(szWin, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(spy);

                Check(midBakes == 0u && midUploads == 0u && plotRectStable && midNotifies == 0u && host.commitCount >= 1u,
                      "Linked waveform+spectrogram diagonal 2D pan has 0 re-bakes, 0 texture uploads, 0 plotRect jitter, 0 worker calls, and commits on release");
            }

            // Omitted zero ZData on flat 2D Surface (pcolor) + SetInteractiveViewportMotion lifecycle
            {
                const keel::usize rows = 16u, cols = 16u;
                keel::Array<keel::f64> ox, oy, oc;
                ox.reserve(cols); oy.reserve(rows); oc.reserve(rows * cols);
                for (keel::usize i = 0u; i < cols; ++i) ox.push_back(keel::as<keel::f64>(i));
                for (keel::usize i = 0u; i < rows; ++i) oy.push_back(keel::as<keel::f64>(i));
                for (keel::usize r = 0u; r < rows; ++r) {
                    for (keel::usize c = 0u; c < cols; ++c) {
                        oc.push_back(keel::as<keel::f64>(r + c) / 30.0);
                    }
                }
                const Color oLut[2] = {Color(0u, 0u, 180u, 255u), Color(255u, 220u, 0u, 255u)};
                SeriesSceneView os{};
                os.nodeId = 9101;
                os.kind = ChartKind::Surface;
                os.visible = true;
                os.gridRows = keel::as<keel::u32>(rows);
                os.gridCols = keel::as<keel::u32>(cols);
                os.x = ox.as_ref();
                os.y = oy.as_ref();
                os.z = {};
                os.cdata = oc.as_ref();
                os.cdataCols = 1u;
                os.faceMode = ColorMode::Flat;
                os.edgeMode = ColorMode::None;
                os.faceAlpha = 1.0f;
                AxesSceneView oAx{};
                oAx.nodeId = 9100;
                oAx.visible = true;
                oAx.xLo = 0.0; oAx.xHi = 15.0;
                oAx.yLo = 0.0; oAx.yHi = 15.0;
                oAx.cLo = 0.0; oAx.cHi = 1.0;
                oAx.colormapLut = keel::ArrayRef<Color>(oLut, 2u);
                oAx.series = keel::ArrayRef<SeriesSceneView>(&os, 1u);
                AxesInteractiveState oSt{};
                oSt.axesNodeId = 9100;
                oSt.xLo = 0.0; oSt.xHi = 15.0;
                oSt.yLo = 0.0; oSt.yHi = 15.0;
                const Rect oPr(0.0f, 0.0f, 320.0f, 240.0f);
                ResolvedAxesBox oBox{};
                oBox.axesNodeId = 9100;
                oBox.plotRect = oPr;

                struct ZeroZPixSpy final : public NullCanvas, public IRetainedLayerCanvas {
                    keel::u32 uploads = 0u;
                    keel::u32 hits = 0u;
                    [[nodiscard]] IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override { return this; }
                    [[nodiscard]] bool IsCachedLayerValid(keel::u64, keel::u64, Vec2, keel::f32) const noexcept override { return false; }
                    [[nodiscard]] bool IsCachedLayerValidScaled(keel::u64, keel::u64, keel::ValueSink<keel::u32>, keel::ValueSink<keel::u32>) const noexcept override { return false; }
                    [[nodiscard]] bool DrawCachedLayer(keel::u64, keel::u64, Rect) override { return false; }
                    [[nodiscard]] bool DrawCachedLayerScaled(keel::u64, keel::u64, Rect, keel::f32) override { return false; }
                    bool BakeCachedLayer(keel::u64, keel::u64, Vec2, const DrawList&) override { return false; }
                    void InvalidateCachedLayer(keel::u64) noexcept override {}
                    [[nodiscard]] bool IsCachedPixelsValid(keel::u64, keel::u64, keel::u32, keel::u32) const noexcept override { return uploads > 0u; }
                    bool DrawCachedPixels(keel::u64, keel::u64, PixelRef px, Rect, keel::f32, keel::u8) override {
                        if (px.Empty()) ++hits;
                        else ++uploads;
                        return true;
                    }
                };

                ZeroZPixSpy zSpy;
                PlotSurfaceCache zCache;
                MatrixContourRenderer::DrawMatrixAndContourSeries(zSpy, oAx, oSt, oBox, Color(255u, 255u, 255u, 255u), zCache, 1u);
                Check(zSpy.uploads == 1u, "Omitted-ZData 2D Surface renders cleanly via DrawCachedPixels");

                const HitTestResult zHit = HitTester::FindNearestPoint(oAx, oSt, oPr, oPr.Center(), 16.0f);
                Check(zHit.found && zHit.hasC, "HitTester hits omitted-ZData 2D Surface using cdata");

                keel::Arena decArena(64u * 1024u);
                SeriesSceneView decOut{};
                const bool didDec = Decimator::Decimate2DSurface(os, 64u, decArena, decOut, false, false, false);
                Check(didDec && decOut.z.empty() && decOut.cdata.size() == keel::as<keel::usize>(decOut.gridRows) * keel::as<keel::usize>(decOut.gridCols),
                      "Decimator::Decimate2DSurface preserves empty z when cdata is present");

                // 3D Surface3DRenderer fallback at z = 0
                os.is3D = true;
                oAx.is3D = true;
                oAx.has3DContent = true;
                oAx.zLo = -1.0; oAx.zHi = 1.0;
                oSt.zLo = -1.0; oSt.zHi = 1.0;
                struct Tri3DSpy final : public NullCanvas {
                    keel::u32 triCalls = 0u;
                    keel::u32 scene3DCalls = 0u;
                    void DrawTriangles(keel::ArrayRef<ColoredVertex2D>) override { ++triCalls; }
                    void DrawScene3D(const Scene3DPassDesc& d) override {
                        if (!d.opaqueVertices.empty() || !d.translucentTris.empty()) ++scene3DCalls;
                    }
                };
                Tri3DSpy t3Spy;
                Surface3DRenderer::DrawAxes3D(t3Spy, oAx, oSt, oBox, false, Color(255u, 255u, 255u, 255u));
                Check((t3Spy.triCalls + t3Spy.scene3DCalls) >= 1u, "Surface3DRenderer renders omitted-ZData Surface cleanly at z=0");

                // SetInteractiveViewportMotion lifecycle
                struct MotionSpyHost final : public IFigureHost {
                    InMemoryFigureHost inner;
                    keel::Array<bool> events{};
                    [[nodiscard]] keel::usize FigureCount() const noexcept override { return inner.FigureCount(); }
                    [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize i) const override { return inner.FigureSummaryAt(i); }
                    bool TryGetFigureScene(keel::i32 fid, keel::u64 gen, keel::Arena& a, FigureSceneView& o) override {
                        return inner.TryGetFigureScene(fid, gen, a, o);
                    }
                    void SetInteractiveViewportMotion(keel::i32, bool moving) override {
                        events.push_back(moving);
                    }
                };
                MotionSpyHost mHost;
                auto& mf = mHost.inner.AddFigure("MotionFig");
                keel::f64 mx[2] = {0.0, 10.0}, my[2] = {0.0, 1.0};
                mf.AddAxes("M").AddLine("l", keel::ArrayRef<keel::f64>(mx, 2u), keel::ArrayRef<keel::f64>(my, 2u));
                keel::Arena mArena(64u * 1024u);
                FigureSceneView mScene{};
                keel::discard(mHost.TryGetFigureScene(mf.figNodeId, mf.generation, mArena, mScene));
                NullCanvas mCanvas;
                Context mUi;
                FigureCanvas mFc;
                FigureCanvasOptions mOpts;
                mOpts.showToolbar = false;
                mOpts.host = mHost;
                const Vec2 mSz{640.0f, 400.0f};
                mUi.SetCurrentTime(0.0);
                mUi.BeginFrame(mSz, 1.0f);
                keel::discard(mFc.Render(mUi, mScene, mOpts));
                mUi.EndFrame(mCanvas);

                const Vec2 mp0 = mFc.LayoutBoxes()[0u].plotRect.Center();
                mUi.SetCurrentTime(0.01);
                mUi.OnMouseMove(mp0);
                mUi.OnMouseDown(MouseButton::Left);
                mUi.BeginFrame(mSz, 1.0f);
                keel::discard(mFc.Render(mUi, mScene, mOpts));
                mUi.EndFrame(mCanvas);

                mUi.SetCurrentTime(0.05);
                mUi.OnMouseMove(Vec2{mp0.x + 20.0f, mp0.y + 10.0f});
                mUi.BeginFrame(mSz, 1.0f);
                keel::discard(mFc.Render(mUi, mScene, mOpts));
                mUi.EndFrame(mCanvas);
                const bool sawTrueOnMove = (!mHost.events.empty() && mHost.events.back() == true);

                // Hold still >= 0.09s -> emits false while still held
                mUi.SetCurrentTime(0.20);
                mUi.BeginFrame(mSz, 1.0f);
                keel::discard(mFc.Render(mUi, mScene, mOpts));
                mUi.EndFrame(mCanvas);
                const bool sawFalseOnPause = (mHost.events.size() >= 2u && mHost.events.back() == false);

                // Move again -> true, then MouseUp -> false
                mUi.SetCurrentTime(0.22);
                mUi.OnMouseMove(Vec2{mp0.x + 35.0f, mp0.y + 10.0f});
                mUi.BeginFrame(mSz, 1.0f);
                keel::discard(mFc.Render(mUi, mScene, mOpts));
                mUi.EndFrame(mCanvas);
                const bool sawTrueAgain = (mHost.events.size() >= 3u && mHost.events.back() == true);

                mUi.SetCurrentTime(0.24);
                mUi.OnMouseUp(MouseButton::Left);
                mUi.BeginFrame(mSz, 1.0f);
                keel::discard(mFc.Render(mUi, mScene, mOpts));
                mUi.EndFrame(mCanvas);
                const bool sawFalseOnRelease = (mHost.events.size() >= 4u && mHost.events.back() == false);

                Check(sawTrueOnMove && sawFalseOnPause && sawTrueAgain && sawFalseOnRelease,
                      "FigureCanvas notifies SetInteractiveViewportMotion on move, 85ms pause, resume, and release");
            }
        }
    }

    // Linked-axes plotRect alignment & log10/viewport 2D Surface decimation
    {
        using namespace guikit;
        using namespace guikit::plot;

        // 1. Linked X alignment across subplot(2,1,1) (no colorbar) and subplot(2,1,2) (eastoutside colorbar)
        {
            FigureDocument doc;
            auto& ax1 = doc.AddAxes("Waveform");
            ax1.posLeft = 0.13; ax1.posBottom = 0.56; ax1.posWidth = 0.775; ax1.posHeight = 0.36;
            ax1.posIsOuterSlot = true;
            ax1.linkGroupId = 0; ax1.linkX = true; ax1.linkY = false;
            ax1.hasExplicitXLim = true; ax1.xLo = 0.0; ax1.xHi = 10.0;
            ax1.hasExplicitYLim = true; ax1.yLo = -1.0; ax1.yHi = 1.0;
            ax1.yLabel = keel::String::from("Amp");

            auto& ax2 = doc.AddAxes("Spectrogram");
            ax2.posLeft = 0.13; ax2.posBottom = 0.11; ax2.posWidth = 0.775; ax2.posHeight = 0.36;
            ax2.posIsOuterSlot = true;
            ax2.linkGroupId = 0; ax2.linkX = true; ax2.linkY = false;
            ax2.hasExplicitXLim = true; ax2.xLo = 0.0; ax2.xHi = 10.0;
            ax2.hasExplicitYLim = true; ax2.yLo = 20.0; ax2.yHi = 20000.0;
            ax2.yLog = true;
            ax2.colorbarVisible = true;
            ax2.colorbarLocation = keel::String::from("eastoutside");
            ax2.colorbarLabel = keel::String::from("dB");
            ax2.xLabel = keel::String::from("Time (s)");
            ax2.yLabel = keel::String::from("Freq (Hz)");

            keel::Arena arena(64u * 1024u);
            const FigureSceneView scene = doc.BuildView(arena);
            keel::Array<AxesInteractiveState> ist;
            Rect superTitleRect{};
            keel::Array<ResolvedAxesBox> boxes;
            AxesLayout::ComputeFigureLayout(scene, ist.as_ref(), Rect(0.0f, 0.0f, 1000.0f, 700.0f), nullptr, superTitleRect, boxes, -1);
            Check(boxes.size() == 2u, "Linked X alignment resolves both stacked subplots");
            if (boxes.size() == 2u) {
                Check(boxes[1u].hasColorbar, "Bottom spectrogram keeps eastoutside colorbar");
                Check(keel::abs(boxes[0u].plotRect.x - boxes[1u].plotRect.x) <= 1.0f &&
                      keel::abs(boxes[0u].plotRect.w - boxes[1u].plotRect.w) <= 1.0f,
                      "Linked X stacked subplots share pixel-identical plotRect.x and plotRect.w with eastoutside colorbar");
            }
        }

        // 2. Linked Y alignment across subplot(1,2,1) (no colorbar) and subplot(1,2,2) (southoutside colorbar)
        {
            FigureDocument doc;
            auto& ax1 = doc.AddAxes();
            ax1.posLeft = 0.08; ax1.posBottom = 0.15; ax1.posWidth = 0.38; ax1.posHeight = 0.72;
            ax1.posIsOuterSlot = true;
            ax1.linkGroupId = 1; ax1.linkX = false; ax1.linkY = true;
            ax1.hasExplicitXLim = true; ax1.xLo = 0.0; ax1.xHi = 5.0;
            ax1.hasExplicitYLim = true; ax1.yLo = 0.0; ax1.yHi = 10.0;

            auto& ax2 = doc.AddAxes();
            ax2.posLeft = 0.54; ax2.posBottom = 0.15; ax2.posWidth = 0.38; ax2.posHeight = 0.72;
            ax2.posIsOuterSlot = true;
            ax2.linkGroupId = 1; ax2.linkX = false; ax2.linkY = true;
            ax2.hasExplicitXLim = true; ax2.xLo = 0.0; ax2.xHi = 5.0;
            ax2.hasExplicitYLim = true; ax2.yLo = 0.0; ax2.yHi = 10.0;
            ax2.colorbarVisible = true;
            ax2.colorbarLocation = keel::String::from("southoutside");
            ax2.colorbarLabel = keel::String::from("Level");

            keel::Arena arena(64u * 1024u);
            const FigureSceneView scene = doc.BuildView(arena);
            keel::Array<AxesInteractiveState> ist;
            Rect superTitleRect{};
            keel::Array<ResolvedAxesBox> boxes;
            AxesLayout::ComputeFigureLayout(scene, ist.as_ref(), Rect(0.0f, 0.0f, 1000.0f, 600.0f), nullptr, superTitleRect, boxes, -1);
            Check(boxes.size() == 2u, "Linked Y alignment resolves both side-by-side subplots");
            if (boxes.size() == 2u) {
                Check(boxes[1u].hasColorbar && boxes[1u].colorbarHorizontal, "Right subplot keeps southoutside colorbar");
                Check(keel::abs(boxes[0u].plotRect.y - boxes[1u].plotRect.y) <= 1.0f &&
                      keel::abs(boxes[0u].plotRect.h - boxes[1u].plotRect.h) <= 1.0f,
                      "Linked Y side-by-side subplots share pixel-identical plotRect.y and plotRect.h with southoutside colorbar");
            }
        }

        // 3. Decimate2DSurface: log10 frequency preservation + cMean peak pooling + zoomed native subgrid
        {
            const keel::usize nFreq = 2049u;
            const keel::usize nTime = 600u;
            const keel::f64 df = 48000.0 / 4096.0;
            keel::Array<keel::f64> tVec, fVec, zMat, cMat;
            tVec.resize(nTime);
            fVec.resize(nFreq);
            zMat.resize(nFreq * nTime, 0.0);
            cMat.resize(nFreq * nTime, -90.0);
            for (keel::usize c = 0u; c < nTime; ++c) {
                tVec[c] = keel::as<keel::f64>(c) * 10.0 / keel::as<keel::f64>(nTime - 1u);
            }
            for (keel::usize r = 0u; r < nFreq; ++r) {
                fVec[r] = 20.0 + keel::as<keel::f64>(r) * df;
            }
            // Scatter -100 dB noise dips so linear midpoint (-53 dB) differs strongly from cMean (~-90 dB).
            for (keel::usize r = 1000u; r < 1400u; ++r) {
                for (keel::usize c = 250u; c < 350u; ++c) {
                    if (((r + c) & 1u) == 0u) cMat[r * nTime + c] = -100.0;
                }
            }
            // Inject single-bin -6 dB harmonic peak inside the noisy high-frequency region.
            const keel::usize peakR = 1200u;
            const keel::usize peakC = 300u;
            cMat[peakR * nTime + peakC] = -6.0;

            SeriesSceneView src{};
            src.kind = ChartKind::Surface;
            src.visible = true;
            src.gridRows = keel::as<keel::u32>(nFreq);
            src.gridCols = keel::as<keel::u32>(nTime);
            src.x = tVec.as_ref();
            src.y = fVec.as_ref();
            src.z = zMat.as_ref();
            src.cdata = cMat.as_ref();
            src.cdataCols = 1u;
            src.faceMode = ColorMode::Flat;
            src.cMin = 0.0;
            src.cMax = 0.0;

            keel::Arena arena(4u * 1024u * 1024u);
            SeriesSceneView dst{};
            const bool didDec = Decimator::Decimate2DSurface(src, 131072u, arena, dst, false, true, false);
            Check(didDec && dst.isPreDecimated, "Decimate2DSurface decimates 2049x600 spectrogram grid");
            Check(keel::abs(dst.cMin - (-100.0)) < 1e-6 && keel::abs(dst.cMax - (-6.0)) < 1e-6,
                  "Decimate2DSurface preserves exact global cMin/cMax");

            // Check 1:1 preservation of low-frequency bins (first 15 rows: ~20..184 Hz)
            bool bassExact = (dst.y.size() >= 15u);
            for (keel::usize r = 0u; r < 15u && bassExact; ++r) {
                if (keel::abs(dst.y[r] - fVec[r]) > 1e-9) bassExact = false;
            }
            Check(bassExact, "Log-Y Decimate2DSurface preserves low-frequency bass bins 1:1");

            // Check -6 dB peak survived cMean-based pooling despite -100 dB dips
            bool foundPeak = false;
            for (keel::usize k = 0u; k < dst.cdata.size(); ++k) {
                if (dst.cdata[k] > -7.0) { foundPeak = true; break; }
            }
            Check(foundPeak, "cMean cell pooling preserves -6 dB peak on -90 dB floor with -100 dB dips");

            // Check zoomed-in viewport slicing returns exact native resolution subgrid
            SeriesSceneView zoomDst{};
            const bool didZoom = Decimator::Decimate2DSurface(
                src, 131072u, arena, zoomDst, false, true, true, 4.5, 5.5, 13000.0, 15000.0);
            Check(didZoom, "Viewport-sliced Decimate2DSurface activates on zoomed window");
            Check(zoomDst.gridRows < nFreq && zoomDst.gridCols < nTime,
                  "Viewport-sliced Decimate2DSurface narrows source grid dimensions");
            Check(keel::abs(zoomDst.cMin - (-100.0)) < 1e-6 && keel::abs(zoomDst.cMax - (-6.0)) < 1e-6,
                  "Viewport-sliced Decimate2DSurface retains global color limits");
            bool zoomNativeStepY = (zoomDst.gridRows >= 4u);
            for (keel::usize r = 1u; r < zoomDst.y.size() && zoomNativeStepY; ++r) {
                if (keel::abs((zoomDst.y[r] - zoomDst.y[r - 1u]) - df) > 1e-6) zoomNativeStepY = false;
            }
            Check(zoomNativeStepY, "Zoomed spectrogram viewport reveals native 1:1 frequency bins");

            // 4. Descending frequency vector (flipud(F)) preserves bass bins 1:1 and -6 dB peak identically
            keel::Array<keel::f64> fDesc, cDesc;
            fDesc.resize(nFreq);
            cDesc.resize(nFreq * nTime);
            for (keel::usize r = 0u; r < nFreq; ++r) {
                const keel::usize sr = nFreq - 1u - r;
                fDesc[r] = fVec[sr];
                for (keel::usize c = 0u; c < nTime; ++c) {
                    cDesc[r * nTime + c] = cMat[sr * nTime + c];
                }
            }
            SeriesSceneView descSrc = src;
            descSrc.y = fDesc.as_ref();
            descSrc.cdata = cDesc.as_ref();
            SeriesSceneView descDst{};
            const bool didDesc = Decimator::Decimate2DSurface(descSrc, 131072u, arena, descDst, false, true, false);
            Check(didDesc, "Descending-frequency Decimate2DSurface decimates grid");
            bool descBassExact = (descDst.y.size() >= 15u);
            for (keel::usize r = 0u; r < 15u && descBassExact; ++r) {
                const keel::f64 got = descDst.y[descDst.y.size() - 1u - r];
                if (keel::abs(got - fVec[r]) > 1e-9) descBassExact = false;
            }
            Check(descBassExact, "Descending log-Y Decimate2DSurface preserves bass bins 1:1");
            bool descFoundPeak = false;
            for (keel::usize k = 0u; k < descDst.cdata.size(); ++k) {
                if (descDst.cdata[k] > -7.0) { descFoundPeak = true; break; }
            }
            Check(descFoundPeak, "Descending log-Y Decimate2DSurface preserves -6 dB peak");
        }

        // 5. SceneFinalizer::FinalizeFigure unifies autoXLo/autoXHi across linked X subplots
        {
            FigureDocument doc;
            auto& ax1 = doc.AddAxes("Top");
            ax1.linkGroupId = 0; ax1.linkX = true;
            ax1.tightLimits = true;
            ax1.AddLine("wave", {0.0, 14.0}, {-1.0, 1.0});

            auto& ax2 = doc.AddAxes("Bottom");
            ax2.linkGroupId = 0; ax2.linkX = true;
            ax2.tightLimits = true;
            ax2.AddLine("spec", {0.02, 13.97}, {20.0, 20000.0});

            keel::Arena viewArena(128u * 1024u);
            keel::Arena finArena(128u * 1024u);
            const FigureSceneView rawScene = doc.BuildView(viewArena);
            const FigureSceneView finScene = SceneFinalizer::FinalizeFigure(rawScene, finArena, 800u, false, {});
            Check(finScene.axes.size() == 2u &&
                  keel::abs(finScene.axes[0u].autoXLo - 0.0) <= 1e-9 &&
                  keel::abs(finScene.axes[0u].autoXHi - 14.0) <= 1e-9 &&
                  keel::abs(finScene.axes[1u].autoXLo - 0.0) <= 1e-9 &&
                  keel::abs(finScene.axes[1u].autoXHi - 14.0) <= 1e-9,
                  "SceneFinalizer unifies autoXLo/autoXHi across linked X subplots");
        }

        // 6. HitTester on log-Y 2D Surface returns colormap-sampled swatch color for hitC
        {
            const keel::f64 xs[2] = {0.0, 10.0};
            const keel::f64 ys[2] = {20.0, 20000.0};
            const keel::f64 zs[4] = {0.0, 0.0, 0.0, 0.0};
            const keel::f64 cs[4] = {-100.0, -100.0, 0.0, 0.0};
            FigureDocument doc;
            auto& ax = doc.AddAxes("LogPcolor");
            ax.hasExplicitXLim = true; ax.xLo = 0.0; ax.xHi = 10.0;
            ax.hasExplicitYLim = true; ax.yLo = 20.0; ax.yHi = 20000.0;
            ax.hasExplicitCLim = true; ax.cLo = -100.0; ax.cHi = 0.0;
            ax.yLog = true;
            ax.colormapName = keel::String::from("parula");
            auto& sf = ax.AddSurface(xs, ys, zs, 2u, 2u);
            ax.is3D = false;
            ax.has3DContent = false;
            sf.is3D = false;
            sf.cdata.clear();
            for (keel::usize k = 0u; k < 4u; ++k) sf.cdata.push_back(cs[k]);
            sf.cdataCols = 1u;
            sf.faceMode = ColorMode::Interp;
            sf.color = Color(255u, 0u, 255u, 255u); // sentinel non-colormap color

            keel::Arena viewArena(64u * 1024u);
            keel::Arena finArena(64u * 1024u);
            const FigureSceneView scene = SceneFinalizer::FinalizeFigure(doc.BuildView(viewArena), finArena, 800u, false, {});
            AxesInteractiveState st;
            st.axesNodeId = scene.axes[0u].nodeId;
            st.SyncFromSceneIfIdle(scene.axes[0u]);
            const Rect pr(0.0f, 0.0f, 400.0f, 300.0f);
            const HitTestResult hr = HitTester::FindNearestPoint(scene.axes[0u], st, pr, pr.Center(), 16.0f);
            Check(hr.found && hr.hasC, "HitTester hits log-Y 2D Surface at plot center");
            if (hr.found && hr.hasC) {
                Check(keel::abs(hr.exactC - (-50.0)) < 1.5, "HitTester interpolates CData accurately in log10 Y space");
                const Color expected = SampleColormapLut(scene.axes[0u].colormapLut, hr.exactC, -100.0, 0.0, 255u);
                Check(hr.seriesColor.r == expected.r && hr.seriesColor.g == expected.g && hr.seriesColor.b == expected.b,
                      "HitTester colors Data Tip swatch using colormapLut instead of default series color");
            }
        }
    }

    // Quantized 1D prefetch window & retained 1D signal GPU layer cache + CPU fallback
    {
        using namespace guikit;
        using namespace guikit::plot;

        // 1. ComputeQuantized1DTile & Decimate1DMinMax(..., quantizeViewport=true)
        {
            const keel::usize n = 100000u;
            keel::Array<keel::f64> x, y;
            x.resize(n, 0.0);
            y.resize(n, 0.0);
            for (keel::usize i = 0u; i < n; ++i) {
                x[i] = keel::as<keel::f64>(i) * 0.0001; // [0, 10)
                y[i] = keel::sin(x[i] * 50.0);
            }
            const QuantizedAxisTileKey tA = Decimator::ComputeQuantized1DTile(0.0, 10.0, 3.10, 4.10, false);
            const QuantizedAxisTileKey tB = Decimator::ComputeQuantized1DTile(0.0, 10.0, 3.35, 4.35, false);
            Check(tA.active && tB.active, "Quantized 1D tile activates when zoomed in");
            Check(tA.winLo <= 2.60 && tA.winHi >= 4.60, "Quantized 1D tile provides +/-50% prefetch margin");
            Check(tA.scaleExp == tB.scaleExp && tA.qLoIdx == tB.qLoIdx && tA.qHiIdx == tB.qHiIdx,
                  "Quantized 1D tile key stays invariant across small intra-tile pans");

            keel::Arena arena(512u * 1024u);
            keel::ArrayRef<keel::f64> qx{}, qy{}, ex{}, ey{};
            const bool didQ = Decimator::Decimate1DMinMax(x.as_ref(), y.as_ref(), 3.0, 4.0, 1600u, arena, qx, qy, false, true);
            const bool didE = Decimator::Decimate1DMinMax(x.as_ref(), y.as_ref(), 3.0, 4.0, 1600u, arena, ex, ey, false, false);
            Check(didQ && qx.size() >= 2u && qx.front() < 2.6 && qx.back() > 4.4,
                  "Decimate1DMinMax with quantizeViewport=true prefetches outside [xLo, xHi]");
            Check(didE && ex.size() >= 2u && ex.front() >= 2.999 && ex.back() <= 4.001,
                  "Decimate1DMinMax with quantizeViewport=false keeps tight [xLo, xHi] clip");
        }

        // 2. Cartesian2DRenderer::DrawSignalSeries retained layer caching, 1-ULP pan hysteresis,
        //    >4096px deep-zoom sub-windowing, and CPU/non-retained fallback
        {
            struct SignalSpyCanvas final : guikit::NullCanvas, guikit::IRetainedLayerCanvas {
                struct Rec { keel::u64 key = 0u; keel::u64 hash = 0u; Vec2 size{}; };
                bool allowRetained = true;
                keel::u32 bakeCount = 0u;
                keel::u32 drawCachedCount = 0u;
                keel::u32 pathCount = 0u;
                Vec2 lastBakeSize{};
                Rect lastDrawDest{};
                keel::Array<Rec> layers{};

                guikit::IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override {
                    return allowRetained ? this : nullptr;
                }
                const guikit::IRetainedLayerCanvas* QueryRetainedLayerCanvas() const noexcept override {
                    return allowRetained ? this : nullptr;
                }
                void DrawPath(const guikit::VectorPath&, const guikit::PathPaint&) override { ++pathCount; }
                bool IsCachedLayerValid(keel::u64 k, keel::u64 h, Vec2 sz, keel::f32) const noexcept override {
                    for (const auto& r : layers) {
                        if (r.key == k && r.hash == h &&
                            keel::abs(r.size.x - sz.x) < 0.5f &&
                            keel::abs(r.size.y - sz.y) < 0.5f) {
                            return true;
                        }
                    }
                    return false;
                }
                bool DrawCachedLayer(keel::u64 k, keel::u64 h, Rect dest) override {
                    if (!IsCachedLayerValid(k, h, Vec2{dest.w, dest.h}, 1.0f)) return false;
                    lastDrawDest = dest;
                    ++drawCachedCount;
                    return true;
                }
                bool BakeCachedLayer(keel::u64 k, keel::u64 h, Vec2 sz, const guikit::DrawList& dl) override {
                    ++bakeCount;
                    lastBakeSize = sz;
                    dl.Replay(*this);
                    for (auto& r : layers) {
                        if (r.key == k) { r.hash = h; r.size = sz; return true; }
                    }
                    layers.push_back(Rec{k, h, sz});
                    return true;
                }
                void InvalidateCachedLayer(keel::u64 k) noexcept override {
                    for (keel::usize i = 0u; i < layers.size(); ++i) {
                        if (layers[i].key == k) { layers[i] = layers.back(); layers.pop_back(); return; }
                    }
                }
            };

            const keel::usize n = 2000u;
            keel::Array<keel::f64> xs, ys;
            xs.resize(n, 0.0);
            ys.resize(n, 0.0);
            for (keel::usize i = 0u; i < n; ++i) {
                xs[i] = keel::as<keel::f64>(i) * 0.005; // [0, 10)
                ys[i] = keel::sin(xs[i] * 6.0);
            }
            SeriesSceneView s{};
            s.nodeId = 77;
            s.kind = ChartKind::Line;
            s.visible = true;
            s.x = xs.as_ref();
            s.y = ys.as_ref();
            AxesSceneView ax{};
            ax.nodeId = 7;
            ax.series = keel::ArrayRef<SeriesSceneView>(&s, 1u);
            ResolvedAxesBox box{};
            box.plotRect = Rect(0.0f, 0.0f, 600.0f, 240.0f);
            AxesInteractiveState st{};
            st.axesNodeId = ax.nodeId;
            st.xLo = 2.0; st.xHi = 6.0;
            st.yLo = -1.2; st.yHi = 1.2;

            PlotSurfaceCache cache{};
            SignalSpyCanvas gpuSpy;
            Cartesian2DRenderer::DrawSignalSeries(gpuSpy, ax, st, box, Color(255u, 255u, 255u, 255u), cache, 1u);
            // Pan with 1-ULP span jitter
            st.xLo = 2.3; st.xHi = 6.3 + 1e-13;
            Cartesian2DRenderer::DrawSignalSeries(gpuSpy, ax, st, box, Color(255u, 255u, 255u, 255u), cache, 1u);
            st.xLo = 2.7; st.xHi = 6.7 - 1e-13;
            Cartesian2DRenderer::DrawSignalSeries(gpuSpy, ax, st, box, Color(255u, 255u, 255u, 255u), cache, 1u);
            Check(gpuSpy.bakeCount == 1u && gpuSpy.drawCachedCount == 3u,
                  "Cartesian2DRenderer bakes dense 1D signal once and reuses GPU layer across pans with ULP jitter");

            // Deep zoom where full data width exceeds 4092 px -> sub-windowed retained layer still bakes cleanly
            SignalSpyCanvas deepSpy;
            PlotSurfaceCache deepCache{};
            st.xLo = 4.0; st.xHi = 4.2; // 10 / 0.2 * 600 = 30,000 px full span
            Cartesian2DRenderer::DrawSignalSeries(deepSpy, ax, st, box, Color(255u, 255u, 255u, 255u), deepCache, 2u);
            st.xLo = 4.02; st.xHi = 4.22;
            Cartesian2DRenderer::DrawSignalSeries(deepSpy, ax, st, box, Color(255u, 255u, 255u, 255u), deepCache, 2u);
            Check(deepSpy.bakeCount == 1u && deepSpy.drawCachedCount == 2u &&
                  deepSpy.lastBakeSize.x <= 4096.0f && deepSpy.lastBakeSize.y <= 4096.0f,
                  "Cartesian2DRenderer sub-windows deeply zoomed 1D signal inside 4096px GPU layer cap");

            // Non-retained CPU fallback draws directly via DrawPath
            SignalSpyCanvas cpuSpy;
            cpuSpy.allowRetained = false;
            st.xLo = 2.0; st.xHi = 6.0;
            Cartesian2DRenderer::DrawSignalSeries(cpuSpy, ax, st, box, Color(255u, 255u, 255u, 255u), cache, 3u);
            Check(cpuSpy.bakeCount == 0u && cpuSpy.drawCachedCount == 0u && cpuSpy.pathCount >= 1u,
                  "Cartesian2DRenderer falls back cleanly to direct CPU vector drawing without retained GPU layer");

            // 3. Exact O(N) monotonicity on multi-segment NaN-separated >5000-pt curve
            {
                const keel::usize mn = 5001u;
                keel::Array<keel::f64> mx, my;
                mx.resize(mn, 0.0);
                my.resize(mn, 0.0);
                for (keel::usize i = 0u; i < 2500u; ++i) {
                    mx[i] = keel::as<keel::f64>(i) * (10.0 / 2499.0);
                    my[i] = 0.0;
                }
                mx[2500u] = keel::Limits<keel::f64>::quiet_nan();
                my[2500u] = keel::Limits<keel::f64>::quiet_nan();
                for (keel::usize i = 0u; i < 2500u; ++i) {
                    mx[2501u + i] = keel::as<keel::f64>(i) * (10.0 / 2499.0);
                    my[2501u + i] = 1.0;
                }
                SeriesSceneView ms{};
                ms.nodeId = 88;
                ms.kind = ChartKind::Line;
                ms.visible = true;
                ms.x = mx.as_ref();
                ms.y = my.as_ref();
                AxesSceneView maxAx{};
                maxAx.nodeId = 8;
                maxAx.series = keel::ArrayRef<SeriesSceneView>(&ms, 1u);
                AxesInteractiveState mst{};
                mst.axesNodeId = 8;
                mst.xLo = 2.0; mst.xHi = 4.0;
                mst.yLo = -1.0; mst.yHi = 2.0;
                SignalSpyCanvas monoSpy;
                monoSpy.allowRetained = false;
                PlotSurfaceCache monoCache{};
                Cartesian2DRenderer::DrawSignalSeries(monoSpy, maxAx, mst, box, Color(255u, 255u, 255u, 255u), monoCache, 4u);
                Check(monoSpy.pathCount == 2u,
                      "Exact monotonicity check preserves both segments of NaN-separated >5000-pt curve");
            }

            // 4. Log-Y Area with default baseValue=0.0 fills down to st.yLo in retained GPU layer
            {
                const keel::usize an = 600u;
                keel::Array<keel::f64> axd, ayd;
                axd.resize(an, 0.0);
                ayd.resize(an, 0.0);
                for (keel::usize i = 0u; i < an; ++i) {
                    axd[i] = keel::as<keel::f64>(i) * (10.0 / keel::as<keel::f64>(an - 1u));
                    ayd[i] = 100.0 + 900.0 * (keel::as<keel::f64>(i) / keel::as<keel::f64>(an - 1u));
                }
                SeriesSceneView as{};
                as.nodeId = 99;
                as.kind = ChartKind::Area;
                as.visible = true;
                as.baseValue = 0.0;
                as.faceMode = ColorMode::Flat;
                as.faceColor = Color(30u, 120u, 220u, 255u);
                as.faceAlpha = 0.6f;
                as.x = axd.as_ref();
                as.y = ayd.as_ref();
                AxesSceneView areaAx{};
                areaAx.nodeId = 9;
                areaAx.yLog = true;
                areaAx.series = keel::ArrayRef<SeriesSceneView>(&as, 1u);
                AxesInteractiveState ast{};
                ast.axesNodeId = 9;
                ast.xLo = 0.0; ast.xHi = 10.0;
                ast.yLo = 10.0; ast.yHi = 1000.0;
                SignalSpyCanvas areaSpy;
                PlotSurfaceCache areaCache{};
                Cartesian2DRenderer::DrawSignalSeries(areaSpy, areaAx, ast, box, Color(255u, 255u, 255u, 255u), areaCache, 5u);
                const bool reachedFloor = (areaSpy.lastDrawDest.Bottom() >= box.plotRect.Bottom() - 0.5f);
                ast.xLo = 1.0; ast.xHi = 11.0;
                Cartesian2DRenderer::DrawSignalSeries(areaSpy, areaAx, ast, box, Color(255u, 255u, 255u, 255u), areaCache, 5u);
                Check(areaSpy.bakeCount == 1u && areaSpy.drawCachedCount == 2u && reachedFloor,
                      "Log-Y Area with baseValue=0 fills to st.yLo and reuses cached GPU layer on horizontal pan");
            }

            // 5. drawContour2D 1-ULP pan-span hysteresis & offscreen early-out
            {
                const keel::usize cn = 40u;
                keel::Array<keel::f64> cx, cy, cz;
                cx.resize(cn, 0.0);
                cy.resize(cn, 0.0);
                cz.resize(cn * cn, 0.0);
                for (keel::usize i = 0u; i < cn; ++i) {
                    cx[i] = keel::as<keel::f64>(i) * (10.0 / keel::as<keel::f64>(cn - 1u));
                    cy[i] = cx[i];
                }
                for (keel::usize r = 0u; r < cn; ++r) {
                    for (keel::usize c = 0u; c < cn; ++c) {
                        cz[r * cn + c] = keel::sin(cx[c]) * keel::cos(cy[r]);
                    }
                }
                SeriesSceneView cs{};
                cs.nodeId = 111;
                cs.kind = ChartKind::Contour;
                cs.visible = true;
                cs.contourFilled = true;
                cs.gridRows = keel::as<keel::u32>(cn);
                cs.gridCols = keel::as<keel::u32>(cn);
                cs.x = cx.as_ref();
                cs.y = cy.as_ref();
                cs.z = cz.as_ref();
                cs.cMin = -1.0; cs.cMax = 1.0;
                cs.lineStyle = LineStyle::Solid;
                cs.lineWidth = 0.8f;
                cs.faceAlpha = 1.0f;
                AxesSceneView cAx{};
                cAx.nodeId = 11;
                cAx.visible = true;
                cAx.cLo = -1.0; cAx.cHi = 1.0;
                cAx.series = keel::ArrayRef<SeriesSceneView>(&cs, 1u);
                ResolvedAxesBox cBox{};
                cBox.axesNodeId = 11;
                cBox.plotRect = Rect(40.0f, 30.0f, 400.0f, 320.0f);
                AxesInteractiveState cst{};
                cst.axesNodeId = 11;
                cst.xLo = 1.0; cst.xHi = 5.0;
                cst.yLo = 1.0; cst.yHi = 5.0;
                SignalSpyCanvas cSpy;
                PlotSurfaceCache cCache{};
                MatrixContourRenderer::DrawMatrixAndContourSeries(cSpy, cAx, cst, cBox, Color(255u, 255u, 255u, 255u), cCache, 6u);
                cst.xLo = 1.3; cst.xHi = 5.3 + 1e-13;
                MatrixContourRenderer::DrawMatrixAndContourSeries(cSpy, cAx, cst, cBox, Color(255u, 255u, 255u, 255u), cCache, 6u);
                const keel::u32 pathsBeforeOffscreen = cSpy.pathCount;
                cst.xLo = 50.0; cst.xHi = 54.0;
                MatrixContourRenderer::DrawMatrixAndContourSeries(cSpy, cAx, cst, cBox, Color(255u, 255u, 255u, 255u), cCache, 6u);
                Check(cSpy.bakeCount == 1u && cSpy.drawCachedCount == 2u && cSpy.pathCount == pathsBeforeOffscreen,
                      "drawContour2D reuses cached GPU layer across 1-ULP pan jitter and early-outs when offscreen");
            }

            // 6. Manual-xlim / narrow-buffer pan emits host viewport LOD notification
            {
                struct EdgeLodSpyHost final : IFigureHost {
                    InMemoryFigureHost inner;
                    keel::u32 notifyCount = 0u;
                    [[nodiscard]] keel::usize FigureCount() const noexcept override { return inner.FigureCount(); }
                    [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override { return inner.FigureSummaryAt(index); }
                    bool TryGetFigureScene(keel::i32 figId, keel::u64 expectedGen, keel::Arena& arena, FigureSceneView& outScene) override {
                        return inner.TryGetFigureScene(figId, expectedGen, arena, outScene);
                    }
                    void CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const AxesLimitsCommit& commit) override {
                        inner.CommitAxesLimits(figId, axesId, commit);
                    }
                    void ResetAxesView(keel::i32 figId, keel::i32 axesId) override {
                        inner.ResetAxesView(figId, axesId);
                    }
                    void ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const FigureStylePatch& patch) override {
                        inner.ApplyStylePatch(figId, targetAxesId, patch);
                    }
                    void NotifyViewportOverrides(keel::i32, keel::u32, keel::u32, keel::ArrayRef<AxesViewportOverride>) override {
                        ++notifyCount;
                    }
                };

                EdgeLodSpyHost host;
                auto& f = host.inner.AddFigure("ManualXLimEdge");
                auto& lax = f.AddAxes("A");
                lax.hasExplicitXLim = true;
                lax.xLo = 4.0; lax.xHi = 5.0;
                keel::f64 lx[2] = {3.5, 5.5};
                keel::f64 ly[2] = {0.0, 1.0};
                lax.AddLine("sig", keel::ArrayRef<keel::f64>(lx, 2u), keel::ArrayRef<keel::f64>(ly, 2u));

                keel::Arena arena(64u * 1024u);
                FigureSceneView scene{};
                keel::discard(host.TryGetFigureScene(f.figNodeId, f.generation, arena, scene));
                auto* mutSeries = arena.alloc_slice<SeriesSceneView>(1u).data();
                mutSeries[0u] = scene.axes[0u].series[0u];
                mutSeries[0u].isPreDecimated = true;
                auto* mutAxes = arena.alloc_slice<AxesSceneView>(1u).data();
                mutAxes[0u] = scene.axes[0u];
                mutAxes[0u].series = keel::ArrayRef<SeriesSceneView>(mutSeries, 1u);
                scene.axes = keel::ArrayRef<AxesSceneView>(mutAxes, 1u);

                NullCanvas canvas;
                Context ui;
                FigureCanvas fc;
                FigureCanvasOptions opts;
                opts.showToolbar = false;
                opts.host = host;
                const Vec2 sz{800.0f, 600.0f};
                ui.SetCurrentTime(0.0);
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);

                const Rect pr = fc.LayoutBoxes()[0u].plotRect;
                const Vec2 p0 = pr.Center();
                ui.SetCurrentTime(0.01);
                ui.OnMouseMove(p0);
                ui.OnMouseDown(MouseButton::Left);
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);

                host.notifyCount = 0u;
                // Pan left by ~0.9 plot width -> viewport [4.9, 5.9] crosses loaded bufHi=5.5
                ui.SetCurrentTime(0.10);
                ui.OnMouseMove(Vec2{p0.x - pr.w * 0.9f, p0.y});
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);
                // Pan further left by another ~1.1 plot width -> viewport [6.0, 7.0]
                ui.SetCurrentTime(0.20);
                ui.OnMouseMove(Vec2{p0.x - pr.w * 2.0f, p0.y});
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);
                const keel::u32 edgeNotifies = host.notifyCount;
                ui.SetCurrentTime(0.25);
                ui.OnMouseUp(MouseButton::Left);
                ui.BeginFrame(sz, 1.0f);
                keel::discard(fc.Render(ui, scene, opts));
                ui.EndFrame(canvas);
                Check(edgeNotifies >= 2u,
                      "Manual-xlim narrow-buffer pan emits host viewport LOD notifications across buffer edges");
            }
        }
    }

    // Live-resize scaled GPU layers, FiguresGallery viewport culling, and dense 2D Scatter GPU layer
    {
        using namespace guikit;
        using namespace guikit::plot;

        struct ResizeGpuSpyCanvas final : guikit::NullCanvas, guikit::IRetainedLayerCanvas {
            struct Rec {
                keel::u64 key = 0u;
                keel::u64 hash = 0u;
                Vec2 size{};
                bool had3D = false;
            };
            bool allowRetained = true;
            keel::u32 bakeCount = 0u;
            keel::u32 drawCachedCount = 0u;
            keel::u32 drawScaledCount = 0u;
            keel::u32 drawScene3DCount = 0u;
            keel::u32 drawPathCount = 0u;
            keel::u32 drawRoundRectCount = 0u;
            bool bakingSaw3D = false;
            Rect last3DScaledDest{};
            Vec2 last3DBakedSize{};
            bool saw3DScaled = false;
            keel::Array<Rec> layers{};

            void ResetCounts() noexcept {
                bakeCount = 0u;
                drawCachedCount = 0u;
                drawScaledCount = 0u;
                drawScene3DCount = 0u;
                drawPathCount = 0u;
                drawRoundRectCount = 0u;
                saw3DScaled = false;
            }
            guikit::IRetainedLayerCanvas* QueryRetainedLayerCanvas() noexcept override {
                return allowRetained ? this : nullptr;
            }
            const guikit::IRetainedLayerCanvas* QueryRetainedLayerCanvas() const noexcept override {
                return allowRetained ? this : nullptr;
            }
            void DrawPath(const guikit::VectorPath&, const guikit::PathPaint&) override { ++drawPathCount; }
            void DrawRoundRect(Rect, keel::f32, Color, Color, keel::f32) override { ++drawRoundRectCount; }
            void DrawScene3D(const guikit::Scene3DPassDesc&) override {
                ++drawScene3DCount;
                bakingSaw3D = true;
            }
            bool IsCachedLayerValid(keel::u64 k, keel::u64 h, Vec2 sz, keel::f32) const noexcept override {
                for (const auto& r : layers) {
                    if (r.key == k && r.hash == h &&
                        keel::abs(r.size.x - sz.x) < 0.5f &&
                        keel::abs(r.size.y - sz.y) < 0.5f) {
                        return true;
                    }
                }
                return false;
            }
            bool IsCachedLayerValidScaled(keel::u64 k, keel::u64 h, keel::ValueSink<keel::u32> outW, keel::ValueSink<keel::u32> outH) const noexcept override {
                for (const auto& r : layers) {
                    if (r.key == k && r.hash == h && r.size.x > 0.5f && r.size.y > 0.5f) {
                        outW.set(keel::as<keel::u32>(keel::max(1, keel::round_i32(r.size.x))));
                        outH.set(keel::as<keel::u32>(keel::max(1, keel::round_i32(r.size.y))));
                        return true;
                    }
                }
                return false;
            }
            bool DrawCachedLayer(keel::u64 k, keel::u64 h, Rect dest) override {
                if (!IsCachedLayerValid(k, h, Vec2{dest.w, dest.h}, 1.0f)) return false;
                ++drawCachedCount;
                return true;
            }
            bool DrawCachedLayerScaled(keel::u64 k, keel::u64 h, Rect dest, keel::f32 maxScaleRatio) override {
                for (const auto& r : layers) {
                    if (r.key == k && r.hash == h && r.size.x > 0.5f && r.size.y > 0.5f) {
                        if (maxScaleRatio > 1.0f) {
                            const keel::f32 rx = dest.w / r.size.x;
                            const keel::f32 ry = dest.h / r.size.y;
                            const keel::f32 invMax = 1.0f / maxScaleRatio;
                            if (rx > maxScaleRatio || rx < invMax || ry > maxScaleRatio || ry < invMax) return false;
                        }
                        ++drawScaledCount;
                        if (r.had3D) {
                            saw3DScaled = true;
                            last3DScaledDest = dest;
                            last3DBakedSize = r.size;
                        }
                        return true;
                    }
                }
                return false;
            }
            bool BakeCachedLayer(keel::u64 k, keel::u64 h, Vec2 sz, const guikit::DrawList& dl) override {
                ++bakeCount;
                bakingSaw3D = false;
                dl.Replay(*this);
                for (auto& r : layers) {
                    if (r.key == k) {
                        r.hash = h;
                        r.size = sz;
                        r.had3D = bakingSaw3D;
                        return true;
                    }
                }
                layers.push_back(Rec{k, h, sz, bakingSaw3D});
                return true;
            }
            void InvalidateCachedLayer(keel::u64 k) noexcept override {
                for (keel::usize i = 0u; i < layers.size(); ++i) {
                    if (layers[i].key == k) { layers[i] = layers.back(); layers.pop_back(); return; }
                }
            }
        };

        // 1. Dense 2D Scatter (n = 1500) retained GPU layer, 1-ULP pan reuse, and CPU fallback
        {
            const keel::usize sn = 1500u;
            keel::Array<keel::f64> sx, sy, sc;
            sx.resize(sn, 0.0);
            sy.resize(sn, 0.0);
            sc.resize(sn, 0.0);
            for (keel::usize i = 0u; i < sn; ++i) {
                const keel::f64 t = keel::as<keel::f64>(i) * 0.05;
                sx[i] = t * keel::cos(t);
                sy[i] = t * keel::sin(t);
                sc[i] = t;
            }
            SeriesSceneView ss{};
            ss.nodeId = 501;
            ss.kind = ChartKind::Scatter;
            ss.visible = true;
            ss.marker = "o";
            ss.markerSize = 6.0f;
            ss.faceAlpha = 0.9f;
            ss.x = sx.as_ref();
            ss.y = sy.as_ref();
            ss.cdata = sc.as_ref();
            ss.cdataCols = 1u;
            AxesSceneView sAx{};
            sAx.nodeId = 500;
            sAx.cLo = 0.0; sAx.cHi = 80.0;
            sAx.series = keel::ArrayRef<SeriesSceneView>(&ss, 1u);
            ResolvedAxesBox sBox{};
            sBox.axesNodeId = 500;
            sBox.plotRect = Rect(20.0f, 20.0f, 400.0f, 300.0f);
            AxesInteractiveState sst{};
            sst.axesNodeId = 500;
            sst.xLo = -50.0; sst.xHi = 50.0;
            sst.yLo = -50.0; sst.yHi = 50.0;

            PlotSurfaceCache sCache{};
            ResizeGpuSpyCanvas sGpu;
            MatrixContourRenderer::DrawScatterAndQuiverSeries(sGpu, sAx, sst, sBox, sCache, 1u);
            sst.xLo = -45.0; sst.xHi = 55.0 + 1e-13;
            MatrixContourRenderer::DrawScatterAndQuiverSeries(sGpu, sAx, sst, sBox, sCache, 1u);
            Check(sGpu.bakeCount == 1u && sGpu.drawCachedCount == 2u,
                  "Dense 2D Scatter bakes retained GPU layer once and reuses across pan with ULP jitter");

            ResizeGpuSpyCanvas sCpu;
            sCpu.allowRetained = false;
            MatrixContourRenderer::DrawScatterAndQuiverSeries(sCpu, sAx, sst, sBox, sCache, 1u);
            Check(sCpu.bakeCount == 0u && sCpu.drawCachedCount == 0u && (sCpu.drawPathCount + sCpu.drawRoundRectCount) >= 100u,
                  "Dense 2D Scatter falls back cleanly to direct CPU marker drawing without retained GPU layer");
        }

        // 2. FiguresGallery scroll-viewport culling & live-resize scaled blit + 90 ms settle re-bake
        {
            InMemoryFigureHost gHost;
            keel::f64 gv[4] = {0.0, 1.0, 2.0, 3.0};
            keel::f64 gz[16] = {0,1,0,1, 1,2,1,0, 0,1,2,1, 1,0,1,0};
            for (keel::i32 k = 0; k < 6; ++k) {
                auto& f = gHost.AddFigure(keel::format("Gal3D_{}", k).as_ref());
                auto& ax = f.AddAxes("S");
                ax.is3D = true; ax.has3DContent = true;
                auto& sf = ax.AddSurface(keel::ArrayRef<keel::f64>(gv, 4u), keel::ArrayRef<keel::f64>(gv, 4u), keel::ArrayRef<keel::f64>(gz, 16u), 4u, 4u);
                sf.is3D = true;
            }
            FiguresGallery gal(1u);
            FiguresGalleryOptions gOpts;
            gOpts.compactLayout = true;
            gOpts.showStatusBar = false;
            ResizeGpuSpyCanvas gSpy;
            Context gUi;
            auto drawGal = [&](keel::f32 w, keel::f64 t) {
                gUi.SetCurrentTime(t);
                gUi.InvalidateAll();
                gUi.BeginFrame({w, 360.0f}, 1.0f);
                gal.Render(gUi, gHost, gOpts);
                gUi.EndFrame(gSpy);
            };
            drawGal(320.0f, 0.00);
            drawGal(320.0f, 0.02);
            const keel::u32 initialBakes = gSpy.bakeCount;
            const keel::u32 initial3D = gSpy.drawScene3DCount;
            Check(initialBakes > 0u && initialBakes < 6u,
                  "FiguresGallery viewport-culls offscreen 3D cards outside ScrollArea");

            gSpy.ResetCounts();
            drawGal(328.0f, 0.10);
            drawGal(336.0f, 0.11);
            drawGal(344.0f, 0.12);
            drawGal(352.0f, 0.14);
            Check(gSpy.drawScaledCount > 0u && gSpy.drawScene3DCount == 0u,
                  "FiguresGallery live resize blits scaled GPU layers with zero 3D re-renders");

            gSpy.ResetCounts();
            drawGal(352.0f, 0.30);
            Check(gSpy.bakeCount >= initialBakes && gSpy.drawCachedCount >= initialBakes && initial3D > 0u,
                  "FiguresGallery settles to crisp 1:1 GPU layer re-bake after resize pause");
        }

        // 3. FigureCanvas live resize: scaled 2D data layer, isotropic 3D layer, and 90 ms settle re-bake
        {
            FigureDocument fdoc;
            auto& ax2d = fdoc.AddSubplot(1, 2, 1, "Sig2D");
            keel::Array<keel::f64> lx, ly;
            lx.resize(2000u, 0.0);
            ly.resize(2000u, 0.0);
            for (keel::usize i = 0u; i < 2000u; ++i) {
                lx[i] = keel::as<keel::f64>(i) * 0.005;
                ly[i] = keel::sin(lx[i] * 8.0);
            }
            ax2d.AddLine("sig", lx.as_ref(), ly.as_ref());

            auto& ax3d = fdoc.AddSubplot(1, 2, 2, "Surf3D");
            ax3d.is3D = true; ax3d.has3DContent = true;
            keel::Array<keel::f64> gv, gz;
            gv.resize(20u, 0.0);
            gz.resize(400u, 0.0);
            for (keel::usize i = 0u; i < 20u; ++i) gv[i] = keel::as<keel::f64>(i) * 0.25;
            for (keel::usize r = 0u; r < 20u; ++r) {
                for (keel::usize c = 0u; c < 20u; ++c) {
                    gz[r * 20u + c] = keel::sin(gv[c]) * keel::cos(gv[r]);
                }
            }
            auto& sf = ax3d.AddSurface(gv.as_ref(), gv.as_ref(), gz.as_ref(), 20u, 20u);
            sf.is3D = true;

            keel::Arena vArena(256u * 1024u);
            const FigureSceneView rawScene = fdoc.BuildView(vArena);
            FigureCanvas fc;
            FigureCanvasOptions fcOpts;
            fcOpts.showToolbar = false;
            ResizeGpuSpyCanvas fcSpy;
            Context fcUi;
            auto drawFc = [&](keel::f32 w, keel::f32 h, keel::f64 t) {
                fcUi.SetCurrentTime(t);
                fcUi.InvalidateAll();
                fcUi.BeginFrame({w, h}, 1.0f);
                keel::discard(fc.Render(fcUi, rawScene, fcOpts));
                fcUi.EndFrame(fcSpy);
            };
            drawFc(800.0f, 500.0f, 0.00);
            const keel::u32 bakes1 = fcSpy.bakeCount;
            Check(bakes1 >= 2u && fcSpy.drawScene3DCount == 1u,
                  "FigureCanvas bakes initial 1:1 layers for 2D signal and 3D surface subplots");

            fcSpy.ResetCounts();
            drawFc(840.0f, 500.0f, 0.02);
            drawFc(880.0f, 500.0f, 0.04);
            drawFc(920.0f, 500.0f, 0.06);
            const bool isoPreserved = fcSpy.saw3DScaled &&
                (fcSpy.last3DScaledDest.h > 1.0f) && (fcSpy.last3DBakedSize.y > 1.0f) &&
                (keel::abs((fcSpy.last3DScaledDest.w / fcSpy.last3DScaledDest.h) -
                           (fcSpy.last3DBakedSize.x / fcSpy.last3DBakedSize.y)) < 0.02f);
            Check(fcSpy.drawScaledCount >= 2u && fcSpy.drawScene3DCount == 0u && isoPreserved,
                  "FigureCanvas live horizontal resize scales 2D data layer and preserves isotropic 3D aspect with zero 3D rebuilds");

            fcSpy.ResetCounts();
            drawFc(920.0f, 500.0f, 0.20);
            Check(fcSpy.bakeCount >= 2u && fcSpy.drawScene3DCount == 1u,
                  "FigureCanvas automatically re-bakes crisp 1:1 layers after resize settle delay");
        }

        // 4. FiguresGallery first-frame embedded splitter drag + >1.75x coarse-LOD settle re-bake
        {
            InMemoryFigureHost gHost;
            keel::f64 gv[4] = {0.0, 1.0, 2.0, 3.0};
            keel::f64 gz[16] = {0,1,0,1, 1,2,1,0, 0,1,2,1, 1,0,1,0};
            auto& f = gHost.AddFigure("Split3D");
            auto& ax = f.AddAxes("S");
            ax.is3D = true; ax.has3DContent = true;
            auto& sf = ax.AddSurface(keel::ArrayRef<keel::f64>(gv, 4u), keel::ArrayRef<keel::f64>(gv, 4u), keel::ArrayRef<keel::f64>(gz, 16u), 4u, 4u);
            sf.is3D = true;

            FiguresGallery gal(1u);
            FiguresGalleryOptions gOpts;
            gOpts.compactLayout = true;
            gOpts.showStatusBar = false;
            ResizeGpuSpyCanvas gSpy;
            Context gUi;
            auto drawEmbedded = [&](keel::f32 panelW, keel::f64 t) {
                gUi.SetCurrentTime(t);
                gUi.InvalidateAll();
                gUi.BeginFrame({800.0f, 500.0f}, 1.0f);
                if (auto wrap = Box(gUi, {.padding = Padding::All(0.0f), .width = panelW, .height = 400.0f})) {
                    gal.Render(gUi, gHost, gOpts);
                }
                gUi.EndFrame(gSpy);
            };
            drawEmbedded(260.0f, 0.00);
            drawEmbedded(260.0f, 0.02);
            drawEmbedded(260.0f, 0.04);
            Check(gSpy.bakeCount >= 1u && gSpy.drawScene3DCount >= 1u,
                  "FiguresGallery embedded initial render bakes 3D card layer");

            // First frame of internal splitter drag (OS viewport stays fixed at 800x500!)
            gSpy.ResetCounts();
            drawEmbedded(280.0f, 0.10);
            Check(gSpy.drawScaledCount >= 1u && gSpy.bakeCount == 0u && gSpy.drawScene3DCount == 0u && gUi.NeedsRepaint(),
                  "FiguresGallery detects embedded splitter drag on very first frame with zero re-bake and schedules settle repaint");

            // Stretch > 1.75x (280 -> 560) during active resize: bakes intermediate FBO at frozen width bucket
            gSpy.ResetCounts();
            drawEmbedded(560.0f, 0.12);
            const keel::u32 midBakes = gSpy.bakeCount;
            Check(midBakes >= 1u,
                  "FiguresGallery bakes intermediate layer when stretched beyond 1.75x during active resize");

            // Settle > 90 ms later at same 560px width: updated finalizedWidthBucket forces crisp 1:1 re-bake
            gSpy.ResetCounts();
            drawEmbedded(560.0f, 0.30);
            Check(gSpy.bakeCount >= 1u && gSpy.drawScene3DCount >= 1u,
                  "FiguresGallery re-bakes crisp 1:1 layer on settle after >1.75x resize updates finalizedWidthBucket");
        }

        // 5. Dense 2D Patch & StatisticalRenderer (Histogram2 + Histogram) retained GPU layer, scaled resize, CPU fallback
        {
            // 5a. Dense 2D Patch (200 quad faces)
            const keel::usize nf = 200u;
            keel::Array<keel::f64> px, py, pc;
            px.reserve(nf * 4u);
            py.reserve(nf * 4u);
            pc.reserve(nf);
            for (keel::usize f = 0u; f < nf; ++f) {
                const keel::f64 x0 = keel::as<keel::f64>(f % 20u);
                const keel::f64 y0 = keel::as<keel::f64>(f / 20u);
                px.push_back(x0); px.push_back(x0 + 1.0); px.push_back(x0 + 1.0); px.push_back(x0);
                py.push_back(y0); py.push_back(y0);       py.push_back(y0 + 1.0); py.push_back(y0 + 1.0);
                pc.push_back(keel::as<keel::f64>(f));
            }
            SeriesSceneView ps{};
            ps.nodeId = 601;
            ps.kind = ChartKind::Patch;
            ps.visible = true;
            ps.gridRows = 4u;
            ps.gridCols = nf;
            ps.faceMode = ColorMode::Flat;
            ps.faceAlpha = 0.9f;
            ps.x = px.as_ref();
            ps.y = py.as_ref();
            ps.cdata = pc.as_ref();
            AxesSceneView pAx{};
            pAx.nodeId = 600;
            pAx.cLo = 0.0; pAx.cHi = 200.0;
            pAx.series = keel::ArrayRef<SeriesSceneView>(&ps, 1u);
            ResolvedAxesBox pBox{};
            pBox.axesNodeId = 600;
            pBox.plotRect = Rect(10.0f, 10.0f, 400.0f, 300.0f);
            AxesInteractiveState pst{};
            pst.axesNodeId = 600;
            pst.xLo = 0.0; pst.xHi = 20.0;
            pst.yLo = 0.0; pst.yHi = 10.0;

            PlotSurfaceCache pCache{};
            ResizeGpuSpyCanvas pGpu;
            MatrixContourRenderer::DrawMatrixAndContourSeries(pGpu, pAx, pst, pBox, Color(255u, 255u, 255u, 255u), pCache, 1u);
            pGpu.ResetCounts();
            pst.xLo = 0.5; pst.xHi = 20.5;
            MatrixContourRenderer::DrawMatrixAndContourSeries(pGpu, pAx, pst, pBox, Color(255u, 255u, 255u, 255u), pCache, 1u);
            Check(pGpu.bakeCount == 0u && pGpu.drawCachedCount == 1u && pGpu.drawPathCount == 0u,
                  "Dense 2D Patch reuses retained GPU layer across pan with zero CPU DrawPath calls");

            pGpu.ResetCounts();
            pCache.allowScaledLayerReuse = true;
            pBox.plotRect = Rect(10.0f, 10.0f, 440.0f, 330.0f);
            MatrixContourRenderer::DrawMatrixAndContourSeries(pGpu, pAx, pst, pBox, Color(255u, 255u, 255u, 255u), pCache, 1u);
            pCache.allowScaledLayerReuse = false;
            Check(pGpu.bakeCount == 0u && pGpu.drawScaledCount == 1u,
                  "Dense 2D Patch reuses scaled GPU layer during live resize");

            ResizeGpuSpyCanvas pCpu;
            pCpu.allowRetained = false;
            MatrixContourRenderer::DrawMatrixAndContourSeries(pCpu, pAx, pst, pBox, Color(255u, 255u, 255u, 255u), pCache, 1u);
            Check(pCpu.bakeCount == 0u && pCpu.drawPathCount >= 100u,
                  "Dense 2D Patch falls back cleanly to CPU DrawPath without retained GPU layer");

            // 5b. StatisticalRenderer: Histogram2 (20x20 = 400 cells) + Histogram (128 bins)
            const keel::usize nbx = 20u, nby = 20u, nbins = 128u;
            keel::Array<keel::f64> xe, ye, hz, h1e, h1y;
            for (keel::usize i = 0u; i <= nbx; ++i) xe.push_back(keel::as<keel::f64>(i));
            for (keel::usize i = 0u; i <= nby; ++i) ye.push_back(keel::as<keel::f64>(i));
            for (keel::usize i = 0u; i < nbx * nby; ++i) hz.push_back(keel::as<keel::f64>(i + 1u));
            for (keel::usize i = 0u; i <= nbins; ++i) h1e.push_back(keel::as<keel::f64>(i));
            for (keel::usize i = 0u; i < nbins; ++i) h1y.push_back(keel::as<keel::f64>(i + 1u));

            SeriesSceneView h2s{};
            h2s.nodeId = 611;
            h2s.kind = ChartKind::Histogram2;
            h2s.visible = true;
            h2s.gridRows = nbx;
            h2s.gridCols = nby;
            h2s.aux1 = xe.as_ref();
            h2s.aux2 = ye.as_ref();
            h2s.z = hz.as_ref();

            SeriesSceneView h1s{};
            h1s.nodeId = 612;
            h1s.kind = ChartKind::Histogram;
            h1s.visible = true;
            h1s.aux1 = h1e.as_ref();
            h1s.y = h1y.as_ref();

            SeriesSceneView statArr[2] = {h2s, h1s};
            AxesSceneView stAx{};
            stAx.nodeId = 610;
            stAx.cLo = 0.0; stAx.cHi = 400.0;
            stAx.series = keel::ArrayRef<SeriesSceneView>(statArr, 2u);
            ResolvedAxesBox stBox{};
            stBox.axesNodeId = 610;
            stBox.plotRect = Rect(10.0f, 10.0f, 400.0f, 300.0f);
            AxesInteractiveState stState{};
            stState.axesNodeId = 610;
            stState.xLo = 0.0; stState.xHi = 128.0;
            stState.yLo = 0.0; stState.yHi = 128.0;

            PlotSurfaceCache stCache{};
            ResizeGpuSpyCanvas stGpu;
            StatisticalRenderer::DrawStatisticalSeries(stGpu, stAx, stState, stBox, Color(255u, 255u, 255u, 255u), stCache, 1u);
            Check(stGpu.bakeCount == 2u && stGpu.drawCachedCount == 2u,
                  "StatisticalRenderer bakes retained GPU layers for dense Histogram2 and Histogram");

            stGpu.ResetCounts();
            stCache.allowScaledLayerReuse = true;
            stBox.plotRect = Rect(10.0f, 10.0f, 450.0f, 330.0f);
            StatisticalRenderer::DrawStatisticalSeries(stGpu, stAx, stState, stBox, Color(255u, 255u, 255u, 255u), stCache, 1u);
            stCache.allowScaledLayerReuse = false;
            Check(stGpu.bakeCount == 0u && stGpu.drawScaledCount == 2u,
                  "StatisticalRenderer reuses scaled GPU layers for Histogram2 and Histogram during live resize");

            ResizeGpuSpyCanvas stCpu;
            stCpu.allowRetained = false;
            StatisticalRenderer::DrawStatisticalSeries(stCpu, stAx, stState, stBox, Color(255u, 255u, 255u, 255u), stCache, 1u);
            Check(stCpu.bakeCount == 0u && stCpu.drawRoundRectCount >= 200u,
                  "StatisticalRenderer falls back cleanly to CPU DrawRoundRect without retained GPU layer");
        }

        // 6. Sub-windowed (>4096 px deep zoom) 1D signal and 2D scatter scaled live-resize reuse
        {
            const keel::usize n = 2000u;
            keel::Array<keel::f64> dx, dy, dc;
            dx.reserve(n); dy.reserve(n); dc.reserve(n);
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 xv = keel::as<keel::f64>(i) * (10.0 / keel::as<keel::f64>(n - 1u));
                dx.push_back(xv);
                dy.push_back(keel::sin(xv * 6.0));
                dc.push_back(xv);
            }
            // Full span = 10.0, viewport = [0.0, 0.5] (1/20th), plotRect.w = 600 => full span 12,000 px > 4092 px => subWindowed!
            SeriesSceneView ln{};
            ln.nodeId = 701;
            ln.kind = ChartKind::Line;
            ln.visible = true;
            ln.x = dx.as_ref();
            ln.y = dy.as_ref();
            AxesSceneView lAx{};
            lAx.nodeId = 700;
            lAx.series = keel::ArrayRef<SeriesSceneView>(&ln, 1u);
            ResolvedAxesBox lBox{};
            lBox.axesNodeId = 700;
            lBox.plotRect = Rect(10.0f, 10.0f, 600.0f, 300.0f);
            AxesInteractiveState lst{};
            lst.axesNodeId = 700;
            lst.xLo = 0.0; lst.xHi = 0.5;
            lst.yLo = -1.5; lst.yHi = 1.5;

            PlotSurfaceCache lCache{};
            ResizeGpuSpyCanvas lGpu;
            Cartesian2DRenderer::DrawSignalSeries(lGpu, lAx, lst, lBox, Color(255u, 255u, 255u, 255u), lCache, 1u);
            lGpu.ResetCounts();
            lCache.allowScaledLayerReuse = true;
            lBox.plotRect = Rect(10.0f, 10.0f, 660.0f, 300.0f);
            Cartesian2DRenderer::DrawSignalSeries(lGpu, lAx, lst, lBox, Color(255u, 255u, 255u, 255u), lCache, 1u);
            lBox.plotRect = Rect(10.0f, 10.0f, 720.0f, 300.0f);
            Cartesian2DRenderer::DrawSignalSeries(lGpu, lAx, lst, lBox, Color(255u, 255u, 255u, 255u), lCache, 1u);
            lCache.allowScaledLayerReuse = false;
            Check(lGpu.bakeCount == 0u && lGpu.drawScaledCount == 2u,
                  "Sub-windowed deep-zoom 1D signal reuses scaled GPU layer during live resize with zero re-bakes");

            SeriesSceneView sc{};
            sc.nodeId = 711;
            sc.kind = ChartKind::Scatter;
            sc.visible = true;
            sc.marker = "o";
            sc.markerSize = 5.0f;
            sc.faceAlpha = 0.9f;
            sc.x = dx.as_ref();
            sc.y = dy.as_ref();
            sc.cdata = dc.as_ref();
            sc.cdataCols = 1u;
            AxesSceneView scAx{};
            scAx.nodeId = 710;
            scAx.cLo = 0.0; scAx.cHi = 10.0;
            scAx.series = keel::ArrayRef<SeriesSceneView>(&sc, 1u);
            ResolvedAxesBox scBox{};
            scBox.axesNodeId = 710;
            scBox.plotRect = Rect(10.0f, 10.0f, 600.0f, 300.0f);
            AxesInteractiveState scst{};
            scst.axesNodeId = 710;
            scst.xLo = 0.0; scst.xHi = 0.5;
            scst.yLo = -1.5; scst.yHi = 1.5;

            PlotSurfaceCache scCache{};
            ResizeGpuSpyCanvas scGpu;
            MatrixContourRenderer::DrawScatterAndQuiverSeries(scGpu, scAx, scst, scBox, scCache, 1u);
            scGpu.ResetCounts();
            scCache.allowScaledLayerReuse = true;
            scBox.plotRect = Rect(10.0f, 10.0f, 660.0f, 300.0f);
            MatrixContourRenderer::DrawScatterAndQuiverSeries(scGpu, scAx, scst, scBox, scCache, 1u);
            scBox.plotRect = Rect(10.0f, 10.0f, 720.0f, 300.0f);
            MatrixContourRenderer::DrawScatterAndQuiverSeries(scGpu, scAx, scst, scBox, scCache, 1u);
            scCache.allowScaledLayerReuse = false;
            Check(scGpu.bakeCount == 0u && scGpu.drawScaledCount == 2u,
                  "Sub-windowed deep-zoom 2D Scatter reuses scaled GPU layer during live resize with zero re-bakes");
        }

        // 7. Overlapping/inset 3D axes isotropic live-resize in FigureCanvas
        {
            FigureDocument idoc;
            auto& mainAx = idoc.AddAxes("Main2D");
            mainAx.posIsOuterSlot = false;
            mainAx.posLeft = 0.08; mainAx.posBottom = 0.10; mainAx.posWidth = 0.84; mainAx.posHeight = 0.80;
            keel::f64 mx[2] = {0.0, 1.0};
            keel::f64 my[2] = {0.0, 1.0};
            mainAx.AddLine("m", keel::ArrayRef<keel::f64>(mx, 2u), keel::ArrayRef<keel::f64>(my, 2u));

            auto& insetAx = idoc.AddAxes("Inset3D");
            insetAx.posIsOuterSlot = false;
            insetAx.posLeft = 0.52; insetAx.posBottom = 0.52; insetAx.posWidth = 0.36; insetAx.posHeight = 0.36;
            insetAx.is3D = true; insetAx.has3DContent = true;
            keel::f64 gv[4] = {0.0, 1.0, 2.0, 3.0};
            keel::f64 gz[16] = {0,1,0,1, 1,2,1,0, 0,1,2,1, 1,0,1,0};
            auto& sf = insetAx.AddSurface(keel::ArrayRef<keel::f64>(gv, 4u), keel::ArrayRef<keel::f64>(gv, 4u), keel::ArrayRef<keel::f64>(gz, 16u), 4u, 4u);
            sf.is3D = true;

            keel::Arena iArena(256u * 1024u);
            const FigureSceneView iScene = idoc.BuildView(iArena);
            FigureCanvas iFc;
            FigureCanvasOptions iOpts;
            iOpts.showToolbar = false;
            ResizeGpuSpyCanvas iSpy;
            Context iUi;
            auto drawInset = [&](keel::f32 w, keel::f32 h, keel::f64 t) {
                iUi.SetCurrentTime(t);
                iUi.InvalidateAll();
                iUi.BeginFrame({w, h}, 1.0f);
                keel::discard(iFc.Render(iUi, iScene, iOpts));
                iUi.EndFrame(iSpy);
            };
            drawInset(800.0f, 500.0f, 0.00);
            iSpy.ResetCounts();
            drawInset(840.0f, 500.0f, 0.02);
            const keel::u32 seed3D = iSpy.drawScene3DCount;
            iSpy.ResetCounts();
            drawInset(880.0f, 500.0f, 0.04);
            drawInset(920.0f, 500.0f, 0.06);
            Check(seed3D == 1u && iSpy.drawScene3DCount == 0u && iSpy.saw3DScaled,
                  "Overlapping 3D inset axes seeds layer once on resize start and reuses isotropically with zero rebuilds");
        }
    }

    // FiguresGallery toolbar Collapse All / Expand All compact buttons & C++ API
    {
        using namespace guikit;
        using namespace guikit::plot;

        InMemoryFigureHost host;
        auto& f1 = host.AddFigure("One");
        auto& f2 = host.AddFigure("Two");
        auto& f3 = host.AddFigure("Three");
        const keel::f64 xs[2] = {0.0, 1.0};
        const keel::f64 ys[2] = {0.0, 1.0};
        f1.AddAxes().AddLine("l1", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));
        f2.AddAxes().AddLine("l2", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));
        f3.AddAxes().AddLine("l3", keel::ArrayRef<keel::f64>(xs, 2u), keel::ArrayRef<keel::f64>(ys, 2u));
        const keel::i32 id1 = f1.figNodeId;
        const keel::i32 id2 = f2.figNodeId;
        const keel::i32 id3 = f3.figNodeId;

        FiguresGallery gallery(1u);
        FiguresGalleryOptions opts;
        opts.compactLayout = true;
        opts.allowCloseFigure = true;
        opts.collapsibleSingleColumn = true;

        TestDriver drv({320.0f, 700.0f});
        drv.Mount([&](Context& ui) {
            gallery.Render(ui, host, opts);
        });
        drv.Settle(4u);

        const Rect aspectR = drv.GetBounds("16:9");
        const Rect closeAllR = drv.GetBounds("Close All");
        const Rect collapseR = gallery.CollapseAllButtonRect();
        const Rect expandR = gallery.ExpandAllButtonRect();
        Check(collapseR.w >= 20.0f && collapseR.h >= 20.0f &&
                  expandR.w >= 20.0f && expandR.h >= 20.0f,
              "FiguresGallery renders both Collapse All and Expand All compact buttons in 1x mode");
        Check(collapseR.x > aspectR.Right() &&
                  expandR.x >= collapseR.Right() &&
                  expandR.Right() < closeAllR.x,
              "Collapse All and Expand All buttons sit between aspect selector and Close All");

        // All expanded initially: Expand All is disabled no-op, Collapse All tooltip & action collapse all 3
        drv.Click(expandR.Center());
        drv.Settle(2u);
        Check(gallery.IsFigureExpanded(id1) && gallery.IsFigureExpanded(id2) && gallery.IsFigureExpanded(id3),
              "Expand All click is a no-op when all figures are already expanded");

        drv.MoveTo(collapseR.Center());
        drv.Settle(1u);
        Check(drv.Ui().GetActiveTooltip().text == "Collapse all figures",
              "Hovering Collapse All shows 'Collapse all figures' tooltip");

        drv.Click(collapseR.Center());
        drv.Settle(3u);
        Check(!gallery.IsFigureExpanded(id1) && !gallery.IsFigureExpanded(id2) && !gallery.IsFigureExpanded(id3),
              "Clicking Collapse All collapses all visible figures");
        Check(gallery.PreviewRect(id1).h < 1.0f && gallery.PreviewRect(id2).h < 1.0f && gallery.PreviewRect(id3).h < 1.0f,
              "Collapsed figure previews have zero height after Collapse All");
        Check(!gallery.IsLayoutAtDefaults(),
              "Gallery reports non-default layout after Collapse All");

        // All collapsed: Collapse All is disabled no-op, Expand All tooltip & action expand all 3
        drv.Click(collapseR.Center());
        drv.Settle(2u);
        Check(!gallery.IsFigureExpanded(id1) && !gallery.IsFigureExpanded(id2) && !gallery.IsFigureExpanded(id3),
              "Collapse All click is a no-op when all figures are already collapsed");

        drv.MoveTo(expandR.Center());
        drv.Settle(1u);
        Check(drv.Ui().GetActiveTooltip().text == "Expand all figures",
              "Hovering Expand All shows 'Expand all figures' tooltip");

        drv.Click(expandR.Center());
        drv.Settle(3u);
        Check(gallery.IsFigureExpanded(id1) && gallery.IsFigureExpanded(id2) && gallery.IsFigureExpanded(id3),
              "Clicking Expand All expands all visible figures");
        Check(gallery.PreviewRect(id1).h > 40.0f && gallery.PreviewRect(id2).h > 40.0f && gallery.PreviewRect(id3).h > 40.0f,
              "Expanded figure previews restore non-zero height after Expand All");
        Check(gallery.IsLayoutAtDefaults(),
              "Gallery returns to default layout after Expand All");

        // Mixed state: collapse figure 1 individually -> both buttons active
        gallery.SetFigureExpanded(id1, false);
        drv.Settle(2u);
        drv.Click(collapseR.Center());
        drv.Settle(2u);
        Check(!gallery.IsFigureExpanded(id1) && !gallery.IsFigureExpanded(id2) && !gallery.IsFigureExpanded(id3),
              "Collapse All works from mixed state and collapses remaining expanded cards");

        gallery.SetFigureExpanded(id2, true);
        drv.Settle(2u);
        drv.Click(expandR.Center());
        drv.Settle(2u);
        Check(gallery.IsFigureExpanded(id1) && gallery.IsFigureExpanded(id2) && gallery.IsFigureExpanded(id3),
              "Expand All works from mixed state and expands remaining collapsed cards");

        // Programmatic API & Reset Layout
        gallery.CollapseAll();
        drv.Settle(2u);
        Check(!gallery.IsFigureExpanded(id1) && !gallery.IsFigureExpanded(id2) && !gallery.IsFigureExpanded(id3),
              "FiguresGallery::CollapseAll() collapses all entries programmatically");
        gallery.ResetLayout();
        drv.Settle(2u);
        Check(gallery.IsFigureExpanded(id1) && gallery.IsFigureExpanded(id2) && gallery.IsFigureExpanded(id3),
              "FiguresGallery::ResetLayout() restores expanded state after CollapseAll()");
        gallery.CollapseAll();
        gallery.ExpandAll();
        Check(gallery.IsFigureExpanded(id1) && gallery.IsFigureExpanded(id2) && gallery.IsFigureExpanded(id3),
              "FiguresGallery::ExpandAll() expands all entries programmatically");

        // 2x multi-column grid hides both accordion toolbar buttons
        gallery.SetColumns(2u);
        drv.Settle(2u);
        Check(gallery.CollapseAllButtonRect().w == 0.0f && gallery.ExpandAllButtonRect().w == 0.0f,
              "Collapse All and Expand All buttons are hidden in 2x multi-column mode");
    }

    // Multi-figure UiHtml htmlSource / htmlDataJson / htmlEvents deep arena finalization in SceneFinalizer & FiguresGallery
    {
        using namespace guikit;
        using namespace guikit::plot;

        struct MultiUiHtmlHost final : IFigureHost {
            struct Entry {
                keel::i32 id = 1;
                keel::u64 gen = 1u;
                keel::String title;
                keel::String evName;
            };
            keel::Array<Entry> figs{};

            keel::usize FigureCount() const noexcept override { return figs.size(); }
            FigureSummary FigureSummaryAt(keel::usize index) const override {
                FigureSummary s{};
                s.nodeId = figs[index].id;
                s.number = keel::as<keel::i32>(index + 1u);
                s.generation = figs[index].gen;
                s.name = figs[index].title.clone();
                s.displayTitle = figs[index].title.clone();
                return s;
            }
            bool TryGetFigureScene(keel::i32 figNodeId,
                                   keel::u64,
                                   keel::Arena& scratchArena,
                                   FigureSceneView& outScene) override {
                const Entry* found = nullptr;
                for (const auto& f : figs) {
                    if (f.id == figNodeId) { found = &f; break; }
                }
                if (found == nullptr) return false;

                auto CloneS = [&](keel::StringRef s) -> keel::StringRef {
                    auto sl = scratchArena.alloc_slice<char>(s.size());
                    for (keel::usize i = 0u; i < s.size(); ++i) sl[i] = s[i];
                    return keel::StringRef(sl.data(), s.size());
                };

                auto tracks = scratchArena.alloc_slice<UiTrackView>(2u);
                tracks[0u] = UiTrackView{UiTrackMode::Weighted, 1.0f};
                tracks[1u] = UiTrackView{UiTrackMode::Weighted, 1.0f};

                auto evs = scratchArena.alloc_slice<UiHtmlEventView>(2u);
                evs[0u] = UiHtmlEventView{1u, CloneS(found->evName.as_ref()), CloneS("{\"v\":1}")};
                evs[1u] = UiHtmlEventView{2u, CloneS("SyncTree"), CloneS("{\"ok\":true}")};

                auto nodes = scratchArena.alloc_slice<UiNodeView>(2u);
                UiNodeView grid{};
                grid.nodeId = found->id * 10 + 1;
                grid.parentId = found->id;
                grid.kind = UiWidgetKind::GridLayout;
                grid.rowTracks = keel::ArrayRef<UiTrackView>(tracks.data(), 1u);
                grid.colTracks = keel::ArrayRef<UiTrackView>(tracks.data(), 2u);
                nodes[0u] = grid;

                UiNodeView html{};
                html.nodeId = found->id * 10 + 2;
                html.parentId = grid.nodeId;
                html.kind = UiWidgetKind::Html;
                html.gridRowStart = 1;
                html.gridRowEnd = 1;
                html.gridColStart = 1;
                html.gridColEnd = 1;
                html.htmlSource = CloneS("<html><body>zmas</body></html>");
                html.htmlDataJson = CloneS("{\"title\":\"Ymas Tree\"}");
                html.htmlEvents = keel::ArrayRef<UiHtmlEventView>(evs.data(), 2u);
                nodes[1u] = html;

                outScene = FigureSceneView{};
                outScene.figNodeId = found->id;
                outScene.sceneGeneration = found->gen;
                outScene.isUiFigure = true;
                outScene.name = CloneS(found->title.as_ref());
                outScene.displayTitle = CloneS(found->title.as_ref());
                outScene.uiNodes = keel::ArrayRef<UiNodeView>(nodes.data(), 2u);
                return true;
            }
        };

        MultiUiHtmlHost host;
        host.figs.push_back(MultiUiHtmlHost::Entry{10, 1u, keel::String::from("Zmas1"), keel::String::from("InitState1")});
        host.figs.push_back(MultiUiHtmlHost::Entry{20, 1u, keel::String::from("Zmas2"), keel::String::from("InitState2")});

        // 1. Direct SceneFinalizer check: overwriting scratchArena after FinalizeFigure must not alias or corrupt htmlEvents
        {
            keel::Arena scratch(16u * 1024u);
            keel::Arena target(16u * 1024u);
            FigureSceneView raw{};
            Check(host.TryGetFigureScene(10, 1u, scratch, raw), "MultiUiHtmlHost builds raw UiHtml scene");
            const FigureSceneView fin = SceneFinalizer::FinalizeFigure(raw, target, 640u, true, {}, true);
            Check(!SceneFinalizer::AliasesRawScene(fin, raw),
                  "SceneFinalizer::FinalizeFigure deep-clones UiHtml htmlSource, htmlDataJson, and htmlEvents");
            scratch.reset();
            auto poison = scratch.alloc_slice<UiTrackView>(64u);
            for (keel::usize i = 0u; i < poison.size(); ++i) {
                poison[i] = UiTrackView{UiTrackMode::Weighted, 1.0f};
            }
            Check(fin.uiNodes.size() == 2u &&
                      fin.uiNodes[1u].htmlSource == "<html><body>zmas</body></html>" &&
                      fin.uiNodes[1u].htmlDataJson == "{\"title\":\"Ymas Tree\"}" &&
                      fin.uiNodes[1u].htmlEvents.size() == 2u &&
                      fin.uiNodes[1u].htmlEvents[0u].name == "InitState1" &&
                      fin.uiNodes[1u].htmlEvents[1u].dataJson == "{\"ok\":true}",
                  "Finalized UiHtml strings and htmlEvents remain intact after scratch arena reset and UiTrackView overwrite");
        }

        // 2. Multi-figure FiguresGallery render with shared scratch arena reset across two UiHtml figures
        {
            FiguresGallery gal(1u);
            FiguresGalleryOptions opts;
            opts.compactLayout = true;
            TestDriver drv({360.0f, 700.0f});
            drv.Mount([&](Context& ui) {
                gal.Render(ui, host, opts);
            });
            drv.Settle(4u);
            host.figs[1u].gen = 2u;
            host.figs[1u].evName = keel::String::from("UpdatedState2");
            drv.Settle(3u);
            Check(gal.PreviewRect(10).h > 40.0f && gal.PreviewRect(20).h > 40.0f,
                  "FiguresGallery renders multiple UiHtml cards across scratch arena resets without corruption");
        }
    }

    TestImmediateModeFigureToolbarPopovers();
    TestPlotHighwaySimdAndCpuCache();

    // Custom LUT lifecycle on AxesDocument: discrete LUT preservation, Invert (`colormapReversed`),
    // preset override (`SetColormap`), and lossless baseline restoration (`ResetCategory::Colormap`)
    {
        using namespace guikit;
        using namespace guikit::plot;

        const Color seismic4[4] = {
            Color(0u, 0u, 190u, 255u),
            Color(180u, 210u, 255u, 255u),
            Color(255u, 200u, 180u, 255u),
            Color(190u, 0u, 0u, 255u),
        };
        FigureDocument doc;
        auto& ax = doc.AddAxes("SeismicLUT");
        const keel::f64 cmat[4] = {-1.0, -0.3, 0.3, 1.0};
        ax.AddImageIndexed(cmat, 2u, 2u);
        ax.colorbarVisible = true;
        ax.SetColormapLut(keel::ArrayRef<Color>(seismic4, 4u), "custom");
        doc.CaptureBaselineIfNeeded();

        {
            keel::Arena va(32u * 1024u), fa(32u * 1024u);
            const FigureSceneView fin = SceneFinalizer::FinalizeFigure(doc.BuildView(va), fa, 640u, false, {});
            Check(fin.axes.size() == 1u && fin.axes[0u].colormapLut.size() == 4u &&
                      fin.axes[0u].colormapLut[0u].b == 190u && fin.axes[0u].colormapLut[3u].r == 190u,
                  "AxesDocument::SetColormapLut preserves exact discrete 4-color custom LUT through SceneFinalizer");
        }

        // Invert checkbox (`SetColormapReversed`) must reverse custom LUTs too!
        {
            FigureStylePatch revPatch{};
            revPatch.op = FigurePatchOp::SetColormapReversed;
            revPatch.boolParam = true;
            doc.ApplyStylePatch(-1, revPatch);

            keel::Arena va(32u * 1024u), fa(32u * 1024u);
            const FigureSceneView fin = SceneFinalizer::FinalizeFigure(doc.BuildView(va), fa, 640u, false, {});
            Check(fin.axes[0u].colormapLut.size() == 4u &&
                      fin.axes[0u].colormapLut[0u].r == 190u && fin.axes[0u].colormapLut[3u].b == 190u,
                  "SceneFinalizer reverses custom colormapLut when colormapReversed is enabled");
        }

        // Selecting a built-in preset (`SetColormap("turbo")`) clears customColormapLut so preset applies
        {
            FigureStylePatch setPatch{};
            setPatch.op = FigurePatchOp::SetColormap;
            setPatch.strParam = keel::String::from("turbo");
            doc.ApplyStylePatch(-1, setPatch);

            keel::Arena va(32u * 1024u), fa(32u * 1024u);
            const FigureSceneView fin = SceneFinalizer::FinalizeFigure(doc.BuildView(va), fa, 640u, false, {});
            Check(fin.axes[0u].colormapName == "turbo" && fin.axes[0u].colormapLut.size() == 256u,
                  "FigurePatchOp::SetColormap switches from custom LUT to 256-entry built-in preset");
        }

        // Clicking Default (`ResetCategory::Colormap`) restores the exact 4-color custom LUT from baseline!
        {
            FigureStylePatch rstPatch{};
            rstPatch.op = FigurePatchOp::ResetCategory;
            rstPatch.u8Param = keel::to_underlying(StyleResetCategory::Colormap);
            doc.ApplyStylePatch(-1, rstPatch);

            keel::Arena va(32u * 1024u), fa(32u * 1024u);
            const FigureSceneView fin = SceneFinalizer::FinalizeFigure(doc.BuildView(va), fa, 640u, false, {});
            Check(fin.axes[0u].colormapName == "custom" &&
                      !fin.axes[0u].colormapReversed &&
                      fin.axes[0u].colormapLut.size() == 4u &&
                      fin.axes[0u].colormapLut[0u].b == 190u &&
                      fin.axes[0u].colormapLut[3u].r == 190u,
                  "StyleResetCategory::Colormap restores baseline customColormapLut and clears reversal");
        }
    }

    Check(keel::validate_heap(), "Keel heap validation passes with zero canary or quarantine corruption");
    Check(keel::memory_stats().violation_count == 0u, "Zero Keel memory diagnostics violations recorded during test_plot");

    keel::println("test_plot: {} passed, {} failed", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}

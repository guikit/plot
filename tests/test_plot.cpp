#include "guikit/backend/null_canvas.hpp"
#include "guikit/context.hpp"
#include "guikit/plot.hpp"
#include "keel/arena.h"
#include "keel/array.h"
#include "keel/format.h"
#include "keel/fs.h"
#include "keel/io.h"
#include "keel/math.h"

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
    opts.host = &host;

    // Frame 1 at 800x600 initializes baseline viewport (no spurious refresh)
    ui.BeginFrame({800.0f, 600.0f});
    keel::discard(fc.Render(ui, scene, opts));
    ui.EndFrame(canvas);

    // Frame 2 still at 800x600 (no resize)
    ui.BeginFrame({800.0f, 600.0f});
    keel::discard(fc.Render(ui, scene, opts));
    ui.EndFrame(canvas);
    Check(host.notifyCount == 0u, "FigureCanvas skips LOD refresh when viewport is unchanged");

    // Frame 3 resized to 1120x820 (> 180px wider, > 140px taller) -> triggers notification
    ui.BeginFrame({1120.0f, 820.0f});
    keel::discard(fc.Render(ui, scene, opts));
    ui.EndFrame(canvas);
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
    ui.OnMouseMove(hdr1);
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

} // namespace

int main() {
    TestTickEngine();
    TestColormapsAndFinalizer();
    TestDecimator();
    TestHitTesterAndSvgExport();
    TestHeadlessAllThreeApiLevels();
    TestViewportResizeLodNotification();
    TestLocalOverridesZoomLodAndOffscreenExport();
    TestGalleryAccordionSelectionAndDoubleClick();

    keel::println("test_plot: {} passed, {} failed", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}

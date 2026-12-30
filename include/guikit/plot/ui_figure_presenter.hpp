#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/context.hpp"
#include "guikit/core/geometry.hpp"
#include "guikit/core/sizing.hpp"
#include "guikit/plot/figure_canvas.hpp"
#include "guikit/plot/i_figure_host.hpp"
#include "guikit/plot/plot_types.hpp"
#include "guikit/style/state_color.hpp"
#include "guikit/views/table.hpp"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/optional.h"
#include "keel/smart_ptr.h"
#include "keel/string.h"

namespace guikit::plot {

/// Configuration options for `UiFigurePresenter::Render`.
struct UiFigurePresenterOptions {
    bool hostConnected = true;
    bool offscreenPreview = false;
    bool offscreenExport = false;
    bool measureOnly = false;
    keel::f32 offscreenPixelScale = 0.0f;
    AxisSize width{SizeMode::Stretch};
    AxisSize height{SizeMode::Stretch};
    Border border{.width = 0.0f, .radius = 0.0f};
    keel::Optional<IFigureHost&> host = keel::kNullOpt;
};

/// Single-source GuiKit presenter for modern App Designer UI figures (`uifigure` + `uigridlayout` + `ui*` + `uiaxes`).
/// Powers interactive rendering inside `FiguresExplorer` as well as headless offscreen rasterization/SVG export
/// in `FigureExporter` and thumbnail previews in `FiguresGallery`.
class UiFigurePresenter {
public:
    UiFigurePresenter() noexcept = default;
    ~UiFigurePresenter() noexcept = default;

    void Reset() noexcept;

    void Render(
        Context& ui,
        const FigureSceneView& rawScene,
        const UiFigurePresenterOptions& opts = {}
    );

    /// Renders a settled 2-pass offscreen frame of `rawScene` into `bounds` on `canvas` (PNG, SVG, or gallery preview).
    /// Layouts at the figure's design resolution (`figWidth x figHeight`) and maps into `bounds` via native `Transform2D`.
    static void PaintOffscreen(
        ICanvas& canvas,
        Rect bounds,
        const FigureSceneView& rawScene,
        bool allowUpscale = false
    );

private:
    struct EmbeddedAxesSlot {
        keel::i32 axesNodeId = -1;
        keel::UniquePtr<FigureCanvas> canvas{};
    };

    struct ControlStateEntry {
        keel::i32 figNodeId = -1;
        keel::i32 nodeId = -1;
        bool initialized = false;
        bool wasActive = false;
        bool wasFocused = false;
        bool htmlWasHovered = false;
        keel::u64 lastPostedHtmlSeq = 0u;
        Vec2 lastHtmlMousePx{-1.0f, -1.0f};
        keel::f64 liveScalar = 0.0;
        keel::f64 liveScalar2 = 100.0;
        keel::f64 lastSceneScalar = 0.0;
        keel::f64 lastSceneScalar2 = 100.0;
        keel::String editText{};
        keel::String lastSceneText{};
        keel::i32 editTableRow = -1;
        keel::i32 editTableCol = -1;
        keel::String cellEditBuf{};
        bool cellEditFocusPending = false;
        TableViewState tableState{};
    };

    [[nodiscard]] FigureCanvas& GetOrCreateAxesCanvas(keel::i32 axesNodeId);
    [[nodiscard]] ControlStateEntry& GetOrCreateControlState(keel::i32 figNodeId, keel::i32 nodeId);

    keel::i32 m_lastFigNodeId = -1;
    bool m_figMouseDragging = false;
    Vec2 m_lastFigMousePt{-1.0f, -1.0f};
    keel::Array<EmbeddedAxesSlot> m_axesCanvases{};
    keel::Array<ControlStateEntry> m_controlStates{};
};

} // namespace guikit::plot

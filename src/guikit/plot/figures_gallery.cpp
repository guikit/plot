#include "guikit/plot/figures_gallery.hpp"

#include "guikit/actions/button.hpp"
#include "guikit/actions/menu_button.hpp"
#include "guikit/display/canvas_widget.hpp"
#include "guikit/display/empty_state.hpp"
#include "guikit/graphics/draw_list.hpp"
#include "guikit/display/text.hpp"
#include "guikit/fields/input_field.hpp"
#include "guikit/fields/select.hpp"
#include "guikit/layout/column.hpp"
#include "guikit/layout/row.hpp"
#include "guikit/layout/scroll_area.hpp"
#include "guikit/layout/spacer.hpp"
#include "guikit/overlays/context_menu.hpp"
#include "guikit/plot/axes_layout.hpp"
#include "guikit/plot/figure_painter.hpp"
#include "guikit/plot/scene_finalizer.hpp"
#include "guikit/style/style_painter.hpp"
#include "guikit/surfaces/accordion.hpp"
#include "guikit/surfaces/box.hpp"
#include "guikit/surfaces/card.hpp"
#include "guikit/surfaces/status_bar.hpp"
#include "guikit/surfaces/toolbar.hpp"
#include "guikit/text/text_util.hpp"
#include "keel/algo.h"
#include "keel/arena.h"
#include "keel/atomic.h"
#include "keel/format.h"
#include "keel/hash.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

keel::Atomic<keel::u64> g_nextGalleryLayerInstanceId{1u};

[[nodiscard]] keel::u64 NextGalleryLayerInstanceId() noexcept {
    return g_nextGalleryLayerInstanceId.fetch_add(1u, keel::MemoryOrder::Relaxed);
}

[[nodiscard]] keel::f32 AspectRatioValue(PreviewAspect aspect) noexcept {
    switch (aspect) {
        case PreviewAspect::Standard4x3: return 4.0f / 3.0f;
        case PreviewAspect::Square1x1: return 1.0f;
        case PreviewAspect::Widescreen16x9:
        default: return 16.0f / 9.0f;
    }
}

[[nodiscard]] bool ContainsIgnoreCase(keel::StringRef hay, keel::StringRef needle) noexcept {
    if (needle.empty()) return true;
    if (hay.size() < needle.size()) return false;
    for (keel::usize i = 0u; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (keel::usize j = 0u; j < needle.size(); ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = keel::as<char>(a + ('a' - 'A'));
            if (b >= 'A' && b <= 'Z') b = keel::as<char>(b + ('a' - 'A'));
            if (a != b) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

} // namespace

FiguresGallery::FiguresGallery(keel::u32 defaultColumns) noexcept
    : m_defaultColumns((defaultColumns < 1u) ? 1u : ((defaultColumns > 4u) ? 4u : defaultColumns))
    , m_columns(m_defaultColumns)
    , m_layerInstanceId(NextGalleryLayerInstanceId()) {}

FiguresGallery::PreviewEntry* FiguresGallery::FindOrCreateEntry(keel::i32 figId) {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->figNodeId == figId) return m_entries[i].get();
    }
    auto entry = keel::make_unique<PreviewEntry>();
    entry->figNodeId = figId;
    PreviewEntry* ptr = entry.get();
    m_entries.push_back(keel::move(entry));
    return ptr;
}

bool FiguresGallery::IsFigureExpanded(keel::i32 figId) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->figNodeId == figId) return m_entries[i]->expanded;
    }
    return true;
}

void FiguresGallery::SetFigureExpanded(keel::i32 figId, bool expanded) noexcept {
    if (figId <= 0) return;
    PreviewEntry* entry = FindOrCreateEntry(figId);
    if (entry->expanded != expanded) {
        entry->expanded = expanded;
        entry->lastDrawnBounds = {};
    }
}

void FiguresGallery::SetAllFiguresExpanded(bool expanded) noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->expanded != expanded) {
            m_entries[i]->expanded = expanded;
            m_entries[i]->lastDrawnBounds = {};
        }
    }
}

Rect FiguresGallery::CardRect(keel::i32 figId) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->figNodeId == figId) return m_entries[i]->lastCardRect;
    }
    return {};
}

Rect FiguresGallery::HeaderRect(keel::i32 figId) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->figNodeId == figId) return m_entries[i]->lastHeaderRect;
    }
    return {};
}

Rect FiguresGallery::PreviewRect(keel::i32 figId) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->figNodeId == figId) return m_entries[i]->lastPreviewRect;
    }
    return {};
}

bool FiguresGallery::HasPreviewData(keel::i32 figId) const noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i]->figNodeId == figId) return m_entries[i]->hasData;
    }
    return false;
}

bool FiguresGallery::IsLayoutAtDefaults() const noexcept {
    if (m_columns != m_defaultColumns) return false;
    if (m_aspect != PreviewAspect::Widescreen16x9) return false;
    if (!m_filter.empty()) return false;
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (!m_entries[i]->expanded) return false;
    }
    return true;
}

void FiguresGallery::ResetEntryDrawnBounds() noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        m_entries[i]->lastDrawnBounds = {};
    }
}

void FiguresGallery::SetColumns(keel::u32 cols) noexcept {
    const keel::u32 clamped = (cols < 1u) ? 1u : ((cols > 4u) ? 4u : cols);
    if (m_columns != clamped) {
        m_columns = clamped;
        ResetEntryDrawnBounds();
    }
}

void FiguresGallery::SetAspectRatio(PreviewAspect aspect) noexcept {
    if (m_aspect != aspect) {
        m_aspect = aspect;
        ResetEntryDrawnBounds();
    }
}

void FiguresGallery::ResetLayout() noexcept {
    m_columns = m_defaultColumns;
    m_aspect = PreviewAspect::Widescreen16x9;
    m_filter.clear();
    m_clearFilterEditBuffer = true;
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        m_entries[i]->expanded = true;
        m_entries[i]->lastDrawnBounds = {};
    }
}

void FiguresGallery::ClearTransientState() noexcept {
    m_selectedFigId = -1;
    m_contextMenuFigId = -1;
    m_lastContentWidth = 0.0f;
    m_prevScrollSize = {};
    m_prevUiViewport = {};
    m_lastResizeSec = -100.0;
    m_lastResizeFrame = 0u;
    m_resizeActive = false;
    m_skipBoundsRead = true;
    m_lastCollapseAllRect = {};
    m_lastExpandAllRect = {};
    ResetEntryDrawnBounds();
}

void FiguresGallery::InvalidateFigureCache(keel::i32 figId) noexcept {
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        PreviewEntry& e = *m_entries[i];
        if (figId < 0 || e.figNodeId == figId) {
            e.syncedFigGen = 0u;
            e.syncedSceneGen = 0u;
            e.syncedRawSceneGen = 0u;
            e.pixelCache.Invalidate();
        }
    }
    ++m_layerEpoch;
}

void FiguresGallery::Clear() noexcept {
    m_entries.clear();
    m_scratchArena.reset();
    m_selectedFigId = -1;
    m_contextMenuFigId = -1;
    m_lastContentWidth = 0.0f;
    m_prevScrollSize = {};
    m_prevUiViewport = {};
    m_lastResizeSec = -100.0;
    m_lastResizeFrame = 0u;
    m_resizeActive = false;
    m_skipBoundsRead = true;
    m_lastCollapseAllRect = {};
    m_lastExpandAllRect = {};
    ++m_layerEpoch;
}

void FiguresGallery::PruneClosedEntries(keel::ArrayRef<FigureSummary> figs) {
    keel::usize idx = 0u;
    while (idx < m_entries.size()) {
        bool alive = false;
        for (keel::usize j = 0u; j < figs.size(); ++j) {
            if (figs[j].nodeId == m_entries[idx]->figNodeId) {
                alive = true;
                break;
            }
        }
        if (!alive) {
            m_entries.swap_remove(idx);
        } else {
            ++idx;
        }
    }
}

void FiguresGallery::Render(
    Context& ui,
    IFigureHost& host,
    const FiguresGalleryOptions& opts
) {
    const bool connected = host.IsConnected();
    const keel::f64 nowSec = ui.GetCurrentTimeSec();
    const keel::u64 frameIdx = ui.GetFrameIndex();
    m_frameTimeSec = nowSec;
    m_frameIndex = frameIdx;
    const Vec2 curUiVp = ui.GetLogicalViewport();
    if (m_prevUiViewport.x <= 4.0f) {
        m_prevUiViewport = curUiVp;
    } else if (keel::abs(curUiVp.x - m_prevUiViewport.x) > 0.5f ||
               keel::abs(curUiVp.y - m_prevUiViewport.y) > 0.5f) {
        m_prevUiViewport = curUiVp;
        if (m_prevScrollSize.x > 24.0f) {
            m_lastResizeSec = nowSec;
            m_lastResizeFrame = frameIdx;
            m_resizeActive = true;
        }
    }
    bool settledThisFrame = false;
    if (m_resizeActive) {
        const bool settledByTime = (nowSec - m_lastResizeSec) >= 0.09;
        const bool settledByIdleFrames = (nowSec == m_lastResizeSec) && (frameIdx >= m_lastResizeFrame + 3u);
        if (settledByTime || settledByIdleFrames) {
            m_resizeActive = false;
            settledThisFrame = true;
        }
    }
    const keel::usize totalFigs = connected ? host.FigureCount() : 0u;
    const keel::i32 activeFigId = connected ? host.ActiveFigureId() : -1;
    const keel::u64 sceneGen = connected ? host.SceneGeneration() : 0u;

    keel::Array<FigureSummary> allFigs;
    allFigs.reserve(totalFigs);
    for (keel::usize i = 0u; i < totalFigs; ++i) {
        allFigs.push_back(host.FigureSummaryAt(i));
    }
    PruneClosedEntries(allFigs.as_ref());

    if (!ui.GetOpenPopupId().IsValid()) {
        m_contextMenuFigId = -1;
    } else if (m_contextMenuFigId > 0) {
        bool cmAlive = false;
        for (keel::usize i = 0u; i < allFigs.size(); ++i) {
            if (allFigs[i].nodeId == m_contextMenuFigId) { cmAlive = true; break; }
        }
        if (!cmAlive) m_contextMenuFigId = -1;
    }

    if (!opts.selectable) {
        m_selectedFigId = -1;
    } else if (m_selectedFigId > 0) {
        bool selAlive = false;
        for (keel::usize i = 0u; i < allFigs.size(); ++i) {
            if (allFigs[i].nodeId == m_selectedFigId) { selAlive = true; break; }
        }
        if (!selAlive) m_selectedFigId = -1;
    }

    const bool ideIsDark = ui.GetTheme().palette.background.IsDarkSurface();
    auto resetFigureToBaseline = [&](keel::i32 fid) {
        FigureStylePatch patch;
        patch.op = FigurePatchOp::ResetCategory;
        patch.u8Param = keel::to_underlying(StyleResetCategory::All);
        patch.ideIsDark = ideIsDark;
        host.ApplyStylePatch(fid, kAllAxesScope, patch);
        if (PreviewEntry* pe = FindOrCreateEntry(fid)) {
            pe->syncedFigGen = 0u;
            pe->syncedSceneGen = 0u;
            pe->syncedRawSceneGen = 0u;
            pe->pixelCache.Invalidate();
        }
    };

    const UiTheme& theme = ui.GetTheme();
    const ThemePalette& pal = theme.palette;
    const bool recessedPreview = theme.Painter().GetChromeMetrics(theme).recessedRegions;
    const keel::f32 previewFrameInset = recessedPreview
        ? theme.Painter().GetSurfaceFrameInset(theme, SurfaceRole::Sunken, 1.0f, false)
        : 0.0f;
    const keel::f32 cardFrameInset = theme.Painter().GetSurfaceFrameInset(theme, SurfaceRole::Flat, 1.0f, false);
    const bool sunkenGalleryViewport = !opts.compactLayout && recessedPreview;
    const keel::f32 galleryFrameInset = sunkenGalleryViewport
        ? theme.Painter().GetSurfaceFrameInset(theme, SurfaceRole::Sunken, 1.0f, false)
        : 0.0f;
    const keel::f32 rootPadX = opts.compactLayout ? 8.0f : 0.0f;
    const keel::f32 fallbackContentW = (opts.initialWidthHint > 24.0f)
        ? keel::max(24.0f, opts.initialWidthHint - rootPadX - galleryFrameInset * 2.0f)
        : (opts.compactLayout ? 240.0f : keel::max(320.0f, ui.GetLogicalViewport().x));
    const keel::f32 effectiveContentW = (m_lastContentWidth > 24.0f)
        ? m_lastContentWidth
        : fallbackContentW;

    bool pendingCloseAll = false;

    auto trimmedFilter = [&]() noexcept -> keel::StringRef {
        keel::StringRef q = m_filter.as_ref();
        while (!q.empty() && (q.front() == ' ' || q.front() == '\t' || q.front() == '\r' || q.front() == '\n')) {
            q = q.substr(1u);
        }
        while (!q.empty() && (q.back() == ' ' || q.back() == '\t' || q.back() == '\r' || q.back() == '\n')) {
            q = q.substr(0u, q.size() - 1u);
        }
        return q;
    };
    auto matchesFigureFilter = [&](const FigureSummary& fs, keel::StringRef q) noexcept -> bool {
        if (!fs.visible) return false;
        if (q.empty()) return true;
        return ContainsIgnoreCase(fs.displayTitle.as_ref(), q) ||
               ContainsIgnoreCase(fs.name.as_ref(), q);
    };

    auto emitControls = [&]() {
        Response filterRes{};
        if (!opts.compactLayout) {
            InputFieldOptions filterOpts;
            filterOpts.placeholder = "Filter figures...";
            filterOpts.prefix = Icon::Search();
            filterOpts.clearable = true;
            filterOpts.blurOnCancel = m_filter.empty();
            filterOpts.size = UiSize::Xs;
            filterOpts.width = 200.0f;
            filterRes = InputField(ui, m_filter, filterOpts);
            if (m_clearFilterEditBuffer) {
                ui.SetTextEditBuffer(filterRes.id, "");
                ui.SetTextEditCursor(filterRes.id, 0u, 0u);
                m_clearFilterEditBuffer = false;
            }
            if (filterRes.focused && !m_filter.empty() && ui.ConsumeKey(Key::Escape)) {
                m_filter.clear();
                ui.SetTextEditBuffer(filterRes.id, "");
                ui.SetTextEditCursor(filterRes.id, 0u, 0u);
                ui.RequestRepaint(2);
            }
        }

        const bool layoutAtDefaults = IsLayoutAtDefaults();
        const bool hasOpenFigures = connected && !allFigs.empty();
        const UiSize btnSize = opts.compactLayout ? UiSize::Xs : UiSize::Sm;
        const AxisSize btnHeight = opts.compactLayout ? AxisSize(21.0f) : AxisSize{};
        if (auto resetMenu = MenuButton(ui, {
            .text = "Reset",
            .tooltip = "Reset gallery layout or restore all figures to script defaults",
            .disabled = layoutAtDefaults && !hasOpenFigures,
            .size = btnSize,
            .height = btnHeight,
            .style = ButtonStyle::Default,
        }, {.minWidth = 184.0f, .size = UiSize::Sm})) {
            if (resetMenu.Item("Reset Layout", {.disabled = layoutAtDefaults})) {
                ResetLayout();
                if (filterRes.id.IsValid()) {
                    ui.SetTextEditBuffer(filterRes.id, "");
                    ui.SetTextEditCursor(filterRes.id, 0u, 0u);
                    m_clearFilterEditBuffer = false;
                }
                ui.RequestRepaint(2);
            }
            if (resetMenu.Item("Reset All Figures", {.disabled = !hasOpenFigures})) {
                for (keel::usize i = 0u; i < allFigs.size(); ++i) {
                    resetFigureToBaseline(allFigs[i].nodeId);
                }
                if (opts.onFigureReset) {
                    opts.onFigureReset(kAllAxesScope);
                }
                ui.RequestRepaint(2);
            }
        }

        static constexpr keel::StringRef kColLabels[4] = {"1x", "2x", "3x", "4x"};
        keel::usize colIdx = keel::clamp<keel::usize>(keel::as<keel::usize>(m_columns - 1u), 0u, 3u);
        SelectOptions colOpts;
        colOpts.tooltip = "Thumbnail columns";
        colOpts.size = UiSize::Sm;
        colOpts.width = SizeMode::Fit;
        if (Select(ui, colIdx, keel::ArrayRef<keel::StringRef>(kColLabels, 4u), colOpts).changed) {
            SetColumns(keel::as<keel::u32>(colIdx + 1u));
        }

        static constexpr keel::StringRef kAspectLabels[3] = {"16:9", "4:3", "1:1"};
        keel::usize aspIdx = keel::clamp<keel::usize>(keel::to_underlying(m_aspect), 0u, 2u);
        SelectOptions aspOpts;
        aspOpts.tooltip = "Aspect ratio for figure previews";
        aspOpts.size = UiSize::Sm;
        aspOpts.width = SizeMode::Fit;
        if (Select(ui, aspIdx, keel::ArrayRef<keel::StringRef>(kAspectLabels, 3u), aspOpts).changed) {
            SetAspectRatio(keel::from_underlying<PreviewAspect>(keel::as<keel::u8>(aspIdx)));
        }

        const bool showAccordionControls = (m_columns == 1u) && opts.collapsibleSingleColumn;
        if (showAccordionControls) {
            const keel::StringRef curQ = trimmedFilter();
            bool hasMatchingFigures = false;
            bool anyExpanded = false;
            bool anyCollapsed = false;
            for (keel::usize i = 0u; i < allFigs.size(); ++i) {
                if (!matchesFigureFilter(allFigs[i], curQ)) continue;
                hasMatchingFigures = true;
                if (IsFigureExpanded(allFigs[i].nodeId)) {
                    anyExpanded = true;
                } else {
                    anyCollapsed = true;
                }
            }

            const Response collapseRes = Button(ui, {
                .icon = Icon::CollapseAll(),
                .square = true,
                .tooltip = "Collapse all figures",
                .disabled = !connected || !hasMatchingFigures || !anyExpanded,
                .size = btnSize,
                .height = btnHeight,
                .style = ButtonStyle::Default
            });
            m_lastCollapseAllRect = collapseRes.rect;
            if (collapseRes) {
                for (keel::usize i = 0u; i < allFigs.size(); ++i) {
                    if (matchesFigureFilter(allFigs[i], curQ)) {
                        SetFigureExpanded(allFigs[i].nodeId, false);
                    }
                }
                ui.RequestRepaint(2);
            }

            const Response expandRes = Button(ui, {
                .icon = Icon::ExpandAll(),
                .square = true,
                .tooltip = "Expand all figures",
                .disabled = !connected || !hasMatchingFigures || !anyCollapsed,
                .size = btnSize,
                .height = btnHeight,
                .style = ButtonStyle::Default
            });
            m_lastExpandAllRect = expandRes.rect;
            if (expandRes) {
                for (keel::usize i = 0u; i < allFigs.size(); ++i) {
                    if (matchesFigureFilter(allFigs[i], curQ)) {
                        SetFigureExpanded(allFigs[i].nodeId, true);
                    }
                }
                ui.RequestRepaint(2);
            }
        } else {
            m_lastCollapseAllRect = {};
            m_lastExpandAllRect = {};
        }

        Spacer(ui);

        if (opts.showCreateButton) {
            if (Button(ui, {
                .icon = Icon::Plus(),
                .square = true,
                .tooltip = "New figure",
                .disabled = !connected,
                .size = btnSize,
                .height = btnHeight,
                .style = ButtonStyle::Ghost
            })) {
                if (opts.onCreateFigure) opts.onCreateFigure();
                else host.CreateFigure();
            }
        }

        if (opts.allowCloseFigure) {
            const bool iconOnlyCloseAll = opts.compactLayout && effectiveContentW > 24.0f && effectiveContentW < 252.0f;
            if (Button(ui, {
                .text = iconOnlyCloseAll ? keel::StringRef{} : keel::StringRef("Close All"),
                .icon = iconOnlyCloseAll ? Icon::Close() : Icon{},
                .square = iconOnlyCloseAll,
                .tooltip = "Close all open figures",
                .disabled = !hasOpenFigures,
                .size = btnSize,
                .height = btnHeight,
                .style = ButtonStyle::Default
            })) {
                pendingCloseAll = true;
            }
        }
    };

    // ── Filtered figure list ───────────────────────────────────────────────
    keel::Array<keel::usize> visIndices;
    visIndices.reserve(allFigs.size());
    const keel::StringRef filterQ = trimmedFilter();
    for (keel::usize i = 0u; i < allFigs.size(); ++i) {
        if (!matchesFigureFilter(allFigs[i], filterQ)) continue;
        visIndices.push_back(i);
    }

    if (auto root = Column(ui, {
        .gap = opts.compactLayout ? 6.0f : 0.0f,
        .padding = opts.compactLayout ? Padding::All(4.0f) : Padding::All(0.0f),
        .width = SizeMode::Stretch,
        .height = SizeMode::Stretch
    })) {
        // ── 1. Controls bar ────────────────────────────────────────────────
        if (opts.compactLayout) {
            if (auto barRow = Row(ui, {
                .gap = 2.0f,
                .align = Alignment::Center,
                .width = SizeMode::Stretch
            })) {
                emitControls();
            }
        } else {
            if (auto tb = Toolbar(ui, {
                .style = ToolbarStyle::Header,
                .overflow = ToolbarOverflow::Clip,
                .gap = 6.0f,
                .padding = Padding::Symmetric(10.0f, 0.0f),
                .border = Border{.width = sunkenGalleryViewport ? 0.0f : 1.0f, .radius = 0.0f},
                .size = UiSize::Sm
            })) {
                emitControls();
            }
        }

        // ── 2. Scrollable Multi-Column Live Thumbnail Grid ─────────────────
        const keel::u32 cols = keel::clamp<keel::u32>(m_columns, 1u, 4u);
        const keel::f32 rowGap = opts.compactLayout ? 8.0f : 12.0f;
        const keel::f32 outerPad = opts.compactLayout ? 8.0f : 24.0f;
        const keel::f32 availW = keel::max(120.0f, effectiveContentW - outerPad);
        const keel::f32 colW = keel::max(
            60.0f,
            (availW - rowGap * keel::as<keel::f32>(cols - 1u)) / keel::as<keel::f32>(cols)
        );
        const keel::f32 canvasW = keel::max(48.0f, colW - 12.0f - (cardFrameInset + previewFrameInset) * 2.0f);
        const keel::f32 canvasH = keel::clamp(
            keel::round(canvasW / AspectRatioValue(m_aspect)),
            56.0f,
            opts.compactLayout ? 480.0f : 560.0f
        );
        const keel::f32 previewOuterH = canvasH + previewFrameInset * 2.0f;

        keel::i32 pendingOpen = -1;
        keel::i32 pendingSubplotFig = -1;
        keel::i32 pendingSubplotAxes = -1;
        keel::i32 pendingWindow = -1;
        keel::i32 pendingClose = -1;
        keel::i32 pendingReset = -1;

        if (auto galleryWell = Box(ui, {
            .gap = 0.0f,
            .padding = Padding::All(0.0f),
            .width = SizeMode::Stretch,
            .height = SizeMode::Stretch,
            .background = StateColor::None(),
            .border = sunkenGalleryViewport ? Border{.width = 1.0f, .radius = 0.0f} : Border{.width = 0.0f, .radius = 0.0f},
            .surface = sunkenGalleryViewport ? SurfaceRole::Sunken : SurfaceRole::None,
            .clipChildren = sunkenGalleryViewport
        })) {
        if (auto scroll = ScrollArea(ui, {
            .gap = rowGap,
            .padding = opts.compactLayout ? Padding::All(2.0f) : Padding::All(12.0f),
            .width = SizeMode::Stretch,
            .height = SizeMode::Stretch,
            .size = UiSize::Sm
        })) {
            Rect scrollBounds{};
            if (m_skipBoundsRead) {
                m_skipBoundsRead = false;
            } else {
                scrollBounds = scroll.GetBounds();
                if (scrollBounds.w > 24.0f) {
                    m_lastContentWidth = scrollBounds.w;
                }
                if (scrollBounds.w > 24.0f && scrollBounds.h > 24.0f) {
                    if (m_prevScrollSize.x <= 24.0f) {
                        m_prevScrollSize = {scrollBounds.w, scrollBounds.h};
                        ResetEntryDrawnBounds();
                    } else if (keel::abs(scrollBounds.w - m_prevScrollSize.x) > 0.5f ||
                               keel::abs(scrollBounds.h - m_prevScrollSize.y) > 0.5f) {
                        m_prevScrollSize = {scrollBounds.w, scrollBounds.h};
                        // Ignore 1-frame delayed ScrollArea catch-up on the exact settle frame
                        if (!settledThisFrame) {
                            m_lastResizeSec = nowSec;
                            m_lastResizeFrame = frameIdx;
                            m_resizeActive = true;
                        }
                    }
                }
            }
            if (m_resizeActive) {
                ui.RequestRepaint(2);
            }
            const bool hasScrollClip = (scrollBounds.w > 24.0f && scrollBounds.h > 24.0f);
            const Vec2 logVp = ui.GetLogicalViewport();

            if (!connected) {
                EmptyStateOptions discOpts;
                discOpts.title = host.DisconnectedTitle();
                if (!opts.disconnectedActionLabel.empty() && opts.onDisconnectedAction) {
                    discOpts.actionLabel = opts.disconnectedActionLabel;
                    discOpts.onAction = opts.onDisconnectedAction;
                }
                discOpts.size = UiSize::Sm;
                discOpts.padding = Padding::All(opts.compactLayout ? 12.0f : 24.0f);
                keel::discard(EmptyState(ui, discOpts));
            } else if (visIndices.empty()) {
                EmptyStateOptions esOpts;
                esOpts.title = allFigs.empty() ? opts.emptyTitle : opts.noMatchText;
                if (allFigs.empty() && !opts.emptyHint.empty()) {
                    esOpts.description = opts.emptyHint;
                }
                esOpts.size = UiSize::Sm;
                esOpts.padding = Padding::All(opts.compactLayout ? 12.0f : 24.0f);
                keel::discard(EmptyState(ui, esOpts));
            } else {
                const Id gridFocusOwnerId = ui.MakeChildId(keel::CallSite::current());
                auto gridFocusScope = ui.ScopedFocusOwner(gridFocusOwnerId);

                struct CardFocusSlot {
                    keel::i32 figNodeId{-1};
                    Id headerFocusId{};
                    Id primaryFocusId{};
                };
                keel::Array<CardFocusSlot> focusSlots;
                focusSlots.reserve(visIndices.size());

                for (keel::usize rowStart = 0u; rowStart < visIndices.size(); rowStart += cols) {
                    ui.PushId(keel::as<keel::i32>(rowStart));
                    if (auto gridRow = Row(ui, {
                        .gap = rowGap,
                        .align = Alignment::Start,
                        .width = SizeMode::Stretch
                    })) {
                        for (keel::u32 cIdx = 0u; cIdx < cols; ++cIdx) {
                            const keel::usize listIdx = rowStart + cIdx;
                            if (listIdx >= visIndices.size()) {
                                ui.PushId(keel::as<keel::i32>(cIdx));
                                keel::discard(Box(ui, {
                                    .width = SizeMode::Stretch,
                                    .height = 1.0f
                                }));
                                ui.PopId();
                                continue;
                            }

                            const FigureSummary& sum = allFigs[visIndices[listIdx]];
                            ui.PushId(sum.nodeId);

                            PreviewEntry* entry = FindOrCreateEntry(sum.nodeId);
                            const bool isActive = (sum.nodeId == activeFigId);
                            const bool isSelected = opts.selectable && (m_selectedFigId > 0) && (sum.nodeId == m_selectedFigId);
                            const bool isMenuHighlighted = (m_contextMenuFigId > 0) && (sum.nodeId == m_contextMenuFigId);
                            const bool useAccordion = (cols == 1u) && opts.collapsibleSingleColumn;
                            const bool showBody = !useAccordion || entry->expanded;

                            const bool knownOffscreen = entry->hasData && hasScrollClip && entry->lastCardRect.h > 4.0f &&
                                (entry->lastCardRect.Bottom() < scrollBounds.y - previewOuterH ||
                                 entry->lastCardRect.y > scrollBounds.Bottom() + previewOuterH);
                            if ((showBody || !entry->hasData) && !knownOffscreen) {
                                m_scratchArena.reset();
                                FigureSceneView rawScene{};
                                const bool gotFresh = host.TryGetFigureScene(sum.nodeId, sum.generation, m_scratchArena, rawScene);
                                const bool hasScene = gotFresh || host.TryGetCachedPreviewScene(sum.nodeId, m_scratchArena, rawScene);
                                if (!hasScene) {
                                    entry->previewScene = FigureSceneView{};
                                    entry->hasData = false;
                                } else {
                                    const keel::u32 approxW = keel::max<keel::u32>(64u, keel::as<keel::u32>(canvasW));
                                    const keel::u32 widthBucket = (approxW / 32u) * 32u;
                                    const bool contentChanged = !entry->hasData ||
                                        entry->syncedFigGen != sum.generation ||
                                        entry->syncedSceneGen != sceneGen ||
                                        entry->syncedRawSceneGen != rawScene.sceneGeneration ||
                                        entry->syncedIdeDark != ideIsDark;
                                    const bool widthChanged = (entry->finalizedWidthBucket != widthBucket);
                                    if (contentChanged || (widthChanged && !m_resizeActive)) {
                                        entry->previewArena.reset();
                                        FigureSceneView effRaw = rawScene;
                                        effRaw.bgColor = ResolveEffectiveFigureBg(rawScene, ideIsDark);
                                        entry->previewScene = SceneFinalizer::FinalizeFigure(
                                            effRaw,
                                            entry->previewArena,
                                            approxW,
                                            true
                                        );
                                        entry->syncedFigGen = sum.generation;
                                        entry->syncedSceneGen = sceneGen;
                                        entry->syncedRawSceneGen = rawScene.sceneGeneration;
                                        entry->finalizedWidthBucket = widthBucket;
                                        entry->syncedIdeDark = ideIsDark;
                                        entry->hasData = true;
                                        entry->pixelCache.Invalidate();
                                        entry->lastDrawnBounds = {};
                                    }
                                }
                            }
                            if (!showBody) {
                                entry->lastPreviewRect = {};
                            }

                            const keel::String titleStr = sum.displayTitle.empty()
                                ? keel::format("Figure {}", sum.number)
                                : sum.displayTitle.clone();

                            StateColor borderCol{};
                            borderCol.normal = isSelected ? pal.accent : (isMenuHighlighted ? pal.borderHover : pal.border);
                            borderCol.hover = isSelected ? pal.accent : pal.borderHover;

                            StateColor cardBg{};
                            cardBg.normal = isMenuHighlighted ? pal.surfaceHover.WithAlphaF(0.35f) : pal.surface;
                            cardBg.hover = pal.surfaceHover.WithAlphaF(0.35f);

                            const Border cardBorder{
                                .width = isSelected ? 1.5f : 1.0f,
                                .color = borderCol
                            };

                            auto emitContextMenu = [&](const Response& anchorRes) {
                                if (auto cm = ContextMenuOnRightClick(ui, anchorRes, {.size = UiSize::Sm})) {
                                    m_contextMenuFigId = sum.nodeId;
                                    if (cm.Item("Open Figure")) {
                                        if (opts.selectable) m_selectedFigId = sum.nodeId;
                                        pendingOpen = sum.nodeId;
                                    }
                                    if (opts.onOpenWindow) {
                                        if (cm.Item("Open in Separate Window", {.icon = Icon::ExternalLink()})) {
                                            pendingWindow = sum.nodeId;
                                        }
                                    }
                                    if (entry->hasData && entry->previewScene.axes.size() > 1u && opts.onOpenSubplot) {
                                        if (auto sub = cm.SubMenu("Open Subplot", {.icon = Icon::LineChart()})) {
                                            keel::Array<keel::usize> order;
                                            AxesLayout::CollectVisualSubplotOrder(entry->previewScene.axes, order);
                                            for (keel::usize k = 0u; k < order.size(); ++k) {
                                                const AxesSceneView& ax = entry->previewScene.axes[order[k]];
                                                const keel::String slbl = ax.title.empty()
                                                    ? keel::format("Subplot {}", k + 1u)
                                                    : keel::format("Subplot {}: {}", k + 1u, ax.title);
                                                if (sub.Item(slbl.as_ref())) {
                                                    pendingSubplotFig = sum.nodeId;
                                                    pendingSubplotAxes = ax.nodeId;
                                                }
                                            }
                                        }
                                    }
                                    if (cm.Item("Reset Figure")) {
                                        pendingReset = sum.nodeId;
                                    }
                                    if (opts.allowCloseFigure) {
                                        cm.Separator();
                                        if (cm.Item("Close Figure", {.icon = Icon::Trash()})) {
                                            pendingClose = sum.nodeId;
                                        }
                                    }
                                }
                            };

                            auto renderPreviewCanvas = [&]() -> Id {
                                keel::Fnv1aHasher ph;
                                ph.add_int(entry->figNodeId);
                                ph.add_int(entry->hasData ? 1 : 0);
                                ph.add_int(entry->previewScene.sceneGeneration);
                                ph.add_int(entry->finalizedWidthBucket);
                                ph.add_int(entry->previewScene.bgColor.r);
                                ph.add_int(entry->previewScene.bgColor.g);
                                ph.add_int(entry->previewScene.bgColor.b);
                                ph.add_int(keel::to_underlying(entry->previewScene.canvasTheme));
                                ph.add_int(keel::to_underlying(entry->previewScene.seriesPalette));
                                ph.add_int(entry->previewScene.hasCustomSeriesPalette ? 1 : 0);
                                ph.add_int(keel::round_i64(canvasW));
                                ph.add_int(keel::round_i64(canvasH));
                                ph.add_int(m_resizeActive ? 1 : 0);
                                Response previewRes{};
                                if (auto previewWell = Box(ui, {
                                    .gap = 0.0f,
                                    .padding = Padding::All(0.0f),
                                    .width = SizeMode::Stretch,
                                    .height = previewOuterH,
                                    .background = StateColor::None(),
                                    .border = recessedPreview ? Border{.width = 1.0f, .radius = 0.0f} : Border{.width = 0.0f, .radius = 0.0f},
                                    .surface = recessedPreview ? SurfaceRole::Sunken : SurfaceRole::None,
                                    .clipChildren = recessedPreview
                                })) {
                                    previewRes = CanvasWidget(
                                        ui,
                                        {
                                            .intrinsicSize = {canvasW, canvasH},
                                            .focusable = opts.selectable,
                                            .clip = true,
                                            .cursor = CursorType::Default,
                                            .contentHash = ph.state,
                                            .size = UiSize::Sm,
                                            .width = SizeMode::Stretch,
                                            .height = SizeMode::Stretch
                                        },
                                        [self = this, uiPtr = &ui, entry, instId = m_layerInstanceId, epoch = m_layerEpoch, scrollBounds, hasScrollClip, settledThisFrame, logVp](ICanvas& canvas, Rect bounds, const Response& /*state*/, const UiTheme& th) {
                                            const Rect clipR = hasScrollClip ? scrollBounds : Rect(0.0f, 0.0f, logVp.x, logVp.y);
                                            if (clipR.w > 8.0f && clipR.h > 8.0f) {
                                                if (bounds.Bottom() < clipR.y - 2.0f || bounds.y > clipR.Bottom() + 2.0f ||
                                                    bounds.Right() < clipR.x - 2.0f || bounds.x > clipR.Right() + 2.0f) {
                                                    return;
                                                }
                                            }
                                            if (!entry->hasData) {
                                                canvas.DrawRect(bounds, th.palette.surface);
                                                canvas.DrawTextBox(
                                                    "Loading...",
                                                    bounds,
                                                    11.0f,
                                                    th.palette.textMuted,
                                                    0.5f,
                                                    0.5f
                                                );
                                                return;
                                            }
                                            bool localResizeActive = self->m_resizeActive;
                                            if (entry->lastDrawnBounds.w <= 4.0f || entry->lastDrawnBounds.h <= 4.0f) {
                                                entry->lastDrawnBounds = bounds;
                                            } else if (keel::abs(bounds.w - entry->lastDrawnBounds.w) > 0.5f ||
                                                       keel::abs(bounds.h - entry->lastDrawnBounds.h) > 0.5f) {
                                                entry->lastDrawnBounds = bounds;
                                                if (!settledThisFrame) {
                                                    self->m_lastResizeSec = self->m_frameTimeSec;
                                                    self->m_lastResizeFrame = self->m_frameIndex;
                                                    self->m_resizeActive = true;
                                                    localResizeActive = true;
                                                    uiPtr->RequestRepaint(2);
                                                }
                                            }
                                            const FigureSceneView& pscene = entry->previewScene;
                                            keel::Fnv1aHasher h;
                                            h.add_int(entry->figNodeId);
                                            h.add_int(pscene.sceneGeneration);
                                            h.add_int(entry->finalizedWidthBucket);
                                            h.add_int(pscene.bgColor.r);
                                            h.add_int(pscene.bgColor.g);
                                            h.add_int(pscene.bgColor.b);
                                            h.add_int(keel::to_underlying(pscene.canvasTheme));
                                            h.add_int(keel::to_underlying(pscene.seriesPalette));
                                            h.add_int(pscene.hasCustomSeriesPalette ? 1 : 0);
                                            h.add_int(keel::round_i64(keel::as<keel::f64>(canvas.GetScale()) * 100.0));
                                            const keel::u64 cacheHash = h.state;

                                            bool restored = false;
                                            if (auto* gpuLayer = canvas.QueryRetainedLayerCanvas()) {
                                                const keel::u64 layerKey = keel::hash_args(
                                                    0x4647414C5F4C5952ULL,
                                                    instId,
                                                    epoch,
                                                    entry->figNodeId
                                                );
                                                if (gpuLayer->DrawCachedLayer(layerKey, cacheHash, bounds)) {
                                                    restored = true;
                                                } else if (localResizeActive && gpuLayer->DrawCachedLayerScaled(layerKey, cacheHash, bounds, 1.75f)) {
                                                    restored = true;
                                                } else {
                                                    entry->surfaceCache.allowScaledLayerReuse = false;
                                                    DrawList localList;
                                                    DrawListRecorder localRec(localList, &canvas);
                                                    localRec.Begin(
                                                        keel::as<keel::u32>(keel::max(1, keel::round_i32(bounds.w * canvas.GetScale()))),
                                                        keel::as<keel::u32>(keel::max(1, keel::round_i32(bounds.h * canvas.GetScale()))),
                                                        canvas.GetScale()
                                                    );
                                                    FigurePainter::PaintFinalizedPreview(
                                                        localRec,
                                                        Rect(0.0f, 0.0f, bounds.w, bounds.h),
                                                        pscene,
                                                        &entry->surfaceCache
                                                    );
                                                    if (gpuLayer->BakeCachedLayer(layerKey, cacheHash, Vec2{bounds.w, bounds.h}, localList)) {
                                                        restored = gpuLayer->DrawCachedLayer(layerKey, cacheHash, bounds);
                                                    }
                                                }
                                            }
                                            if (!restored && canvas.UsesCpuFramebuffer() && entry->pixelCache.valid &&
                                                entry->pixelCache.stateHash == cacheHash &&
                                                keel::abs(entry->pixelCache.rect.w - bounds.w) < 0.5f &&
                                                keel::abs(entry->pixelCache.rect.h - bounds.h) < 0.5f) {
                                                restored = canvas.RestoreRegion(
                                                    bounds,
                                                    PixelRef(entry->pixelCache.pixels.as_ref(), entry->pixelCache.width, entry->pixelCache.height)
                                                );
                                            }
                                            if (!restored) {
                                                FigurePainter::PaintFinalizedPreview(canvas, bounds, pscene, &entry->surfaceCache);
                                                if (canvas.UsesCpuFramebuffer()) {
                                                    keel::u32 cw = 0u, ch = 0u;
                                                    if (canvas.CaptureRegion(bounds, entry->pixelCache.pixels, cw, ch)) {
                                                        entry->pixelCache.width = cw;
                                                        entry->pixelCache.height = ch;
                                                        entry->pixelCache.rect = bounds;
                                                        entry->pixelCache.stateHash = cacheHash;
                                                        entry->pixelCache.valid = true;
                                                    }
                                                }
                                            }
                                        }
                                    );
                                }
                                entry->lastPreviewRect = previewRes.rect;

                                if (opts.selectable && previewRes.clicked) {
                                    m_selectedFigId = sum.nodeId;
                                }
                                if (previewRes.doubleClicked) {
                                    if (opts.selectable) m_selectedFigId = sum.nodeId;
                                    pendingOpen = sum.nodeId;
                                }
                                if (opts.selectable &&
                                    previewRes.focused &&
                                    ui.GetInputModality() == InputModality::Keyboard &&
                                    m_selectedFigId != sum.nodeId) {
                                    m_selectedFigId = sum.nodeId;
                                }
                                emitContextMenu(previewRes);
                                return previewRes.id;
                            };

                            if (auto card = Card(ui, {
                                .gap = useAccordion ? 0.0f : 5.0f,
                                .padding = useAccordion ? Padding::All(0.0f) : Padding::All(6.0f),
                                .width = SizeMode::Stretch,
                                .height = SizeMode::Fit,
                                .background = cardBg,
                                .border = cardBorder
                            })) {
                                entry->lastCardRect = card.GetBounds();

                                if (useAccordion) {
                                    AccordionOptions aopts;
                                    aopts.label = titleStr.as_ref();
                                    if (isActive && !opts.activeBadgeText.empty()) {
                                        aopts.badge = UiText(opts.activeBadgeText, theme.GetSemanticAccent(UiVariant::Primary));
                                    }
                                    aopts.closable = opts.allowCloseFigure;
                                    aopts.closeTooltip = "Close Figure";
                                    aopts.chevronPlacement = Placement::Leading;
                                    aopts.gap = 0.0f;
                                    aopts.padding = Padding(6.0f, 0.0f, 6.0f, 6.0f);
                                    aopts.background = StateColor::None();
                                    aopts.border = Border{.width = 0.0f, .radius = 0.0f};
                                    aopts.size = UiSize::Sm;

                                    const bool wasExpanded = entry->expanded;
                                    auto acc = Accordion(ui, entry->expanded, aopts);
                                    if (entry->expanded != wasExpanded) {
                                        entry->lastDrawnBounds = {};
                                    }
                                    if (acc.closeClicked) {
                                        pendingClose = sum.nodeId;
                                    }
                                    if (opts.selectable) {
                                        ui.RegisterFocusable(acc.response.id, false);
                                    }
                                    entry->lastHeaderRect = acc.response.rect;
                                    if (opts.selectable && acc.response.clicked) {
                                        m_selectedFigId = sum.nodeId;
                                        ui.RequestFocus(acc.response.id);
                                    }
                                    if (opts.selectable &&
                                        ui.IsFocused(acc.response.id) &&
                                        ui.GetInputModality() == InputModality::Keyboard) {
                                        m_selectedFigId = sum.nodeId;
                                    }
                                    emitContextMenu(acc.response);
                                    if (acc) {
                                        keel::discard(renderPreviewCanvas());
                                    }
                                    focusSlots.push_back(CardFocusSlot{
                                        .figNodeId = sum.nodeId,
                                        .headerFocusId = acc.response.id,
                                        .primaryFocusId = acc.response.id
                                    });
                                } else {
                                    Id headerFocusId{};
                                    if (auto hdr = Row(ui, {
                                        .gap = 4.0f,
                                        .align = Alignment::Center,
                                        .width = SizeMode::Stretch,
                                        .height = 22.0f
                                    })) {
                                        entry->lastHeaderRect = hdr.GetBounds();
                                        const keel::StringRef titleView = ui.AllocString(titleStr.as_ref());
                                        const keel::StringRef badgeView = (isActive && !opts.activeBadgeText.empty())
                                            ? ui.AllocString(opts.activeBadgeText)
                                            : keel::StringRef{};
                                        const keel::f32 hdrFontEst = theme.ResolveFontSize(TextRole::LabelSmall, UiSize::Sm);
                                        const keel::f32 hdrBadgeFontEst = keel::max(9.5f, hdrFontEst - 0.5f);
                                        const keel::f32 estHdrW = (entry->lastHeaderRect.w > 8.0f) ? entry->lastHeaderRect.w : canvasW;
                                        const keel::f32 closeReserve = opts.allowCloseFigure ? 24.0f : 0.0f;
                                        const keel::f32 badgeReserve = badgeView.empty()
                                            ? 0.0f
                                            : (TextUtil::MeasureWidth(badgeView, hdrBadgeFontEst) + 15.0f);
                                        const keel::f32 estAvailTitleW = keel::max(0.0f, estHdrW - 4.0f - closeReserve - badgeReserve);
                                        const bool titleTruncated = !titleView.empty() &&
                                            (TextUtil::MeasureWidth(titleView, hdrFontEst) > estAvailTitleW + 0.5f);
                                        const keel::u64 hdrHash = keel::hash_args(sum.nodeId, titleView, badgeView, isSelected, isMenuHighlighted);

                                        const Response hdrHitRes = CanvasWidget(
                                            ui,
                                            {
                                                .intrinsicSize = {60.0f, 22.0f},
                                                .focusable = opts.selectable,
                                                .clip = true,
                                                .cursor = CursorType::Default,
                                                .contentHash = hdrHash,
                                                .tooltip = titleTruncated ? UiText(titleStr.as_ref()) : UiText{},
                                                .size = UiSize::Sm,
                                                .width = SizeMode::Stretch,
                                                .height = 22.0f
                                            },
                                            [titleView, badgeView](ICanvas& canvas, Rect bounds, const Response& /*state*/, const UiTheme& th) {
                                                const keel::f32 titleFont = th.ResolveFontSize(TextRole::LabelSmall, UiSize::Sm);
                                                const keel::f32 badgeFont = keel::max(9.5f, titleFont - 0.5f);
                                                const keel::f32 leftX = bounds.x + 2.0f;
                                                keel::f32 rightX = bounds.Right() - 2.0f;

                                                if (!badgeView.empty() && rightX > leftX + 20.0f) {
                                                    const keel::f32 badgePadX = 5.0f;
                                                    const keel::f32 badgeTextW = TextUtil::MeasureWidth(badgeView, badgeFont, &canvas);
                                                    const keel::f32 badgeW = badgeTextW + badgePadX * 2.0f;
                                                    const keel::f32 badgeH = keel::min(bounds.h - 2.0f, badgeFont + 5.0f);
                                                    const Rect badgeRect{
                                                        rightX - badgeW,
                                                        bounds.Center().y - badgeH * 0.5f,
                                                        badgeW,
                                                        badgeH
                                                    };
                                                    const Color accent = th.GetSemanticAccent(UiVariant::Primary);
                                                    const Color badgeBg = accent.WithAlphaF(0.18f);
                                                    const Color badgeBorder = accent.WithAlphaF(0.42f);
                                                    const Color badgeFg = th.EnsureReadableInk(accent, th.palette.surface);
                                                    canvas.DrawRoundRect(badgeRect, badgeH * 0.35f, badgeBg, badgeBorder, 1.0f);
                                                    canvas.DrawTextBox(badgeView, badgeRect, badgeFont, badgeFg, 0.5f, 0.5f);
                                                    rightX = badgeRect.x - 5.0f;
                                                }

                                                const keel::f32 availW = keel::max(0.0f, rightX - leftX);
                                                if (!titleView.empty() && availW > 4.0f) {
                                                    const auto truncated = TextUtil::TruncateWithEllipsis(titleView, availW, titleFont, &canvas);
                                                    if (!truncated.empty()) {
                                                        canvas.DrawTextBox(
                                                            truncated.as_ref(),
                                                            Rect{leftX, bounds.y, availW, bounds.h},
                                                            titleFont,
                                                            th.palette.textPrimary,
                                                            0.0f,
                                                            0.5f
                                                        );
                                                    }
                                                }
                                            }
                                        );
                                        headerFocusId = hdrHitRes.id;
                                        if (opts.selectable && hdrHitRes.clicked) {
                                            m_selectedFigId = sum.nodeId;
                                        }
                                        if (hdrHitRes.doubleClicked) {
                                            if (opts.selectable) m_selectedFigId = sum.nodeId;
                                            pendingOpen = sum.nodeId;
                                        }
                                        if (opts.selectable &&
                                            hdrHitRes.focused &&
                                            ui.GetInputModality() == InputModality::Keyboard) {
                                            m_selectedFigId = sum.nodeId;
                                        }
                                        emitContextMenu(hdrHitRes);

                                        if (opts.allowCloseFigure) {
                                            if (Button(ui, {
                                                .icon = Icon::Close(),
                                                .square = true,
                                                .tooltip = "Close Figure",
                                                .size = UiSize::Xs,
                                                .style = ButtonStyle::Ghost
                                            })) {
                                                pendingClose = sum.nodeId;
                                            }
                                        }
                                    }

                                    const Id previewFocusId = renderPreviewCanvas();
                                    focusSlots.push_back(CardFocusSlot{
                                        .figNodeId = sum.nodeId,
                                        .headerFocusId = headerFocusId,
                                        .primaryFocusId = previewFocusId
                                    });
                                }
                            }

                            ui.PopId();
                        }
                    }
                    ui.PopId();
                }

                if (opts.selectable && !focusSlots.empty() && ui.IsFocusWithin(gridFocusOwnerId) && !ui.GetOpenPopupId().IsValid()) {
                    bool foundCur = false;
                    keel::usize curIdx = 0u;
                    if (m_selectedFigId > 0) {
                        for (keel::usize i = 0u; i < focusSlots.size(); ++i) {
                            if (focusSlots[i].figNodeId == m_selectedFigId) {
                                curIdx = i;
                                foundCur = true;
                                break;
                            }
                        }
                    }
                    if (!foundCur) {
                        const Id focusedId = ui.GetFocusedId();
                        for (keel::usize i = 0u; i < focusSlots.size(); ++i) {
                            if (focusSlots[i].headerFocusId == focusedId || focusSlots[i].primaryFocusId == focusedId) {
                                curIdx = i;
                                foundCur = true;
                                break;
                            }
                        }
                    }
                    if (!foundCur && activeFigId > 0) {
                        for (keel::usize i = 0u; i < focusSlots.size(); ++i) {
                            if (focusSlots[i].figNodeId == activeFigId) {
                                curIdx = i;
                                foundCur = true;
                                break;
                            }
                        }
                    }

                    auto selectSlot = [&](keel::usize idx) {
                        const keel::usize clamped = keel::min(idx, focusSlots.size() - 1u);
                        m_selectedFigId = focusSlots[clamped].figNodeId;
                        ui.RequestFocus(focusSlots[clamped].primaryFocusId, FocusReason::Keyboard);
                        ui.ScrollToId(focusSlots[clamped].primaryFocusId);
                        ui.InvalidateAll();
                    };

                    if (ui.ConsumeKey(Key::Up)) {
                        selectSlot(curIdx >= cols ? (curIdx - cols) : 0u);
                    }
                    if (ui.ConsumeKey(Key::Down)) {
                        selectSlot(keel::min(focusSlots.size() - 1u, curIdx + cols));
                    }
                    if (ui.ConsumeKey(Key::Home)) {
                        selectSlot(0u);
                    }
                    if (ui.ConsumeKey(Key::End)) {
                        selectSlot(focusSlots.size() - 1u);
                    }
                    if (ui.ConsumeKey(Key::Left)) {
                        if (cols == 1u && opts.collapsibleSingleColumn) {
                            const keel::i32 fid = focusSlots[curIdx].figNodeId;
                            SetFigureExpanded(fid, false);
                            m_selectedFigId = fid;
                            ui.RequestFocus(focusSlots[curIdx].headerFocusId, FocusReason::Keyboard);
                            ui.InvalidateAll();
                        } else {
                            selectSlot(curIdx > 0u ? (curIdx - 1u) : 0u);
                        }
                    }
                    if (ui.ConsumeKey(Key::Right)) {
                        if (cols == 1u && opts.collapsibleSingleColumn) {
                            const keel::i32 fid = focusSlots[curIdx].figNodeId;
                            SetFigureExpanded(fid, true);
                            m_selectedFigId = fid;
                            ui.RequestFocus(focusSlots[curIdx].headerFocusId, FocusReason::Keyboard);
                            ui.InvalidateAll();
                        } else {
                            selectSlot(keel::min(focusSlots.size() - 1u, curIdx + 1u));
                        }
                    }
                    if (cols == 1u && opts.collapsibleSingleColumn && ui.ConsumeKey(Key::Space)) {
                        const keel::i32 fid = focusSlots[curIdx].figNodeId;
                        SetFigureExpanded(fid, !IsFigureExpanded(fid));
                        m_selectedFigId = fid;
                        ui.RequestFocus(focusSlots[curIdx].headerFocusId, FocusReason::Keyboard);
                        ui.InvalidateAll();
                    }
                    if (ui.ConsumeKey(Key::Enter)) {
                        const keel::i32 fid = focusSlots[curIdx].figNodeId;
                        if (fid > 0) {
                            m_selectedFigId = fid;
                            pendingOpen = fid;
                        }
                    }
                }
            }
        }
        }

        if (pendingOpen > 0) {
            host.SetActiveFigure(pendingOpen);
            if (opts.onOpenFigure) opts.onOpenFigure(pendingOpen);
        }
        if (pendingSubplotFig > 0 && pendingSubplotAxes >= 0 && opts.onOpenSubplot) {
            opts.onOpenSubplot(pendingSubplotFig, pendingSubplotAxes);
        }
        if (pendingWindow > 0 && opts.onOpenWindow) {
            opts.onOpenWindow(pendingWindow);
        }
        if (pendingReset > 0) {
            resetFigureToBaseline(pendingReset);
            if (opts.onFigureReset) {
                opts.onFigureReset(pendingReset);
            }
            ui.RequestRepaint(2);
        }
        if (pendingClose > 0) {
            if (m_selectedFigId == pendingClose) m_selectedFigId = -1;
            if (m_contextMenuFigId == pendingClose) m_contextMenuFigId = -1;
            if (opts.onCloseFigure) opts.onCloseFigure(pendingClose);
            else host.CloseFigure(pendingClose);
            ui.RequestRepaint(2);
        }
        if (pendingCloseAll) {
            m_selectedFigId = -1;
            m_contextMenuFigId = -1;
            if (opts.onCloseAllFigures) opts.onCloseAllFigures();
            else host.CloseAllFigures();
            ui.RequestRepaint(2);
        }

        if (opts.showStatusBar) {
            if (auto sb = StatusBar(ui, {.size = UiSize::Sm})) {
                if (!connected) {
                    sb.Segment({
                        .text = host.DisconnectedTitle(),
                        .dotColor = theme.GetSemanticAccent(UiVariant::Danger),
                        .priority = 10
                    });
                    sb.Separator();
                    sb.Segment({
                        .text = "0 figures",
                        .priority = 8
                    });
                } else {
                    sb.Segment({
                        .text = ui.Format("{} {}", visIndices.size(), visIndices.size() == 1u ? "figure" : "figures"),
                        .priority = 10
                    });
                }
                sb.Spacer();
                if (!opts.windowMetricsText.empty()) {
                    sb.Segment({.text = opts.windowMetricsText, .priority = -1});
                }
            }
        }
    }
}

} // namespace guikit::plot

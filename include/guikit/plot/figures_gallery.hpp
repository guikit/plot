#pragma once

#include "guikit/context.hpp"
#include "guikit/core/geometry.hpp"
#include "guikit/plot/i_figure_host.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/arena.h"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/function.h"
#include "keel/smart_ptr.h"
#include "keel/string.h"

namespace guikit::plot {

/// Configuration and callbacks for `FiguresGallery`.
struct FiguresGalleryOptions {
    bool compactLayout = false;
    bool showStatusBar = true;
    bool collapsibleSingleColumn = true;
    bool selectable = false;
    bool showCreateButton = false;
    bool allowCloseFigure = false;
    keel::f32 initialWidthHint = 0.0f;
    keel::StringRef activeBadgeText{"active"};
    keel::StringRef emptyTitle{"No open figures"};
    keel::StringRef noMatchText{"No matching figures"};
    keel::StringRef emptyHint{};
    keel::StringRef disconnectedActionLabel{};
    keel::StringRef windowMetricsText{};
    keel::Function<void(keel::i32 figId)> onOpenFigure{};
    keel::Function<void(keel::i32 figId, keel::i32 axesId)> onOpenSubplot{};
    keel::Function<void(keel::i32 figId)> onOpenWindow{};
    keel::Function<void()> onCreateFigure{};
    keel::Function<void(keel::i32 figId)> onCloseFigure{};
    keel::Function<void()> onCloseAllFigures{};
    keel::Function<void(keel::i32 figId)> onFigureReset{};
    keel::FunctionRef<void()> onDisconnectedAction{};
};

/// Live thumbnail gallery of figures backed by any `IFigureHost`.
class FiguresGallery {
public:
    explicit FiguresGallery(keel::u32 defaultColumns = 1u) noexcept;

    void Render(
        Context& ui,
        IFigureHost& host,
        const FiguresGalleryOptions& opts = {}
    );

    [[nodiscard]] keel::u32 DefaultColumns() const noexcept { return m_defaultColumns; }
    [[nodiscard]] keel::u32 Columns() const noexcept { return m_columns; }
    void SetColumns(keel::u32 cols) noexcept;

    [[nodiscard]] PreviewAspect DefaultAspectRatio() const noexcept { return PreviewAspect::Widescreen16x9; }
    [[nodiscard]] PreviewAspect AspectRatio() const noexcept { return m_aspect; }
    void SetAspectRatio(PreviewAspect aspect) noexcept;

    [[nodiscard]] keel::StringRef FilterText() const noexcept { return m_filter.as_ref(); }
    [[nodiscard]] bool IsLayoutAtDefaults() const noexcept;
    void ResetLayout() noexcept;

    [[nodiscard]] keel::i32 SelectedFigureId() const noexcept { return m_selectedFigId; }
    void SetSelectedFigureId(keel::i32 figId) noexcept { m_selectedFigId = figId; }

    [[nodiscard]] keel::usize CachedPreviewCount() const noexcept { return m_entries.size(); }
    [[nodiscard]] bool IsFigureExpanded(keel::i32 figId) const noexcept;
    void SetFigureExpanded(keel::i32 figId, bool expanded) noexcept;
    void SetAllFiguresExpanded(bool expanded) noexcept;
    void CollapseAll() noexcept { SetAllFiguresExpanded(false); }
    void ExpandAll() noexcept { SetAllFiguresExpanded(true); }
    [[nodiscard]] Rect CollapseAllButtonRect() const noexcept { return m_lastCollapseAllRect; }
    [[nodiscard]] Rect ExpandAllButtonRect() const noexcept { return m_lastExpandAllRect; }
    [[nodiscard]] Rect CardRect(keel::i32 figId) const noexcept;
    [[nodiscard]] Rect HeaderRect(keel::i32 figId) const noexcept;
    [[nodiscard]] Rect PreviewRect(keel::i32 figId) const noexcept;
    [[nodiscard]] bool HasPreviewData(keel::i32 figId) const noexcept;
    void ClearTransientState() noexcept;
    void InvalidateFigureCache(keel::i32 figId = -1) noexcept;
    void Clear() noexcept;

private:
    struct PreviewEntry {
        keel::i32 figNodeId = -1;
        keel::u64 syncedFigGen = 0u;
        keel::u64 syncedSceneGen = 0u;
        keel::u64 syncedRawSceneGen = 0u;
        keel::u32 finalizedWidthBucket = 0u;
        bool syncedIdeDark = false;
        bool hasData = false;
        bool expanded = true;
        Rect lastCardRect{};
        Rect lastHeaderRect{};
        Rect lastPreviewRect{};
        Rect lastDrawnBounds{};
        keel::Arena previewArena{512u * 1024u};
        FigureSceneView previewScene{};
        PlotBaseLayerCache pixelCache{};
        PlotSurfaceCache surfaceCache{};
    };

    [[nodiscard]] PreviewEntry* FindOrCreateEntry(keel::i32 figId);
    void PruneClosedEntries(keel::ArrayRef<FigureSummary> figs);
    void ResetEntryDrawnBounds() noexcept;

    keel::u32 m_defaultColumns = 1u;
    keel::u32 m_columns = 1u;
    PreviewAspect m_aspect = PreviewAspect::Widescreen16x9;
    keel::f32 m_lastContentWidth = 0.0f;
    Vec2 m_prevScrollSize{0.0f, 0.0f};
    Vec2 m_prevUiViewport{0.0f, 0.0f};
    keel::f64 m_lastResizeSec = -100.0;
    keel::u64 m_lastResizeFrame = 0u;
    keel::f64 m_frameTimeSec = 0.0;
    keel::u64 m_frameIndex = 0u;
    bool m_resizeActive = false;
    keel::u64 m_layerInstanceId = 0u;
    keel::u64 m_layerEpoch = 1u;
    keel::i32 m_selectedFigId = -1;
    keel::i32 m_contextMenuFigId = -1;
    bool m_clearFilterEditBuffer = false;
    bool m_skipBoundsRead = false;
    Rect m_lastCollapseAllRect{};
    Rect m_lastExpandAllRect{};
    keel::String m_filter{};
    keel::Arena m_scratchArena{32u * 1024u};
    keel::Array<keel::UniquePtr<PreviewEntry>> m_entries{};
};

} // namespace guikit::plot

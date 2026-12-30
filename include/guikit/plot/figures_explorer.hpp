#pragma once

#include "guikit/context.hpp"
#include "guikit/core/geometry.hpp"
#include "guikit/core/id.hpp"
#include "guikit/core/sizing.hpp"
#include "guikit/plot/figure_canvas.hpp"
#include "guikit/plot/figures_gallery.hpp"
#include "guikit/plot/i_figure_host.hpp"
#include "guikit/plot/plot_types.hpp"
#include "guikit/plot/ui_figure_presenter.hpp"
#include "guikit/style/state_color.hpp"
#include "keel/arena.h"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/function.h"
#include "keel/string.h"

namespace guikit::plot {

/// Host-supplied chrome and action callbacks for `FiguresExplorer`.
struct FiguresExplorerOptions {
    bool showTitleBar = false;
    bool bindToWindow = false;
    bool showPopoutButton = false;
    bool showFullscreenButton = false;
    bool showCloseButton = false;
    bool isFullscreen = false;
    bool showNewFigureButton = false;
    bool showClearButton = false;
    bool allowCloseFigure = false;
    keel::StringRef rootLabel{"Figures"};
    keel::StringRef activeBadgeText{"active"};
    keel::StringRef emptyTitle{"No open figures"};
    keel::StringRef noMatchText{"No matching figures"};
    keel::StringRef emptyHint{};
    keel::StringRef disconnectedActionLabel{};
    keel::StringRef windowMetricsText{};
    AxisSize width{SizeMode::Stretch};
    AxisSize height{SizeMode::Stretch};
    Border border{.width = 0.0f, .radius = 0.0f};
    keel::Function<void(keel::i32 figId)> onPopout{};
    keel::Function<void(keel::i32 figId, keel::i32 axesId, bool overview)> onPopoutState{};
    keel::Function<void(keel::i32 figId)> onOpenFigureInWindow{};
    keel::Function<void()> onToggleFullscreen{};
    keel::Function<void()> onClose{};
    keel::FunctionRef<void()> onDisconnectedAction{};
};

/// Composite hierarchical Figures workbench (`Figures > Figure N > Subplot K`):
/// AddressBar navigation + Back/Forward history + `FiguresGallery` overview + `FigureCanvas` + StatusBar.
class FiguresExplorer {
public:
    FiguresExplorer() = default;

    void OpenOverview() noexcept;
    void OpenFigure(keel::i32 figId = -1, keel::i32 focusedAxesId = -1) noexcept;
    void FocusSubplot(keel::i32 axesId) noexcept;
    void ClearFocusedSubplot() noexcept;
    bool NavigateAddress(const IFigureHost& host, keel::StringRef expr);
    void GoBack() noexcept;
    void GoForward() noexcept;
    void NotifyFigureReset(keel::i32 figId = -1) noexcept;
    void ResetNavigationSession() noexcept;
    void Clear() noexcept;

    void Render(
        Context& ui,
        IFigureHost& host,
        const FiguresExplorerOptions& opts = {}
    );

    [[nodiscard]] bool IsOverview() const noexcept { return m_overviewActive; }
    [[nodiscard]] FigureNavLevel NavLevel() const noexcept {
        if (m_overviewActive) return FigureNavLevel::Overview;
        return (m_focusedAxesId >= 0) ? FigureNavLevel::SingleSubplot : FigureNavLevel::SingleFigure;
    }
    [[nodiscard]] keel::i32 ActiveFigureId() const noexcept { return m_targetFigId; }
    [[nodiscard]] keel::i32 ActiveAxesId() const noexcept { return m_canvas.ActiveAxesId(); }
    [[nodiscard]] keel::i32 FocusedAxesId() const noexcept { return m_focusedAxesId; }
    [[nodiscard]] bool IsSubplotFocused() const noexcept { return !m_overviewActive && m_focusedAxesId >= 0 && m_lastAxesCount > 1u; }
    [[nodiscard]] PlotTool ActiveTool() const noexcept { return m_canvas.ActiveTool(); }
    void SetActiveTool(PlotTool tool) noexcept { m_canvas.SetActiveTool(tool); }

    [[nodiscard]] bool CanGoBack() const noexcept { return m_navIndex > 0u && !m_navStack.empty(); }
    [[nodiscard]] bool CanGoForward() const noexcept { return !m_navStack.empty() && (m_navIndex + 1u < m_navStack.size()); }

    [[nodiscard]] FiguresGallery& Gallery() noexcept { return m_gallery; }
    [[nodiscard]] const FiguresGallery& Gallery() const noexcept { return m_gallery; }
    [[nodiscard]] FigureCanvas& Canvas() noexcept { return m_canvas; }
    [[nodiscard]] const FigureCanvas& Canvas() const noexcept { return m_canvas; }

    [[nodiscard]] keel::String BuildWindowTitle(keel::StringRef appPrefix = "Figures") const;

private:
    struct NavEntry {
        bool overview = false;
        keel::i32 figId = -1;
        keel::i32 axesId = -1;

        [[nodiscard]] bool Equals(const NavEntry& o) const noexcept {
            if (overview != o.overview) return false;
            if (overview) return true;
            return figId == o.figId && axesId == o.axesId;
        }
    };

    void ApplyNavEntry(const NavEntry& entry, bool recordHistory) noexcept;
    void RecordNavHistory(const NavEntry& entry);
    void RecordRecentPath(keel::StringRef canonical);
    void ResolvePendingSubplot(const FigureSceneView& scene, keel::ArrayRef<keel::usize> visualOrder) noexcept;

    bool m_overviewActive = false;
    keel::i32 m_targetFigId = -1;
    keel::i32 m_focusedAxesId = -1;
    keel::i32 m_pendingSubplotOrdinal = -1;
    keel::String m_pendingSubplotQuery{};
    keel::String m_lastFigTitle{};
    keel::String m_lastFocusedSubplotLabel{};
    keel::i32 m_lastFigNumber = -1;
    keel::usize m_lastAxesCount = 0u;

    FiguresGallery m_gallery{2u};
    FigureCanvas m_canvas{};
    UiFigurePresenter m_uiPresenter{};
    keel::Arena m_sceneArena{256u * 1024u};

    keel::Array<NavEntry> m_navStack{};
    keel::usize m_navIndex = 0u;
    bool m_navPendingRecord = false;
    keel::Array<keel::String> m_recentPaths{};
    keel::String m_addressInput{};
    keel::u64 m_completeRevision = 1u;
    keel::String m_statusBanner{};
};

} // namespace guikit::plot

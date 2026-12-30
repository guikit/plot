#include "guikit/plot/figures_explorer.hpp"

#include "guikit/actions/button.hpp"
#include "guikit/display/empty_state.hpp"
#include "guikit/display/separator.hpp"
#include "guikit/display/text.hpp"
#include "guikit/fields/address_bar.hpp"
#include "guikit/layout/column.hpp"
#include "guikit/layout/row.hpp"
#include "guikit/plot/axes_layout.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "guikit/style/style_painter.hpp"
#include "guikit/surfaces/box.hpp"
#include "guikit/surfaces/card.hpp"
#include "guikit/surfaces/header_bar.hpp"
#include "guikit/surfaces/status_bar.hpp"
#include "keel/arena.h"
#include "keel/format.h"

namespace guikit::plot {

namespace {

[[nodiscard]] keel::String FormatSubplotSegmentLabel(keel::usize idx0, const AxesSceneView& ax) {
    return ax.title.empty()
        ? keel::format("Subplot {}", idx0 + 1u)
        : keel::format("Subplot {}: {}", idx0 + 1u, ax.title);
}

[[nodiscard]] bool StartsWithIgnoreCase(keel::StringRef s, keel::StringRef prefix) noexcept {
    if (s.size() < prefix.size()) return false;
    for (keel::usize i = 0u; i < prefix.size(); ++i) {
        char a = s[i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = keel::as<char>(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = keel::as<char>(b + ('a' - 'A'));
        if (a != b) return false;
    }
    return true;
}

[[nodiscard]] bool EqualsIgnoreCase(keel::StringRef a, keel::StringRef b) noexcept {
    if (a.size() != b.size()) return false;
    return StartsWithIgnoreCase(a, b);
}

[[nodiscard]] keel::i32 ParsePositiveInt(keel::StringRef s) noexcept {
    if (s.empty()) return -1;
    keel::i32 v = 0;
    for (keel::usize i = 0u; i < s.size(); ++i) {
        const char ch = s[i];
        if (ch < '0' || ch > '9') return -1;
        v = v * 10 + (ch - '0');
        if (v > 100000) return -1;
    }
    return (v > 0) ? v : -1;
}

[[nodiscard]] keel::i32 ParseSubplotOrdinal(keel::StringRef s) noexcept {
    keel::StringRef t = s.trim();
    if (StartsWithIgnoreCase(t, "subplot ")) {
        t = t.substr(8u).trim();
    } else if (StartsWithIgnoreCase(t, "axes ")) {
        t = t.substr(5u).trim();
    } else if (StartsWithIgnoreCase(t, "ax ")) {
        t = t.substr(3u).trim();
    }
    // Strip trailing ": title" if present
    const keel::usize colon = t.find(':');
    if (colon != keel::kInvalidIndex) {
        t = t.substr(0u, colon).trim();
    }
    return ParsePositiveInt(t);
}

} // namespace

void FiguresExplorer::OpenOverview() noexcept {
    m_overviewActive = true;
    m_focusedAxesId = -1;
    m_lastFocusedSubplotLabel.clear();
    m_pendingSubplotOrdinal = -1;
    m_pendingSubplotQuery.clear();
    m_navPendingRecord = true;
}

void FiguresExplorer::OpenFigure(keel::i32 figId, keel::i32 focusedAxesId) noexcept {
    if (m_targetFigId != figId) {
        m_lastFigTitle.clear();
        m_lastFigNumber = -1;
        m_lastAxesCount = 0u;
        m_lastFocusedSubplotLabel.clear();
    }
    m_overviewActive = false;
    m_targetFigId = figId;
    m_focusedAxesId = focusedAxesId;
    if (focusedAxesId < 0) {
        m_lastFocusedSubplotLabel.clear();
    }
    m_pendingSubplotOrdinal = -1;
    m_pendingSubplotQuery.clear();
    m_navPendingRecord = true;
    m_canvas.InvalidateCache();
}

void FiguresExplorer::FocusSubplot(keel::i32 axesId) noexcept {
    if (axesId < 0) return;
    m_overviewActive = false;
    m_focusedAxesId = axesId;
    m_pendingSubplotOrdinal = -1;
    m_pendingSubplotQuery.clear();
    m_navPendingRecord = true;
    m_canvas.InvalidateCache();
}

void FiguresExplorer::ClearFocusedSubplot() noexcept {
    m_focusedAxesId = -1;
    m_lastFocusedSubplotLabel.clear();
    m_pendingSubplotOrdinal = -1;
    m_pendingSubplotQuery.clear();
    m_navPendingRecord = true;
    m_canvas.InvalidateCache();
}

void FiguresExplorer::RecordNavHistory(const NavEntry& entry) {
    if (!m_navStack.empty() && m_navIndex < m_navStack.size() && m_navStack[m_navIndex].Equals(entry)) {
        return;
    }
    while (m_navStack.size() > m_navIndex + 1u) {
        m_navStack.pop_back();
    }
    if (m_navStack.size() >= 64u) {
        m_navStack.erase(0u);
    }
    m_navStack.push_back(entry);
    m_navIndex = m_navStack.size() - 1u;
}

void FiguresExplorer::RecordRecentPath(keel::StringRef canonical) {
    if (canonical.empty()) return;
    for (keel::usize i = 0u; i < m_recentPaths.size(); ++i) {
        if (m_recentPaths[i].as_ref() == canonical) {
            if (i == 0u) return;
            keel::String moved = keel::move(m_recentPaths[i]);
            for (keel::usize j = i; j > 0u; --j) {
                m_recentPaths[j] = keel::move(m_recentPaths[j - 1u]);
            }
            m_recentPaths[0u] = keel::move(moved);
            return;
        }
    }
    if (m_recentPaths.size() >= 12u) {
        m_recentPaths.pop_back();
    }
    m_recentPaths.push_back(keel::String{});
    for (keel::usize j = m_recentPaths.size() - 1u; j > 0u; --j) {
        m_recentPaths[j] = keel::move(m_recentPaths[j - 1u]);
    }
    m_recentPaths[0u] = keel::String::from(canonical);
}

void FiguresExplorer::ApplyNavEntry(const NavEntry& entry, bool recordHistory) noexcept {
    if (m_targetFigId != entry.figId) {
        m_lastFigTitle.clear();
        m_lastFigNumber = -1;
        m_lastAxesCount = 0u;
        m_lastFocusedSubplotLabel.clear();
    }
    m_overviewActive = entry.overview;
    m_targetFigId = entry.figId;
    m_focusedAxesId = entry.axesId;
    if (entry.overview || entry.axesId < 0) {
        m_lastFocusedSubplotLabel.clear();
    }
    m_pendingSubplotOrdinal = -1;
    m_pendingSubplotQuery.clear();
    if (recordHistory) {
        RecordNavHistory(entry);
    }
    m_canvas.InvalidateCache();
}

void FiguresExplorer::GoBack() noexcept {
    if (!CanGoBack()) return;
    --m_navIndex;
    ApplyNavEntry(m_navStack[m_navIndex], false);
}

void FiguresExplorer::GoForward() noexcept {
    if (!CanGoForward()) return;
    ++m_navIndex;
    ApplyNavEntry(m_navStack[m_navIndex], false);
}

void FiguresExplorer::ResetNavigationSession() noexcept {
    m_targetFigId = -1;
    m_focusedAxesId = -1;
    m_pendingSubplotOrdinal = -1;
    m_pendingSubplotQuery.clear();
    m_lastFigTitle.clear();
    m_lastFocusedSubplotLabel.clear();
    m_lastFigNumber = -1;
    m_lastAxesCount = 0u;
    m_navStack.clear();
    m_navIndex = 0u;
    m_navPendingRecord = false;
    m_addressInput.clear();
    m_statusBanner.clear();
    m_sceneArena.reset();
    m_gallery.ClearTransientState();
    m_canvas.Reset();
    m_uiPresenter.Reset();
}

void FiguresExplorer::Clear() noexcept {
    m_targetFigId = -1;
    m_focusedAxesId = -1;
    m_pendingSubplotOrdinal = -1;
    m_pendingSubplotQuery.clear();
    m_lastFigTitle.clear();
    m_lastFocusedSubplotLabel.clear();
    m_lastFigNumber = -1;
    m_lastAxesCount = 0u;
    m_navStack.clear();
    m_navIndex = 0u;
    m_navPendingRecord = false;
    m_addressInput.clear();
    m_statusBanner.clear();
    m_sceneArena.reset();
    m_gallery.Clear();
    m_canvas.Reset();
    m_uiPresenter.Reset();
}

void FiguresExplorer::ResolvePendingSubplot(const FigureSceneView& scene, keel::ArrayRef<keel::usize> visualOrder) noexcept {
    if (m_pendingSubplotOrdinal <= 0 && m_pendingSubplotQuery.empty()) return;
    if (visualOrder.empty()) return;

    if (m_pendingSubplotOrdinal > 0) {
        const keel::usize idx0 = keel::as<keel::usize>(m_pendingSubplotOrdinal - 1);
        if (idx0 < visualOrder.size()) {
            m_focusedAxesId = scene.axes[visualOrder[idx0]].nodeId;
            m_navPendingRecord = true;
            m_canvas.InvalidateCache();
        }
        m_pendingSubplotOrdinal = -1;
        m_pendingSubplotQuery.clear();
        return;
    }

    if (!m_pendingSubplotQuery.empty()) {
        for (keel::usize k = 0u; k < visualOrder.size(); ++k) {
            const AxesSceneView& ax = scene.axes[visualOrder[k]];
            if (EqualsIgnoreCase(ax.title, m_pendingSubplotQuery.as_ref())) {
                m_focusedAxesId = ax.nodeId;
                m_navPendingRecord = true;
                m_canvas.InvalidateCache();
                break;
            }
        }
        m_pendingSubplotQuery.clear();
    }
}

void FiguresExplorer::NotifyFigureReset(keel::i32 figId) noexcept {
    m_gallery.InvalidateFigureCache(figId);
    if (figId < 0 || figId == m_targetFigId || figId == m_canvas.LastFigureId()) {
        m_canvas.Reset();
        m_uiPresenter.Reset();
    }
}

bool FiguresExplorer::NavigateAddress(const IFigureHost& host, keel::StringRef expr) {
    const keel::StringRef trimmed = expr.trim();
    if (trimmed.empty() ||
        trimmed == "/" ||
        EqualsIgnoreCase(trimmed, "figures") ||
        EqualsIgnoreCase(trimmed, "overview") ||
        EqualsIgnoreCase(trimmed, "all figures")) {
        OpenOverview();
        return true;
    }

    // Internal dropdown token "fig:<id>" or "ax:<id>"
    if (StartsWithIgnoreCase(trimmed, "fig:")) {
        const keel::i32 fid = ParsePositiveInt(trimmed.substr(4u).trim());
        if (fid > 0) {
            OpenFigure(fid, -1);
            return true;
        }
    }
    if (StartsWithIgnoreCase(trimmed, "ax:")) {
        const keel::i32 aid = ParsePositiveInt(trimmed.substr(3u).trim());
        if (aid > 0) {
            FocusSubplot(aid);
            return true;
        }
    }

    // Split on '/' or '>' hierarchy separators
    keel::Array<keel::StringRef> parts;
    keel::usize segStart = 0u;
    for (keel::usize i = 0u; i < trimmed.size(); ++i) {
        if (trimmed[i] == '/' || trimmed[i] == '>') {
            const keel::StringRef p = trimmed.substr(segStart, i - segStart).trim();
            if (!p.empty()) parts.push_back(p);
            segStart = i + 1u;
        }
    }
    if (segStart <= trimmed.size()) {
        const keel::StringRef tail = trimmed.substr(segStart).trim();
        if (!tail.empty()) parts.push_back(tail);
    }

    if (!parts.empty() && EqualsIgnoreCase(parts[0u], "figures")) {
        parts.erase(0u);
        if (parts.empty()) {
            OpenOverview();
            return true;
        }
    }

    // Compact "N.M" shorthand (e.g. "1.2" -> Figure 1, Subplot 2)
    keel::StringRef figToken = parts[0u];
    keel::StringRef subToken{};
    if (parts.size() >= 2u) {
        subToken = parts[1u];
    } else {
        const keel::usize dotPos = figToken.find('.');
        if (dotPos != keel::kInvalidIndex && dotPos > 0u && dotPos + 1u < figToken.size()) {
            const keel::i32 a = ParsePositiveInt(figToken.substr(0u, dotPos));
            const keel::i32 b = ParsePositiveInt(figToken.substr(dotPos + 1u));
            if (a > 0 && b > 0) {
                figToken = figToken.substr(0u, dotPos);
                subToken = parts[0u].substr(dotPos + 1u);
            }
        }
    }

    if (StartsWithIgnoreCase(figToken, "figure ")) {
        figToken = figToken.substr(7u).trim();
    }
    const keel::usize colon = figToken.find(':');
    if (colon != keel::kInvalidIndex) {
        figToken = figToken.substr(0u, colon).trim();
    }
    const keel::i32 figNum = ParsePositiveInt(figToken);
    if (figNum <= 0) return false;

    const keel::usize nFigs = host.FigureCount();
    keel::i32 matchedNodeId = -1;
    for (keel::usize i = 0u; i < nFigs; ++i) {
        const FigureSummary sum = host.FigureSummaryAt(i);
        if (sum.number == figNum || sum.nodeId == figNum) {
            matchedNodeId = sum.nodeId;
            break;
        }
    }
    if (matchedNodeId < 0) return false;

    if (m_targetFigId != matchedNodeId) {
        m_lastFigTitle.clear();
        m_lastFigNumber = -1;
        m_lastAxesCount = 0u;
        m_lastFocusedSubplotLabel.clear();
    }
    m_overviewActive = false;
    m_targetFigId = matchedNodeId;
    m_focusedAxesId = -1;
    m_pendingSubplotOrdinal = -1;
    m_pendingSubplotQuery.clear();

    if (!subToken.empty()) {
        const keel::i32 ord = ParseSubplotOrdinal(subToken);
        if (ord > 0) {
            m_pendingSubplotOrdinal = ord;
        } else {
            m_pendingSubplotQuery = keel::String::from(subToken);
        }
    }

    m_navPendingRecord = true;
    m_canvas.InvalidateCache();
    return true;
}

keel::String FiguresExplorer::BuildWindowTitle(keel::StringRef appPrefix) const {
    if (m_overviewActive) {
        return keel::String::from(appPrefix);
    }
    keel::String figTitle{};
    if (!m_lastFigTitle.empty()) {
        figTitle = m_lastFigTitle.clone();
    } else if (m_lastFigNumber > 0) {
        figTitle = keel::format("Figure {}", m_lastFigNumber);
    } else {
        return keel::String::from(appPrefix);
    }
    if (IsSubplotFocused() && !m_lastFocusedSubplotLabel.empty()) {
        return keel::format("{} — {} — {}", appPrefix, figTitle, m_lastFocusedSubplotLabel);
    }
    return keel::format("{} — {}", appPrefix, figTitle);
}

void FiguresExplorer::Render(
    Context& ui,
    IFigureHost& host,
    const FiguresExplorerOptions& opts
) {
    const bool connected = host.IsConnected();
    const bool listReady = connected && host.IsFigureListReady();
    const keel::usize totalFigs = connected ? host.FigureCount() : 0u;
    const keel::i32 activeEngineFigId = connected ? host.ActiveFigureId() : -1;

    keel::Array<FigureSummary> summaries;
    summaries.reserve(totalFigs);
    for (keel::usize i = 0u; i < totalFigs; ++i) {
        summaries.push_back(host.FigureSummaryAt(i));
    }

    if (!m_overviewActive && listReady && summaries.empty()) {
        m_overviewActive = true;
        m_focusedAxesId = -1;
        m_lastAxesCount = 0u;
    } else if (!m_overviewActive && listReady && !summaries.empty()) {
        bool targetAlive = false;
        for (keel::usize i = 0u; i < summaries.size(); ++i) {
            if (summaries[i].nodeId == m_targetFigId) { targetAlive = true; break; }
        }
        if (!targetAlive) {
            m_targetFigId = (activeEngineFigId > 0) ? activeEngineFigId : summaries[0u].nodeId;
            m_focusedAxesId = -1;
        }
    }

    m_sceneArena.reset();
    FigureSceneView figScene{};
    bool hasScene = false;
    keel::i32 curFigNumber = -1;
    keel::String curFigLabel{};
    keel::Array<keel::usize> visualOrder;

    if (!m_overviewActive && connected && m_targetFigId > 0) {
        keel::u64 gen = 0u;
        for (keel::usize i = 0u; i < summaries.size(); ++i) {
            if (summaries[i].nodeId == m_targetFigId) {
                gen = summaries[i].generation;
                curFigNumber = summaries[i].number;
                curFigLabel = summaries[i].displayTitle.empty()
                    ? keel::format("Figure {}", summaries[i].number)
                    : summaries[i].displayTitle.clone();
                m_lastFigNumber = curFigNumber;
                m_lastFigTitle = curFigLabel.clone();
                break;
            }
        }
        hasScene = host.TryGetFigureScene(m_targetFigId, gen, m_sceneArena, figScene);
        if (!hasScene) {
            hasScene = host.TryGetCachedPreviewScene(m_targetFigId, m_sceneArena, figScene);
        }
        if (hasScene) {
            m_lastFigNumber = figScene.figNumber;
            m_lastAxesCount = figScene.axes.size();
            m_lastFigTitle = !figScene.displayTitle.empty()
                ? keel::String::from(figScene.displayTitle)
                : (!figScene.name.empty()
                    ? keel::format("Figure {}: {}", figScene.figNumber, figScene.name)
                    : keel::format("Figure {}", figScene.figNumber));
            if (curFigNumber <= 0 && figScene.figNumber > 0) {
                curFigNumber = figScene.figNumber;
                curFigLabel = m_lastFigTitle.clone();
            }
            AxesLayout::CollectVisualSubplotOrder(figScene.axes, visualOrder);
            ResolvePendingSubplot(figScene, visualOrder.as_ref());
            if (m_focusedAxesId >= 0) {
                bool focusedAlive = false;
                if (figScene.axes.size() > 1u) {
                    for (keel::usize k = 0u; k < figScene.axes.size(); ++k) {
                        if (figScene.axes[k].nodeId == m_focusedAxesId) {
                            focusedAlive = true;
                            break;
                        }
                    }
                }
                if (!focusedAlive) {
                    m_focusedAxesId = -1;
                    m_canvas.InvalidateCache();
                }
            }
        }
    }

    if ((m_navPendingRecord || m_navStack.empty()) &&
        (m_overviewActive || !connected || listReady || m_targetFigId > 0)) {
        m_navPendingRecord = false;
        RecordNavHistory(NavEntry{m_overviewActive, m_targetFigId, m_focusedAxesId});
    }

    // Hierarchical keyboard navigation (Alt+Left / Alt+Right / Alt+Up / Escape out of subplot focus)
    if (!ui.WantsTextInput() && !ui.GetOpenPopupId().IsValid() && !ui.HasOpenTransientOverlay()) {
        const KeyModifiers mods = ui.GetKeyModifiers();
        if (mods.alt && CanGoBack() && ui.ConsumeKey(Key::Left)) {
            GoBack();
        } else if (mods.alt && CanGoForward() && ui.ConsumeKey(Key::Right)) {
            GoForward();
        } else if (mods.alt && !m_overviewActive && ui.ConsumeKey(Key::Up)) {
            if (IsSubplotFocused()) ClearFocusedSubplot();
            else OpenOverview();
        } else if (!mods.alt && !mods.ctrl && IsSubplotFocused() && ui.ConsumeKey(Key::Escape)) {
            ClearFocusedSubplot();
        }
    }

    keel::String subSegLabel{};
    const bool curSubplotFocused = !m_overviewActive && m_focusedAxesId >= 0 && hasScene && figScene.axes.size() > 1u;
    if (curSubplotFocused) {
        for (keel::usize k = 0u; k < visualOrder.size(); ++k) {
            if (figScene.axes[visualOrder[k]].nodeId == m_focusedAxesId) {
                subSegLabel = FormatSubplotSegmentLabel(k, figScene.axes[visualOrder[k]]);
                break;
            }
        }
    }
    if (curSubplotFocused && !subSegLabel.empty()) {
        m_lastFocusedSubplotLabel = subSegLabel.clone();
    } else {
        m_lastFocusedSubplotLabel.clear();
    }

    const ThemePalette& pal = ui.GetTheme().palette;

    if (auto shell = Card(ui, {
        .gap = 0.0f,
        .padding = Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .border = opts.border,
        .surface = SurfaceRole::Window,
        .clipChildren = true
    })) {
        // ── 1. Optional CSD / Modal HeaderBar (consistent across Window & Modal surfaces) ──
        if (opts.showTitleBar) {
            if (auto hb = HeaderBar(ui, {
                .title = opts.rootLabel,
                .icon = Icon::LineChart(),
                .showWindowTitle = false,
                .centerTitle = false,
                .showWindowControls = opts.bindToWindow,
                .bindToWindow = opts.bindToWindow,
                .allowDrag = opts.bindToWindow,
                .allowDoubleClickMaximize = opts.bindToWindow || opts.showFullscreenButton,
                .size = UiSize::Sm
            })) {
                hb.Spacer();

                if (!opts.bindToWindow) {
                    if (opts.showPopoutButton) {
                        if (hb.CaptionButton({
                            .kind = WindowControlKind::PopOut,
                            .tooltip = "Open Figures in separate window",
                            .disabled = !connected
                        })) {
                            if (opts.onPopoutState) {
                                opts.onPopoutState(m_targetFigId, m_focusedAxesId, m_overviewActive);
                            } else if (opts.onPopout) {
                                opts.onPopout(m_targetFigId);
                            }
                        }
                    }
                    if (opts.showFullscreenButton) {
                        if (hb.CaptionButton({
                            .kind = WindowControlKind::Maximize,
                            .tooltip = opts.isFullscreen ? "Restore window size" : "Expand to full window",
                            .maximized = opts.isFullscreen
                        })) {
                            if (opts.onToggleFullscreen) opts.onToggleFullscreen();
                        }
                    }
                    if (opts.showCloseButton) {
                        if (hb.CaptionButton({
                            .kind = WindowControlKind::Close,
                            .tooltip = "Close (Esc)"
                        })) {
                            if (opts.onClose) opts.onClose();
                        }
                    }
                    if (opts.showFullscreenButton && opts.onToggleFullscreen && hb.ConsumeCaptionDoubleClick()) {
                        opts.onToggleFullscreen();
                    }
                }
            }
        }

        // ── 2. Hierarchical AddressBar Row (`Figures > Figure N > Subplot K`)
        keel::Array<AddressBarSegment> segs;
        segs.push_back(AddressBarSegment{
            .text = opts.rootLabel,
            .openChildrenOnClick = false
        });
        if (!m_overviewActive && curFigNumber > 0) {
            segs.push_back(AddressBarSegment{
                .text = curFigLabel.as_ref(),
                .openChildrenOnClick = false
            });
        }
        if (curSubplotFocused && !subSegLabel.empty()) {
            segs.push_back(AddressBarSegment{
                .text = subSegLabel.as_ref(),
                .openChildrenOnClick = false
            });
        }

        keel::Array<AddressBarHistoryItem> histItems;
        for (keel::usize i = 0u; i < m_recentPaths.size(); ++i) {
            histItems.push_back(AddressBarHistoryItem{.text = m_recentPaths[i].as_ref(), .icon = Icon::LineChart()});
        }

        if (auto navRow = Box(ui, {
            .direction = FlexDirection::Row,
            .gap = 4.0f,
            .padding = Padding::Symmetric(10.0f, 4.0f),
            .align = Alignment::Center,
            .width = SizeMode::Stretch,
            .height = SizeMode::Fit,
            .background = StateColor{pal.surface}
        })) {
            if (Button(ui, {
                .icon = Icon::ArrowLeft(),
                .square = true,
                .tooltip = "Back",
                .disabled = !CanGoBack(),
                .size = UiSize::Sm,
                .style = ButtonStyle::Ghost
            })) {
                GoBack();
            }
            if (Button(ui, {
                .icon = Icon::ArrowRight(),
                .square = true,
                .tooltip = "Forward",
                .disabled = !CanGoForward(),
                .size = UiSize::Sm,
                .style = ButtonStyle::Ghost
            })) {
                GoForward();
            }
            if (Button(ui, {
                .icon = Icon::ArrowUp(),
                .square = true,
                .tooltip = "Parent level",
                .disabled = m_overviewActive,
                .size = UiSize::Sm,
                .style = ButtonStyle::Ghost
            })) {
                if (curSubplotFocused) ClearFocusedSubplot();
                else OpenOverview();
            }

            const AddressBarResult bar = AddressBar(
                ui,
                m_addressInput,
                segs.as_ref(),
                histItems.as_ref(),
                AddressBarCallbacks{
                    .onChildren = [&](keel::usize segIdx, keel::Array<AddressBarEntry>& outEntries) {
                        if (segIdx == 0u) {
                            for (keel::usize i = 0u; i < summaries.size(); ++i) {
                                const FigureSummary& f = summaries[i];
                                keel::String sfx{};
                                if (f.nodeId == activeEngineFigId && !opts.activeBadgeText.empty()) {
                                    sfx = keel::String::from(opts.activeBadgeText);
                                }
                                outEntries.push_back(AddressBarEntry{
                                    .text = f.displayTitle.empty() ? keel::format("Figure {}", f.number) : f.displayTitle.clone(),
                                    .value = keel::format("fig:{}", f.nodeId),
                                    .suffix = keel::move(sfx),
                                    .active = (!m_overviewActive && f.nodeId == m_targetFigId)
                                });
                            }
                        } else if (segIdx == 1u && hasScene && figScene.axes.size() > 1u) {
                            for (keel::usize k = 0u; k < visualOrder.size(); ++k) {
                                const AxesSceneView& ax = figScene.axes[visualOrder[k]];
                                outEntries.push_back(AddressBarEntry{
                                    .text = FormatSubplotSegmentLabel(k, ax),
                                    .value = keel::format("ax:{}", ax.nodeId),
                                    .active = (curSubplotFocused && ax.nodeId == m_focusedAxesId)
                                });
                            }
                        }
                    },
                    .onComplete = [&](keel::StringRef /*query*/, keel::Array<AddressBarEntry>& outComp) {
                        outComp.push_back(AddressBarEntry{
                            .text = keel::String::from(opts.rootLabel),
                            .value = keel::String::from("figures")
                        });
                        for (keel::usize i = 0u; i < summaries.size(); ++i) {
                            outComp.push_back(AddressBarEntry{
                                .text = summaries[i].displayTitle.empty() ? keel::format("Figure {}", summaries[i].number) : summaries[i].displayTitle.clone(),
                                .value = keel::format("{}", summaries[i].number)
                            });
                        }
                        if (!m_overviewActive && hasScene && figScene.axes.size() > 1u && curFigNumber > 0) {
                            for (keel::usize k = 0u; k < visualOrder.size(); ++k) {
                                const AxesSceneView& ax = figScene.axes[visualOrder[k]];
                                outComp.push_back(AddressBarEntry{
                                    .text = keel::format("Figure {} / {}", curFigNumber, FormatSubplotSegmentLabel(k, ax)),
                                    .value = keel::format("{}/{}", curFigNumber, k + 1u)
                                });
                            }
                        }
                    }
                },
                AddressBarOptions{
                    .leadingIcon = Icon::LineChart(),
                    .placeholder = "Figures / 1 / 1/2",
                    .completionRevision = m_completeRevision,
                    .size = UiSize::Sm,
                    .width = SizeMode::Stretch
                }
            );

            if (bar.clickedSegment.has_value()) {
                if (*bar.clickedSegment == 0u) OpenOverview();
                else if (*bar.clickedSegment == 1u && curSubplotFocused) ClearFocusedSubplot();
            }
            if (bar.childSegment.has_value() && !bar.selectedChildValue.empty()) {
                keel::discard(NavigateAddress(host, bar.selectedChildValue));
            } else if (bar.selectedHistory.has_value() && *bar.selectedHistory < m_recentPaths.size()) {
                keel::discard(NavigateAddress(host, m_recentPaths[*bar.selectedHistory].as_ref()));
            } else if (bar.submittedText) {
                if (NavigateAddress(host, m_addressInput.as_ref())) {
                    RecordRecentPath(m_addressInput.as_ref());
                    ++m_completeRevision;
                }
            }
        }

        const bool recessedWell = ui.GetTheme().Painter().GetChromeMetrics(ui.GetTheme()).recessedRegions;
        const bool omitNavSeparator = recessedWell && !m_overviewActive && (!connected || !hasScene);
        if (!omitNavSeparator) {
            Separator(ui);
        }

        // ── 3. Content Area ────────────────────────────────────────────────
        if (m_overviewActive) {
            FiguresGalleryOptions gopts;
            gopts.compactLayout = false;
            gopts.showStatusBar = true;
            gopts.showCreateButton = opts.showNewFigureButton;
            gopts.allowCloseFigure = opts.allowCloseFigure;
            const bool shellRoundedOverride = opts.border.radius.has_value() && (*opts.border.radius > 0.01f);
            const keel::f32 shellFrameInset = (opts.border.width > 0.0f)
                ? ui.GetTheme().Painter().GetSurfaceFrameInset(
                      ui.GetTheme(),
                      SurfaceRole::Window,
                      opts.border.width,
                      shellRoundedOverride
                  )
                : 0.0f;
            const keel::f32 rawShellW = opts.width.IsFixed()
                ? opts.width.Dp()
                : ui.GetLogicalViewport().x;
            gopts.initialWidthHint = keel::max(24.0f, rawShellW - shellFrameInset * 2.0f);
            gopts.activeBadgeText = opts.activeBadgeText;
            gopts.emptyTitle = opts.emptyTitle;
            gopts.noMatchText = opts.noMatchText;
            gopts.emptyHint = opts.emptyHint;
            gopts.disconnectedActionLabel = opts.disconnectedActionLabel;
            gopts.windowMetricsText = opts.windowMetricsText;
            gopts.onOpenFigure = [&](keel::i32 fid) { OpenFigure(fid, -1); };
            gopts.onOpenSubplot = [&](keel::i32 fid, keel::i32 aid) { OpenFigure(fid, aid); };
            if (opts.onOpenFigureInWindow) {
                gopts.onOpenWindow = [&](keel::i32 fid) {
                    opts.onOpenFigureInWindow(fid);
                };
            }
            gopts.onFigureReset = [&](keel::i32 fid) {
                NotifyFigureReset(fid);
            };
            gopts.onDisconnectedAction = opts.onDisconnectedAction;
            m_gallery.Render(ui, host, gopts);
        } else if (!connected) {
            if (auto emptyBox = Box(ui, {
                .direction = FlexDirection::Column,
                .width = SizeMode::Stretch,
                .height = SizeMode::Stretch,
                .background = StateColor{pal.surface},
                .border = recessedWell ? Border{.width = 1.0f, .radius = 0.0f} : Border{.width = 0.0f, .radius = 0.0f},
                .surface = recessedWell ? SurfaceRole::Sunken : SurfaceRole::None,
                .clipChildren = recessedWell
            })) {
                EmptyStateOptions discOpts;
                discOpts.title = host.DisconnectedTitle();
                discOpts.actionLabel = opts.disconnectedActionLabel;
                discOpts.onAction = opts.onDisconnectedAction;
                discOpts.size = UiSize::Sm;
                keel::discard(EmptyState(ui, discOpts));
            }
            if (auto sb = StatusBar(ui, {.size = UiSize::Sm})) {
                sb.Segment({
                    .text = host.DisconnectedTitle(),
                    .dotColor = ui.GetTheme().GetSemanticAccent(UiVariant::Danger),
                    .priority = 10
                });
                sb.Spacer();
                if (!opts.windowMetricsText.empty()) {
                    sb.Segment({.text = opts.windowMetricsText, .priority = -1});
                }
            }
        } else if (!hasScene) {
            if (auto emptyBox = Box(ui, {
                .direction = FlexDirection::Column,
                .width = SizeMode::Stretch,
                .height = SizeMode::Stretch,
                .background = StateColor{pal.surface},
                .border = recessedWell ? Border{.width = 1.0f, .radius = 0.0f} : Border{.width = 0.0f, .radius = 0.0f},
                .surface = recessedWell ? SurfaceRole::Sunken : SurfaceRole::None,
                .clipChildren = recessedWell
            })) {
                keel::discard(EmptyState(
                    ui,
                    (!listReady || !summaries.empty()) ? keel::StringRef("Loading figure...") : opts.emptyTitle,
                    {.size = UiSize::Sm}
                ));
            }
            if (auto sb = StatusBar(ui, {.size = UiSize::Sm})) {
                sb.Segment({.text = "Ready", .dotColor = ui.GetTheme().GetSemanticAccent(UiVariant::Success), .priority = 10});
                sb.Spacer();
                if (!opts.windowMetricsText.empty()) {
                    sb.Segment({.text = opts.windowMetricsText, .priority = -1});
                }
            }
        } else if (figScene.isUiFigure || !figScene.uiNodes.empty()) {
            UiFigurePresenterOptions uopts;
            uopts.hostConnected = connected;
            uopts.width = SizeMode::Stretch;
            uopts.height = SizeMode::Stretch;
            uopts.border = Border{.width = 0.0f, .radius = 0.0f};
            uopts.host = host;
            m_uiPresenter.Render(ui, figScene, uopts);

            keel::String hostBanner = host.ConsumeStatusBanner();
            if (!hostBanner.empty()) {
                m_statusBanner = keel::move(hostBanner);
            }
            if (auto sb = StatusBar(ui, {.size = UiSize::Sm})) {
                sb.Segment({
                    .text = "UI App Ready",
                    .dotColor = ui.GetTheme().GetSemanticAccent(UiVariant::Success),
                    .priority = 10
                });
                if (!m_statusBanner.empty()) {
                    sb.Separator();
                    sb.Segment({.text = m_statusBanner.as_ref(), .priority = 9});
                }
                sb.Spacer();
                if (!opts.windowMetricsText.empty()) {
                    sb.Segment({.text = opts.windowMetricsText, .priority = -1});
                }
            }
        } else {
            FigureCanvasOptions copts;
            copts.showToolbar = true;
            copts.showNewFigureButton = opts.showNewFigureButton;
            copts.showClearButton = opts.showClearButton;
            copts.showPopoutButton = opts.showPopoutButton && !opts.showTitleBar;
            copts.showVectorPrintExport = host.SupportsVectorPrintExport();
            copts.hostConnected = connected;
            copts.focusedAxesId = curSubplotFocused ? m_focusedAxesId : -1;
            copts.defaultExportDir = host.DefaultExportDirectory();
            copts.width = SizeMode::Stretch;
            copts.height = SizeMode::Stretch;
            copts.border = Border{.width = 0.0f, .radius = 0.0f};
            copts.host = host;
            copts.onShowAllSubplots = [&]() { ClearFocusedSubplot(); };
            copts.onFocusSubplot = [&](keel::i32 aid) { FocusSubplot(aid); };
            copts.onOpenOverview = [&]() { OpenOverview(); };
            copts.onPopout = [&]() {
                if (opts.onPopoutState) opts.onPopoutState(m_targetFigId, m_focusedAxesId, m_overviewActive);
                else if (opts.onPopout) opts.onPopout(m_targetFigId);
            };

            const FigureCanvasResponse cres = m_canvas.Render(ui, figScene, copts);
            if (!cres.statusBanner.empty()) {
                m_statusBanner = cres.statusBanner.clone();
            }

            if (auto sb = StatusBar(ui, {.size = UiSize::Sm})) {
                if (cres.hasHoverReadout) {
                    sb.Segment({
                        .text = cres.hoverIsPolar
                            ? ui.Format("Theta: {:.1f}°   R: {}", cres.hoverDataX, TickEngine::FormatValueCompact(cres.hoverDataY))
                            : ui.Format("X: {}   Y: {}",
                                        TickEngine::FormatValueCompact(cres.hoverDataX),
                                        TickEngine::FormatValueCompact(cres.hoverDataY)),
                        .priority = 10
                    });
                } else {
                    sb.Segment({
                        .text = "Ready",
                        .dotColor = ui.GetTheme().GetSemanticAccent(UiVariant::Success),
                        .priority = 10
                    });
                }

                if (!m_statusBanner.empty()) {
                    sb.Separator();
                    sb.Segment({.text = m_statusBanner.as_ref(), .priority = 9});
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

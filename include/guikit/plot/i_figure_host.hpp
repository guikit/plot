#pragma once

#include "guikit/plot/figure_document.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/arena.h"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/function.h"
#include "keel/ref.h"
#include "keel/string.h"

namespace guikit::plot {

/// Non-blocking reactive host/provider interface abstracting in-memory figures vs remote IPC engines.
/// Used by `FiguresGallery` and `FiguresExplorer` (`numkit/ide` implements `EngineFigureHost`).
class IFigureHost {
public:
    virtual ~IFigureHost() = default;

    [[nodiscard]] virtual bool IsConnected() const noexcept { return true; }
    /// Returns `false` while an async/IPC host is connected but still awaiting an authoritative figure list snapshot.
    [[nodiscard]] virtual bool IsFigureListReady() const noexcept { return true; }
    [[nodiscard]] virtual keel::StringRef DisconnectedTitle() const noexcept { return "Disconnected"; }
    [[nodiscard]] virtual keel::StringRef DisconnectedHint() const noexcept { return ""; }
    [[nodiscard]] virtual keel::u64 SceneGeneration() const noexcept { return 0u; }

    [[nodiscard]] virtual keel::usize FigureCount() const noexcept = 0;
    [[nodiscard]] virtual FigureSummary FigureSummaryAt(keel::usize index) const = 0;
    [[nodiscard]] virtual keel::i32 ActiveFigureId() const noexcept { return -1; }
    [[nodiscard]] virtual keel::StringRef DefaultExportDirectory() const noexcept { return ""; }
    [[nodiscard]] virtual bool SupportsVectorPrintExport() const noexcept { return false; }

    /// Non-blocking fetch of the latest figure scene. Returns `false` if not yet cached/available
    /// (remote hosts should kick off an async refresh on cache miss / generation mismatch).
    virtual bool TryGetFigureScene(
        keel::i32 figId,
        keel::u64 expectedGen,
        keel::Arena& arena,
        FigureSceneView& outScene
    ) = 0;

    /// Optional non-blocking fetch of a cached preview scene even if stale (for smooth thumbnails).
    virtual bool TryGetCachedPreviewScene(
        keel::i32 figId,
        keel::Arena& arena,
        FigureSceneView& outScene
    ) {
        return TryGetFigureScene(figId, 0u, arena, outScene);
    }

    virtual void NotifyViewportOverrides(
        keel::i32 figId,
        keel::u32 viewportW,
        keel::u32 viewportH,
        keel::ArrayRef<AxesViewportOverride> overrides
    ) {
        keel::unused(figId, viewportW, viewportH, overrides);
    }

    virtual void SetInteractiveViewportMotion(keel::i32 figId, bool activelyMoving) {
        keel::unused(figId, activelyMoving);
    }

    virtual void CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const AxesLimitsCommit& commit) {
        keel::unused(figId, axesId, commit);
    }

    virtual void ResetAxesView(keel::i32 figId, keel::i32 axesId) {
        keel::unused(figId, axesId);
    }

    virtual void CommitAxesView3D(keel::i32 figId, keel::i32 axesId, keel::f64 azDeg, keel::f64 elDeg) {
        keel::unused(figId, axesId, azDeg, elDeg);
    }

    virtual void SetAxesGrid(keel::i32 figId, keel::i32 axesId, bool majorOn, bool minorOn) {
        keel::unused(figId, axesId, majorOn, minorOn);
    }

    virtual void ToggleAxesLegend(keel::i32 figId, keel::i32 axesId) {
        keel::unused(figId, axesId);
    }

    virtual void ToggleAxesColorbar(keel::i32 figId, keel::i32 axesId) {
        keel::unused(figId, axesId);
    }

    virtual void ToggleSeriesVisible(keel::i32 figId, keel::i32 axesId, keel::i32 seriesId) {
        keel::unused(figId, axesId, seriesId);
    }

    virtual void SetFigureColormap(keel::i32 figId, keel::i32 axesId, keel::StringRef cmapName) {
        keel::unused(figId, axesId, cmapName);
    }

    /// Unified declarative style/configuration patch (preferred path for `FigureToolbar`).
    /// Pass `targetAxesId == kAllAxesScope` (`-1`) to apply to all compatible axes in `figId`.
    virtual void ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const FigureStylePatch& patch) {
        keel::unused(figId, targetAxesId, patch);
    }

    /// Dispatches an interactive UI component or modal dialog event from `UiFigurePresenter` to the engine host.
    virtual void DispatchUiEvent(const UiEventPayload& ev) {
        keel::unused(ev);
    }

    virtual void SetActiveFigure(keel::i32 figId) {
        keel::unused(figId);
    }

    virtual void CreateFigure() {}
    virtual void ClearFigure(keel::i32 figId) { keel::unused(figId); }
    virtual void CloseFigure(keel::i32 figId) { keel::unused(figId); }
    virtual void CloseAllFigures() {
        const keel::usize n = FigureCount();
        if (n == 0u) return;
        keel::Array<keel::i32> ids;
        ids.reserve(n);
        for (keel::usize i = 0u; i < n; ++i) {
            const keel::i32 id = FigureSummaryAt(i).nodeId;
            if (id > 0) ids.push_back(id);
        }
        for (keel::usize i = 0u; i < ids.size(); ++i) {
            CloseFigure(ids[i]);
        }
    }

    /// Optional async exact hit-test hook for pre-decimated remote series.
    virtual void RequestAsyncHitTest(const AsyncHitTestQuery& query) { keel::unused(query); }
    virtual bool PollAsyncHitTest(HitTestResult& outResult) {
        keel::unused(outResult);
        return false;
    }

    /// Optional host-handled export (`PNG`/`SVG`/`PDF`/`EPS`). Return `true` if handled by host;
    /// return `false` to fall back to `FigureExporter` built-in PNG/SVG export.
    virtual bool ExportFigureToFile(
        keel::i32 figId,
        ExportFormat fmt,
        keel::StringRef filePath,
        keel::u32 widthPx,
        keel::u32 heightPx,
        ExportBackgroundMode bgMode = ExportBackgroundMode::AsShown
    ) {
        keel::unused(figId, fmt, filePath, widthPx, heightPx, bgMode);
        return false;
    }

    /// Optional asynchronous host-handled export callback wrapper.
    virtual bool ExportFigureToFileAsync(
        keel::i32 figId,
        ExportFormat fmt,
        keel::StringRef filePath,
        keel::u32 widthPx,
        keel::u32 heightPx,
        ExportBackgroundMode bgMode,
        keel::Function<void(bool ok, keel::StringRef path)> onDone
    ) {
        const bool ok = ExportFigureToFile(figId, fmt, filePath, widthPx, heightPx, bgMode);
        if (onDone) {
            onDone(ok, filePath);
        }
        return ok;
    }

    /// Optional transient status message produced by async host operations (e.g. export complete).
    virtual keel::String ConsumeStatusBanner() { return {}; }
};

} // namespace guikit::plot

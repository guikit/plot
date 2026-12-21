#pragma once

#include "guikit/plot/i_figure_host.hpp"
#include "keel/array.h"

namespace guikit::plot {

/// Ready-to-use in-memory `IFigureHost` storing a collection of `FigureDocument`s.
class InMemoryFigureHost final : public IFigureHost {
public:
    InMemoryFigureHost() = default;

    FigureDocument& AddFigure(keel::StringRef name = {});
    [[nodiscard]] FigureDocument* FindFigure(keel::i32 figId) noexcept;
    [[nodiscard]] const FigureDocument* FindFigure(keel::i32 figId) const noexcept;
    void ClearAll() noexcept;

    [[nodiscard]] keel::u64 SceneGeneration() const noexcept override { return m_sceneGen; }
    [[nodiscard]] keel::usize FigureCount() const noexcept override { return m_figures.size(); }
    [[nodiscard]] FigureSummary FigureSummaryAt(keel::usize index) const override;
    [[nodiscard]] keel::i32 ActiveFigureId() const noexcept override { return m_activeFigId; }

    bool TryGetFigureScene(
        keel::i32 figId,
        keel::u64 expectedGen,
        keel::Arena& arena,
        FigureSceneView& outScene
    ) override;

    void CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const AxesLimitsCommit& commit) override;
    void ResetAxesView(keel::i32 figId, keel::i32 axesId) override;
    void CommitAxesView3D(keel::i32 figId, keel::i32 axesId, keel::f64 azDeg, keel::f64 elDeg) override;
    void SetAxesGrid(keel::i32 figId, keel::i32 axesId, bool majorOn, bool minorOn) override;
    void ToggleAxesLegend(keel::i32 figId, keel::i32 axesId) override;
    void ToggleAxesColorbar(keel::i32 figId, keel::i32 axesId) override;
    void ToggleSeriesVisible(keel::i32 figId, keel::i32 axesId, keel::i32 seriesId) override;
    void SetFigureColormap(keel::i32 figId, keel::i32 axesId, keel::StringRef cmapName) override;
    void ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const FigureStylePatch& patch) override;
    void SetActiveFigure(keel::i32 figId) override;
    void CreateFigure() override;
    void ClearFigure(keel::i32 figId) override;
    void CloseFigure(keel::i32 figId) override;
    void CloseAllFigures() override;

private:
    keel::Array<FigureDocument> m_figures{};
    keel::i32 m_nextFigId = 1;
    keel::i32 m_nextFigNumber = 1;
    keel::i32 m_activeFigId = -1;
    keel::u64 m_sceneGen = 1u;
};

} // namespace guikit::plot

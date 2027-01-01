#include "guikit/plot/in_memory_figure_host.hpp"

namespace guikit::plot {

FigureDocument& InMemoryFigureHost::AddFigure(keel::StringRef name) {
    FigureDocument doc;
    doc.figNodeId = m_nextFigId++;
    doc.figNumber = m_nextFigNumber++;
    doc.name = keel::String::from(name);
    doc.generation = 1u;
    m_figures.push_back(keel::move(doc));
    m_activeFigId = m_figures.back().figNodeId;
    ++m_sceneGen;
    return m_figures.back();
}

FigureDocument* InMemoryFigureHost::FindFigure(keel::i32 figId) noexcept {
    if (figId <= 0 && !m_figures.empty()) {
        if (m_activeFigId > 0) {
            for (keel::usize i = 0u; i < m_figures.size(); ++i) {
                if (m_figures[i].figNodeId == m_activeFigId) return &m_figures[i];
            }
        }
        return &m_figures.back();
    }
    for (keel::usize i = 0u; i < m_figures.size(); ++i) {
        if (m_figures[i].figNodeId == figId) return &m_figures[i];
    }
    return nullptr;
}

const FigureDocument* InMemoryFigureHost::FindFigure(keel::i32 figId) const noexcept {
    if (figId <= 0 && !m_figures.empty()) {
        if (m_activeFigId > 0) {
            for (keel::usize i = 0u; i < m_figures.size(); ++i) {
                if (m_figures[i].figNodeId == m_activeFigId) return &m_figures[i];
            }
        }
        return &m_figures.back();
    }
    for (keel::usize i = 0u; i < m_figures.size(); ++i) {
        if (m_figures[i].figNodeId == figId) return &m_figures[i];
    }
    return nullptr;
}

void InMemoryFigureHost::ClearAll() noexcept {
    m_figures.clear();
    m_activeFigId = -1;
    m_nextFigId = 1;
    m_nextFigNumber = 1;
    ++m_sceneGen;
}

FigureSummary InMemoryFigureHost::FigureSummaryAt(keel::usize index) const {
    if (index >= m_figures.size()) return {};
    return m_figures[index].BuildSummary();
}

bool InMemoryFigureHost::TryGetFigureScene(
    keel::i32 figId,
    keel::u64 /*expectedGen*/,
    keel::Arena& arena,
    FigureSceneView& outScene
) {
    const FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) {
        return false;
    }
    outScene = doc->BuildView(arena);
    return true;
}

void InMemoryFigureHost::CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const AxesLimitsCommit& commit) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    AxesDocument* ax = doc->FindAxes(axesId);
    if (ax == nullptr) return;
    ax->CaptureBaselineIfNeeded();
    if (commit.hasXLim && commit.xHi > commit.xLo) {
        ax->xLo = commit.xLo;
        ax->xHi = commit.xHi;
        ax->hasExplicitXLim = true;
    }
    if (commit.hasYLim && commit.yHi > commit.yLo) {
        ax->yLo = commit.yLo;
        ax->yHi = commit.yHi;
        ax->hasExplicitYLim = true;
    }
    if (commit.hasY2Lim && commit.y2Hi > commit.y2Lo) {
        ax->y2Lo = commit.y2Lo;
        ax->y2Hi = commit.y2Hi;
        ax->hasExplicitY2Lim = true;
    }
    if (commit.hasRLim && commit.rHi > commit.rLo) {
        ax->rLo = commit.rLo;
        ax->rHi = commit.rHi;
        ax->hasExplicitRLim = true;
    }
    doc->TouchGeneration();
    ++m_sceneGen;
}

void InMemoryFigureHost::ResetAxesView(keel::i32 figId, keel::i32 axesId) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    AxesDocument* ax = doc->FindAxes(axesId);
    if (ax == nullptr) return;
    ax->CaptureBaselineIfNeeded();
    const auto& b = ax->baseline;
    ax->hasExplicitXLim = b.hasExplicitXLim;
    ax->hasExplicitYLim = b.hasExplicitYLim;
    ax->hasExplicitY2Lim = b.hasExplicitY2Lim;
    ax->hasExplicitZLim = b.hasExplicitZLim;
    ax->hasExplicitRLim = b.hasExplicitRLim;
    ax->xLo = b.xLo; ax->xHi = b.xHi;
    ax->yLo = b.yLo; ax->yHi = b.yHi;
    ax->y2Lo = b.y2Lo; ax->y2Hi = b.y2Hi;
    ax->zLo = b.zLo; ax->zHi = b.zHi;
    ax->rLo = b.rLo; ax->rHi = b.rHi;
    ax->tightLimits = b.tightLimits;
    if (ax->is3D) {
        ax->viewAz = b.viewAz;
        ax->viewEl = b.viewEl;
    }
    doc->TouchGeneration();
    ++m_sceneGen;
}

void InMemoryFigureHost::CommitAxesView3D(keel::i32 figId, keel::i32 axesId, keel::f64 azDeg, keel::f64 elDeg) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    AxesDocument* ax = doc->FindAxes(axesId);
    if (ax == nullptr) return;
    ax->CaptureBaselineIfNeeded();
    ax->viewAz = azDeg;
    ax->viewEl = elDeg;
    doc->TouchGeneration();
    ++m_sceneGen;
}

void InMemoryFigureHost::SetAxesGrid(keel::i32 figId, keel::i32 axesId, bool majorOn, bool minorOn) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    AxesDocument* ax = doc->FindAxes(axesId);
    if (ax == nullptr) return;
    ax->CaptureBaselineIfNeeded();
    ax->xGrid = majorOn;
    ax->yGrid = majorOn;
    ax->zGrid = majorOn;
    ax->gridMinor = minorOn;
    ax->xMinorGrid = minorOn;
    ax->yMinorGrid = minorOn;
    ax->zMinorGrid = minorOn;
    doc->TouchGeneration();
    ++m_sceneGen;
}

void InMemoryFigureHost::ToggleAxesLegend(keel::i32 figId, keel::i32 axesId) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    AxesDocument* ax = doc->FindAxes(axesId);
    if (ax == nullptr) return;
    ax->CaptureBaselineIfNeeded();
    ax->legendVisible = !ax->legendVisible;
    doc->TouchGeneration();
    ++m_sceneGen;
}

void InMemoryFigureHost::ToggleAxesColorbar(keel::i32 figId, keel::i32 axesId) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    AxesDocument* ax = doc->FindAxes(axesId);
    if (ax == nullptr) return;
    ax->CaptureBaselineIfNeeded();
    ax->colorbarVisible = !ax->colorbarVisible;
    doc->TouchGeneration();
    ++m_sceneGen;
}

void InMemoryFigureHost::ToggleSeriesVisible(keel::i32 figId, keel::i32 axesId, keel::i32 seriesId) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    AxesDocument* ax = doc->FindAxes(axesId);
    if (ax == nullptr) return;
    for (keel::usize i = 0u; i < ax->series.size(); ++i) {
        if (ax->series[i].nodeId == seriesId) {
            ax->series[i].visible = !ax->series[i].visible;
            doc->TouchGeneration();
            ++m_sceneGen;
            return;
        }
    }
}

void InMemoryFigureHost::SetFigureColormap(keel::i32 figId, keel::i32 axesId, keel::StringRef cmapName) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    if (axesId >= 0) {
        if (AxesDocument* ax = doc->FindAxes(axesId)) {
            ax->CaptureBaselineIfNeeded();
            ax->colormapName = keel::String::from(cmapName);
            ax->customColormapLut.clear();
        }
    } else {
        for (keel::usize i = 0u; i < doc->axes.size(); ++i) {
            doc->axes[i].CaptureBaselineIfNeeded();
            doc->axes[i].colormapName = keel::String::from(cmapName);
            doc->axes[i].customColormapLut.clear();
        }
    }
    doc->TouchGeneration();
    ++m_sceneGen;
}

void InMemoryFigureHost::ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const FigureStylePatch& patch) {
    FigureDocument* doc = FindFigure(figId);
    if (doc == nullptr) return;
    doc->ApplyStylePatch(targetAxesId, patch);
    ++m_sceneGen;
}

void InMemoryFigureHost::SetActiveFigure(keel::i32 figId) {
    if (FindFigure(figId) != nullptr) {
        m_activeFigId = figId;
    }
}

void InMemoryFigureHost::CreateFigure() {
    keel::discard(AddFigure());
}

void InMemoryFigureHost::ClearFigure(keel::i32 figId) {
    if (FigureDocument* doc = FindFigure(figId)) {
        doc->Clear();
        ++m_sceneGen;
    }
}

void InMemoryFigureHost::CloseFigure(keel::i32 figId) {
    for (keel::usize i = 0u; i < m_figures.size(); ++i) {
        if (m_figures[i].figNodeId == figId) {
            m_figures.erase(i);
            if (m_activeFigId == figId) {
                m_activeFigId = m_figures.empty() ? -1 : m_figures.back().figNodeId;
            }
            ++m_sceneGen;
            return;
        }
    }
}

void InMemoryFigureHost::CloseAllFigures() {
    if (m_figures.empty()) return;
    m_figures.clear();
    m_activeFigId = -1;
    ++m_sceneGen;
}

} // namespace guikit::plot

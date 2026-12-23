#pragma once

#include "guikit/plot/figure_document.hpp"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/ref.h"
#include "keel/string.h"

namespace guikit::plot {

/// Normalization mode for 1D, polar, and 2D histogram binning.
enum class HistogramNorm : keel::u8 {
    Count = 0u,
    Probability = 1u,
    Pdf = 2u,
    CountDensity = 3u,
    CumCount = 4u,
    Cdf = 5u,
};

/// Computes 1D histogram bin edges and normalized values from raw samples.
/// When `numBins == 0`, selects bin count automatically via Scott's / Sturges' rule clamped to `[5, 64]`.
void ComputeHistogram1D(
    keel::ArrayRef<keel::f64> samples,
    keel::u32 numBins,
    HistogramNorm norm,
    keel::Array<keel::f64>& outEdges,
    keel::Array<keel::f64>& outValues
);

/// Computes normalized 1D histogram values for explicit monotonically increasing `edges`.
void ComputeHistogram1DWithEdges(
    keel::ArrayRef<keel::f64> samples,
    keel::ArrayRef<keel::f64> edges,
    HistogramNorm norm,
    keel::Array<keel::f64>& outValues
);

/// Computes circular angular histogram bin edges in `[0, 2*pi]` and normalized bin values.
/// Input angles (radians) are wrapped modulo `2*pi`. When `numBins == 0`, defaults to `20`.
void ComputePolarHistogram(
    keel::ArrayRef<keel::f64> thetaRadSamples,
    keel::u32 numBins,
    HistogramNorm norm,
    keel::Array<keel::f64>& outThetaEdges,
    keel::Array<keel::f64>& outValues
);

/// Computes 2D joint histogram bin edges and row-major counts (`outCountsRowMajor[ix * nby + iy]`).
/// When `numBinsX == 0` or `numBinsY == 0`, defaults to `16`.
void ComputeHistogram2D(
    keel::ArrayRef<keel::f64> xSamples,
    keel::ArrayRef<keel::f64> ySamples,
    keel::u32 numBinsX,
    keel::u32 numBinsY,
    HistogramNorm norm,
    keel::Array<keel::f64>& outXEdges,
    keel::Array<keel::f64>& outYEdges,
    keel::Array<keel::f64>& outCountsRowMajor
);

/// Computes quartiles, IQR Tukey whiskers (`1.5 * IQR`), and outliers for a single sample group.
/// Returns `false` if no finite samples are provided.
[[nodiscard]] bool ComputeBoxSummary(
    keel::f64 xPos,
    keel::f64 boxWidth,
    keel::ArrayRef<keel::f64> samples,
    BoxSummaryDocument& outBox
);

/// Computes grouped box-and-whisker summaries from parallel `(groupIds, values)` arrays.
/// When `groupIds` is empty, treats `values` as a single group at `xPos = 1.0`.
void ComputeGroupedBoxSummaries(
    keel::ArrayRef<keel::f64> groupIds,
    keel::ArrayRef<keel::f64> values,
    keel::Array<BoxSummaryDocument>& outBoxes
);

/// Builds a 3D waterfall curtain patch series (`rows` curtains, `cols + 2` vertices per curtain).
/// `zRowMajor` is sized `rows * cols` with index `r * cols + c`.
/// `xVecOrGrid` and `yVecOrGrid` may be 1D vectors (`cols`, `rows`) or full `rows * cols` grids.
void BuildWaterfallSeries(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    SeriesDocument& outPatch
);

/// Populates `ax` as a proportional circular pie chart with optional exploded slices and outside labels.
void PopulatePieAxes(
    AxesDocument& ax,
    keel::ArrayRef<keel::f64> values,
    keel::ArrayRef<keel::f64> explode = {},
    keel::ArrayRef<keel::StringRef> labels = {}
);

/// Arena-allocated variant of `ComputeHistogram1D` for immediate-mode `AxesScope`.
void ComputeHistogram1DArena(
    keel::ArrayRef<keel::f64> samples,
    keel::u32 numBins,
    HistogramNorm norm,
    keel::Arena& arena,
    keel::ArrayRef<keel::f64>& outEdges,
    keel::ArrayRef<keel::f64>& outValues
);

/// Arena-allocated variant of `ComputePolarHistogram` for immediate-mode `AxesScope`.
void ComputePolarHistogramArena(
    keel::ArrayRef<keel::f64> thetaRadSamples,
    keel::u32 numBins,
    HistogramNorm norm,
    keel::Arena& arena,
    keel::ArrayRef<keel::f64>& outThetaEdges,
    keel::ArrayRef<keel::f64>& outValues
);

/// Arena-allocated variant of `ComputeHistogram2D` for immediate-mode `AxesScope`.
void ComputeHistogram2DArena(
    keel::ArrayRef<keel::f64> xSamples,
    keel::ArrayRef<keel::f64> ySamples,
    keel::u32 numBinsX,
    keel::u32 numBinsY,
    HistogramNorm norm,
    keel::Arena& arena,
    keel::ArrayRef<keel::f64>& outXEdges,
    keel::ArrayRef<keel::f64>& outYEdges,
    keel::ArrayRef<keel::f64>& outCountsRowMajor
);

/// Arena-allocated variant of `ComputeGroupedBoxSummaries` for immediate-mode `AxesScope`.
void ComputeGroupedBoxSummariesArena(
    keel::ArrayRef<keel::f64> groupIds,
    keel::ArrayRef<keel::f64> values,
    keel::Arena& arena,
    keel::ArrayRef<BoxSummaryView>& outBoxes
);

/// Arena-allocated variant of `BuildWaterfallSeries` for immediate-mode `AxesScope`.
void BuildWaterfallSeriesView(
    keel::ArrayRef<keel::f64> xVecOrGrid,
    keel::ArrayRef<keel::f64> yVecOrGrid,
    keel::ArrayRef<keel::f64> zRowMajor,
    keel::u32 rows,
    keel::u32 cols,
    keel::Arena& arena,
    SeriesSceneView& outPatch
);

} // namespace guikit::plot

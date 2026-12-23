#pragma once

#include "guikit/plot/plot_types.hpp"
#include "keel/arena.h"
#include "keel/core.h"

namespace guikit::plot {

/// Fast client-side LOD decimation for raw (non-pre-decimated) 1D and 2D series.
class Decimator {
public:
    /// Performs O(N) M4 bucket envelope decimation on `(x, y)` inside `[xLo, xHi]`,
    /// preserving first/min/max/last samples in ascending order and NaN breaks.
    /// When `xLog` is true and `x` is monotonic, buckets are spaced evenly in `log10(x)`.
    /// Allocates result slices in `arena`.
    static bool Decimate1DMinMax(
        keel::ArrayRef<keel::f64> x,
        keel::ArrayRef<keel::f64> y,
        keel::f64 xLo,
        keel::f64 xHi,
        keel::u32 maxPoints,
        keel::Arena& arena,
        keel::ArrayRef<keel::f64>& outX,
        keel::ArrayRef<keel::f64>& outY,
        bool xLog = false
    );

    /// Decimates a dense scatter series using a 2D viewport occupancy grid (or uniform stride
    /// when `clipToViewport` is false, e.g. 3D or polar scatter), allocating slices in `arena`.
    static bool Decimate2DScatter(
        const SeriesSceneView& src,
        bool clipToViewport,
        keel::f64 xLo,
        keel::f64 xHi,
        keel::f64 yLo,
        keel::f64 yHi,
        keel::Arena& arena,
        SeriesSceneView& outDst
    );

    /// Subsamples a regular 2D grid `(x, y, z, cdata)` when `rows * cols > maxCells` into `arena`.
    static bool Decimate2DSurface(
        const SeriesSceneView& src,
        keel::u32 maxCells,
        keel::Arena& arena,
        SeriesSceneView& outDst
    );
};

} // namespace guikit::plot

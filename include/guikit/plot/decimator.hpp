#pragma once

#include "guikit/plot/plot_types.hpp"
#include "keel/arena.h"
#include "keel/core.h"

namespace guikit::plot {

/// Fast client-side LOD decimation for raw (non-pre-decimated) 1D and 2D series.
class Decimator {
public:
    /// Performs O(N) min-max bucket envelope decimation on `(x, y)` inside `[xLo, xHi]`,
    /// preserving peaks, start/end samples, and NaN breaks. Allocates result slices in `arena`.
    static bool Decimate1DMinMax(
        keel::ArrayRef<keel::f64> x,
        keel::ArrayRef<keel::f64> y,
        keel::f64 xLo,
        keel::f64 xHi,
        keel::u32 maxPoints,
        keel::Arena& arena,
        keel::ArrayRef<keel::f64>& outX,
        keel::ArrayRef<keel::f64>& outY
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

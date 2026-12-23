#pragma once

#include "guikit/plot/plot_types.hpp"
#include "keel/arena.h"
#include "keel/core.h"

namespace guikit::plot {

/// Quantized tile descriptor for 1D viewport prefetching with `±50%` margin.
struct QuantizedAxisTileKey {
    bool active = false;
    keel::i64 scaleExp = 0;
    keel::i64 qLoIdx = 0;
    keel::i64 qHiIdx = 0;
    keel::f64 winLo = 0.0;
    keel::f64 winHi = 0.0;
    keel::f64 spanRatio = 1.0;
};

/// Fast client-side LOD decimation for raw (non-pre-decimated) 1D and 2D series.
class Decimator {
public:
    /// Computes a quantized `±50%` prefetch window covering `[viewLo, viewHi]` within `[dataLo, dataHi]`.
    [[nodiscard]] static QuantizedAxisTileKey ComputeQuantized1DTile(
        keel::f64 dataLo,
        keel::f64 dataHi,
        keel::f64 viewLo,
        keel::f64 viewHi,
        bool isLog = false
    ) noexcept;

    /// Performs O(N) M4 bucket envelope decimation on `(x, y)` inside `[xLo, xHi]`,
    /// preserving first/min/max/last samples in ascending order and NaN breaks.
    /// When `xLog` is true and `x` is monotonic, buckets are spaced evenly in `log10(x)`.
    /// When `quantizeViewport` is true, monotonic data is prefetched across a quantized `±50%` tile window.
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
        bool xLog = false,
        bool quantizeViewport = false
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
    /// When `xLog`/`yLog` are true for monotonic 1D coordinate vectors, sampling is spaced in `log10`
    /// coordinates; when `clipToViewport` is true, 1D monotonic axes are sliced to a quantized tile window.
    static bool Decimate2DSurface(
        const SeriesSceneView& src,
        keel::u32 maxCells,
        keel::Arena& arena,
        SeriesSceneView& outDst,
        bool xLog = false,
        bool yLog = false,
        bool clipToViewport = false,
        keel::f64 xLo = 1.0,
        keel::f64 xHi = 0.0,
        keel::f64 yLo = 1.0,
        keel::f64 yHi = 0.0
    );
};

} // namespace guikit::plot

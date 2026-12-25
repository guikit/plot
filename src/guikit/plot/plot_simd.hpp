#pragma once

#include "guikit/core/geometry.hpp"
#include "guikit/graphics/color.hpp"
#include "keel/core.h"

namespace guikit::plot::detail {

#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY

[[nodiscard]] bool IsMonotonicNonDecreasingF64Hwy(const keel::f64* x, keel::usize n) noexcept;

void ScanDecimateBucketF64Hwy(
    const keel::f64* x,
    const keel::f64* y,
    keel::usize b0,
    keel::usize b1,
    bool& outHasFinite,
    bool& outSawNan,
    keel::usize& outFirstIdx,
    keel::usize& outLastIdx,
    keel::usize& outMinIdx,
    keel::usize& outMaxIdx,
    keel::f64& outMinY,
    keel::f64& outMaxY
) noexcept;

void ScanSignalLinearBBoxAndMonoF64Hwy(
    const keel::f64* x,
    const keel::f64* y,
    keel::usize n,
    bool& outValid,
    keel::f64& outUMin,
    keel::f64& outUMax,
    keel::f64& outVMin,
    keel::f64& outVMax,
    bool& outXMonotonic
) noexcept;

void ProjectLinearSeriesToScreenHwy(
    const keel::f64* x,
    const keel::f64* y,
    keel::usize startIdx,
    keel::usize count,
    keel::f64 xLo,
    keel::f64 invXSpan,
    keel::f64 yLo,
    keel::f64 invYSpan,
    bool xRev,
    bool yRev,
    keel::f32 plotX,
    keel::f32 plotY,
    keel::f32 plotW,
    keel::f32 plotH,
    guikit::Vec2* outPts,
    keel::u8* outValid
) noexcept;

void DecodeImageRgbRowHwy(
    const keel::u8* srcRowRgba,
    keel::u32* dstRowAbgr,
    keel::usize cols,
    bool flipX
) noexcept;

void DecodeImageIndexedRowHwy(
    const keel::u8* srcRowIdx,
    keel::u32* dstRowAbgr,
    keel::usize cols,
    bool flipX,
    const keel::u32* lutAbgr255
) noexcept;

void MapGridCellsFlatAbgrF64Hwy(
    const keel::f64* cRow,
    const keel::f64* zRow0,
    const keel::f64* zRow1,
    keel::usize cStart,
    keel::usize visCols,
    keel::f64 clo,
    keel::f64 invCSpan,
    const keel::u32* lutAbgr256,
    keel::u32* outRowAbgr
) noexcept;

void RasterizeRectilinearInterpRowHwy(
    const keel::i32* colCell,
    const keel::f32* colFrac,
    keel::usize rw,
    keel::usize cStart,
    const keel::u8* rowCellValid,
    const guikit::Color* rowC00,
    const guikit::Color* rowC01,
    const guikit::Color* rowC11,
    const guikit::Color* rowC10,
    keel::f32 ty,
    keel::u8 alpha,
    keel::u32* dstRow
) noexcept;

void ScanFiniteMinMaxF64Hwy(
    const keel::f64* data,
    keel::usize count,
    bool& outHasValid,
    keel::f64& outMin,
    keel::f64& outMax
) noexcept;

void RasterizeSurfaceTriRowHwy(
    keel::u32* rowPtr,
    keel::i32 minX,
    keel::i32 maxX,
    keel::i64 eRow0,
    keel::i64 eRow1,
    keel::i64 eRow2,
    keel::i64 stepX0,
    keel::i64 stepX1,
    keel::i64 stepX2,
    bool isInterp,
    keel::f32 cRow,
    keel::f32 cStepX,
    const keel::u32* lut256,
    keel::u32 flatAbgr
) noexcept;

void FilterFiniteAndMinMaxF64Hwy(
    const keel::f64* src,
    keel::usize count,
    keel::f64* dstFinite,
    keel::usize& outFiniteCount,
    keel::f64& outMin,
    keel::f64& outMax
) noexcept;

void ComputeMeanVarianceF64Hwy(
    const keel::f64* src,
    keel::usize count,
    keel::f64& outMean,
    keel::f64& outVar
) noexcept;

void ProjectGrid3DLinearRowHwy(
    const keel::f64* xRow,
    bool xIs1D,
    keel::f64 yVal,
    const keel::f64* zRow,
    keel::usize cols,
    keel::f64 xLo, keel::f64 invXSpan, keel::f64 xHalf, bool xRev,
    keel::f64 yNorm,
    keel::f64 zLo, keel::f64 invZSpan, keel::f64 zHalf, bool zRev,
    keel::f64 rightUx, keel::f64 rightUy,
    keel::f64 upVx, keel::f64 upVy, keel::f64 upVz,
    keel::f64 viewDx, keel::f64 viewDy, keel::f64 viewDz,
    keel::f64 depthMin, keel::f64 depthInvSpan,
    keel::f32 centerPxX, keel::f32 centerPxY, keel::f32 scalePx,
    keel::f64 boxHalfX, keel::f64 boxHalfY, keel::f64 boxHalfZ,
    keel::f64* outCubeX, keel::f64* outCubeY, keel::f64* outCubeZ,
    guikit::Vec2* outPx,
    keel::f32* outDepth,
    keel::u8* outValid,
    keel::u8* outOutcode,
    keel::u8& ioAnyOutcode
) noexcept;

void FindNearestCartesianPointLinearF64Hwy(
    const keel::f64* x,
    const keel::f64* y,
    keel::usize n,
    keel::f64 xLo,
    keel::f64 invXSpan,
    keel::f64 yLo,
    keel::f64 invYSpan,
    bool xRev,
    bool yRev,
    keel::f32 plotX,
    keel::f32 plotY,
    keel::f32 plotW,
    keel::f32 plotH,
    keel::f32 cursorX,
    keel::f32 cursorY,
    keel::f64& ioBestDistSq,
    bool& outImproved,
    keel::usize& outBestIdx
) noexcept;

#endif // GUIKIT_PLOT_WITH_HIGHWAY

} // namespace guikit::plot::detail

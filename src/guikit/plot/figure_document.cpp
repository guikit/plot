#include "guikit/plot/figure_document.hpp"

#include "keel/format.h"

namespace guikit::plot {

namespace {

[[nodiscard]] keel::Array<keel::f64> CopyF64(keel::ArrayRef<keel::f64> src) {
    keel::Array<keel::f64> out;
    out.reserve(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        out.push_back(src[i]);
    }
    return out;
}

} // namespace

SeriesDocument& AxesDocument::AddLine(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Line;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.6f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddScatter(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::f32 markerSize) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Scatter;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.marker = keel::String::from("o");
    s.markerSize = markerSize;
    s.markerFaceMode = ColorMode::Flat;
    s.faceMode = ColorMode::Auto;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddBar(keel::StringRef label, keel::ArrayRef<keel::f64> x, keel::ArrayRef<keel::f64> y, keel::f64 barWidth) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Bar;
    s.label = keel::String::from(label);
    s.x = CopyF64(x);
    s.y = CopyF64(y);
    s.barWidth = barWidth;
    s.faceMode = ColorMode::Auto;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddHistogram(keel::StringRef label, keel::ArrayRef<keel::f64> edges, keel::ArrayRef<keel::f64> counts) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Histogram;
    s.label = keel::String::from(label);
    s.x = CopyF64(edges);
    s.y = CopyF64(counts);
    s.faceMode = ColorMode::Auto;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddPolarLine(keel::StringRef label, keel::ArrayRef<keel::f64> thetaRad, keel::ArrayRef<keel::f64> rho) {
    polar = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Line;
    s.label = keel::String::from(label);
    s.x = CopyF64(thetaRad);
    s.y = CopyF64(rho);
    s.faceMode = ColorMode::Auto;
    s.lineWidth = 1.6f;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddHeatmap(keel::ArrayRef<keel::f64> valuesColMajor, keel::u32 rows, keel::u32 cols) {
    isHeatmap = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Heatmap;
    s.gridRows = rows;
    s.gridCols = cols;
    s.imageRows = rows;
    s.imageCols = cols;
    s.cdata = CopyF64(valuesColMajor);
    s.cdataCols = 1u;
    s.faceMode = ColorMode::Flat;
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddSurface(
    keel::ArrayRef<keel::f64> xVec,
    keel::ArrayRef<keel::f64> yVec,
    keel::ArrayRef<keel::f64> zColMajor,
    keel::u32 rows,
    keel::u32 cols
) {
    is3D = true;
    xGrid = true;
    yGrid = true;
    zGrid = true;
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Surface;
    s.is3D = true;
    has3DContent = true;
    s.gridRows = rows;
    s.gridCols = cols;
    s.x = CopyF64(xVec);
    s.y = CopyF64(yVec);
    s.z = CopyF64(zColMajor);
    s.cdata = CopyF64(zColMajor);
    s.faceMode = ColorMode::Flat;
    s.edgeMode = ColorMode::Fixed;
    s.edgeColor = Color(38u, 38u, 38u, 90u);
    series.push_back(keel::move(s));
    return series.back();
}

SeriesDocument& AxesDocument::AddText(keel::f64 x, keel::f64 y, keel::StringRef text, Color color, keel::f32 textFontSize) {
    SeriesDocument s;
    s.nodeId = NextSeriesId();
    s.kind = ChartKind::Text;
    s.handleVisible = false;
    s.label = keel::String::from(text);
    s.x.push_back(x);
    s.y.push_back(y);
    s.color = color;
    s.faceMode = ColorMode::None;
    s.edgeMode = ColorMode::None;
    s.fontSize = textFontSize;
    series.push_back(keel::move(s));
    return series.back();
}

void AxesDocument::CaptureBaselineIfNeeded() {
    if (baseline.valid) return;
    baseline.valid = true;
    baseline.visible = visible;
    baseline.boxOn = boxOn;
    baseline.xGrid = xGrid;
    baseline.yGrid = yGrid;
    baseline.zGrid = zGrid;
    baseline.xMinorGrid = xMinorGrid || gridMinor;
    baseline.yMinorGrid = yMinorGrid || gridMinor;
    baseline.zMinorGrid = zMinorGrid || gridMinor;
    baseline.gridLineStyle = gridLineStyle;
    baseline.minorGridLineStyle = minorGridLineStyle;
    baseline.gridAlpha = gridAlpha;
    baseline.xLog = xLog;
    baseline.yLog = yLog;
    baseline.y2Log = y2Log;
    baseline.zLog = zLog;
    baseline.xReverse = xReverse;
    baseline.yReverse = yReverse;
    baseline.zReverse = zReverse;
    baseline.thetaClockwise = thetaClockwise;
    baseline.thetaZeroLoc = thetaZeroLoc.clone();
    baseline.hasDataAspect = hasDataAspect;
    baseline.hasPba = hasPba;
    baseline.darX = darX; baseline.darY = darY; baseline.darZ = darZ;
    baseline.pbaX = pbaX; baseline.pbaY = pbaY; baseline.pbaZ = pbaZ;
    baseline.aspectPreset = aspectPreset;
    baseline.tightLimits = tightLimits;
    baseline.hasExplicitXLim = hasExplicitXLim;
    baseline.hasExplicitYLim = hasExplicitYLim;
    baseline.hasExplicitY2Lim = hasExplicitY2Lim;
    baseline.hasExplicitZLim = hasExplicitZLim;
    baseline.hasExplicitRLim = hasExplicitRLim;
    baseline.hasExplicitCLim = hasExplicitCLim;
    baseline.xLo = xLo; baseline.xHi = xHi;
    baseline.yLo = yLo; baseline.yHi = yHi;
    baseline.y2Lo = y2Lo; baseline.y2Hi = y2Hi;
    baseline.zLo = zLo; baseline.zHi = zHi;
    baseline.rLo = rLo; baseline.rHi = rHi;
    baseline.cLo = cLo; baseline.cHi = cHi;
    baseline.climAuto = climAuto;
    baseline.viewAz = viewAz;
    baseline.viewEl = viewEl;
    baseline.titleVisible = titleVisible;
    baseline.xLabelVisible = xLabelVisible;
    baseline.yLabelVisible = yLabelVisible;
    baseline.y2LabelVisible = y2LabelVisible;
    baseline.zLabelVisible = zLabelVisible;
    baseline.cellLabelVisible = cellLabelVisible;
    baseline.legendVisible = legendVisible;
    baseline.legendBoxOn = legendBoxOn;
    baseline.legendLocation = legendLocation.clone();
    baseline.colorbarVisible = colorbarVisible;
    baseline.colorbarLocation = colorbarLocation.clone();
    baseline.colormapName = colormapName.clone();
    baseline.colormapReversed = colormapReversed;
}

void FigureDocument::CaptureBaselineIfNeeded() {
    if (!baseline.valid) {
        baseline.valid = true;
        baseline.bgColor = bgColor;
        baseline.superTitleVisible = superTitleVisible;
        baseline.canvasTheme = canvasTheme;
        baseline.seriesPalette = seriesPalette;
        baseline.hasCustomSeriesPalette = hasCustomSeriesPalette;
    }
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        axes[i].CaptureBaselineIfNeeded();
    }
}

namespace {

void ResetAxesCategory(AxesDocument& ax, StyleResetCategory cat) {
    ax.CaptureBaselineIfNeeded();
    const auto& b = ax.baseline;
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Fit) {
        ax.hasExplicitXLim = b.hasExplicitXLim;
        ax.hasExplicitYLim = b.hasExplicitYLim;
        ax.hasExplicitY2Lim = b.hasExplicitY2Lim;
        ax.hasExplicitZLim = b.hasExplicitZLim;
        ax.hasExplicitRLim = b.hasExplicitRLim;
        ax.xLo = b.xLo; ax.xHi = b.xHi;
        ax.yLo = b.yLo; ax.yHi = b.yHi;
        ax.y2Lo = b.y2Lo; ax.y2Hi = b.y2Hi;
        ax.zLo = b.zLo; ax.zHi = b.zHi;
        ax.rLo = b.rLo; ax.rHi = b.rHi;
        ax.tightLimits = b.tightLimits;
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::View) {
        ax.viewAz = b.viewAz;
        ax.viewEl = b.viewEl;
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Axes) {
        ax.visible = b.visible;
        ax.boxOn = b.boxOn;
        ax.xLog = b.xLog;
        ax.yLog = b.yLog;
        ax.y2Log = b.y2Log;
        ax.zLog = b.zLog;
        ax.xReverse = b.xReverse;
        ax.yReverse = b.yReverse;
        ax.zReverse = b.zReverse;
        ax.thetaClockwise = b.thetaClockwise;
        ax.thetaZeroLoc = b.thetaZeroLoc.clone();
        ax.hasDataAspect = b.hasDataAspect;
        ax.hasPba = b.hasPba;
        ax.darX = b.darX; ax.darY = b.darY; ax.darZ = b.darZ;
        ax.pbaX = b.pbaX; ax.pbaY = b.pbaY; ax.pbaZ = b.pbaZ;
        ax.aspectPreset = b.aspectPreset;
        ax.tightLimits = b.tightLimits;
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Grid) {
        ax.xGrid = b.xGrid;
        ax.yGrid = b.yGrid;
        ax.zGrid = b.zGrid;
        ax.xMinorGrid = b.xMinorGrid;
        ax.yMinorGrid = b.yMinorGrid;
        ax.zMinorGrid = b.zMinorGrid;
        ax.gridMinor = ax.xMinorGrid || ax.yMinorGrid || ax.zMinorGrid;
        ax.gridLineStyle = b.gridLineStyle;
        ax.minorGridLineStyle = b.minorGridLineStyle;
        ax.gridAlpha = b.gridAlpha;
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Decoration) {
        ax.titleVisible = b.titleVisible;
        ax.xLabelVisible = b.xLabelVisible;
        ax.yLabelVisible = b.yLabelVisible;
        ax.y2LabelVisible = b.y2LabelVisible;
        ax.zLabelVisible = b.zLabelVisible;
        ax.cellLabelVisible = b.cellLabelVisible;
        ax.legendVisible = b.legendVisible;
        ax.legendBoxOn = b.legendBoxOn;
        ax.legendLocation = b.legendLocation.clone();
        ax.colorbarVisible = b.colorbarVisible;
        ax.colorbarLocation = b.colorbarLocation.clone();
    }
    if (cat == StyleResetCategory::All || cat == StyleResetCategory::Colormap) {
        ax.colormapName = b.colormapName.clone();
        ax.colormapReversed = b.colormapReversed;
        ax.hasExplicitCLim = b.hasExplicitCLim;
        ax.cLo = b.cLo;
        ax.cHi = b.cHi;
        ax.climAuto = b.climAuto;
    }
}

void ApplyPatchToAxes(AxesDocument& ax, const FigureStylePatch& patch) {
    ax.CaptureBaselineIfNeeded();
    switch (patch.op) {
        case FigurePatchOp::ResetCategory:
            ResetAxesCategory(ax, keel::from_underlying<StyleResetCategory>(patch.u8Param));
            break;
        case FigurePatchOp::FitAxes: {
            const keel::u8 m = patch.axisMask;
            if ((m & kAxisMaskX) != 0u) ax.hasExplicitXLim = false;
            if ((m & kAxisMaskY) != 0u) ax.hasExplicitYLim = false;
            if ((m & kAxisMaskY2) != 0u) ax.hasExplicitY2Lim = false;
            if ((m & kAxisMaskZ) != 0u) ax.hasExplicitZLim = false;
            if ((m & kAxisMaskR) != 0u) ax.hasExplicitRLim = false;
            ax.tightLimits = true;
            break;
        }
        case FigurePatchOp::SetView3D:
            if (!ax.polar && !ax.isHeatmap) {
                ax.viewAz = patch.f64A;
                ax.viewEl = (patch.f64B < -90.0) ? -90.0 : ((patch.f64B > 90.0) ? 90.0 : patch.f64B);
            }
            break;
        case FigurePatchOp::SetAxesVisible:
            ax.visible = patch.boolParam;
            break;
        case FigurePatchOp::SetBoxOn:
            ax.boxOn = patch.boolParam;
            break;
        case FigurePatchOp::SetAxisReverse:
            if ((patch.axisMask & kAxisMaskX) != 0u) ax.xReverse = patch.boolParam;
            if ((patch.axisMask & (kAxisMaskY | kAxisMaskR)) != 0u) ax.yReverse = patch.boolParam;
            if ((patch.axisMask & kAxisMaskZ) != 0u) ax.zReverse = patch.boolParam;
            break;
        case FigurePatchOp::SetAxisLog:
            if (!ax.polar && !ax.isHeatmap) {
                if ((patch.axisMask & kAxisMaskX) != 0u) { ax.xLog = patch.boolParam; ax.hasExplicitXLim = false; }
                if ((patch.axisMask & kAxisMaskY) != 0u) { ax.yLog = patch.boolParam; ax.hasExplicitYLim = false; }
                if ((patch.axisMask & kAxisMaskY2) != 0u) { ax.y2Log = patch.boolParam; ax.hasExplicitY2Lim = false; }
                if ((patch.axisMask & kAxisMaskZ) != 0u) { ax.zLog = patch.boolParam; ax.hasExplicitZLim = false; }
            }
            break;
        case FigurePatchOp::SetAspectPreset: {
            const AxesAspectPreset p = keel::from_underlying<AxesAspectPreset>(patch.u8Param);
            ax.aspectPreset = p;
            ax.hasDataAspect = false;
            ax.hasPba = false;
            ax.tightLimits = false;
            if (p == AxesAspectPreset::Equal) {
                ax.hasDataAspect = true;
                ax.darX = ax.darY = ax.darZ = 1.0;
            } else if (p == AxesAspectPreset::Square) {
                ax.hasPba = true;
                ax.pbaX = ax.pbaY = ax.pbaZ = 1.0;
            } else if (p == AxesAspectPreset::Tight) {
                ax.tightLimits = true;
            } else if (p == AxesAspectPreset::Image) {
                ax.hasDataAspect = true;
                ax.darX = ax.darY = ax.darZ = 1.0;
                ax.tightLimits = true;
            }
            break;
        }
        case FigurePatchOp::SetPolarClockwise:
            if (ax.polar) ax.thetaClockwise = patch.boolParam;
            break;
        case FigurePatchOp::SetPolarZeroLoc:
            if (ax.polar && !patch.strParam.empty()) {
                ax.thetaZeroLoc = patch.strParam.clone();
            }
            break;
        case FigurePatchOp::SetGridMajor: {
            const keel::u8 m = patch.axisMask;
            if ((m & (kAxisMaskX | kAxisMaskTheta)) != 0u) ax.xGrid = patch.boolParam;
            if ((m & (kAxisMaskY | kAxisMaskR)) != 0u) ax.yGrid = patch.boolParam;
            if ((m & kAxisMaskZ) != 0u) ax.zGrid = patch.boolParam;
            break;
        }
        case FigurePatchOp::SetGridMinor: {
            const keel::u8 m = patch.axisMask;
            if ((m & (kAxisMaskX | kAxisMaskTheta)) != 0u) ax.xMinorGrid = patch.boolParam;
            if ((m & (kAxisMaskY | kAxisMaskR)) != 0u) ax.yMinorGrid = patch.boolParam;
            if ((m & kAxisMaskZ) != 0u) ax.zMinorGrid = patch.boolParam;
            ax.gridMinor = ax.xMinorGrid || ax.yMinorGrid || ax.zMinorGrid;
            break;
        }
        case FigurePatchOp::SetGridStyle:
            ax.gridLineStyle = keel::from_underlying<LineStyle>(patch.u8Param);
            break;
        case FigurePatchOp::SetGridAlpha: {
            const keel::f32 a = keel::as<keel::f32>(patch.f64A);
            ax.gridAlpha = (a < 0.04f) ? 0.04f : ((a > 0.65f) ? 0.65f : a);
            break;
        }
        case FigurePatchOp::SetLabelVisible: {
            const PlotLabelSlot slot = keel::from_underlying<PlotLabelSlot>(patch.u8Param);
            if (slot == PlotLabelSlot::Title) ax.titleVisible = patch.boolParam;
            else if (slot == PlotLabelSlot::XLabel) ax.xLabelVisible = patch.boolParam;
            else if (slot == PlotLabelSlot::YLabel) ax.yLabelVisible = patch.boolParam;
            else if (slot == PlotLabelSlot::Y2Label) ax.y2LabelVisible = patch.boolParam;
            else if (slot == PlotLabelSlot::ZLabel) ax.zLabelVisible = patch.boolParam;
            break;
        }
        case FigurePatchOp::SetLegendVisible:
            ax.legendVisible = patch.boolParam;
            break;
        case FigurePatchOp::SetLegendBox:
            ax.legendBoxOn = patch.boolParam;
            break;
        case FigurePatchOp::SetLegendLocation:
            if (!patch.strParam.empty()) ax.legendLocation = patch.strParam.clone();
            break;
        case FigurePatchOp::SetColorbarVisible:
            ax.colorbarVisible = patch.boolParam;
            break;
        case FigurePatchOp::SetColorbarLocation:
            if (!patch.strParam.empty()) ax.colorbarLocation = patch.strParam.clone();
            break;
        case FigurePatchOp::SetCellLabelsVisible:
            ax.cellLabelVisible = patch.boolParam;
            break;
        case FigurePatchOp::SetColormap:
            if (!patch.strParam.empty()) ax.colormapName = patch.strParam.clone();
            break;
        case FigurePatchOp::SetColormapReversed:
            ax.colormapReversed = patch.boolParam;
            break;
        case FigurePatchOp::SetCLimAuto:
            ax.hasExplicitCLim = false;
            ax.climAuto = true;
            break;
        case FigurePatchOp::FitCLim: {
            bool found = false;
            keel::f64 lo = keel::Limits<keel::f64>::infinity();
            keel::f64 hi = -keel::Limits<keel::f64>::infinity();
            auto includeVal = [&](keel::f64 v) {
                if (keel::is_finite(v)) {
                    lo = keel::min(lo, v);
                    hi = keel::max(hi, v);
                    found = true;
                }
            };
            for (keel::usize si = 0u; si < ax.series.size(); ++si) {
                const SeriesDocument& s = ax.series[si];
                if (!s.visible) continue;
                const bool hasColorDataKind =
                    (s.kind == ChartKind::Surface || s.kind == ChartKind::Contour ||
                     s.kind == ChartKind::ImageIndexed || s.kind == ChartKind::Heatmap);
                if (!s.cdata.empty() && s.cdataCols != 3u) {
                    for (keel::usize k = 0u; k < s.cdata.size(); ++k) includeVal(s.cdata[k]);
                } else if (hasColorDataKind && !s.z.empty()) {
                    for (keel::usize k = 0u; k < s.z.size(); ++k) includeVal(s.z[k]);
                } else if (hasColorDataKind && keel::is_finite(s.cMin) && keel::is_finite(s.cMax) && s.cMax > s.cMin) {
                    includeVal(s.cMin);
                    includeVal(s.cMax);
                }
            }
            if (found) {
                if (!(hi > lo)) hi = lo + 1.0;
                ax.cLo = lo;
                ax.cHi = hi;
            } else {
                ax.cLo = 0.0;
                ax.cHi = 1.0;
            }
            ax.hasExplicitCLim = true;
            ax.climAuto = false;
            break;
        }
        case FigurePatchOp::SetCanvasTheme:
        case FigurePatchOp::SetSeriesPalette:
            break;
    }
}

} // namespace

void FigureDocument::ApplyStylePatch(keel::i32 targetAxesId, const FigureStylePatch& patch) {
    CaptureBaselineIfNeeded();
    if (patch.op == FigurePatchOp::ResetCategory) {
        const StyleResetCategory cat = keel::from_underlying<StyleResetCategory>(patch.u8Param);
        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Theme) {
            bgColor = baseline.bgColor;
            canvasTheme = baseline.canvasTheme;
            seriesPalette = baseline.seriesPalette;
            hasCustomSeriesPalette = baseline.hasCustomSeriesPalette;
        }
        if (cat == StyleResetCategory::All || cat == StyleResetCategory::Decoration) {
            superTitleVisible = baseline.superTitleVisible;
        }
    } else if (patch.op == FigurePatchOp::SetCanvasTheme) {
        canvasTheme = keel::from_underlying<FigureCanvasTheme>(patch.u8Param);
        TouchGeneration();
        return;
    } else if (patch.op == FigurePatchOp::SetSeriesPalette) {
        seriesPalette = keel::from_underlying<SeriesPalette>(patch.u8Param);
        hasCustomSeriesPalette = true;
        TouchGeneration();
        return;
    } else if (patch.op == FigurePatchOp::SetLabelVisible &&
               keel::from_underlying<PlotLabelSlot>(patch.u8Param) == PlotLabelSlot::SuperTitle) {
        superTitleVisible = patch.boolParam;
        TouchGeneration();
        return;
    }

    if (targetAxesId < 0) {
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            ApplyPatchToAxes(axes[i], patch);
        }
    } else if (AxesDocument* ax = FindAxes(targetAxesId)) {
        ApplyPatchToAxes(*ax, patch);
    }
    TouchGeneration();
}

void FigureDocument::Clear() noexcept {
    axes.clear();
    currentAxesId = -1;
    m_nextAxesId = 1;
    baseline = {};
    ++generation;
}

AxesDocument& FigureDocument::AddAxes(keel::StringRef title) {
    AxesDocument ax;
    ax.nodeId = m_nextAxesId++;
    ax.title = keel::String::from(title);
    axes.push_back(keel::move(ax));
    currentAxesId = axes.back().nodeId;
    ++generation;
    return axes.back();
}

AxesDocument& FigureDocument::AddSubplot(keel::i32 rows, keel::i32 cols, keel::i32 index1Based, keel::StringRef title) {
    const keel::i32 rCount = (rows < 1) ? 1 : rows;
    const keel::i32 cCount = (cols < 1) ? 1 : cols;
    const keel::i32 idx0 = (index1Based < 1) ? 0 : (index1Based - 1);
    const keel::i32 row = idx0 / cCount;
    const keel::i32 col = idx0 % cCount;

    const keel::f64 padL = 0.08;
    const keel::f64 padR = 0.05;
    const keel::f64 padB = 0.10;
    const keel::f64 padT = superTitle.empty() ? 0.08 : 0.12;
    const keel::f64 gapX = (cCount > 1) ? 0.08 : 0.0;
    const keel::f64 gapY = (rCount > 1) ? 0.13 : 0.0;

    const keel::f64 cellW = (1.0 - padL - padR - gapX * keel::as<keel::f64>(cCount - 1)) / keel::as<keel::f64>(cCount);
    const keel::f64 cellH = (1.0 - padT - padB - gapY * keel::as<keel::f64>(rCount - 1)) / keel::as<keel::f64>(rCount);

    AxesDocument& ax = AddAxes(title);
    ax.posLeft = padL + keel::as<keel::f64>(col) * (cellW + gapX);
    ax.posWidth = (cellW > 0.05) ? cellW : 0.05;
    ax.posHeight = (cellH > 0.05) ? cellH : 0.05;
    const keel::i32 invRow = (rCount - 1) - row;
    ax.posBottom = padB + keel::as<keel::f64>(invRow) * (cellH + gapY);
    ax.posIsOuterSlot = true;
    return ax;
}

AxesDocument* FigureDocument::FindAxes(keel::i32 axesNodeId) noexcept {
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        if (axes[i].nodeId == axesNodeId) {
            return &axes[i];
        }
    }
    return nullptr;
}

const AxesDocument* FigureDocument::FindAxes(keel::i32 axesNodeId) const noexcept {
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        if (axes[i].nodeId == axesNodeId) {
            return &axes[i];
        }
    }
    return nullptr;
}

FigureSummary FigureDocument::BuildSummary() const {
    FigureSummary sum;
    sum.nodeId = figNodeId;
    sum.number = figNumber;
    sum.generation = generation;
    sum.visible = true;
    sum.numberTitle = true;
    sum.axesCount = keel::as<keel::u32>(axes.size());
    sum.name = name.clone();
    sum.displayTitle = displayTitle.empty()
        ? (name.empty() ? keel::format("Figure {}", figNumber) : keel::format("Figure {}: {}", figNumber, name))
        : displayTitle.clone();
    return sum;
}

FigureSceneView FigureDocument::BuildView(keel::Arena& arena) const {
    FigureSceneView out;
    out.ok = true;
    out.figNodeId = figNodeId;
    out.figNumber = figNumber;
    out.currentAxesId = currentAxesId;
    out.sceneGeneration = generation;
    out.bgColor = bgColor;
    out.name = name.as_ref();
    out.displayTitle = displayTitle.as_ref();
    out.superTitle = superTitle.as_ref();
    out.superTitleFontSize = superTitleFontSize;
    out.superTitleBold = superTitleBold;
    out.superTitleVisible = superTitleVisible;
    out.canvasTheme = canvasTheme;
    out.seriesPalette = seriesPalette;
    out.hasCustomSeriesPalette = hasCustomSeriesPalette;

    if (!axes.empty()) {
        auto axViews = arena.alloc_slice<AxesSceneView>(axes.size());
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            const AxesDocument& d = axes[i];
            AxesSceneView av;
            av.nodeId = d.nodeId;
            av.isHeatmap = d.isHeatmap;
            av.polar = d.polar;
            av.is3D = d.is3D;
            av.has3DContent = d.has3DContent || d.is3D;
            av.visible = d.visible;
            av.boxOn = d.boxOn;
            av.xGrid = d.xGrid;
            av.yGrid = d.yGrid;
            av.zGrid = d.zGrid;
            av.gridMinor = d.gridMinor || d.xMinorGrid || d.yMinorGrid || d.zMinorGrid;
            av.xMinorGrid = d.xMinorGrid || (d.gridMinor && !d.yMinorGrid && !d.zMinorGrid);
            av.yMinorGrid = d.yMinorGrid || (d.gridMinor && !d.xMinorGrid && !d.zMinorGrid);
            av.zMinorGrid = d.zMinorGrid || (d.gridMinor && !d.xMinorGrid && !d.yMinorGrid);
            av.gridLineStyle = d.gridLineStyle;
            av.minorGridLineStyle = d.minorGridLineStyle;
            av.gridAlpha = d.gridAlpha;
            av.aspectPreset = d.aspectPreset;
            av.tightLimits = d.tightLimits;
            av.titleVisible = d.titleVisible;
            av.xLabelVisible = d.xLabelVisible;
            av.yLabelVisible = d.yLabelVisible;
            av.y2LabelVisible = d.y2LabelVisible;
            av.zLabelVisible = d.zLabelVisible;
            av.colormapReversed = d.colormapReversed;
            av.climAuto = d.climAuto;
            av.xLog = d.xLog;
            av.yLog = d.yLog;
            av.y2Log = d.y2Log;
            av.zLog = d.zLog;
            av.xReverse = d.xReverse;
            av.yReverse = d.yReverse;
            av.zReverse = d.zReverse;
            av.yyEnabled = d.yyEnabled;
            av.hasDataAspect = d.hasDataAspect;
            av.hasPba = d.hasPba;
            av.thetaClockwise = d.thetaClockwise;
            av.colorbarVisible = d.colorbarVisible;
            av.legendVisible = d.legendVisible;
            av.legendBoxOn = d.legendBoxOn;
            av.cellLabelVisible = d.cellLabelVisible;
            av.linkX = d.linkX;
            av.linkY = d.linkY;
            av.linkGroupId = d.linkGroupId;
            av.hasExplicitXLim = d.hasExplicitXLim;
            av.hasExplicitYLim = d.hasExplicitYLim;
            av.hasExplicitY2Lim = d.hasExplicitY2Lim;
            av.hasExplicitZLim = d.hasExplicitZLim;
            av.hasExplicitRLim = d.hasExplicitRLim;
            av.hasExplicitCLim = d.hasExplicitCLim;
            av.posLeft = d.posLeft;
            av.posBottom = d.posBottom;
            av.posWidth = d.posWidth;
            av.posHeight = d.posHeight;
            av.posIsOuterSlot = d.posIsOuterSlot;
            av.xLo = d.xLo;
            av.xHi = d.xHi;
            av.yLo = d.yLo;
            av.yHi = d.yHi;
            av.y2Lo = d.y2Lo;
            av.y2Hi = d.y2Hi;
            av.zLo = d.zLo;
            av.zHi = d.zHi;
            av.rLo = d.rLo;
            av.rHi = d.rHi;
            av.cLo = d.cLo;
            av.cHi = d.cHi;
            av.darX = d.darX;
            av.darY = d.darY;
            av.darZ = d.darZ;
            av.pbaX = d.pbaX;
            av.pbaY = d.pbaY;
            av.pbaZ = d.pbaZ;
            av.viewAz = d.viewAz;
            av.viewEl = d.viewEl;
            av.rAxisDeg = d.rAxisDeg;
            av.fontSize = d.fontSize;
            av.lineWidth = d.lineWidth;
            av.title = d.title.as_ref();
            av.subtitle = d.subtitle.as_ref();
            av.xLabel = d.xLabel.as_ref();
            av.yLabel = d.yLabel.as_ref();
            av.yLabel2 = d.yLabel2.as_ref();
            av.zLabel = d.zLabel.as_ref();
            av.thetaZeroLoc = d.thetaZeroLoc.as_ref();
            av.colormapName = d.colormapName.as_ref();
            av.colorbarLocation = d.colorbarLocation.as_ref();
            av.colorbarLabel = d.colorbarLabel.as_ref();
            av.legendLocation = d.legendLocation.as_ref();
            av.xTicks = d.xTicks.as_ref();
            av.yTicks = d.yTicks.as_ref();
            if (!d.xTickLabels.empty()) {
                auto xl = arena.alloc_slice<keel::StringRef>(d.xTickLabels.size());
                for (keel::usize k = 0u; k < d.xTickLabels.size(); ++k) xl[k] = d.xTickLabels[k].as_ref();
                av.xTickLabels = keel::ArrayRef<keel::StringRef>(xl.data(), xl.size());
            }
            if (!d.yTickLabels.empty()) {
                auto yl = arena.alloc_slice<keel::StringRef>(d.yTickLabels.size());
                for (keel::usize k = 0u; k < d.yTickLabels.size(); ++k) yl[k] = d.yTickLabels[k].as_ref();
                av.yTickLabels = keel::ArrayRef<keel::StringRef>(yl.data(), yl.size());
            }
            if (!d.series.empty()) {
                auto sv = arena.alloc_slice<SeriesSceneView>(d.series.size());
                for (keel::usize j = 0u; j < d.series.size(); ++j) {
                    const SeriesDocument& sd = d.series[j];
                    SeriesSceneView s;
                    s.nodeId = sd.nodeId;
                    s.seriesIndex = sd.seriesIndex;
                    s.kind = sd.kind;
                    s.visible = sd.visible;
                    s.handleVisible = sd.handleVisible;
                    s.rightYAxis = sd.rightYAxis;
                    s.is3D = sd.is3D;
                    s.contourFilled = sd.contourFilled;
                    s.contourAtZMin = sd.contourAtZMin;
                    s.barStacked = sd.barStacked;
                    s.barHorizontal = sd.barHorizontal;
                    s.quiverAutoscale = sd.quiverAutoscale;
                    s.fontBold = sd.fontBold;
                    s.fontItalic = sd.fontItalic;
                    s.textClip = sd.textClip;
                    s.textBox = sd.textBox;
                    s.halign = sd.halign;
                    s.valign = sd.valign;
                    s.cdataCols = sd.cdataCols;
                    s.gridRows = sd.gridRows;
                    s.gridCols = sd.gridCols;
                    s.imageRows = sd.imageRows;
                    s.imageCols = sd.imageCols;
                    s.label = sd.label.as_ref();
                    s.marker = sd.marker.as_ref();
                    s.x = sd.x.as_ref();
                    s.y = sd.y.as_ref();
                    s.z = sd.z.as_ref();
                    s.aux1 = sd.aux1.as_ref();
                    s.aux2 = sd.aux2.as_ref();
                    s.sizes = sd.sizes.as_ref();
                    s.cdata = sd.cdata.as_ref();
                    s.imagePixels = sd.imagePixels.as_ref();
                    if (!sd.boxes.empty()) {
                        auto bv = arena.alloc_slice<BoxSummaryView>(sd.boxes.size());
                        for (keel::usize b = 0u; b < sd.boxes.size(); ++b) {
                            const BoxSummaryDocument& bd = sd.boxes[b];
                            bv[b] = BoxSummaryView{
                                bd.xPos, bd.boxWidth, bd.q1, bd.median, bd.q3,
                                bd.whiskerLo, bd.whiskerHi, bd.outliers.as_ref()
                            };
                        }
                        s.boxes = keel::ArrayRef<BoxSummaryView>(bv.data(), bv.size());
                    }
                    s.color = sd.color;
                    s.faceColor = sd.faceColor;
                    s.edgeColor = sd.edgeColor;
                    s.markerFaceColor = sd.markerFaceColor;
                    s.markerEdgeColor = sd.markerEdgeColor;
                    s.faceMode = sd.faceMode;
                    s.edgeMode = sd.edgeMode;
                    s.markerFaceMode = sd.markerFaceMode;
                    s.markerEdgeMode = sd.markerEdgeMode;
                    s.lineStyle = sd.lineStyle;
                    s.lineWidth = sd.lineWidth;
                    s.markerSize = sd.markerSize;
                    s.faceAlpha = sd.faceAlpha;
                    s.barWidth = sd.barWidth;
                    s.baseValue = sd.baseValue;
                    s.quiverScale = sd.quiverScale;
                    s.cMin = sd.cMin;
                    s.cMax = sd.cMax;
                    s.fontSize = sd.fontSize;
                    s.textRotation = sd.textRotation;
                    s.textMargin = sd.textMargin;
                    sv[j] = s;
                }
                av.series = keel::ArrayRef<SeriesSceneView>(sv.data(), sv.size());
            }
            axViews[i] = av;
        }
        out.axes = keel::ArrayRef<AxesSceneView>(axViews.data(), axViews.size());
    }
    return out;
}

} // namespace guikit::plot

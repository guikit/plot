#include "guikit/plot/figure_toolbar.hpp"

#include "guikit/actions/button.hpp"
#include "guikit/actions/menu_button.hpp"
#include "guikit/controls/checkbox.hpp"
#include "guikit/display/canvas_widget.hpp"
#include "guikit/display/separator.hpp"
#include "guikit/display/text.hpp"
#include "guikit/layout/column.hpp"
#include "guikit/layout/row.hpp"
#include "guikit/layout/scroll_area.hpp"
#include "guikit/layout/spacer.hpp"
#include "guikit/layout/wrap.hpp"
#include "guikit/overlays/popover.hpp"
#include "guikit/plot/colormaps.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "guikit/surfaces/card.hpp"
#include "guikit/surfaces/toolbar.hpp"
#include "keel/format.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

struct TriBool {
    bool value = false;
    bool mixed = false;
};

[[nodiscard]] bool UseMultiSubplotScope(const FigureToolbarOptions& opts) noexcept {
    return opts.isMultiSubplotOverview && opts.scene.has_value() && opts.scene->axes.size() > 1u;
}

[[nodiscard]] bool AxesHasColormapData(const AxesSceneView& ax) noexcept {
    if (ax.isHeatmap || ax.colorbarVisible) return true;
    for (keel::usize i = 0u; i < ax.series.size(); ++i) {
        const SeriesSceneView& s = ax.series[i];
        if (s.kind == ChartKind::Surface ||
            s.kind == ChartKind::Contour ||
            s.kind == ChartKind::Heatmap ||
            s.kind == ChartKind::ImageIndexed ||
            s.kind == ChartKind::Histogram2 ||
            (!s.cdata.empty() && s.cdataCols != 3u)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] const AxesSceneView* ResolveColormapReferenceAxes(const FigureToolbarOptions& opts) noexcept {
    if (opts.activeAxes.has_value() && (!UseMultiSubplotScope(opts) || AxesHasColormapData(*opts.activeAxes))) {
        return &*opts.activeAxes;
    }
    if (opts.scene.has_value()) {
        for (keel::usize i = 0u; i < opts.scene->axes.size(); ++i) {
            if (AxesHasColormapData(opts.scene->axes[i])) {
                return &opts.scene->axes[i];
            }
        }
    }
    return opts.activeAxes ? &*opts.activeAxes : nullptr;
}

template <typename FilterFn, typename ValueFn>
[[nodiscard]] TriBool AggregateAxesBool(
    const FigureToolbarOptions& opts,
    FilterFn&& filter,
    ValueFn&& getter
) noexcept {
    keel::usize total = 0u;
    keel::usize onCount = 0u;
    if (UseMultiSubplotScope(opts)) {
        const auto& axes = opts.scene->axes;
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            if (!filter(axes[i])) continue;
            ++total;
            if (getter(axes[i])) ++onCount;
        }
    } else if (opts.activeAxes.has_value() && filter(*opts.activeAxes)) {
        total = 1u;
        onCount = getter(*opts.activeAxes) ? 1u : 0u;
    }
    TriBool out;
    out.value = (total > 0u) && (onCount == total);
    out.mixed = (onCount > 0u) && (onCount < total);
    return out;
}

template <typename FilterFn, typename ValueFn>
[[nodiscard]] bool AllAxesMatch(
    const FigureToolbarOptions& opts,
    FilterFn&& filter,
    ValueFn&& pred
) noexcept {
    keel::usize total = 0u;
    if (UseMultiSubplotScope(opts)) {
        const auto& axes = opts.scene->axes;
        for (keel::usize i = 0u; i < axes.size(); ++i) {
            if (!filter(axes[i])) continue;
            ++total;
            if (!pred(axes[i])) return false;
        }
    } else if (opts.activeAxes.has_value() && filter(*opts.activeAxes)) {
        return pred(*opts.activeAxes);
    }
    return total > 0u;
}

void EmitPatch(const FigureToolbarCallbacks& cb, const FigureStylePatch& patch) {
    if (cb.onApplyStylePatch) {
        cb.onApplyStylePatch(patch);
    }
}

void EmitResetCategory(const FigureToolbarCallbacks& cb, StyleResetCategory cat) {
    FigureStylePatch p;
    p.op = FigurePatchOp::ResetCategory;
    p.u8Param = keel::to_underlying(cat);
    EmitPatch(cb, p);
}

void SectionCaption(Context& ui, keel::StringRef label) {
    Text(ui, label, {.role = TextRole::LabelSmall, .variant = UiVariant::Muted});
}

bool PillToggle(Context& ui, keel::StringRef label, bool active, bool disabled = false, keel::StringRef tip = {}) {
    return Button(ui, {
        .text = label,
        .active = active,
        .tooltip = tip,
        .disabled = disabled,
        .size = UiSize::Sm,
        .style = active ? ButtonStyle::Soft : ButtonStyle::Outline,
        .variant = active ? UiVariant::Primary : UiVariant::Default,
    }).clicked;
}

void DrawColormapPreviewBar(
    ICanvas& canvas,
    Rect bounds,
    keel::ArrayRef<Color> lut,
    bool reversed,
    const UiTheme& theme
) {
    if (bounds.w < 2.0f || bounds.h < 2.0f || lut.empty()) return;
    constexpr keel::usize kSteps = 32u;
    const keel::f32 stepW = bounds.w / keel::as<keel::f32>(kSteps);
    for (keel::usize i = 0u; i < kSteps; ++i) {
        const keel::usize srcIdx = reversed
            ? ((kSteps - 1u - i) * (lut.size() - 1u)) / (kSteps - 1u)
            : (i * (lut.size() - 1u)) / (kSteps - 1u);
        canvas.DrawRect(Rect(bounds.x + keel::as<keel::f32>(i) * stepW, bounds.y, stepW + 0.75f, bounds.h), lut[srcIdx]);
    }
    canvas.DrawRoundRect(bounds, 2.0f, Color::Transparent(), theme.palette.borderSubtle, 1.0f);
}

void DrawSeriesPaletteDots(
    ICanvas& canvas,
    Rect bounds,
    keel::ArrayRef<Color> colors,
    const UiTheme& /*theme*/
) {
    const keel::usize count = colors.size() < 7u ? colors.size() : 7u;
    if (count == 0u || bounds.w < 8.0f) return;
    const keel::f32 dot = keel::clamp(bounds.h - 2.0f, 7.0f, 10.0f);
    const keel::f32 gap = 3.0f;
    const keel::f32 cy = bounds.y + (bounds.h - dot) * 0.5f;
    for (keel::usize i = 0u; i < count; ++i) {
        const keel::f32 x = bounds.x + keel::as<keel::f32>(i) * (dot + gap);
        if (x + dot > bounds.Right() + 1.0f) break;
        canvas.DrawRoundRect(Rect(x, cy, dot, dot), dot * 0.5f, colors[i], Color::Transparent(), 0.0f);
    }
}

void RenderToolGroup(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb,
    bool show3DOrbit
) {
    const bool hasAxes = opts.activeAxes.has_value();
    auto toolBtn = [&](Icon ic, PlotTool tool, keel::StringRef tip) {
        const bool active = hasAxes && (opts.activeTool == tool);
        if (Button(ui, {
            .icon = ic,
            .active = active,
            .square = true,
            .tooltip = tip,
            .disabled = !hasAxes,
            .size = UiSize::Sm,
            .style = active ? ButtonStyle::Soft : ButtonStyle::Ghost,
            .variant = active ? UiVariant::Primary : UiVariant::Default,
        })) {
            if (cb.onSelectTool) cb.onSelectTool(tool);
        }
    };

    toolBtn(Icon::Swap(), PlotTool::Pan, "Pan axes (Wheel zooms; Ctrl=X, Alt=Y)");
    if (show3DOrbit) {
        toolBtn(Icon::Refresh(), PlotTool::Orbit3D, "Orbit 3D camera (Drag to rotate)");
    }
    toolBtn(Icon::Search(), PlotTool::BoxZoom, "Box Zoom (Drag rect; Ctrl=X band, Alt=Y band)");
    toolBtn(Icon::Target(), PlotTool::DataCursor, "Data Tip (Click to pin, Shift+Click for multiple)");

    if (Button(ui, {
        .icon = Icon::ChevronLeft(),
        .square = true,
        .tooltip = "Previous Zoom View",
        .disabled = !opts.canBack,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    })) {
        if (cb.onHistoryBack) cb.onHistoryBack();
    }

    if (Button(ui, {
        .icon = Icon::ChevronRight(),
        .square = true,
        .tooltip = "Next Zoom View",
        .disabled = !opts.canForward,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    })) {
        if (cb.onHistoryForward) cb.onHistoryForward();
    }
}

void RenderFitMenu(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    const AxesSceneView* ax = opts.activeAxes ? &*opts.activeAxes : nullptr;
    const bool hasAxes = (ax != nullptr);
    const bool is3D = hasAxes && (ax->is3D || ax->has3DContent);
    const bool isPolar = hasAxes && ax->polar;

    const bool autoFitOn = hasAxes && !isPolar && !is3D && ((opts.activeAutoFitMask != 0u) || opts.anyAutoFitActive);
    if (auto menu = MenuButton(ui, {
        .text = "Fit",
        .icon = Icon::Expand(),
        .active = autoFitOn,
        .tooltip = autoFitOn ? "Fit axis limits (Auto-Fit active)" : "Fit axis limits to visible data",
        .disabled = !hasAxes,
        .size = UiSize::Sm,
        .style = autoFitOn ? ButtonStyle::Soft : ButtonStyle::Ghost,
        .variant = autoFitOn ? UiVariant::Primary : UiVariant::Default,
    }, {.minWidth = 188.0f, .size = UiSize::Md})) {
        if (menu.Item("Default")) {
            EmitResetCategory(cb, StyleResetCategory::Fit);
        }
        menu.Separator();
        if (menu.Item("All")) {
            FigureStylePatch p;
            p.op = FigurePatchOp::FitAxes;
            p.axisMask = kAxisMaskAll;
            EmitPatch(cb, p);
        }
        menu.Section("AXES");
        if (isPolar) {
            if (menu.Item("R")) {
                FigureStylePatch p;
                p.op = FigurePatchOp::FitAxes;
                p.axisMask = kAxisMaskR;
                EmitPatch(cb, p);
            }
        } else {
            if (menu.Item("X")) {
                FigureStylePatch p;
                p.op = FigurePatchOp::FitAxes;
                p.axisMask = kAxisMaskX;
                EmitPatch(cb, p);
            }
            if (menu.Item("Y")) {
                FigureStylePatch p;
                p.op = FigurePatchOp::FitAxes;
                p.axisMask = kAxisMaskY;
                EmitPatch(cb, p);
            }
            if (ax->yyEnabled && menu.Item("Y Right")) {
                FigureStylePatch p;
                p.op = FigurePatchOp::FitAxes;
                p.axisMask = kAxisMaskY2;
                EmitPatch(cb, p);
            }
            if (is3D && menu.Item("Z")) {
                FigureStylePatch p;
                p.op = FigurePatchOp::FitAxes;
                p.axisMask = kAxisMaskZ;
                EmitPatch(cb, p);
            }
            if (!is3D && !ax->isHeatmap) {
                menu.Section("AUTO-FIT (FOLLOW)");
                const bool locked = opts.activeDataAspectLocked;
                if (menu.Item("Auto-Fit Y", {
                    .checked = (opts.activeAutoFitMask & kAxisMaskY) != 0u,
                    .hasCheck = true,
                    .disabled = locked,
                })) {
                    if (cb.onToggleAutoFit) cb.onToggleAutoFit(kAxisMaskY);
                }
                if (ax->yyEnabled && menu.Item("Auto-Fit Y Right", {
                    .checked = (opts.activeAutoFitMask & kAxisMaskY2) != 0u,
                    .hasCheck = true,
                    .disabled = locked,
                })) {
                    if (cb.onToggleAutoFit) cb.onToggleAutoFit(kAxisMaskY2);
                }
                if (menu.Item("Auto-Fit X", {
                    .checked = (opts.activeAutoFitMask & kAxisMaskX) != 0u,
                    .hasCheck = true,
                    .disabled = locked,
                })) {
                    if (cb.onToggleAutoFit) cb.onToggleAutoFit(kAxisMaskX);
                }
            }
        }
    }
}

void RenderView3DMenu(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    const AxesSceneView* ax = opts.activeAxes ? &*opts.activeAxes : nullptr;
    const bool hasAxes = (ax != nullptr);

    struct ViewPreset {
        keel::StringRef label;
        keel::f64 az;
        keel::f64 el;
    };
    static constexpr ViewPreset kPresets[] = {
        {"Iso (Default)", -37.5,  30.0},
        {"Top (XY)",        0.0,  90.0},
        {"Bottom (XY-)",    0.0, -90.0},
        {"Front (XZ)",      0.0,   0.0},
        {"Back (XZ-)",    180.0,   0.0},
        {"Right (YZ)",     90.0,   0.0},
        {"Left (YZ-)",    -90.0,   0.0},
    };

    if (auto menu = MenuButton(ui, {
        .text = "View",
        .tooltip = "3D camera view presets",
        .disabled = !hasAxes,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    }, {.minWidth = 188.0f, .size = UiSize::Md})) {
        if (menu.Item("Default")) {
            EmitResetCategory(cb, StyleResetCategory::View);
        }
        menu.Section("PRESETS");
        const keel::f64 curAz = opts.hasActiveViewOverride ? opts.activeViewAz : (hasAxes ? ax->viewAz : -37.5);
        const keel::f64 curEl = opts.hasActiveViewOverride ? opts.activeViewEl : (hasAxes ? ax->viewEl : 30.0);
        for (keel::usize i = 0u; i < sizeof(kPresets) / sizeof(kPresets[0]); ++i) {
            const bool isActive = hasAxes &&
                keel::abs(curAz - kPresets[i].az) < 0.5 &&
                keel::abs(curEl - kPresets[i].el) < 0.5;
            if (menu.Item(kPresets[i].label, {.checked = isActive, .hasCheck = true, .isRadio = true})) {
                FigureStylePatch p;
                p.op = FigurePatchOp::SetView3D;
                p.f64A = kPresets[i].az;
                p.f64B = kPresets[i].el;
                EmitPatch(cb, p);
            }
        }
    }
}

void RenderAxesPopover(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    const AxesSceneView* ax = opts.activeAxes ? &*opts.activeAxes : nullptr;
    const bool hasAxes = (ax != nullptr);
    const bool is3D = hasAxes && (ax->is3D || ax->has3DContent);
    const bool isPolar = hasAxes && ax->polar;
    const bool isHeatmap = hasAxes && ax->isHeatmap;

    if (auto pop = PopoverButton(ui, ButtonOptions{
        .text = "Axes",
        .trailingIcon = Icon::ChevronDown(),
        .tooltip = "Configure axes visibility, direction, scale, and aspect",
        .disabled = !hasAxes,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    }, PopoverOptions{
        .placement = PopoverPlacement::BottomStart,
        .offset = 4.0f,
    })) {
        if (auto card = Card(ui, {
            .gap = 8.0f,
            .padding = Padding::All(12.0f),
            .width = AxisSize::Fixed(260.0f),
            .surface = SurfaceRole::Popup,
        })) {
            if (Button(ui, {
                .text = "Default",
                .align = Alignment::Start,
                .size = UiSize::Sm,
                .width = SizeMode::Stretch,
                .style = ButtonStyle::Ghost,
            })) {
                EmitResetCategory(cb, StyleResetCategory::Axes);
            }

            Separator(ui, {.orientation = Orientation::Horizontal});
            SectionCaption(ui, "VISIBLE");

            const auto anyAxesFilter = [](const AxesSceneView&) noexcept { return true; };
            const auto nonPolarFilter = [](const AxesSceneView& a) noexcept { return !a.polar; };
            const auto polarFilter = [](const AxesSceneView& a) noexcept { return a.polar; };
            const auto nonHeatmapFilter = [](const AxesSceneView& a) noexcept { return !a.polar && !a.isHeatmap; };
            const auto yyFilter = [](const AxesSceneView& a) noexcept { return !a.polar && !a.isHeatmap && a.yyEnabled; };
            const auto axes3DFilter = [](const AxesSceneView& a) noexcept { return !a.polar && !a.isHeatmap && (a.is3D || a.has3DContent); };

            const TriBool axisVisTb = AggregateAxesBool(opts, anyAxesFilter, [](const AxesSceneView& a) noexcept { return a.visible; });
            bool axisVis = axisVisTb.value;
            if (Checkbox(ui, "Axis", axisVis, {.indeterminate = axisVisTb.mixed, .size = UiSize::Md}).changed) {
                FigureStylePatch p;
                p.op = FigurePatchOp::SetAxesVisible;
                p.boolParam = axisVisTb.mixed ? true : axisVis;
                EmitPatch(cb, p);
            }
            if (!isPolar) {
                const TriBool boxTb = AggregateAxesBool(opts, nonPolarFilter, [](const AxesSceneView& a) noexcept { return a.boxOn; });
                bool boxOn = boxTb.value;
                if (Checkbox(ui, "Box", boxOn, {.indeterminate = boxTb.mixed, .size = UiSize::Md}).changed) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetBoxOn;
                    p.boolParam = boxTb.mixed ? true : boxOn;
                    EmitPatch(cb, p);
                }
            }

            if (isPolar) {
                Separator(ui, {.orientation = Orientation::Horizontal});
                SectionCaption(ui, "POLAR");
                const TriBool cwTb = AggregateAxesBool(opts, polarFilter, [](const AxesSceneView& a) noexcept { return a.thetaClockwise; });
                bool cw = cwTb.value;
                if (Checkbox(ui, "Clockwise theta", cw, {.indeterminate = cwTb.mixed, .size = UiSize::Md}).changed) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetPolarClockwise;
                    p.boolParam = cwTb.mixed ? true : cw;
                    EmitPatch(cb, p);
                }
                const TriBool rRevTb = AggregateAxesBool(opts, polarFilter, [](const AxesSceneView& a) noexcept { return a.yReverse; });
                bool rRev = rRevTb.value;
                if (Checkbox(ui, "Reverse R", rRev, {.indeterminate = rRevTb.mixed, .size = UiSize::Md}).changed) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetAxisReverse;
                    p.axisMask = kAxisMaskR;
                    p.boolParam = rRevTb.mixed ? true : rRev;
                    EmitPatch(cb, p);
                }
                SectionCaption(ui, "0° LOCATION");
                static constexpr keel::StringRef kZeroLocs[4] = {"right", "top", "left", "bottom"};
                static constexpr keel::StringRef kZeroLbls[4] = {"Right", "Top", "Left", "Bottom"};
                if (auto row = Wrap(ui, {.gap = 6.0f, .width = SizeMode::Stretch})) {
                    for (keel::usize i = 0u; i < 4u; ++i) {
                        const bool locActive = AllAxesMatch(opts, polarFilter, [&](const AxesSceneView& a) noexcept {
                            const keel::StringRef loc = a.thetaZeroLoc.empty() ? keel::StringRef("right") : a.thetaZeroLoc;
                            return loc.equals_ignore_ascii_case(kZeroLocs[i]);
                        });
                        if (PillToggle(ui, kZeroLbls[i], locActive)) {
                            FigureStylePatch p;
                            p.op = FigurePatchOp::SetPolarZeroLoc;
                            p.strParam = keel::String::from(kZeroLocs[i]);
                            EmitPatch(cb, p);
                        }
                    }
                }
            } else {
                Separator(ui, {.orientation = Orientation::Horizontal});
                if (auto hdr = Row(ui, {.gap = 6.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                    SectionCaption(ui, "REVERSE · LOG");
                    Spacer(ui, 1.0f);
                    if (auto revCol = Row(ui, {.justify = Justify::Center, .width = AxisSize::Fixed(40.0f)})) {
                        SectionCaption(ui, "REV");
                    }
                    if (!isHeatmap) {
                        if (auto logCol = Row(ui, {.justify = Justify::Center, .width = AxisSize::Fixed(40.0f)})) {
                            SectionCaption(ui, "LOG");
                        }
                    }
                }

                auto axisMatrixRow = [&](keel::StringRef lbl, keel::u8 mask, TriBool revTb, TriBool logTb, bool allowRev, bool allowLog) {
                    if (auto r = Row(ui, {.gap = 6.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                        Text(ui, lbl, {.role = TextRole::BodyMedium});
                        Spacer(ui, 1.0f);
                        if (auto revCell = Row(ui, {.justify = Justify::Center, .width = AxisSize::Fixed(40.0f)})) {
                            bool rv = revTb.value;
                            if (Checkbox(ui, rv, {.indeterminate = revTb.mixed, .disabled = !allowRev, .size = UiSize::Md}).changed) {
                                FigureStylePatch p;
                                p.op = FigurePatchOp::SetAxisReverse;
                                p.axisMask = mask;
                                p.boolParam = revTb.mixed ? true : rv;
                                EmitPatch(cb, p);
                            }
                        }
                        if (!isHeatmap) {
                            if (auto logCell = Row(ui, {.justify = Justify::Center, .width = AxisSize::Fixed(40.0f)})) {
                                bool lv = logTb.value;
                                if (Checkbox(ui, lv, {.indeterminate = logTb.mixed, .disabled = !allowLog, .size = UiSize::Md}).changed) {
                                    FigureStylePatch p;
                                    p.op = FigurePatchOp::SetAxisLog;
                                    p.axisMask = mask;
                                    p.boolParam = logTb.mixed ? true : lv;
                                    EmitPatch(cb, p);
                                }
                            }
                        }
                    }
                };

                axisMatrixRow(
                    "X",
                    kAxisMaskX,
                    AggregateAxesBool(opts, nonPolarFilter, [](const AxesSceneView& a) noexcept { return a.xReverse; }),
                    AggregateAxesBool(opts, nonHeatmapFilter, [](const AxesSceneView& a) noexcept { return a.xLog; }),
                    true,
                    !isHeatmap
                );
                axisMatrixRow(
                    "Y",
                    kAxisMaskY,
                    AggregateAxesBool(opts, nonPolarFilter, [](const AxesSceneView& a) noexcept { return a.yReverse; }),
                    AggregateAxesBool(opts, nonHeatmapFilter, [](const AxesSceneView& a) noexcept { return a.yLog; }),
                    true,
                    !isHeatmap
                );
                if (ax->yyEnabled && !isHeatmap) {
                    axisMatrixRow(
                        "Y Right",
                        kAxisMaskY2,
                        TriBool{},
                        AggregateAxesBool(opts, yyFilter, [](const AxesSceneView& a) noexcept { return a.y2Log; }),
                        false,
                        true
                    );
                }
                if (is3D && !isHeatmap) {
                    axisMatrixRow(
                        "Z",
                        kAxisMaskZ,
                        AggregateAxesBool(opts, axes3DFilter, [](const AxesSceneView& a) noexcept { return a.zReverse; }),
                        AggregateAxesBool(opts, axes3DFilter, [](const AxesSceneView& a) noexcept { return a.zLog; }),
                        true,
                        true
                    );
                }

                Separator(ui, {.orientation = Orientation::Horizontal});
                SectionCaption(ui, "ASPECT");
                struct AspectChoice {
                    keel::StringRef label;
                    AxesAspectPreset preset;
                };
                static constexpr AspectChoice kAspects[5] = {
                    {"Auto",   AxesAspectPreset::Auto},
                    {"Equal",  AxesAspectPreset::Equal},
                    {"Square", AxesAspectPreset::Square},
                    {"Tight",  AxesAspectPreset::Tight},
                    {"Image",  AxesAspectPreset::Image},
                };
                if (auto wrap = Wrap(ui, {.gap = 4.0f, .width = SizeMode::Stretch})) {
                    for (keel::usize i = 0u; i < 5u; ++i) {
                        const AxesAspectPreset preset = kAspects[i].preset;
                        const bool aspectActive = AllAxesMatch(opts, nonPolarFilter, [preset](const AxesSceneView& a) noexcept {
                            return a.aspectPreset == preset;
                        });
                        if (PillToggle(ui, kAspects[i].label, aspectActive)) {
                            FigureStylePatch p;
                            p.op = FigurePatchOp::SetAspectPreset;
                            p.u8Param = keel::to_underlying(preset);
                            EmitPatch(cb, p);
                        }
                    }
                }
            }
        }
    }
}

void RenderGridPopover(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    const AxesSceneView* ax = opts.activeAxes ? &*opts.activeAxes : nullptr;
    const bool hasAxes = (ax != nullptr);
    const bool is3D = hasAxes && (ax->is3D || ax->has3DContent);
    const bool isPolar = hasAxes && ax->polar;
    const bool isHeatmap = hasAxes && ax->isHeatmap;

    if (auto pop = PopoverButton(ui, ButtonOptions{
        .text = "Grid",
        .trailingIcon = Icon::ChevronDown(),
        .tooltip = "Configure per-axis major/minor gridlines, style, and contrast",
        .disabled = !hasAxes,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    }, PopoverOptions{
        .placement = PopoverPlacement::BottomStart,
        .offset = 4.0f,
    })) {
        if (auto card = Card(ui, {
            .gap = 8.0f,
            .padding = Padding::All(12.0f),
            .width = AxisSize::Fixed(252.0f),
            .surface = SurfaceRole::Popup,
        })) {
            if (Button(ui, {
                .text = "Default",
                .align = Alignment::Start,
                .size = UiSize::Sm,
                .width = SizeMode::Stretch,
                .style = ButtonStyle::Ghost,
            })) {
                EmitResetCategory(cb, StyleResetCategory::Grid);
            }

            Separator(ui, {.orientation = Orientation::Horizontal});

            const auto anyAxesFilter = [](const AxesSceneView&) noexcept { return true; };
            const auto axes3DFilter = [](const AxesSceneView& a) noexcept { return a.is3D || a.has3DContent; };
            const auto heatmapFilter = [](const AxesSceneView& a) noexcept { return a.isHeatmap; };

            if (isHeatmap) {
                const TriBool gvTb = AggregateAxesBool(opts, heatmapFilter, [](const AxesSceneView& a) noexcept { return a.xGrid || a.yGrid; });
                bool gv = gvTb.value;
                if (Checkbox(ui, "Cell gridlines", gv, {.indeterminate = gvTb.mixed, .size = UiSize::Md}).changed) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetGridMajor;
                    p.axisMask = kAxisMaskX | kAxisMaskY;
                    p.boolParam = gvTb.mixed ? true : gv;
                    EmitPatch(cb, p);
                }
            } else {
                if (auto hdr = Row(ui, {.gap = 6.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                    SectionCaption(ui, "GRID");
                    Spacer(ui, 1.0f);
                    if (auto majCol = Row(ui, {.justify = Justify::Center, .width = AxisSize::Fixed(40.0f)})) {
                        SectionCaption(ui, "MAJ");
                    }
                    if (auto minCol = Row(ui, {.justify = Justify::Center, .width = AxisSize::Fixed(40.0f)})) {
                        SectionCaption(ui, "MIN");
                    }
                }

                const TriBool majX = AggregateAxesBool(opts, anyAxesFilter, [](const AxesSceneView& a) noexcept { return a.xGrid; });
                const TriBool majY = AggregateAxesBool(opts, anyAxesFilter, [](const AxesSceneView& a) noexcept { return a.yGrid; });
                const TriBool majZ = AggregateAxesBool(opts, axes3DFilter, [](const AxesSceneView& a) noexcept { return a.zGrid; });
                const TriBool minX = AggregateAxesBool(opts, anyAxesFilter, [](const AxesSceneView& a) noexcept { return a.xMinorGrid; });
                const TriBool minY = AggregateAxesBool(opts, anyAxesFilter, [](const AxesSceneView& a) noexcept { return a.yMinorGrid; });
                const TriBool minZ = AggregateAxesBool(opts, axes3DFilter, [](const AxesSceneView& a) noexcept { return a.zMinorGrid; });

                auto combineTri = [](TriBool a, TriBool b) noexcept -> TriBool {
                    const bool anyOn = a.value || a.mixed || b.value || b.mixed;
                    const bool allOn = a.value && !a.mixed && b.value && !b.mixed;
                    return TriBool{allOn, anyOn && !allOn};
                };
                TriBool allMaj = combineTri(majX, majY);
                TriBool allMin = combineTri(minX, minY);
                if (is3D) {
                    allMaj = combineTri(allMaj, majZ);
                    allMin = combineTri(allMin, minZ);
                }
                const keel::u8 allMask = isPolar
                    ? (kAxisMaskR | kAxisMaskTheta)
                    : (is3D ? (kAxisMaskX | kAxisMaskY | kAxisMaskZ) : (kAxisMaskX | kAxisMaskY));

                auto gridRow = [&](keel::StringRef lbl, keel::u8 mask, TriBool majTb, TriBool minTb) {
                    if (auto r = Row(ui, {.gap = 6.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                        Text(ui, lbl, {.role = TextRole::BodyMedium});
                        Spacer(ui, 1.0f);
                        if (auto majCell = Row(ui, {.justify = Justify::Center, .width = AxisSize::Fixed(40.0f)})) {
                            bool mv = majTb.value;
                            if (Checkbox(ui, mv, {.indeterminate = majTb.mixed, .size = UiSize::Md}).changed) {
                                FigureStylePatch p;
                                p.op = FigurePatchOp::SetGridMajor;
                                p.axisMask = mask;
                                p.boolParam = majTb.mixed ? true : mv;
                                EmitPatch(cb, p);
                            }
                        }
                        if (auto minCell = Row(ui, {.justify = Justify::Center, .width = AxisSize::Fixed(40.0f)})) {
                            bool nv = minTb.value;
                            if (Checkbox(ui, nv, {.indeterminate = minTb.mixed, .size = UiSize::Md}).changed) {
                                FigureStylePatch p;
                                p.op = FigurePatchOp::SetGridMinor;
                                p.axisMask = mask;
                                p.boolParam = minTb.mixed ? true : nv;
                                EmitPatch(cb, p);
                            }
                        }
                    }
                };

                gridRow("All", allMask, allMaj, allMin);
                Separator(ui, {.orientation = Orientation::Horizontal});
                if (isPolar) {
                    SectionCaption(ui, "POLAR");
                    gridRow("R", kAxisMaskR, majY, minY);
                    gridRow("θ", kAxisMaskTheta, majX, minX);
                } else {
                    gridRow("X", kAxisMaskX, majX, minX);
                    gridRow("Y", kAxisMaskY, majY, minY);
                    if (is3D) {
                        gridRow("Z", kAxisMaskZ, majZ, minZ);
                    }
                }
            }

            Separator(ui, {.orientation = Orientation::Horizontal});
            SectionCaption(ui, "STYLE");
            if (auto sRow = Row(ui, {.gap = 4.0f, .width = SizeMode::Stretch})) {
                struct StyleChoice {
                    keel::StringRef label;
                    LineStyle style;
                };
                static constexpr StyleChoice kStyles[3] = {
                    {"Solid",  LineStyle::Solid},
                    {"Dashed", LineStyle::Dashed},
                    {"Dotted", LineStyle::Dotted},
                };
                for (keel::usize i = 0u; i < 3u; ++i) {
                    const LineStyle st = kStyles[i].style;
                    const bool styleActive = AllAxesMatch(opts, anyAxesFilter, [st](const AxesSceneView& a) noexcept {
                        return a.gridLineStyle == st;
                    });
                    if (PillToggle(ui, kStyles[i].label, styleActive)) {
                        FigureStylePatch p;
                        p.op = FigurePatchOp::SetGridStyle;
                        p.u8Param = keel::to_underlying(st);
                        EmitPatch(cb, p);
                    }
                }
            }

            SectionCaption(ui, "CONTRAST");
            if (auto cRow = Row(ui, {.gap = 4.0f, .width = SizeMode::Stretch})) {
                const bool isSubtle = AllAxesMatch(opts, anyAxesFilter, [](const AxesSceneView& a) noexcept {
                    return a.gridAlpha <= 0.11f;
                });
                const bool isStrong = AllAxesMatch(opts, anyAxesFilter, [](const AxesSceneView& a) noexcept {
                    return a.gridAlpha >= 0.24f;
                });
                const bool isNormal = AllAxesMatch(opts, anyAxesFilter, [](const AxesSceneView& a) noexcept {
                    return a.gridAlpha > 0.11f && a.gridAlpha < 0.24f;
                });
                if (PillToggle(ui, "Subtle", isSubtle)) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetGridAlpha;
                    p.f64A = 0.08;
                    EmitPatch(cb, p);
                }
                if (PillToggle(ui, "Normal", isNormal)) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetGridAlpha;
                    p.f64A = 0.16;
                    EmitPatch(cb, p);
                }
                if (PillToggle(ui, "Strong", isStrong)) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetGridAlpha;
                    p.f64A = 0.32;
                    EmitPatch(cb, p);
                }
            }
        }
    }
}

void RenderDecorationMenu(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    const AxesSceneView* ax = opts.activeAxes ? &*opts.activeAxes : nullptr;
    const FigureSceneView* fig = opts.scene ? &*opts.scene : nullptr;
    const bool hasAxes = (ax != nullptr);
    const bool is3D = hasAxes && (ax->is3D || ax->has3DContent);
    const bool isPolar = hasAxes && ax->polar;
    const bool isHeatmap = hasAxes && ax->isHeatmap;

    if (auto menu = MenuButton(ui, {
        .text = "Decoration",
        .tooltip = "Toggle labels, legend, colorbar, and placement",
        .disabled = !hasAxes,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    }, {.minWidth = 220.0f, .size = UiSize::Md})) {
        if (menu.Item("Default")) {
            EmitResetCategory(cb, StyleResetCategory::Decoration);
        }
        menu.Section("LABELS");

        auto labelToggle = [&](keel::StringRef text, PlotLabelSlot slot, bool current, bool hasContent) {
            bool v = current;
            if (menu.Checkbox(text, v, {.disabled = !hasContent, .keepOpen = true}).changed) {
                FigureStylePatch p;
                p.op = FigurePatchOp::SetLabelVisible;
                p.u8Param = keel::to_underlying(slot);
                p.boolParam = v;
                EmitPatch(cb, p);
            }
        };

        if (fig != nullptr && !fig->superTitle.empty()) {
            labelToggle("Super Title", PlotLabelSlot::SuperTitle, fig->superTitleVisible, true);
        }
        labelToggle("Title", PlotLabelSlot::Title, ax->titleVisible, !ax->title.empty());
        if (!isPolar) {
            labelToggle("X Label", PlotLabelSlot::XLabel, ax->xLabelVisible, !ax->xLabel.empty());
            labelToggle("Y Label", PlotLabelSlot::YLabel, ax->yLabelVisible, !ax->yLabel.empty());
            if (ax->yyEnabled && !isHeatmap) {
                labelToggle("Y Right Label", PlotLabelSlot::Y2Label, ax->y2LabelVisible, !ax->yLabel2.empty());
            }
            if (is3D) {
                labelToggle("Z Label", PlotLabelSlot::ZLabel, ax->zLabelVisible, !ax->zLabel.empty());
            }
        }
        if (isHeatmap) {
            bool cl = ax->cellLabelVisible;
            if (menu.Checkbox("Cell Labels", cl, {.keepOpen = true}).changed) {
                FigureStylePatch p;
                p.op = FigurePatchOp::SetCellLabelsVisible;
                p.boolParam = cl;
                EmitPatch(cb, p);
            }
        }

        menu.Section("ANNOTATIONS");
        if (!isHeatmap) {
            const TriBool legTb = AggregateAxesBool(
                opts,
                [](const AxesSceneView& a) noexcept { return !a.isHeatmap; },
                [](const AxesSceneView& a) noexcept { return a.legendVisible; }
            );
            bool leg = legTb.value;
            if (menu.Checkbox("Legend", leg, {.keepOpen = true}).changed) {
                FigureStylePatch p;
                p.op = FigurePatchOp::SetLegendVisible;
                p.boolParam = legTb.mixed ? true : leg;
                EmitPatch(cb, p);
            }
            const TriBool legBoxTb = AggregateAxesBool(
                opts,
                [](const AxesSceneView& a) noexcept { return !a.isHeatmap; },
                [](const AxesSceneView& a) noexcept { return a.legendBoxOn; }
            );
            bool legBox = legBoxTb.value;
            if (menu.Checkbox("Legend Box", legBox, {.disabled = !(legTb.value || legTb.mixed), .keepOpen = true}).changed) {
                FigureStylePatch p;
                p.op = FigurePatchOp::SetLegendBox;
                p.boolParam = legBoxTb.mixed ? true : legBox;
                EmitPatch(cb, p);
            }
            if (auto legLoc = menu.SubMenu("Legend Location", {.disabled = !(legTb.value || legTb.mixed)})) {
                static constexpr keel::StringRef kLegIds[] = {
                    "best", "northeast", "northwest", "southeast", "southwest",
                    "north", "south", "east", "west", "eastoutside", "southoutside"
                };
                static constexpr keel::StringRef kLegLabels[] = {
                    "Best", "Northeast", "Northwest", "Southeast", "Southwest",
                    "North", "South", "East", "West", "East Outside", "South Outside"
                };
                for (keel::usize i = 0u; i < sizeof(kLegIds) / sizeof(kLegIds[0]); ++i) {
                    const bool cur = ax->legendLocation.equals_ignore_ascii_case(kLegIds[i]);
                    if (legLoc.Item(kLegLabels[i], {.checked = cur, .hasCheck = true, .isRadio = true})) {
                        FigureStylePatch p;
                        p.op = FigurePatchOp::SetLegendLocation;
                        p.strParam = keel::String::from(kLegIds[i]);
                        EmitPatch(cb, p);
                    }
                }
            }
        }

        bool anyCmapAxes = false;
        if (UseMultiSubplotScope(opts)) {
            for (keel::usize i = 0u; i < opts.scene->axes.size(); ++i) {
                if (AxesHasColormapData(opts.scene->axes[i])) {
                    anyCmapAxes = true;
                    break;
                }
            }
        }
        const TriBool cbTb = anyCmapAxes
            ? AggregateAxesBool(opts, AxesHasColormapData, [](const AxesSceneView& a) noexcept { return a.colorbarVisible; })
            : AggregateAxesBool(opts, [](const AxesSceneView&) noexcept { return true; }, [](const AxesSceneView& a) noexcept { return a.colorbarVisible; });
        bool cbVis = cbTb.value;
        if (menu.Checkbox("Colorbar", cbVis, {.keepOpen = true}).changed) {
            FigureStylePatch p;
            p.op = FigurePatchOp::SetColorbarVisible;
            p.boolParam = cbTb.mixed ? true : cbVis;
            EmitPatch(cb, p);
        }
        const AxesSceneView* cbRefAx = ResolveColormapReferenceAxes(opts);
        const bool cbLocEnabled = UseMultiSubplotScope(opts) ? (cbTb.value || cbTb.mixed) : (cbRefAx != nullptr && cbRefAx->colorbarVisible);
        if (auto cbLoc = menu.SubMenu("Colorbar Location", {.disabled = !cbLocEnabled})) {
            static constexpr keel::StringRef kCbIds[] = {
                "eastoutside", "westoutside", "northoutside", "southoutside"
            };
            static constexpr keel::StringRef kCbLabels[] = {
                "East Outside", "West Outside", "North Outside", "South Outside"
            };
            for (keel::usize i = 0u; i < 4u; ++i) {
                const bool cur = (cbRefAx != nullptr) && cbRefAx->colorbarLocation.equals_ignore_ascii_case(kCbIds[i]);
                if (cbLoc.Item(kCbLabels[i], {.checked = cur, .hasCheck = true, .isRadio = true})) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetColorbarLocation;
                    p.strParam = keel::String::from(kCbIds[i]);
                    EmitPatch(cb, p);
                }
            }
        }
    }
}

void RenderThemePopover(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    const FigureSceneView* fig = opts.scene ? &*opts.scene : nullptr;
    const bool hasFig = opts.hasActiveFigure && (fig != nullptr);
    const FigureCanvasTheme curCanvas = hasFig ? fig->canvasTheme : FigureCanvasTheme::Default;
    const SeriesPalette curPal = hasFig ? fig->seriesPalette : SeriesPalette::Classic;
    const bool ideIsDark = ui.GetTheme().palette.background.IsDarkSurface();
    const bool curDarkSurface = hasFig && IsDarkFigureSurface(ResolveEffectiveFigureBg(*fig, ideIsDark));

    if (auto pop = PopoverButton(ui, ButtonOptions{
        .text = "Theme",
        .trailingIcon = Icon::ChevronDown(),
        .tooltip = "Configure figure canvas background and line color palette",
        .disabled = !hasFig,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    }, PopoverOptions{
        .placement = PopoverPlacement::BottomStart,
        .offset = 4.0f,
    })) {
        if (auto card = Card(ui, {
            .gap = 8.0f,
            .padding = Padding::All(12.0f),
            .width = AxisSize::Fixed(268.0f),
            .surface = SurfaceRole::Popup,
        })) {
            if (Button(ui, {
                .text = "Default",
                .align = Alignment::Start,
                .size = UiSize::Sm,
                .width = SizeMode::Stretch,
                .style = ButtonStyle::Ghost,
            })) {
                EmitResetCategory(cb, StyleResetCategory::Theme);
            }

            Separator(ui, {.orientation = Orientation::Horizontal});
            SectionCaption(ui, "CANVAS");

            auto canvasChoice = [&](keel::StringRef lbl, FigureCanvasTheme mode, Color swatchFill) {
                const bool active = (curCanvas == mode);
                if (auto r = Row(ui, {.gap = 8.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                    const Response swRes = CanvasWidget(
                        ui,
                        {
                            .intrinsicSize = {18.0f, 14.0f},
                            .cursor = CursorType::Pointer,
                            .contentHash = keel::hash_args(swatchFill.r, swatchFill.g, swatchFill.b),
                            .width = AxisSize::Fixed(18.0f),
                            .height = AxisSize::Fixed(14.0f),
                        },
                        [swatchFill](ICanvas& c, Rect b, const Response&, const UiTheme& th) {
                            c.DrawRoundRect(b, 2.0f, swatchFill, th.palette.borderSubtle, 1.0f);
                        });
                    const bool btnClicked = Button(ui, {
                        .text = lbl,
                        .align = Alignment::Start,
                        .active = active,
                        .trailingIcon = active ? Icon::Check() : Icon{},
                        .size = UiSize::Sm,
                        .width = SizeMode::Stretch,
                        .style = active ? ButtonStyle::Soft : ButtonStyle::Ghost,
                        .variant = active ? UiVariant::Primary : UiVariant::Default,
                    }).clicked;
                    if (swRes.clicked || btnClicked) {
                        FigureStylePatch p;
                        p.op = FigurePatchOp::SetCanvasTheme;
                        p.u8Param = keel::to_underlying(mode);
                        p.ideIsDark = ideIsDark;
                        EmitPatch(cb, p);
                    }
                }
            };

            canvasChoice("Paper Light", FigureCanvasTheme::PaperLight, Color(255u, 255u, 255u, 255u));
            canvasChoice("Dark Canvas", FigureCanvasTheme::DarkCanvas, Color(20u, 24u, 32u, 255u));
            canvasChoice("Follow IDE", FigureCanvasTheme::FollowIde, ideIsDark ? Color(20u, 24u, 32u, 255u) : Color(255u, 255u, 255u, 255u));

            Separator(ui, {.orientation = Orientation::Horizontal});
            SectionCaption(ui, "LINE PALETTE");

            static constexpr SeriesPalette kPalettes[5] = {
                SeriesPalette::Classic,
                SeriesPalette::Modern,
                SeriesPalette::OkabeIto,
                SeriesPalette::HighContrast,
                SeriesPalette::Monochrome,
            };
            for (keel::usize i = 0u; i < 5u; ++i) {
                const SeriesPalette pal = kPalettes[i];
                const bool active = hasFig && fig->hasCustomSeriesPalette && (curPal == pal);
                const keel::ArrayRef<Color> cols = SeriesPaletteColors(pal, curDarkSurface);
                if (auto r = Row(ui, {.gap = 8.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                    const Response dotsRes = CanvasWidget(
                        ui,
                        {
                            .intrinsicSize = {92.0f, 16.0f},
                            .cursor = CursorType::Pointer,
                            .contentHash = keel::hash_args(keel::to_underlying(pal), curDarkSurface ? 1 : 0),
                            .width = AxisSize::Fixed(92.0f),
                            .height = AxisSize::Fixed(16.0f),
                        },
                        [cols](ICanvas& c, Rect b, const Response&, const UiTheme& th) {
                            DrawSeriesPaletteDots(c, b, cols, th);
                        });
                    const bool btnClicked = Button(ui, {
                        .text = SeriesPaletteLabel(pal),
                        .align = Alignment::Start,
                        .active = active,
                        .trailingIcon = active ? Icon::Check() : Icon{},
                        .size = UiSize::Sm,
                        .width = SizeMode::Stretch,
                        .style = active ? ButtonStyle::Soft : ButtonStyle::Ghost,
                        .variant = active ? UiVariant::Primary : UiVariant::Default,
                    }).clicked;
                    if (dotsRes.clicked || btnClicked) {
                        FigureStylePatch p;
                        p.op = FigurePatchOp::SetSeriesPalette;
                        p.u8Param = keel::to_underlying(pal);
                        EmitPatch(cb, p);
                    }
                }
            }
        }
    }
}

void RenderColormapPopover(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    const AxesSceneView* ax = ResolveColormapReferenceAxes(opts);
    const bool hasAxes = (ax != nullptr);
    const keel::StringRef curName = (hasAxes && !ax->colormapName.empty()) ? ax->colormapName : keel::StringRef("parula");
    const bool curRev = hasAxes && ax->colormapReversed;

    if (auto pop = PopoverButton(ui, ButtonOptions{
        .text = "Colormap",
        .icon = Icon::Heatmap(),
        .trailingIcon = Icon::ChevronDown(),
        .tooltip = "Select data colormap, invert scale, and adjust color limits",
        .disabled = !hasAxes,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    }, PopoverOptions{
        .placement = PopoverPlacement::BottomStart,
        .offset = 4.0f,
    })) {
        if (auto card = Card(ui, {
            .gap = 8.0f,
            .padding = Padding::All(12.0f),
            .width = AxisSize::Fixed(288.0f),
            .surface = SurfaceRole::Popup,
        })) {
            if (auto top = Row(ui, {.gap = 8.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                if (Button(ui, {
                    .text = "Default",
                    .size = UiSize::Sm,
                    .style = ButtonStyle::Ghost,
                })) {
                    EmitResetCategory(cb, StyleResetCategory::Colormap);
                }
                Spacer(ui, 1.0f);
                bool inv = curRev;
                if (Checkbox(ui, "Invert", inv, {.size = UiSize::Md}).changed) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetColormapReversed;
                    p.boolParam = inv;
                    EmitPatch(cb, p);
                }
            }

            Separator(ui, {.orientation = Orientation::Horizontal});
            SectionCaption(ui, "COLOR LIMITS");
            if (auto limRow = Row(ui, {.gap = 6.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                if (PillToggle(ui, "Auto", ax->climAuto)) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::SetCLimAuto;
                    EmitPatch(cb, p);
                }
                if (PillToggle(ui, "Fit Data", !ax->climAuto)) {
                    FigureStylePatch p;
                    p.op = FigurePatchOp::FitCLim;
                    EmitPatch(cb, p);
                }
                Spacer(ui, 1.0f);
                Text(
                    ui,
                    ui.Format("[{} .. {}]", TickEngine::FormatValueCompact(ax->cLo), TickEngine::FormatValueCompact(ax->cHi)),
                    {.role = TextRole::LabelSmall, .variant = UiVariant::Muted}
                );
            }

            Separator(ui, {.orientation = Orientation::Horizontal});

            if (auto scroll = ScrollArea(ui, {
                .gap = 3.0f,
                .width = SizeMode::Stretch,
                .height = AxisSize::Fixed(280.0f),
                .size = UiSize::Sm,
            })) {
                const keel::ArrayRef<ColormapDescriptor> cmaps = ListBuiltinColormaps();
                bool matchesBuiltin = false;
                if (hasAxes && (ax->colormapLut.empty() || ax->colormapLut.size() == 256u)) {
                    for (keel::usize i = 0u; i < cmaps.size(); ++i) {
                        if (curName.equals_ignore_ascii_case(cmaps[i].id)) {
                            matchesBuiltin = true;
                            break;
                        }
                    }
                }
                const bool isCustomActive = hasAxes && !matchesBuiltin && !ax->colormapLut.empty();
                if (isCustomActive) {
                    SectionCaption(ui, "ACTIVE CUSTOM LUT");
                    const keel::ArrayRef<Color> customLut = ax->colormapLut;
                    keel::u64 lutDigest = customLut.size();
                    for (keel::usize ci = 0u; ci < customLut.size(); ++ci) {
                        lutDigest = (lutDigest * 1315423911ULL) ^
                                    (keel::as<keel::u64>(customLut[ci].r) |
                                     (keel::as<keel::u64>(customLut[ci].g) << 8u) |
                                     (keel::as<keel::u64>(customLut[ci].b) << 16u));
                    }
                    if (auto row = Row(ui, {.gap = 8.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                        keel::discard(CanvasWidget(
                            ui,
                            {
                                .intrinsicSize = {100.0f, 16.0f},
                                .contentHash = lutDigest,
                                .width = AxisSize::Fixed(100.0f),
                                .height = AxisSize::Fixed(16.0f),
                            },
                            [customLut](ICanvas& c, Rect b, const Response&, const UiTheme& th) {
                                // `ax->colormapLut` from `SceneFinalizer` already reflects `colormapReversed`.
                                DrawColormapPreviewBar(c, b, customLut, false, th);
                            }));
                        keel::discard(Button(ui, {
                            .text = ui.Format("Custom ({} colors)", customLut.size()),
                            .align = Alignment::Start,
                            .active = true,
                            .trailingIcon = Icon::Check(),
                            .size = UiSize::Sm,
                            .width = SizeMode::Stretch,
                            .style = ButtonStyle::Soft,
                            .variant = UiVariant::Primary,
                        }));
                    }
                }
                auto emitCategory = [&](ColormapCategory cat, keel::StringRef heading) {
                    SectionCaption(ui, heading);
                    for (keel::usize i = 0u; i < cmaps.size(); ++i) {
                        if (cmaps[i].category != cat) continue;
                        const bool active = !isCustomActive && curName.equals_ignore_ascii_case(cmaps[i].id);
                        const keel::ArrayRef<Color> lut = ResolveNamedColormapLut(cmaps[i].id);
                        if (auto row = Row(ui, {.gap = 8.0f, .align = Alignment::Center, .width = SizeMode::Stretch})) {
                            const Response barRes = CanvasWidget(
                                ui,
                                {
                                    .intrinsicSize = {100.0f, 16.0f},
                                    .cursor = CursorType::Pointer,
                                    .contentHash = keel::hash_args(cmaps[i].id, curRev ? 1 : 0),
                                    .width = AxisSize::Fixed(100.0f),
                                    .height = AxisSize::Fixed(16.0f),
                                },
                                [lut, curRev](ICanvas& c, Rect b, const Response&, const UiTheme& th) {
                                    DrawColormapPreviewBar(c, b, lut, curRev, th);
                                });
                            const bool btnClicked = Button(ui, {
                                .text = cmaps[i].label,
                                .align = Alignment::Start,
                                .active = active,
                                .trailingIcon = active ? Icon::Check() : Icon{},
                                .size = UiSize::Sm,
                                .width = SizeMode::Stretch,
                                .style = active ? ButtonStyle::Soft : ButtonStyle::Ghost,
                                .variant = active ? UiVariant::Primary : UiVariant::Default,
                            }).clicked;
                            if (barRes.clicked || btnClicked) {
                                FigureStylePatch p;
                                p.op = FigurePatchOp::SetColormap;
                                p.strParam = keel::String::from(cmaps[i].id);
                                EmitPatch(cb, p);
                            }
                        }
                    }
                };
                emitCategory(ColormapCategory::Perceptual, "PERCEPTUAL");
                emitCategory(ColormapCategory::Sequential, "SEQUENTIAL");
                emitCategory(ColormapCategory::DivergingCyclic, "DIVERGING & CYCLIC");
            }
        }
    }
}

void RenderExportMenu(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    if (auto expMenu = MenuButton(ui, {
        .text = "Export",
        .icon = Icon::Download(),
        .disabled = !opts.hasActiveFigure,
        .size = UiSize::Sm,
        .style = ButtonStyle::Ghost,
    }, {.minWidth = 224.0f, .size = UiSize::Md})) {
        if (expMenu.Item("Export PNG Image (.png)...")) {
            if (cb.onExport) cb.onExport(ExportFormat::Png);
        }
        if (expMenu.Item("Export Vector SVG (.svg)...")) {
            if (cb.onExport) cb.onExport(ExportFormat::Svg);
        }
        if (opts.showVectorPrintExport) {
            if (expMenu.Item("Export PDF Document (.pdf)...")) {
                if (cb.onExport) cb.onExport(ExportFormat::Pdf);
            }
            if (expMenu.Item("Export PostScript (.eps)...")) {
                if (cb.onExport) cb.onExport(ExportFormat::Eps);
            }
        }
        expMenu.Separator();
        expMenu.Section("BACKGROUND");
        ExportBackgroundMode mode = opts.exportBgMode;
        if (expMenu.Radio("As Shown", mode, ExportBackgroundMode::AsShown, {.keepOpen = true}).changed) {
            if (cb.onSetExportBgMode) cb.onSetExportBgMode(mode);
        }
        if (expMenu.Radio("Paper White", mode, ExportBackgroundMode::PaperWhite, {.keepOpen = true}).changed) {
            if (cb.onSetExportBgMode) cb.onSetExportBgMode(mode);
        }
    }
}

} // namespace

void FigureToolbar::Render(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    if (auto tb = Toolbar(ui, {
        .style = ToolbarStyle::Header,
        .overflow = ToolbarOverflow::Scroll,
        .gap = 4.0f,
        .padding = Padding::Symmetric(8.0f, 0.0f),
        .border = opts.border,
        .size = UiSize::Sm,
    })) {
        const bool hasAxes = opts.activeAxes.has_value();
        const bool show3D = opts.anyAxes3D || (hasAxes && (opts.activeAxes->is3D || opts.activeAxes->has3DContent));

        RenderToolGroup(ui, opts, cb, show3D);

        tb.Separator();

        if (Button(ui, {
            .text = "Reset",
            .tooltip = opts.isMultiSubplotOverview
                ? "Reset all subplots to script defaults (Home / R)"
                : "Reset view and style overrides to script defaults (Home / R)",
            .disabled = !hasAxes,
            .size = UiSize::Sm,
            .style = ButtonStyle::Ghost,
        })) {
            if (cb.onApplyStylePatch) {
                EmitResetCategory(cb, StyleResetCategory::All);
            } else if (cb.onRestoreView) {
                cb.onRestoreView();
            }
        }

        RenderFitMenu(ui, opts, cb);
        if (show3D) {
            RenderView3DMenu(ui, opts, cb);
        }
        RenderAxesPopover(ui, opts, cb);
        RenderGridPopover(ui, opts, cb);
        RenderDecorationMenu(ui, opts, cb);
        RenderThemePopover(ui, opts, cb);
        RenderColormapPopover(ui, opts, cb);

        tb.Separator();

        RenderExportMenu(ui, opts, cb);

        tb.Spacer();

        if (opts.showClearButton) {
            if (Button(ui, {
                .icon = Icon::Trash(),
                .square = true,
                .tooltip = "Clear Figure",
                .disabled = !opts.hasActiveFigure,
                .size = UiSize::Sm,
                .style = ButtonStyle::Ghost,
            })) {
                if (cb.onClearFigure) cb.onClearFigure();
            }
        }

        if (opts.showPopoutButton) {
            if (Button(ui, {
                .icon = Icon::ExternalLink(),
                .square = true,
                .tooltip = "Open Figure in separate window",
                .disabled = !opts.hostConnected,
                .size = UiSize::Sm,
                .style = ButtonStyle::Ghost,
            })) {
                if (cb.onPopout) cb.onPopout();
            }
        }

        if (opts.showNewFigureButton) {
            if (Button(ui, {
                .icon = Icon::Plus(),
                .square = true,
                .tooltip = "New Figure",
                .disabled = !opts.hostConnected,
                .size = UiSize::Sm,
                .style = ButtonStyle::Ghost,
            })) {
                if (cb.onNewFigure) cb.onNewFigure();
            }
        }
    }
}

} // namespace guikit::plot

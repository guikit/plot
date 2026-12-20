#include "guikit/plot/figure_toolbar.hpp"

#include "guikit/actions/button.hpp"
#include "guikit/actions/menu_button.hpp"
#include "guikit/plot/colormaps.hpp"
#include "guikit/surfaces/toolbar.hpp"

namespace guikit::plot {

void FigureToolbar::Render(
    Context& ui,
    const FigureToolbarOptions& opts,
    const FigureToolbarCallbacks& cb
) {
    if (auto tb = Toolbar(ui, {
        .style = ToolbarStyle::Header,
        .overflow = ToolbarOverflow::Clip,
        .gap = 6.0f,
        .padding = Padding::Symmetric(10.0f, 0.0f),
        .border = opts.border,
        .size = UiSize::Sm
    })) {
        const bool hasAxes = (opts.activeAxes != nullptr);
        auto toolBtn = [&](keel::StringRef label, Icon ic, PlotTool tool, keel::StringRef tip) {
            const bool active = hasAxes && (opts.activeTool == tool);
            if (Button(ui, {
                .text = label,
                .icon = ic,
                .tooltip = tip,
                .disabled = !hasAxes,
                .size = UiSize::Xs,
                .style = active ? ButtonStyle::Soft : ButtonStyle::Ghost,
                .variant = active ? UiVariant::Primary : UiVariant::Default
            })) {
                if (cb.onSelectTool) cb.onSelectTool(tool);
            }
        };

        toolBtn("Pan", Icon{}, PlotTool::Pan, "Drag to pan axes (Mouse wheel zooms)");
        toolBtn("Box Zoom", Icon::Search(), PlotTool::BoxZoom, "Drag rectangle to zoom into region");
        toolBtn("Data Tip", Icon::Target(), PlotTool::DataCursor, "Inspect exact sample coordinates (Click to pin, Shift+Click for multiple)");
        toolBtn("3D Orbit", Icon::Refresh(), PlotTool::Orbit3D, "Drag to rotate 3D azimuth & elevation");

        if (Button(ui, {
            .icon = Icon::Plus(),
            .square = true,
            .tooltip = "Zoom In",
            .disabled = !hasAxes,
            .size = UiSize::Xs,
            .style = ButtonStyle::Ghost
        })) {
            if (cb.onStepZoom) cb.onStepZoom(0.75);
        }

        if (Button(ui, {
            .icon = Icon::Minus(),
            .square = true,
            .tooltip = "Zoom Out",
            .disabled = !hasAxes,
            .size = UiSize::Xs,
            .style = ButtonStyle::Ghost
        })) {
            if (cb.onStepZoom) cb.onStepZoom(1.3333333);
        }

        if (Button(ui, {
            .icon = Icon::ChevronLeft(),
            .square = true,
            .tooltip = "Previous Zoom View",
            .disabled = !opts.canBack,
            .size = UiSize::Xs,
            .style = ButtonStyle::Ghost
        })) {
            if (cb.onHistoryBack) cb.onHistoryBack();
        }

        if (Button(ui, {
            .icon = Icon::ChevronRight(),
            .square = true,
            .tooltip = "Next Zoom View",
            .disabled = !opts.canForward,
            .size = UiSize::Xs,
            .style = ButtonStyle::Ghost
        })) {
            if (cb.onHistoryForward) cb.onHistoryForward();
        }

        if (Button(ui, {
            .text = "Home",
            .tooltip = opts.isMultiSubplotOverview
                ? "Restore Auto Limits & Default View (Home / R)"
                : "Restore Auto Limits & Default View (Double-click plot or Home / R)",
            .disabled = !hasAxes,
            .size = UiSize::Xs,
            .style = ButtonStyle::Ghost
        })) {
            if (cb.onRestoreView) cb.onRestoreView();
        }

        tb.Separator();

        const bool gridOn = hasAxes && (opts.activeAxes->xGrid || opts.activeAxes->yGrid || opts.activeAxes->zGrid);
        const bool minorOn = hasAxes && opts.activeAxes->gridMinor;
        const bool legOn = hasAxes && opts.activeAxes->legendVisible;
        const bool cbOn = hasAxes && opts.activeAxes->colorbarVisible;

        if (Button(ui, {
            .text = "Grid",
            .tooltip = "Toggle Major Grid",
            .disabled = !hasAxes,
            .size = UiSize::Xs,
            .style = gridOn ? ButtonStyle::Soft : ButtonStyle::Ghost,
            .variant = gridOn ? UiVariant::Primary : UiVariant::Default
        })) {
            if (cb.onSetGrid) cb.onSetGrid(!gridOn, !gridOn ? minorOn : false);
        }

        if (Button(ui, {
            .text = "Minor",
            .tooltip = "Toggle Minor Grid",
            .disabled = !hasAxes,
            .size = UiSize::Xs,
            .style = minorOn ? ButtonStyle::Soft : ButtonStyle::Ghost,
            .variant = minorOn ? UiVariant::Primary : UiVariant::Default
        })) {
            if (cb.onSetGrid) cb.onSetGrid(minorOn ? gridOn : true, !minorOn);
        }

        if (Button(ui, {
            .text = "Legend",
            .tooltip = "Toggle Legend",
            .disabled = !hasAxes,
            .size = UiSize::Xs,
            .style = legOn ? ButtonStyle::Soft : ButtonStyle::Ghost,
            .variant = legOn ? UiVariant::Primary : UiVariant::Default
        })) {
            if (cb.onToggleLegend) cb.onToggleLegend();
        }

        if (Button(ui, {
            .icon = Icon::Heatmap(),
            .square = true,
            .tooltip = "Toggle Colorbar",
            .disabled = !hasAxes,
            .size = UiSize::Xs,
            .style = cbOn ? ButtonStyle::Soft : ButtonStyle::Ghost,
            .variant = cbOn ? UiVariant::Primary : UiVariant::Default
        })) {
            if (cb.onToggleColorbar) cb.onToggleColorbar();
        }

        if (auto cmapMenu = MenuButton(ui, {
            .text = "Colormap",
            .disabled = !hasAxes,
            .size = UiSize::Xs,
            .style = ButtonStyle::Ghost
        })) {
            const auto names = ListBuiltinColormapNames();
            for (keel::usize i = 0u; i < names.size(); ++i) {
                if (cmapMenu.Item(names[i])) {
                    if (cb.onSelectColormap) cb.onSelectColormap(names[i]);
                }
            }
        }

        tb.Separator();

        if (opts.showClearButton) {
            if (Button(ui, {
                .icon = Icon::Trash(),
                .square = true,
                .tooltip = "Clear Figure",
                .disabled = !opts.hasActiveFigure,
                .size = UiSize::Xs,
                .style = ButtonStyle::Ghost
            })) {
                if (cb.onClearFigure) cb.onClearFigure();
            }
        }

        if (auto expMenu = MenuButton(ui, {
            .text = "Export",
            .icon = Icon::Download(),
            .disabled = !opts.hasActiveFigure,
            .size = UiSize::Xs,
            .style = ButtonStyle::Ghost
        })) {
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
        }

        tb.Spacer();

        if (opts.isSubplotFocused) {
            if (Button(ui, {
                .text = "All Subplots",
                .icon = Icon::Collapse(),
                .tooltip = "Show all subplots in figure",
                .size = UiSize::Xs,
                .style = ButtonStyle::Soft,
                .variant = UiVariant::Primary
            })) {
                if (cb.onShowAllSubplots) cb.onShowAllSubplots();
            }
        }

        if (opts.showPopoutButton) {
            if (Button(ui, {
                .icon = Icon::ExternalLink(),
                .square = true,
                .tooltip = "Open Figure in separate window",
                .disabled = !opts.hostConnected,
                .size = UiSize::Xs,
                .style = ButtonStyle::Ghost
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
                .style = ButtonStyle::Ghost
            })) {
                if (cb.onNewFigure) cb.onNewFigure();
            }
        }
    }
}

} // namespace guikit::plot

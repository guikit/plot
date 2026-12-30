#pragma once

#include "guikit/core/geometry.hpp"
#include "guikit/graphics/color.hpp"
#include "guikit/plot/colormaps.hpp"
#include "keel/array.h"
#include "keel/atomic.h"
#include "keel/core.h"
#include "keel/hash.h"
#include "keel/math.h"
#include "keel/memory.h"
#include "keel/ref.h"
#include "keel/string.h"

namespace guikit::plot {

/// Supported scientific chart primitives across 2D Cartesian, Statistical, Matrix/Contour, Polar, and 3D axes.
enum class ChartKind : keel::u8 {
    Line = 0u,
    Stairs = 1u,
    Stem = 2u,
    Area = 3u,
    ErrorBar = 4u,
    Scatter = 5u,
    Bar = 6u,
    Histogram = 7u,
    Histogram2 = 8u,
    BoxChart = 9u,
    Patch = 10u,
    Rectangle = 11u,
    Quiver = 12u,
    Surface = 13u,
    Contour = 14u,
    ImageIndexed = 15u,
    ImageRgb = 16u,
    Heatmap = 17u,
    Text = 18u,
    ConstantLine = 19u,
};

/// Stroke dash pattern for lines, borders, and legend swatches.
enum class LineStyle : keel::u8 {
    Solid = 0u,
    Dashed = 1u,
    Dotted = 2u,
    DashDot = 3u,
    None = 4u,
};

/// Color binding policy for series faces, edges, and markers.
enum class ColorMode : keel::u8 {
    Fixed = 0u,
    None = 1u,
    Flat = 2u,
    Interp = 3u,
    Auto = 4u,
};

/// Interactive navigation / inspection tool selected on the Figure toolbar.
enum class PlotTool : keel::u8 {
    Pan = 0u,
    BoxZoom = 1u,
    ZoomIn = 2u,
    ZoomOut = 3u,
    DataCursor = 4u,
    Orbit3D = 5u,
};

/// Supported figure export formats.
enum class ExportFormat : keel::u8 {
    Png = 0u,
    Svg = 1u,
    Pdf = 2u,
    Eps = 3u,
};

/// Background policy when exporting figures.
enum class ExportBackgroundMode : keel::u8 {
    AsShown = 0u,
    PaperWhite = 1u,
};

/// Canvas surface theme override for a figure.
enum class FigureCanvasTheme : keel::u8 {
    Default = 0u,
    PaperLight = 1u,
    DarkCanvas = 2u,
    FollowIde = 3u,
};

/// Aspect ratio preset for Cartesian / Heatmap axes.
enum class AxesAspectPreset : keel::u8 {
    Auto = 0u,
    Equal = 1u,
    Square = 2u,
    Tight = 3u,
    Image = 4u,
};

/// Grid contrast intensity presets mapped onto `gridAlpha`.
enum class GridContrastPreset : keel::u8 {
    Subtle = 0u,
    Normal = 1u,
    Strong = 2u,
};

/// Target category for non-destructive baseline reset (`Default` / `Reset`).
enum class StyleResetCategory : keel::u8 {
    All = 0u,
    Fit = 1u,
    View = 2u,
    Axes = 3u,
    Grid = 4u,
    Decoration = 5u,
    Theme = 6u,
    Colormap = 7u,
};

/// Non-destructive decoration label visibility slots.
enum class PlotLabelSlot : keel::u8 {
    SuperTitle = 0u,
    Title = 1u,
    XLabel = 2u,
    YLabel = 3u,
    Y2Label = 4u,
    ZLabel = 5u,
};

/// Axis bitmask flags for `FigureStylePatch::axisMask`.
inline constexpr keel::u8 kAxisMaskX     = 1u << 0;
inline constexpr keel::u8 kAxisMaskY     = 1u << 1;
inline constexpr keel::u8 kAxisMaskY2    = 1u << 2;
inline constexpr keel::u8 kAxisMaskZ     = 1u << 3;
inline constexpr keel::u8 kAxisMaskR     = 1u << 4;
inline constexpr keel::u8 kAxisMaskTheta = 1u << 5;
inline constexpr keel::u8 kAxisMaskAll   = 0x3Fu;

/// Sentinel target axes ID meaning "apply to all compatible axes in the figure".
inline constexpr keel::i32 kAllAxesScope = -1;

/// Declarative figure / axes configuration patch routed through `IFigureHost::ApplyStylePatch`.
enum class FigurePatchOp : keel::u8 {
    ResetCategory = 0u,
    FitAxes = 1u,
    SetView3D = 2u,
    SetAxesVisible = 3u,
    SetBoxOn = 4u,
    SetAxisReverse = 5u,
    SetAxisLog = 6u,
    SetAspectPreset = 7u,
    SetPolarClockwise = 8u,
    SetPolarZeroLoc = 9u,
    SetGridMajor = 10u,
    SetGridMinor = 11u,
    SetGridStyle = 12u,
    SetGridAlpha = 13u,
    SetLabelVisible = 14u,
    SetLegendVisible = 15u,
    SetLegendBox = 16u,
    SetLegendLocation = 17u,
    SetColorbarVisible = 18u,
    SetColorbarLocation = 19u,
    SetCellLabelsVisible = 20u,
    SetCanvasTheme = 21u,
    SetSeriesPalette = 22u,
    SetColormap = 23u,
    SetColormapReversed = 24u,
    SetCLimAuto = 25u,
    FitCLim = 26u,
};

/// Compact owning patch payload dispatched from `FigureToolbar` / `FigureCanvas` to `IFigureHost`.
struct FigureStylePatch {
    FigurePatchOp op = FigurePatchOp::ResetCategory;
    keel::u8 axisMask = kAxisMaskAll;
    keel::u8 u8Param = 0u;
    bool boolParam = false;
    bool ideIsDark = false;
    keel::f64 f64A = 0.0;
    keel::f64 f64B = 0.0;
    keel::String strParam{};

    [[nodiscard]] FigureStylePatch clone(keel::Allocator* alloc = nullptr) const {
        FigureStylePatch out;
        out.op = op;
        out.axisMask = axisMask;
        out.u8Param = u8Param;
        out.boolParam = boolParam;
        out.ideIsDark = ideIsDark;
        out.f64A = f64A;
        out.f64B = f64B;
        out.strParam = strParam.clone(alloc);
        return out;
    }
};

/// Aspect ratio presets for thumbnail cards inside `FiguresGallery`.
enum class PreviewAspect : keel::u8 {
    Widescreen16x9 = 0u,
    Standard4x3 = 1u,
    Square1x1 = 2u,
};

/// Hierarchical navigation level inside `FiguresExplorer`.
enum class FigureNavLevel : keel::u8 {
    Overview = 0u,
    SingleFigure = 1u,
    SingleSubplot = 2u,
};

/// Non-owning statistical summary of a single box-and-whisker group.
struct BoxSummaryView {
    keel::f64 xPos = 1.0;
    keel::f64 boxWidth = 0.5;
    keel::f64 q1 = 0.0;
    keel::f64 median = 0.0;
    keel::f64 q3 = 0.0;
    keel::f64 whiskerLo = 0.0;
    keel::f64 whiskerHi = 0.0;
    keel::ArrayRef<keel::f64> outliers{};
};

/// Non-owning view of a single plotted series inside an axes scene.
struct SeriesSceneView {
    keel::i32 nodeId = -1;
    keel::i32 seriesIndex = -1;
    ChartKind kind = ChartKind::Line;
    bool visible = true;
    bool handleVisible = true;
    bool rightYAxis = false;
    bool is3D = false;
    bool isPreDecimated = false;
    bool contourFilled = false;
    bool contourAtZMin = false;
    bool barStacked = false;
    bool barHorizontal = false;
    bool quiverAutoscale = true;
    bool fontBold = false;
    bool fontItalic = false;
    bool fontMonospace = false;
    bool textClip = false;
    bool textBox = false;
    keel::u8 halign = 0u;
    keel::u8 valign = 2u;
    keel::u8 cdataCols = 0u;
    keel::u64 rawPointCount = 0u;
    keel::u32 gridRows = 0u;
    keel::u32 gridCols = 0u;
    keel::u32 imageRows = 0u;
    keel::u32 imageCols = 0u;

    keel::StringRef label{};
    keel::StringRef marker{};

    keel::ArrayRef<keel::f64> x{};
    keel::ArrayRef<keel::f64> y{};
    keel::ArrayRef<keel::f64> z{};
    keel::ArrayRef<keel::f64> aux1{};
    keel::ArrayRef<keel::f64> aux2{};
    keel::ArrayRef<keel::f64> sizes{};
    keel::ArrayRef<keel::f64> cdata{};
    keel::ArrayRef<keel::u8> imagePixels{};
    keel::ArrayRef<BoxSummaryView> boxes{};

    Color color{0u, 114u, 189u, 255u};
    Color faceColor{0u, 114u, 189u, 255u};
    Color edgeColor{38u, 38u, 38u, 255u};
    Color markerFaceColor{0u, 114u, 189u, 255u};
    Color markerEdgeColor{0u, 114u, 189u, 255u};
    ColorMode faceMode = ColorMode::Fixed;
    ColorMode edgeMode = ColorMode::Fixed;
    ColorMode markerFaceMode = ColorMode::None;
    ColorMode markerEdgeMode = ColorMode::Auto;
    LineStyle lineStyle = LineStyle::Solid;
    keel::f32 lineWidth = 1.0f;
    keel::f32 markerSize = 6.0f;
    keel::f32 faceAlpha = 1.0f;
    keel::f64 barWidth = 0.8;
    keel::f64 baseValue = 0.0;
    keel::f64 quiverScale = 0.9;
    keel::f64 cMin = 0.0;
    keel::f64 cMax = 1.0;
    keel::f32 fontSize = 10.0f;
    keel::f32 textRotation = 0.0f;
    keel::f32 textMargin = 3.0f;
    bool faceLightingNone = false;
    bool faceLightingGouraud = false;
    keel::f32 ambientStrength = 0.3f;
    keel::f32 diffuseStrength = 0.6f;
    keel::f32 specularStrength = 0.9f;
    keel::f32 specularExponent = 10.0f;
};

/// Non-owning view of a 3D directional or point light inside an axes scene.
struct Light3DView {
    keel::f64 dir[3] = {0.0, 0.0, 1.0};
    keel::f64 color[3] = {1.0, 1.0, 1.0};
    bool infinite = true;
};

/// Non-owning view of a single legend row.
struct LegendEntryView {
    keel::i32 seriesNodeId = -1;
    bool seriesVisible = true;
    bool isPatch = false;
    Color color{0u, 114u, 189u, 255u};
    Color faceColor{0u, 114u, 189u, 255u};
    ColorMode faceMode = ColorMode::Fixed;
    LineStyle lineStyle = LineStyle::Solid;
    keel::f32 lineWidth = 1.0f;
    keel::StringRef marker{};
    keel::StringRef label{};
};

/// Non-owning view of a single axes (2D Cartesian, Heatmap, Polar, or 3D) inside a figure scene.
struct AxesSceneView {
    keel::i32 nodeId = -1;
    bool isHeatmap = false;
    bool polar = false;
    bool is3D = false;
    bool has3DContent = false;
    bool visible = true;
    bool boxOn = true;
    bool xGrid = false;
    bool yGrid = false;
    bool zGrid = false;
    bool gridMinor = false;
    bool xMinorGrid = false;
    bool yMinorGrid = false;
    bool zMinorGrid = false;
    LineStyle gridLineStyle = LineStyle::Solid;
    LineStyle minorGridLineStyle = LineStyle::Dotted;
    keel::f32 gridAlpha = 0.15f;
    AxesAspectPreset aspectPreset = AxesAspectPreset::Auto;
    bool tightLimits = false;
    bool titleVisible = true;
    bool xLabelVisible = true;
    bool yLabelVisible = true;
    bool y2LabelVisible = true;
    bool zLabelVisible = true;
    bool colormapReversed = false;
    bool climAuto = true;
    bool xLog = false;
    bool yLog = false;
    bool y2Log = false;
    bool zLog = false;
    bool xReverse = false;
    bool yReverse = false;
    bool zReverse = false;
    bool yyEnabled = false;
    bool hasYLeftColor = false;
    bool hasYRightColor = false;
    bool hasDataAspect = false;
    bool hasPba = false;
    bool thetaClockwise = false;
    bool colorbarVisible = false;
    bool legendVisible = false;
    bool legendBoxOn = true;
    bool fontBold = false;
    bool fontItalic = false;
    bool fontMonospace = false;
    bool cellLabelVisible = true;
    bool linkX = false;
    bool linkY = false;
    keel::i32 linkGroupId = -1;

    bool hasExplicitXLim = false;
    bool hasExplicitYLim = false;
    bool hasExplicitY2Lim = false;
    bool hasExplicitZLim = false;
    bool hasExplicitRLim = false;
    bool hasExplicitCLim = false;

    keel::f64 posLeft = 0.13;
    keel::f64 posBottom = 0.11;
    keel::f64 posWidth = 0.775;
    keel::f64 posHeight = 0.815;
    bool posIsOuterSlot = false;

    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    keel::f64 zLo = 0.0;
    keel::f64 zHi = 1.0;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
    keel::f64 cLo = 0.0;
    keel::f64 cHi = 1.0;

    keel::f64 autoXLo = 0.0;
    keel::f64 autoXHi = 1.0;
    keel::f64 autoYLo = 0.0;
    keel::f64 autoYHi = 1.0;
    keel::f64 autoY2Lo = 0.0;
    keel::f64 autoY2Hi = 1.0;
    keel::f64 autoZLo = 0.0;
    keel::f64 autoZHi = 1.0;
    keel::f64 autoRLo = 0.0;
    keel::f64 autoRHi = 1.0;

    keel::f64 darX = 1.0;
    keel::f64 darY = 1.0;
    keel::f64 darZ = 1.0;
    keel::f64 pbaX = 1.0;
    keel::f64 pbaY = 1.0;
    keel::f64 pbaZ = 1.0;

    keel::f64 viewAz = 0.0;
    keel::f64 viewEl = 90.0;
    keel::f64 rAxisDeg = 80.0;
    bool hasExplicitCamera = false;
    bool clip3D = true;
    bool perspective = false;
    keel::f64 camPos[3] = {0.0, 0.0, 1.0};
    keel::f64 camTarget[3] = {0.0, 0.0, 0.0};
    keel::f64 camUp[3] = {0.0, 1.0, 0.0};
    keel::f64 camViewAngle = 6.6086;

    Color yLeftColor{38u, 38u, 38u, 255u};
    Color yRightColor{217u, 83u, 25u, 255u};

    keel::f32 fontSize = 10.0f;
    keel::f32 lineWidth = 0.75f;
    keel::f32 xTickRot = 0.0f;
    keel::f32 yTickRot = 0.0f;

    keel::StringRef title{};
    keel::StringRef subtitle{};
    keel::StringRef xLabel{};
    keel::StringRef yLabel{};
    keel::StringRef yLabel2{};
    keel::StringRef zLabel{};
    keel::StringRef thetaZeroLoc{};
    keel::StringRef colormapName{};
    keel::StringRef colorbarLocation{};
    keel::StringRef colorbarLabel{};
    keel::StringRef legendLocation{};

    keel::ArrayRef<keel::f64> xTicks{};
    keel::ArrayRef<keel::f64> yTicks{};
    keel::ArrayRef<keel::f64> zTicks{};
    keel::ArrayRef<keel::f64> rTicks{};
    keel::ArrayRef<keel::f64> thetaTicks{};
    keel::ArrayRef<keel::StringRef> xTickLabels{};
    keel::ArrayRef<keel::StringRef> yTickLabels{};
    keel::ArrayRef<keel::StringRef> zTickLabels{};
    keel::ArrayRef<keel::StringRef> thetaTickLabels{};

    keel::ArrayRef<Color> colormapLut{};
    keel::ArrayRef<Light3DView> lights{};
    keel::ArrayRef<LegendEntryView> legendEntries{};
    keel::ArrayRef<SeriesSceneView> series{};
};

/// Non-owning view of a normalized figure-space annotation overlay.
struct AnnotationSceneView {
    keel::i32 nodeId = -1;
    keel::StringRef shapeType{};
    keel::f64 x1 = 0.0;
    keel::f64 y1 = 0.0;
    keel::f64 x2 = 0.1;
    keel::f64 y2 = 0.1;
    keel::StringRef text{};
    Color color{38u, 38u, 38u, 255u};
    Color faceColor{255u, 255u, 255u, 255u};
    bool hasFaceColor = false;
    bool hasEdge = true;
    keel::u8 halign = 0u; // 0 = left, 1 = center, 2 = right
    keel::u8 valign = 1u; // 0 = top, 1 = middle, 2 = bottom
    keel::f32 fontSize = 10.0f;
    bool fontBold = false;
    bool fontItalic = false;
    bool fontMonospace = false;
};

/// Widget taxonomy for modern App Designer UI figures hosted inside `FiguresExplorer` / `FigureExporter`.
enum class UiWidgetKind : keel::u8 {
    GridLayout = 0u,
    Panel = 1u,
    TabGroup = 2u,
    Tab = 3u,
    ButtonGroup = 4u,
    Axes = 5u,
    Button = 6u,
    StateButton = 7u,
    Label = 8u,
    CheckBox = 9u,
    RadioButton = 10u,
    ToggleButton = 11u,
    EditFieldText = 12u,
    EditFieldNumeric = 13u,
    TextArea = 14u,
    DropDown = 15u,
    ListBox = 16u,
    Slider = 17u,
    RangeSlider = 18u,
    Spinner = 19u,
    Switch = 20u,
    ToggleSwitch = 21u,
    RockerSwitch = 22u,
    Lamp = 23u,
    Hyperlink = 24u,
    Html = 25u,
    Table = 26u,
    Tree = 27u,
    CheckBoxTree = 28u,
    TreeNode = 29u,
    Image = 30u,
    Menu = 31u,
    ContextMenu = 32u,
    Toolbar = 33u,
    PushTool = 34u,
    ToggleTool = 35u,
};

/// Track sizing mode for `UiGridLayout` rows and columns (fixed pixels, `'fit'`, `'Nx'` weight).
enum class UiTrackMode : keel::u8 {
    FixedPx = 0u,
    Fit = 1u,
    Weighted = 2u,
};

/// Single row or column track specification in a `UiGridLayout`.
struct UiTrackView {
    UiTrackMode mode = UiTrackMode::Weighted;
    keel::f32 value = 1.0f;
};

/// Interactive widget / dialog event kind dispatched via `IFigureHost::DispatchUiEvent`.
enum class UiEventKind : keel::u8 {
    ButtonPush = 0u,
    ToggleValue = 1u,
    SetScalar = 2u,
    ChangingScalar = 3u,
    SetRange = 4u,
    SetText = 5u,
    ChangingText = 6u,
    SelectIndex = 7u,
    SelectTab = 8u,
    SelectTreeNode = 9u,
    ToggleTreeNodeCheck = 10u,
    SetTreeNodeExpanded = 11u,
    EditTableCell = 12u,
    SelectTableCells = 13u,
    MenuSelected = 14u,
    ToolClicked = 15u,
    ImageClicked = 16u,
    DialogDismiss = 17u,
    ProgressCancel = 18u,
    CloseFigure = 19u,
    HtmlEvent = 20u,
    HtmlDataChanged = 21u,
    FigureMouseDown = 22u,
    FigureMouseMove = 23u,
    FigureMouseUp = 24u,
};

/// Modal overlay kind attached to a UI figure (`uialert`, `uiconfirm`, `uiprogressdlg`).
enum class UiDialogKind : keel::u8 {
    Alert = 0u,
    Confirm = 1u,
    Progress = 2u,
};

/// Non-owning view of an active modal dialog overlay inside a UI figure.
struct UiDialogView {
    keel::u64 dialogId = 0u;
    UiDialogKind kind = UiDialogKind::Alert;
    keel::StringRef title{};
    keel::StringRef message{};
    keel::StringRef icon{};
    keel::ArrayRef<keel::StringRef> options{};
    keel::i32 defaultOption = 1;
    keel::i32 cancelOption = 2;
    keel::f64 progressValue = 0.0;
    bool indeterminate = false;
    bool cancelable = false;
    keel::StringRef cancelText{};
};

/// Non-owning view of a queued host -> HTML (`sendEventToHTMLSource`) event on a `UiHtml` node.
struct UiHtmlEventView {
    keel::u64 seq = 0u;
    keel::StringRef name{};
    keel::StringRef dataJson{};
};

/// Non-owning view of a single UI container, control, menu, tool, or embedded `uiaxes` slot.
struct UiNodeView {
    keel::i32 nodeId = -1;
    keel::i32 parentId = -1;
    UiWidgetKind kind = UiWidgetKind::Panel;
    bool visible = true;
    bool enabled = true;
    bool editable = true;
    bool borderOn = true;
    bool scrollable = false;
    bool multiselect = false;
    bool wordWrap = true;
    bool boolVal = false;
    bool expanded = false;
    bool checked = false;
    bool separatorBefore = false;
    bool fontBold = false;
    bool fontItalic = false;
    bool fontMonospace = false;
    bool hasBgColor = false;
    bool hasFgColor = false;
    bool normalizedUnits = false;
    keel::u8 hAlign = 0u;        // 0 = left, 1 = center, 2 = right
    keel::u8 vAlign = 1u;        // 0 = top, 1 = center, 2 = bottom
    keel::u8 orientation = 0u;   // 0 = horizontal, 1 = vertical
    keel::u8 titlePosition = 0u; // 0 = lefttop, 1 = centertop, 2 = righttop

    keel::f32 posLeft = 0.0f;    // 0-based px from parent client left (or [0..1] when normalizedUnits)
    keel::f32 posBottom = 0.0f;  // 0-based px from parent client bottom (or [0..1] when normalizedUnits)
    keel::f32 posWidth = 100.0f;
    keel::f32 posHeight = 22.0f;

    keel::i32 gridRowStart = 1;
    keel::i32 gridRowEnd = 1;
    keel::i32 gridColStart = 1;
    keel::i32 gridColEnd = 1;
    keel::f32 rowSpacing = 10.0f;
    keel::f32 colSpacing = 10.0f;
    keel::f32 padLeft = 10.0f;
    keel::f32 padBottom = 10.0f;
    keel::f32 padRight = 10.0f;
    keel::f32 padTop = 10.0f;

    keel::f32 fontSize = 12.0f;
    keel::f64 scalarVal = 0.0;
    keel::f64 scalarVal2 = 100.0;
    keel::f64 minVal = 0.0;
    keel::f64 maxVal = 100.0;
    keel::f64 stepVal = 1.0;
    keel::i32 selectedIndex1 = 1;
    keel::i32 selectedNodeId = -1;
    keel::i32 contextMenuId = -1;

    Color bgColor{240u, 240u, 240u, 255u};
    Color fgColor{38u, 38u, 38u, 255u};

    keel::StringRef text{};
    keel::StringRef title{};
    keel::StringRef placeholder{};
    keel::StringRef tooltip{};
    keel::StringRef valueFormat{};
    keel::StringRef url{};
    keel::StringRef accelerator{};

    keel::ArrayRef<UiTrackView> rowTracks{};
    keel::ArrayRef<UiTrackView> colTracks{};
    keel::ArrayRef<keel::StringRef> items{};
    keel::ArrayRef<keel::i32> selectedIndices1{};

    keel::u32 tableRows = 0u;
    keel::u32 tableCols = 0u;
    bool tableRowNumbered = true;
    bool tableColumnSortable = false;
    bool tableStriped = true;
    keel::ArrayRef<keel::StringRef> tableColNames{};
    keel::ArrayRef<keel::StringRef> tableRowNames{};
    keel::ArrayRef<keel::f32> tableColWidths{};
    keel::ArrayRef<keel::u8> tableColEditable{};
    keel::ArrayRef<keel::StringRef> tableCells{};

    keel::u32 imageWidth = 0u;
    keel::u32 imageHeight = 0u;
    keel::u8 imageScaleMethod = 0u; // 0 = fit, 1 = fill, 2 = stretch, 3 = none
    keel::ArrayRef<keel::u32> imageAbgrPixels{};

    keel::StringRef htmlSource{};
    keel::StringRef htmlDataJson{};
    keel::ArrayRef<UiHtmlEventView> htmlEvents{};
};

/// Owning interactive UI event payload sent from `UiFigurePresenter` to `IFigureHost::DispatchUiEvent`.
struct UiEventPayload {
    UiEventKind kind = UiEventKind::ButtonPush;
    keel::i32 figNodeId = -1;
    keel::i32 nodeId = -1;
    keel::u64 dialogId = 0u;
    bool boolVal = false;
    keel::i32 index1 = 1;
    keel::i32 row1 = 1;
    keel::i32 col1 = 1;
    keel::f64 scalarVal = 0.0;
    keel::f64 scalarVal2 = 0.0;
    keel::String textVal{};
    keel::String jsonVal{};
    keel::Array<keel::i32> multiIndices1{};
};

/// Non-owning root view of a complete scientific figure scene (zero-copy over caller arrays or arena slices).
struct FigureSceneView {
    bool ok = true;
    bool isUiFigure = false;
    bool hasWindowMouseCallbacks = false;
    keel::StringRef errorMsg{};
    keel::i32 figNodeId = -1;
    keel::i32 figNumber = 1;
    keel::i32 currentAxesId = -1;
    keel::u64 sceneGeneration = 0u;
    keel::f64 figWidth = 560.0;
    keel::f64 figHeight = 420.0;
    Color bgColor{255u, 255u, 255u, 255u};
    keel::StringRef name{};
    keel::StringRef displayTitle{};
    keel::StringRef superTitle{};
    keel::f32 superTitleFontSize = 14.0f;
    bool superTitleBold = true;
    bool superTitleVisible = true;
    FigureCanvasTheme canvasTheme = FigureCanvasTheme::Default;
    SeriesPalette seriesPalette = SeriesPalette::Classic;
    bool hasCustomSeriesPalette = false;
    keel::ArrayRef<AxesSceneView> axes{};
    keel::ArrayRef<AnnotationSceneView> annotations{};
    keel::ArrayRef<UiNodeView> uiNodes{};
    keel::ArrayRef<UiDialogView> uiDialogs{};
};

/// Lightweight metadata entry for a figure inside `FiguresGallery` and `FiguresExplorer`.
struct FigureSummary {
    keel::i32 nodeId = -1;
    keel::i32 number = 1;
    keel::u64 generation = 0u;
    bool visible = true;
    bool numberTitle = true;
    keel::u32 axesCount = 0u;
    keel::String name{};
    keel::String displayTitle{};

    [[nodiscard]] FigureSummary clone(keel::Allocator* alloc = nullptr) const {
        FigureSummary out;
        out.nodeId = nodeId;
        out.number = number;
        out.generation = generation;
        out.visible = visible;
        out.numberTitle = numberTitle;
        out.axesCount = axesCount;
        out.name = name.clone(alloc);
        out.displayTitle = displayTitle.clone(alloc);
        return out;
    }
};

/// Viewport override forwarded to a remote host for LOD re-decimation.
struct AxesViewportOverride {
    keel::i32 axesNodeId = -1;
    keel::u32 plotWidthPx = 800u;
    keel::u32 plotHeightPx = 500u;
    bool hasXLim = false;
    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    bool hasYLim = false;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    bool hasY2Lim = false;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    bool hasZLim = false;
    keel::f64 zLo = 0.0;
    keel::f64 zHi = 1.0;
    bool hasRLim = false;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
    bool hasView = false;
    keel::f64 viewAz = -37.5;
    keel::f64 viewEl = 30.0;
};

/// Committed axes limits payload sent to `IFigureHost::CommitAxesLimits`.
struct AxesLimitsCommit {
    bool hasXLim = false;
    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    bool hasYLim = false;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    bool hasY2Lim = false;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    bool hasRLim = false;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
};

/// Saved viewport snapshot for Back / Forward zoom & camera history.
struct AxesViewSnapshot {
    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    keel::f64 zLo = 0.0;
    keel::f64 zHi = 1.0;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
    keel::f64 viewAz = 0.0;
    keel::f64 viewEl = 90.0;
    keel::f64 zoom3D = 1.0;
    keel::f64 pan3DX = 0.0;
    keel::f64 pan3DY = 0.0;
    bool hasLocalLimits = false;
    bool hasLocalView = false;
    keel::u8 autoFitMask = 0u;
    keel::u8 localLimitMask = 0u;
};

/// Pinned or hovered data-cursor callout card anchored in data space.
struct PlotDataTip {
    keel::i32 axesNodeId = -1;
    keel::i32 seriesNodeId = -1;
    keel::u64 pointIndex = 0u;
    keel::f64 x = 0.0;
    keel::f64 y = 0.0;
    keel::f64 z = 0.0;
    keel::f64 c = 0.0;
    bool hasZ = false;
    bool hasC = false;
    bool rightY = false;
    Color color{0u, 114u, 189u, 255u};
    keel::String label{};

    [[nodiscard]] PlotDataTip clone(keel::Allocator* alloc = nullptr) const {
        PlotDataTip out;
        out.axesNodeId = axesNodeId;
        out.seriesNodeId = seriesNodeId;
        out.pointIndex = pointIndex;
        out.x = x;
        out.y = y;
        out.z = z;
        out.c = c;
        out.hasZ = hasZ;
        out.hasC = hasC;
        out.rightY = rightY;
        out.color = color;
        out.label = label.clone(alloc);
        return out;
    }
};

/// Result returned by local `HitTester` or async `IFigureHost` hit-test queries.
struct HitTestResult {
    bool found = false;
    keel::i32 axesNodeId = -1;
    keel::i32 seriesNodeId = -1;
    keel::u64 pointIndex = 0u;
    keel::f64 exactX = 0.0;
    keel::f64 exactY = 0.0;
    keel::f64 exactZ = 0.0;
    keel::f64 exactC = 0.0;
    bool hasZ = false;
    bool hasC = false;
    bool rightYAxis = false;
    bool pinOnResult = false;
    bool appendPin = false;
    Color seriesColor{0u, 114u, 189u, 255u};
    keel::String seriesLabel{};
};

/// Query dispatched to `IFigureHost::RequestAsyncHitTest` for pre-decimated series.
struct AsyncHitTestQuery {
    keel::i32 figNodeId = -1;
    keel::i32 axesNodeId = -1;
    keel::f64 queryX = 0.0;
    keel::f64 queryY = 0.0;
    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    bool xLog = false;
    bool yLog = false;
    bool y2Log = false;
    bool pinOnResult = false;
    bool appendPin = false;
};

/// Resolved screen-space geometry, typography, truncation budget, and LOD visibility
/// for a single subplot/axes inside a figure canvas (single source of truth for renderers).
struct ResolvedAxesBox {
    keel::i32 axesNodeId = -1;
    Rect cellBoundRect{};
    Rect outerRect{};
    Rect cardRect{};
    Rect plotRect{};
    Rect colorbarRect{};
    Rect legendRect{};
    Rect xRulerRect{};
    Rect yLeftRulerRect{};
    Rect yRightRulerRect{};
    Rect yLeftAutoBadgeRect{};
    Rect yRightAutoBadgeRect{};
    keel::f32 tickFontSize = 10.5f;
    keel::f32 labelFontSize = 11.5f;
    keel::f32 titleFontSize = 12.6f;
    keel::f32 subtitleFontSize = 10.5f;
    keel::f32 colorbarFontSize = 10.0f;
    keel::f32 legendFontSize = 10.5f;
    keel::f32 maxTitleWidth = 0.0f;
    keel::f32 xTickBandHeight = 13.0f;
    bool hasColorbar = false;
    bool colorbarHorizontal = false;
    bool hasLegend = false;
    bool showTitle = true;
    bool showSubtitle = true;
    bool showAxisLabels = true;
    bool showTickLabels = true;
    bool showColorbarTicks = true;
    bool showColorbarLabel = true;
};

/// Client-side interactive camera/limits state per axes (instant 60+ FPS pan/zoom/orbit + undo/redo stack).
struct AxesInteractiveState {
    keel::i32 axesNodeId = -1;
    bool hasLocalLimits = false;
    bool hasLocalView = false;
    bool lodRefreshNeeded = false;
    keel::u8 autoFitMask = 0u;
    keel::u8 localLimitMask = 0u;

    [[nodiscard]] keel::u8 EffectiveLocalLimitMask() const noexcept {
        return (localLimitMask != 0u) ? localLimitMask : (hasLocalLimits ? kAxisMaskAll : 0u);
    }
    void MarkLocalLimitAxes(keel::u8 mask) noexcept {
        if (hasLocalLimits && localLimitMask == 0u) localLimitMask = kAxisMaskAll;
        localLimitMask = keel::as<keel::u8>(localLimitMask | mask);
        hasLocalLimits = (localLimitMask != 0u);
    }
    void ClearLocalLimitAxes(keel::u8 mask) noexcept {
        if (hasLocalLimits && localLimitMask == 0u) localLimitMask = kAxisMaskAll;
        localLimitMask = keel::as<keel::u8>(localLimitMask & ~mask);
        hasLocalLimits = (localLimitMask != 0u);
    }
    void ClearAllLocalLimits() noexcept {
        localLimitMask = 0u;
        hasLocalLimits = false;
    }

    keel::f64 xLo = 0.0;
    keel::f64 xHi = 1.0;
    keel::f64 yLo = 0.0;
    keel::f64 yHi = 1.0;
    keel::f64 y2Lo = 0.0;
    keel::f64 y2Hi = 1.0;
    keel::f64 zLo = 0.0;
    keel::f64 zHi = 1.0;
    keel::f64 rLo = 0.0;
    keel::f64 rHi = 1.0;
    keel::f64 viewAz = 0.0;
    keel::f64 viewEl = 90.0;
    keel::f64 zoom3D = 1.0;
    keel::f64 pan3DX = 0.0;
    keel::f64 pan3DY = 0.0;

    keel::Array<AxesViewSnapshot> history{};
    keel::usize historyPos = 0u;

    // Local style/visibility overrides (used when `IFigureHost == nullptr`, e.g. immediate-mode `Plot`/`Figure`).
    bool hasGridOverride = false;
    bool overrideMajorGrid = false;
    bool overrideMinorGrid = false;
    keel::u8 gridMajorOverrideMask = 0u;
    keel::u8 gridMajorOverrideValues = 0u;
    keel::u8 gridMinorOverrideMask = 0u;
    keel::u8 gridMinorOverrideValues = 0u;
    bool hasGridStyleOverride = false;
    LineStyle overrideGridStyle = LineStyle::Solid;
    bool hasGridAlphaOverride = false;
    keel::f32 overrideGridAlpha = 0.15f;

    bool hasVisibleOverride = false;
    bool overrideAxesVisible = true;
    bool hasBoxOverride = false;
    bool overrideBoxOn = true;
    keel::u8 overrideReverseMask = 0u;
    keel::u8 overrideReverseValueMask = 0u;
    keel::u8 overrideLogMask = 0u;
    keel::u8 overrideLogValueMask = 0u;
    bool hasAspectOverride = false;
    AxesAspectPreset overrideAspectPreset = AxesAspectPreset::Auto;
    bool hasFitTightOverride = false;
    keel::u8 fitTightAxisMask = 0u;
    bool hasPolarClockwiseOverride = false;
    bool overridePolarClockwise = false;
    keel::String polarZeroLocOverride{};

    keel::u8 labelVisOverrideMask = 0u;
    keel::u8 labelVisOverrideValues = 0u;
    bool hasCellLabelsOverride = false;
    bool overrideCellLabelsVisible = true;
    bool hasLegendOverride = false;
    bool overrideLegendVisible = false;
    bool hasLegendBoxOverride = false;
    bool overrideLegendBoxOn = true;
    keel::String legendLocationOverride{};
    bool hasColorbarOverride = false;
    bool overrideColorbarVisible = false;
    keel::String colorbarLocationOverride{};

    keel::String colormapOverride{};
    bool hasColormapReversedOverride = false;
    bool overrideColormapReversed = false;
    keel::u8 climOverrideMode = 0u; // 0 = none, 1 = SetCLimAuto, 2 = FitCLim
    keel::Array<keel::i32> hiddenSeriesIds{};

    // Track caller raw defaults so external UI toggles (e.g. showroom checkboxes) supersede stale local overrides.
    bool rawInit = false;
    bool lastRawMajorGrid = false;
    bool lastRawMinorGrid = false;
    LineStyle lastRawGridStyle = LineStyle::Solid;
    keel::f32 lastRawGridAlpha = 0.15f;
    bool lastRawVisible = true;
    bool lastRawBoxOn = true;
    keel::u8 lastRawReverseBits = 0u;
    keel::u8 lastRawLogBits = 0u;
    AxesAspectPreset lastRawAspectPreset = AxesAspectPreset::Auto;
    bool lastRawPolarClockwise = false;
    keel::String lastRawPolarZeroLoc{};
    keel::u8 lastRawLabelVisBits = 0u;
    bool lastRawCellLabels = true;
    bool lastRawLegend = false;
    bool lastRawLegendBox = true;
    keel::String lastRawLegendLocation{};
    bool lastRawColorbar = false;
    keel::String lastRawColorbarLocation{};
    keel::String lastRawColormap{};
    bool lastRawColormapReversed = false;

    [[nodiscard]] bool IsSeriesHidden(keel::i32 seriesNodeId) const noexcept {
        for (keel::usize i = 0u; i < hiddenSeriesIds.size(); ++i) {
            if (hiddenSeriesIds[i] == seriesNodeId) return true;
        }
        return false;
    }

    void ToggleSeriesHidden(keel::i32 seriesNodeId) {
        if (seriesNodeId < 0) return;
        for (keel::usize i = 0u; i < hiddenSeriesIds.size(); ++i) {
            if (hiddenSeriesIds[i] == seriesNodeId) {
                hiddenSeriesIds.swap_remove(i);
                return;
            }
        }
        hiddenSeriesIds.push_back(seriesNodeId);
    }

    void ReconcileRawStyleChanges(const AxesSceneView& rawAx) {
        const bool rawMaj = rawAx.xGrid || rawAx.yGrid || rawAx.zGrid;
        const keel::u8 rawRevBits = keel::as<keel::u8>(
            (rawAx.xReverse ? kAxisMaskX : 0u) |
            (rawAx.yReverse ? kAxisMaskY : 0u) |
            (rawAx.zReverse ? kAxisMaskZ : 0u)
        );
        const keel::u8 rawLogBits = keel::as<keel::u8>(
            (rawAx.xLog ? kAxisMaskX : 0u) |
            (rawAx.yLog ? kAxisMaskY : 0u) |
            (rawAx.y2Log ? kAxisMaskY2 : 0u) |
            (rawAx.zLog ? kAxisMaskZ : 0u)
        );
        const keel::u8 rawLabelBits = keel::as<keel::u8>(
            (rawAx.titleVisible ? (1u << keel::to_underlying(PlotLabelSlot::Title)) : 0u) |
            (rawAx.xLabelVisible ? (1u << keel::to_underlying(PlotLabelSlot::XLabel)) : 0u) |
            (rawAx.yLabelVisible ? (1u << keel::to_underlying(PlotLabelSlot::YLabel)) : 0u) |
            (rawAx.y2LabelVisible ? (1u << keel::to_underlying(PlotLabelSlot::Y2Label)) : 0u) |
            (rawAx.zLabelVisible ? (1u << keel::to_underlying(PlotLabelSlot::ZLabel)) : 0u)
        );
        if (!rawInit) {
            lastRawMajorGrid = rawMaj;
            lastRawMinorGrid = rawAx.gridMinor;
            lastRawGridStyle = rawAx.gridLineStyle;
            lastRawGridAlpha = rawAx.gridAlpha;
            lastRawVisible = rawAx.visible;
            lastRawBoxOn = rawAx.boxOn;
            lastRawReverseBits = rawRevBits;
            lastRawLogBits = rawLogBits;
            lastRawAspectPreset = rawAx.aspectPreset;
            lastRawPolarClockwise = rawAx.thetaClockwise;
            lastRawPolarZeroLoc = keel::String::from(rawAx.thetaZeroLoc);
            lastRawLabelVisBits = rawLabelBits;
            lastRawCellLabels = rawAx.cellLabelVisible;
            lastRawLegend = rawAx.legendVisible;
            lastRawLegendBox = rawAx.legendBoxOn;
            lastRawLegendLocation = keel::String::from(rawAx.legendLocation);
            lastRawColorbar = rawAx.colorbarVisible;
            lastRawColorbarLocation = keel::String::from(rawAx.colorbarLocation);
            lastRawColormap = keel::String::from(rawAx.colormapName);
            lastRawColormapReversed = rawAx.colormapReversed;
            rawInit = true;
            return;
        }
        if (rawMaj != lastRawMajorGrid || rawAx.gridMinor != lastRawMinorGrid) {
            lastRawMajorGrid = rawMaj;
            lastRawMinorGrid = rawAx.gridMinor;
            hasGridOverride = false;
            gridMajorOverrideMask = 0u;
            gridMinorOverrideMask = 0u;
        }
        if (rawAx.gridLineStyle != lastRawGridStyle) {
            lastRawGridStyle = rawAx.gridLineStyle;
            hasGridStyleOverride = false;
        }
        if (keel::abs(rawAx.gridAlpha - lastRawGridAlpha) > 1e-4f) {
            lastRawGridAlpha = rawAx.gridAlpha;
            hasGridAlphaOverride = false;
        }
        if (rawAx.visible != lastRawVisible) {
            lastRawVisible = rawAx.visible;
            hasVisibleOverride = false;
        }
        if (rawAx.boxOn != lastRawBoxOn) {
            lastRawBoxOn = rawAx.boxOn;
            hasBoxOverride = false;
        }
        if (rawRevBits != lastRawReverseBits) {
            const keel::u8 changed = keel::as<keel::u8>(rawRevBits ^ lastRawReverseBits);
            lastRawReverseBits = rawRevBits;
            overrideReverseMask = keel::as<keel::u8>(overrideReverseMask & ~changed);
        }
        if (rawLogBits != lastRawLogBits) {
            const keel::u8 changed = keel::as<keel::u8>(rawLogBits ^ lastRawLogBits);
            lastRawLogBits = rawLogBits;
            overrideLogMask = keel::as<keel::u8>(overrideLogMask & ~changed);
        }
        if (rawAx.aspectPreset != lastRawAspectPreset) {
            lastRawAspectPreset = rawAx.aspectPreset;
            hasAspectOverride = false;
        }
        if (rawAx.thetaClockwise != lastRawPolarClockwise) {
            lastRawPolarClockwise = rawAx.thetaClockwise;
            hasPolarClockwiseOverride = false;
        }
        if (rawAx.thetaZeroLoc != lastRawPolarZeroLoc.as_ref()) {
            lastRawPolarZeroLoc = keel::String::from(rawAx.thetaZeroLoc);
            polarZeroLocOverride.clear();
        }
        if (rawLabelBits != lastRawLabelVisBits) {
            const keel::u8 changed = keel::as<keel::u8>(rawLabelBits ^ lastRawLabelVisBits);
            lastRawLabelVisBits = rawLabelBits;
            labelVisOverrideMask = keel::as<keel::u8>(labelVisOverrideMask & ~changed);
        }
        if (rawAx.cellLabelVisible != lastRawCellLabels) {
            lastRawCellLabels = rawAx.cellLabelVisible;
            hasCellLabelsOverride = false;
        }
        if (rawAx.legendVisible != lastRawLegend) {
            lastRawLegend = rawAx.legendVisible;
            hasLegendOverride = false;
        }
        if (rawAx.legendBoxOn != lastRawLegendBox) {
            lastRawLegendBox = rawAx.legendBoxOn;
            hasLegendBoxOverride = false;
        }
        if (rawAx.legendLocation != lastRawLegendLocation.as_ref()) {
            lastRawLegendLocation = keel::String::from(rawAx.legendLocation);
            legendLocationOverride.clear();
        }
        if (rawAx.colorbarVisible != lastRawColorbar) {
            lastRawColorbar = rawAx.colorbarVisible;
            hasColorbarOverride = false;
        }
        if (rawAx.colorbarLocation != lastRawColorbarLocation.as_ref()) {
            lastRawColorbarLocation = keel::String::from(rawAx.colorbarLocation);
            colorbarLocationOverride.clear();
        }
        if (rawAx.colormapName != lastRawColormap.as_ref()) {
            lastRawColormap = keel::String::from(rawAx.colormapName);
            colormapOverride.clear();
        }
        if (rawAx.colormapReversed != lastRawColormapReversed) {
            lastRawColormapReversed = rawAx.colormapReversed;
            hasColormapReversedOverride = false;
        }
    }

    void SyncFromSceneIfIdle(const AxesSceneView& ax) noexcept {
        const keel::u8 locked = keel::as<keel::u8>(EffectiveLocalLimitMask() | autoFitMask);
        if ((locked & kAxisMaskX) == 0u) {
            xLo = ax.xLo;
            xHi = ax.xHi;
        }
        if ((locked & kAxisMaskY) == 0u) {
            yLo = ax.yLo;
            yHi = ax.yHi;
        }
        if ((locked & kAxisMaskY2) == 0u) {
            y2Lo = ax.y2Lo;
            y2Hi = ax.y2Hi;
        }
        if ((locked & kAxisMaskZ) == 0u) {
            zLo = ax.zLo;
            zHi = ax.zHi;
        }
        if ((locked & kAxisMaskR) == 0u) {
            rLo = ax.rLo;
            rHi = ax.rHi;
        }
        if (localLimitMask != 0u) {
            hasLocalLimits = (locked != 0u);
        }
        if (!hasLocalView) {
            viewAz = ax.viewAz;
            viewEl = ax.viewEl;
            zoom3D = 1.0;
            pan3DX = 0.0;
            pan3DY = 0.0;
        }
        if (history.empty()) {
            history.push_back(CurrentSnapshot());
            historyPos = 0u;
        }
    }

    [[nodiscard]] AxesViewSnapshot CurrentSnapshot() const noexcept {
        return AxesViewSnapshot{
            xLo, xHi, yLo, yHi, y2Lo, y2Hi, zLo, zHi, rLo, rHi, viewAz, viewEl, zoom3D, pan3DX, pan3DY, hasLocalLimits, hasLocalView, autoFitMask, localLimitMask
        };
    }

    void PushHistorySnapshot() {
        const AxesViewSnapshot snap = CurrentSnapshot();
        while (history.size() > historyPos + 1u) {
            history.pop_back();
        }
        if (!history.empty()) {
            const AxesViewSnapshot& prev = history.back();
            if (prev.xLo == snap.xLo && prev.xHi == snap.xHi &&
                prev.yLo == snap.yLo && prev.yHi == snap.yHi &&
                prev.y2Lo == snap.y2Lo && prev.y2Hi == snap.y2Hi &&
                prev.zLo == snap.zLo && prev.zHi == snap.zHi &&
                prev.rLo == snap.rLo && prev.rHi == snap.rHi &&
                prev.viewAz == snap.viewAz && prev.viewEl == snap.viewEl &&
                prev.zoom3D == snap.zoom3D && prev.pan3DX == snap.pan3DX && prev.pan3DY == snap.pan3DY &&
                prev.autoFitMask == snap.autoFitMask &&
                prev.localLimitMask == snap.localLimitMask) {
                return;
            }
        }
        if (history.size() >= 64u) {
            history.erase(0u);
        }
        history.push_back(snap);
        historyPos = history.size() - 1u;
    }

    void ApplySnapshotFrom(const AxesViewSnapshot& prev, const AxesViewSnapshot& s) noexcept {
        keel::u8 diffMask = 0u;
        if (prev.xLo != s.xLo || prev.xHi != s.xHi) diffMask |= kAxisMaskX;
        if (prev.yLo != s.yLo || prev.yHi != s.yHi) diffMask |= kAxisMaskY;
        if (prev.y2Lo != s.y2Lo || prev.y2Hi != s.y2Hi) diffMask |= kAxisMaskY2;
        if (prev.zLo != s.zLo || prev.zHi != s.zHi) diffMask |= kAxisMaskZ;
        if (prev.rLo != s.rLo || prev.rHi != s.rHi) diffMask |= kAxisMaskR;
        const bool viewChanged =
            (prev.viewAz != s.viewAz || prev.viewEl != s.viewEl ||
             prev.zoom3D != s.zoom3D || prev.pan3DX != s.pan3DX || prev.pan3DY != s.pan3DY);
        xLo = s.xLo;
        xHi = s.xHi;
        yLo = s.yLo;
        yHi = s.yHi;
        y2Lo = s.y2Lo;
        y2Hi = s.y2Hi;
        zLo = s.zLo;
        zHi = s.zHi;
        rLo = s.rLo;
        rHi = s.rHi;
        viewAz = s.viewAz;
        viewEl = s.viewEl;
        zoom3D = s.zoom3D;
        pan3DX = s.pan3DX;
        pan3DY = s.pan3DY;
        localLimitMask = s.localLimitMask;
        autoFitMask = s.autoFitMask;
        if (s.localLimitMask == 0u && s.hasLocalLimits) {
            localLimitMask = (diffMask != 0u) ? diffMask : kAxisMaskAll;
        }
        hasLocalLimits = (localLimitMask != 0u) || s.hasLocalLimits;
        hasLocalView = s.hasLocalView || viewChanged;
        lodRefreshNeeded = hasLocalLimits;
    }

    void ApplySnapshot(const AxesViewSnapshot& s) noexcept {
        ApplySnapshotFrom(CurrentSnapshot(), s);
    }

    [[nodiscard]] bool CanUndo() const noexcept {
        return historyPos > 0u && !history.empty();
    }

    [[nodiscard]] bool CanRedo() const noexcept {
        return !history.empty() && (historyPos + 1u < history.size());
    }

    bool Undo() noexcept {
        if (!CanUndo()) return false;
        const AxesViewSnapshot prev = history[historyPos];
        --historyPos;
        ApplySnapshotFrom(prev, history[historyPos]);
        return true;
    }

    bool Redo() noexcept {
        if (!CanRedo()) return false;
        const AxesViewSnapshot prev = history[historyPos];
        ++historyPos;
        ApplySnapshotFrom(prev, history[historyPos]);
        return true;
    }
};

/// Retained CPU base-layer pixel cache (`ICanvas::CaptureRegion` / `RestoreRegion`) for zero-cost overlays.
struct PlotBaseLayerCache {
    keel::Array<keel::u32> pixels{};
    keel::u32 width = 0u;
    keel::u32 height = 0u;
    Rect rect{};
    keel::u64 stateHash = 0u;
    bool valid = false;

    void Invalidate() noexcept {
        valid = false;
    }
};

/// Single cached RGBA raster entry or retained GPU layer metadata for a 1D/2D series.
struct PlotSurfaceCacheEntry {
    keel::i32 axesNodeId = -1;
    keel::i32 seriesNodeId = -1;
    keel::usize seriesSlot = 0u;
    keel::u64 stateHash = 0u;
    keel::u64 lastUsedTick = 0u;
    keel::u32 width = 0u;
    keel::u32 height = 0u;
    keel::Array<keel::u32> pixels{};
    keel::u64 bboxHash = 0u;
    keel::f64 uMin = 0.0;
    keel::f64 uMax = 0.0;
    keel::f64 vMin = 0.0;
    keel::f64 vMax = 0.0;
    bool bboxValid = false;
    bool xMonotonic = false;
    bool xMonotonicKnown = false;
    keel::u64 layerDomainKey = 0u;
    keel::i64 lastSpanPxW = 0;
    keel::i64 lastSpanPxH = 0;
    keel::i64 bakedInnerPxW = 0;
    keel::i64 bakedInnerPxH = 0;
    keel::i64 bakedPadPx = 0;
    keel::u64 bakedBaseHash = 0u;
    keel::u64 bakedLayerHash = 0u;
    keel::f64 bakedLoU = 0.0;
    keel::f64 bakedHiU = 0.0;
    keel::f64 bakedLoV = 0.0;
    keel::f64 bakedHiV = 0.0;
    bool hasBakedWindow = false;
    keel::u64 activeMemoEpoch = 0u;
    keel::StaticArray<const void*, 4> memoPtrs{};
    keel::StaticArray<keel::usize, 4> memoLens{};
    keel::StaticArray<keel::u64, 4> memoHashes{};
    keel::StaticArray<keel::u64, 4> memoEpochs{};
};

/// Widget-owned LRU cache of rasterized 2D `ChartKind::Surface` / decoded image pixel buffers
/// and retained GPU layer metadata (stateless renderers).
struct PlotSurfaceCache {
    static constexpr keel::usize kMaxEntries = 32u;
    inline static keel::Atomic<keel::u64> s_nextLayerInstanceId{1u};
    keel::Array<PlotSurfaceCacheEntry> entries{};
    keel::u64 tick = 0u;
    keel::u64 layerInstanceId = 0u;
    keel::u64 layerEpoch = 1u;
    bool allowScaledLayerReuse = false;
    keel::u64 activeDragMemoEpoch = 0u;

    void EnsureLayerInstanceId() noexcept {
        if (layerInstanceId == 0u) {
            layerInstanceId = s_nextLayerInstanceId.fetch_add(1u, keel::MemoryOrder::Relaxed);
        }
    }

    [[nodiscard]] PlotSurfaceCacheEntry* FindOrAllocEntry(
        keel::i32 axesId,
        keel::i32 seriesId,
        keel::usize slot
    ) {
        for (keel::usize i = 0u; i < entries.size(); ++i) {
            PlotSurfaceCacheEntry& e = entries[i];
            if (e.axesNodeId == axesId && e.seriesNodeId == seriesId &&
                (seriesId >= 0 || e.seriesSlot == slot)) {
                e.activeMemoEpoch = activeDragMemoEpoch;
                return &e;
            }
        }
        if (entries.size() < kMaxEntries) {
            entries.push_back(PlotSurfaceCacheEntry{});
            PlotSurfaceCacheEntry* entry = &entries.back();
            entry->axesNodeId = axesId;
            entry->seriesNodeId = seriesId;
            entry->seriesSlot = slot;
            entry->activeMemoEpoch = activeDragMemoEpoch;
            return entry;
        }
        keel::usize lruIdx = 0u;
        for (keel::usize i = 1u; i < entries.size(); ++i) {
            if (entries[i].lastUsedTick < entries[lruIdx].lastUsedTick) {
                lruIdx = i;
            }
        }
        PlotSurfaceCacheEntry* entry = &entries[lruIdx];
        *entry = PlotSurfaceCacheEntry{};
        entry->axesNodeId = axesId;
        entry->seriesNodeId = seriesId;
        entry->seriesSlot = slot;
        entry->activeMemoEpoch = activeDragMemoEpoch;
        return entry;
    }

    void Invalidate() noexcept {
        for (keel::usize i = 0u; i < entries.size(); ++i) {
            entries[i].stateHash = 0u;
            entries[i].bboxHash = 0u;
            entries[i].bboxValid = false;
            entries[i].xMonotonic = false;
            entries[i].xMonotonicKnown = false;
            entries[i].layerDomainKey = 0u;
            entries[i].lastSpanPxW = 0;
            entries[i].lastSpanPxH = 0;
            entries[i].bakedInnerPxW = 0;
            entries[i].bakedInnerPxH = 0;
            entries[i].bakedPadPx = 0;
            entries[i].bakedBaseHash = 0u;
            entries[i].bakedLayerHash = 0u;
            entries[i].hasBakedWindow = false;
            entries[i].activeMemoEpoch = 0u;
            entries[i].memoEpochs = {};
        }
        ++layerEpoch;
    }

    void Clear() noexcept {
        entries.clear();
        tick = 0u;
        ++layerEpoch;
    }
};

/// Fast 4-way unrolled, alignment-safe exact 64-bit word hash over `byteLen` bytes (zero sampling blind spots).
[[nodiscard]] inline keel::u64 HashBytesExact64(const void* data, keel::usize byteLen) noexcept {
    constexpr keel::u64 kOffset = keel::kFnv1aOffsetBasis;
    constexpr keel::u64 kPrime  = keel::kFnv1aPrime;
    constexpr keel::u64 kMix    = 0xbf58476d1ce4e5b9ULL;
    keel::u64 h0 = kOffset ^ keel::as<keel::u64>(byteLen);
    keel::u64 h1 = kOffset ^ 0x9e3779b97f4a7c15ULL;
    keel::u64 h2 = kOffset ^ 0x94d049bb133111ebULL;
    keel::u64 h3 = kOffset ^ 0x517cc1b727220a95ULL;
    if (data == nullptr || byteLen == 0u) {
        return h0 * kPrime;
    }
    const auto* p = static_cast<const keel::u8*>(data);
    keel::usize addrBits = 0u;
    keel::mem_copy(&addrBits, &data, sizeof(addrBits));
    keel::usize offset = 0u;
    keel::u64 h = 0u;
    if ((addrBits & 7u) == 0u) {
        const auto* wp = static_cast<const keel::u64*>(data);
        const keel::usize nWords = byteLen / 8u;
        keel::usize wi = 0u;
        while (wi + 4u <= nWords) {
            h0 = (h0 ^ wp[wi]) * kPrime;
            h1 = (h1 ^ wp[wi + 1u]) * kPrime;
            h2 = (h2 ^ wp[wi + 2u]) * kPrime;
            h3 = (h3 ^ wp[wi + 3u]) * kPrime;
            wi += 4u;
        }
        h = (h0 ^ (h1 * kMix)) ^ ((h2 ^ (h3 * kMix)) >> 17u);
        h *= kPrime;
        while (wi < nWords) {
            h = (h ^ wp[wi]) * kPrime;
            ++wi;
        }
        offset = nWords * 8u;
    } else {
        while (offset + 32u <= byteLen) {
            keel::u64 w0 = 0u, w1 = 0u, w2 = 0u, w3 = 0u;
            keel::mem_copy(&w0, p + offset, 8u);
            keel::mem_copy(&w1, p + offset + 8u, 8u);
            keel::mem_copy(&w2, p + offset + 16u, 8u);
            keel::mem_copy(&w3, p + offset + 24u, 8u);
            h0 = (h0 ^ w0) * kPrime;
            h1 = (h1 ^ w1) * kPrime;
            h2 = (h2 ^ w2) * kPrime;
            h3 = (h3 ^ w3) * kPrime;
            offset += 32u;
        }
        h = (h0 ^ (h1 * kMix)) ^ ((h2 ^ (h3 * kMix)) >> 17u);
        h *= kPrime;
        while (offset + 8u <= byteLen) {
            keel::u64 w = 0u;
            keel::mem_copy(&w, p + offset, 8u);
            h = (h ^ w) * kPrime;
            offset += 8u;
        }
    }
    while (offset < byteLen) {
        h = (h ^ keel::as<keel::u64>(p[offset])) * kPrime;
        ++offset;
    }
    h ^= h >> 30u;
    h *= kMix;
    h ^= h >> 27u;
    h *= 0x94d049bb133111ebULL;
    h ^= h >> 31u;
    return h;
}

/// Feeds the exact content hash of `arr` into `h`. During active interactive pan/zoom/resize
/// (`entry->activeMemoEpoch != 0u`), caches the digest for `(ptr, len, epoch)` to avoid redundant
/// full-buffer scans on unchanged scenes; otherwise always hashes 100% of bytes.
template <typename T>
inline void HashArrayExactMemoized(
    keel::Fnv1aHasher& h,
    keel::ArrayRef<T> arr,
    keel::u64 sceneGeneration = 0u,
    PlotSurfaceCacheEntry* entry = nullptr,
    keel::usize memoSlot = 0u
) noexcept {
    keel::unused(sceneGeneration);
    const keel::usize n = arr.size();
    h.add_int(n);
    if (n == 0u) {
        return;
    }
    if (entry != nullptr && entry->activeMemoEpoch != 0u && memoSlot < 4u) {
        if (entry->memoEpochs[memoSlot] == entry->activeMemoEpoch &&
            entry->memoPtrs[memoSlot] == arr.data() &&
            entry->memoLens[memoSlot] == n) {
            h.add_int(entry->memoHashes[memoSlot]);
            return;
        }
        const keel::u64 digest = HashBytesExact64(arr.data(), n * sizeof(T));
        entry->memoEpochs[memoSlot] = entry->activeMemoEpoch;
        entry->memoPtrs[memoSlot] = arr.data();
        entry->memoLens[memoSlot] = n;
        entry->memoHashes[memoSlot] = digest;
        h.add_int(digest);
        return;
    }
    h.add_int(HashBytesExact64(arr.data(), n * sizeof(T)));
}

/// Result of fitting a transformed data axis `[dataMin, dataMax]` inside an FBO pixel budget.
struct BakedAxisSubWindow {
    bool visible = false;
    bool canBake = false;
    bool subWindowed = false;
    keel::f64 bakeLo = 0.0;
    keel::f64 bakeHi = 0.0;
    keel::i64 spanPx = 0;
};

/// Computes a quantized sub-window for baking a single axis into a retained layer FBO <= `maxFboPx`.
[[nodiscard]] inline BakedAxisSubWindow ComputeBakedAxisSubWindow(
    keel::f64 dataMin,
    keel::f64 dataMax,
    keel::f64 viewLo,
    keel::f64 viewHi,
    keel::f64 axisPhysPx,
    keel::i64 padPx,
    keel::i64 maxFboPx = 4092
) noexcept {
    BakedAxisSubWindow out{};
    if (!keel::is_finite(dataMin) || !keel::is_finite(dataMax) ||
        !keel::is_finite(viewLo) || !keel::is_finite(viewHi) ||
        !keel::is_finite(axisPhysPx) || !(axisPhysPx > 1.0)) {
        return out;
    }
    const keel::f64 dataSpan = dataMax - dataMin;
    const keel::f64 axisSpan = viewHi - viewLo;
    if (!(dataSpan > 0.0) || !(axisSpan > 0.0)) {
        return out;
    }
    const keel::f64 padAxis = axisSpan * (keel::as<keel::f64>(padPx + 2) / keel::max(1.0, axisPhysPx));
    if (dataMax < viewLo - padAxis || dataMin > viewHi + padAxis) {
        out.visible = false;
        return out;
    }
    out.visible = true;

    const keel::i64 maxInnerPx = maxFboPx - 2 * padPx;
    if (maxInnerPx < 4) {
        return out;
    }
    const keel::f64 rawFullSpanPxF = (dataSpan / axisSpan) * axisPhysPx;
    if (keel::is_finite(rawFullSpanPxF) && rawFullSpanPxF <= keel::as<keel::f64>(maxInnerPx)) {
        const keel::i64 rawFullSpanPx = keel::round_i64(rawFullSpanPxF);
        out.canBake = (rawFullSpanPx >= 2);
        out.subWindowed = false;
        out.bakeLo = dataMin;
        out.bakeHi = dataMax;
        out.spanPx = rawFullSpanPx;
        return out;
    }
    if (keel::as<keel::f64>(maxInnerPx) > axisPhysPx * 1.10) {
        const keel::f64 maxBakeSpan = axisSpan * (keel::as<keel::f64>(maxInnerPx) / axisPhysPx);
        const keel::f64 excessSpan = maxBakeSpan - axisSpan;
        if (excessSpan > 0.0 && keel::is_finite(excessSpan)) {
            const keel::f64 qStep = keel::pow(2.0, keel::floor(keel::log2(excessSpan * 0.45) + 1e-9));
            if (qStep > 0.0 && keel::is_finite(qStep)) {
                const keel::f64 bakeW = keel::min(dataSpan, axisSpan + 2.0 * qStep);
                const keel::f64 qLo = keel::floor((viewLo - 0.5 * qStep) / qStep) * qStep;
                const keel::f64 maxBakeLo = keel::max(dataMin, dataMax - bakeW);
                const keel::f64 bakeLo = keel::clamp(qLo, dataMin, maxBakeLo);
                const keel::f64 bakeHi = keel::min(dataMax, bakeLo + bakeW);
                if (bakeHi > bakeLo) {
                    const keel::i64 spanPx = keel::min(
                        maxInnerPx,
                        keel::round_i64(((bakeHi - bakeLo) / axisSpan) * axisPhysPx)
                    );
                    if (spanPx >= 2) {
                        out.canBake = true;
                        out.subWindowed = true;
                        out.bakeLo = bakeLo;
                        out.bakeHi = bakeHi;
                        out.spanPx = spanPx;
                        return out;
                    }
                }
            }
        }
    }
    out.canBake = false;
    return out;
}

/// Returns a copy of `c` with overridden alpha channel `alpha`.
[[nodiscard]] constexpr Color WithPlotAlpha(Color c, keel::u8 alpha = 255u) noexcept {
    return Color(c.r, c.g, c.b, alpha);
}

/// Evaluates whether a figure/axes surface color is dark using linear WCAG sRGB luminance.
[[nodiscard]] constexpr bool IsDarkFigureSurface(Color c) noexcept {
    return c.IsDarkSurface();
}

/// Resolves primary axes/ruler/title ink color against `figBg`.
[[nodiscard]] constexpr Color ResolveFigureInk(Color figBg) noexcept {
    return IsDarkFigureSurface(figBg)
        ? Color(226u, 232u, 240u, 255u)
        : Color(38u, 38u, 38u, 255u);
}

/// Resolves subtle grid/cell-border stroke against `surfaceBg`.
[[nodiscard]] constexpr Color ResolveFigureSubtleStroke(Color surfaceBg, keel::u8 alpha) noexcept {
    return IsDarkFigureSurface(surfaceBg)
        ? Color::DefaultLightInk().WithAlpha(alpha)
        : Color(38u, 38u, 38u, alpha);
}

/// Resolves effective canvas background color honoring `FigureCanvasTheme`.
[[nodiscard]] constexpr Color ResolveEffectiveFigureBg(const FigureSceneView& fig, bool ideIsDark) noexcept {
    switch (fig.canvasTheme) {
        case FigureCanvasTheme::PaperLight: return Color(255u, 255u, 255u, 255u);
        case FigureCanvasTheme::DarkCanvas: return Color(20u, 24u, 32u, 255u);
        case FigureCanvasTheme::FollowIde:  return ideIsDark ? Color(20u, 24u, 32u, 255u) : Color(255u, 255u, 255u, 255u);
        case FigureCanvasTheme::Default:    return fig.bgColor;
    }
    return fig.bgColor;
}

/// Adapts near-black achromatic ink colors when painting on a dark canvas surface,
/// while preserving chromatic script colors (red, blue, green, etc.) unchanged.
[[nodiscard]] constexpr Color AdaptNeutralInkForSurface(Color c, Color surfaceBg) noexcept {
    if (!IsDarkFigureSurface(surfaceBg)) {
        return c;
    }
    const keel::u32 mx = keel::as<keel::u32>((c.r > c.g) ? ((c.r > c.b) ? c.r : c.b) : ((c.g > c.b) ? c.g : c.b));
    const keel::u32 mn = keel::as<keel::u32>((c.r < c.g) ? ((c.r < c.b) ? c.r : c.b) : ((c.g < c.b) ? c.g : c.b));
    if ((mx - mn) <= 12u && mx <= 55u) {
        return Color(226u, 232u, 240u, c.a);
    }
    return c;
}

/// Maps `gridAlpha` (`0..1`) to an 8-bit stroke alpha for major and minor gridlines.
[[nodiscard]] constexpr keel::u8 ResolveGridMajorAlphaByte(keel::f32 gridAlpha, bool darkSurface = false) noexcept {
    const keel::f32 clamped = (gridAlpha < 0.04f) ? 0.04f : ((gridAlpha > 0.65f) ? 0.65f : gridAlpha);
    const keel::f32 mult = darkSurface ? 2.50f : 2.30f;
    const keel::f32 scaled = (clamped * mult > 0.86f) ? 0.86f : (clamped * mult);
    const keel::i32 raw = keel::as<keel::i32>(scaled * 255.0f + 0.5f);
    return keel::as<keel::u8>(raw < 28 ? 28 : (raw > 220 ? 220 : raw));
}

[[nodiscard]] constexpr keel::u8 ResolveGridMinorAlphaByte(keel::f32 gridAlpha, bool darkSurface = false) noexcept {
    const keel::u8 maj = ResolveGridMajorAlphaByte(gridAlpha, darkSurface);
    const keel::i32 raw = keel::as<keel::i32>(keel::as<keel::f32>(maj) * 0.62f + 0.5f);
    return keel::as<keel::u8>(raw < 20 ? 20 : (raw > 175 ? 175 : raw));
}

/// Linearly samples a colormap LUT in `[cLo, cHi]` with clamping.
[[nodiscard]] inline Color SampleColormapLut(
    keel::ArrayRef<Color> lut,
    keel::f64 val,
    keel::f64 cLo,
    keel::f64 cHi,
    keel::u8 alpha = 255u
) noexcept {
    if (lut.empty()) {
        return Color(0u, 114u, 189u, alpha);
    }
    const keel::f64 span = (cHi > cLo) ? (cHi - cLo) : 1.0;
    keel::f64 t = (val - cLo) / span;
    if (!(t >= 0.0)) t = 0.0;
    if (t > 1.0) t = 1.0;
    const keel::usize idx = keel::as<keel::usize>(t * keel::as<keel::f64>(lut.size() - 1u) + 0.5);
    const Color c = lut[idx < lut.size() ? idx : (lut.size() - 1u)];
    return Color(c.r, c.g, c.b, alpha);
}

} // namespace guikit::plot

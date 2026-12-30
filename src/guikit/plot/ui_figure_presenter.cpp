#include "guikit/plot/ui_figure_presenter.hpp"

#include "guikit/actions/button.hpp"
#include "guikit/actions/tab_bar.hpp"
#include "guikit/backend/i_html_surface_provider.hpp"
#include "guikit/controls/checkbox.hpp"
#include "guikit/controls/radio.hpp"
#include "guikit/controls/slider.hpp"
#include "guikit/controls/switch.hpp"
#include "guikit/display/canvas_widget.hpp"
#include "guikit/display/progress_bar.hpp"
#include "guikit/display/separator.hpp"
#include "guikit/display/text.hpp"
#include "guikit/engine/node.hpp"
#include "guikit/engine/solver.hpp"
#include "guikit/fields/input_field.hpp"
#include "guikit/fields/select.hpp"
#include "guikit/fields/spin_box.hpp"
#include "guikit/fields/text_area.hpp"
#include "guikit/layout/column.hpp"
#include "guikit/layout/row.hpp"
#include "guikit/layout/scroll_area.hpp"
#include "guikit/layout/spacer.hpp"
#include "guikit/overlays/context_menu.hpp"
#include "guikit/overlays/modal.hpp"
#include "guikit/plot/axes_layout.hpp"
#include "guikit/plot/figure_painter.hpp"
#include "guikit/plot/scene_finalizer.hpp"
#include "guikit/surfaces/box.hpp"
#include "guikit/surfaces/card.hpp"
#include "guikit/surfaces/menu_bar.hpp"
#include "guikit/surfaces/toolbar.hpp"
#include "guikit/text/text_util.hpp"
#include "guikit/views/table.hpp"
#include "guikit/views/tree_view.hpp"
#include "keel/algo.h"
#include "keel/arena.h"
#include "keel/format.h"
#include "keel/hash.h"
#include "keel/math.h"

namespace guikit::plot {

namespace {

constexpr keel::f32 kPanelHeaderHeightDp = 26.0f;
constexpr keel::f32 kTabHeaderHeightDp   = 30.0f;

[[nodiscard]] bool IsParentMatch(keel::i32 childParentId, keel::i32 containerId, keel::i32 figId) noexcept {
    if (containerId == figId) {
        return childParentId == figId || childParentId <= 0;
    }
    return childParentId == containerId;
}

[[nodiscard]] bool IsLayoutChildKind(UiWidgetKind k) noexcept {
    switch (k) {
        case UiWidgetKind::Menu:
        case UiWidgetKind::ContextMenu:
        case UiWidgetKind::Toolbar:
        case UiWidgetKind::PushTool:
        case UiWidgetKind::ToggleTool:
        case UiWidgetKind::TreeNode:
            return false;
        default:
            return true;
    }
}

[[nodiscard]] const UiNodeView* FindUiNode(keel::ArrayRef<UiNodeView> nodes, keel::i32 nodeId) noexcept {
    if (nodeId <= 0) return nullptr;
    for (keel::usize i = 0u; i < nodes.size(); ++i) {
        if (nodes[i].nodeId == nodeId) return &nodes[i];
    }
    return nullptr;
}

[[nodiscard]] const AxesSceneView* FindAxesNode(keel::ArrayRef<AxesSceneView> axes, keel::i32 axesId) noexcept {
    if (axesId <= 0) return nullptr;
    for (keel::usize i = 0u; i < axes.size(); ++i) {
        if (axes[i].nodeId == axesId) return &axes[i];
    }
    return nullptr;
}

[[nodiscard]] bool TryParseScalarF64(keel::StringRef text, keel::f64& outVal) noexcept {
    keel::StringRef s = text.trim();
    if (s.empty()) return false;
    bool neg = false;
    keel::usize idx = 0u;
    if (s[idx] == '+' || s[idx] == '-') {
        neg = (s[idx] == '-');
        ++idx;
    }
    if (idx >= s.size()) return false;
    keel::f64 acc = 0.0;
    bool anyDigits = false;
    while (idx < s.size() && s[idx] >= '0' && s[idx] <= '9') {
        acc = acc * 10.0 + keel::as<keel::f64>(s[idx] - '0');
        anyDigits = true;
        ++idx;
    }
    if (idx < s.size() && s[idx] == '.') {
        ++idx;
        keel::f64 place = 0.1;
        while (idx < s.size() && s[idx] >= '0' && s[idx] <= '9') {
            acc += keel::as<keel::f64>(s[idx] - '0') * place;
            place *= 0.1;
            anyDigits = true;
            ++idx;
        }
    }
    if (!anyDigits) return false;
    if (idx < s.size() && (s[idx] == 'e' || s[idx] == 'E')) {
        ++idx;
        bool expNeg = false;
        if (idx < s.size() && (s[idx] == '+' || s[idx] == '-')) {
            expNeg = (s[idx] == '-');
            ++idx;
        }
        if (idx >= s.size() || s[idx] < '0' || s[idx] > '9') return false;
        keel::i32 expVal = 0;
        while (idx < s.size() && s[idx] >= '0' && s[idx] <= '9') {
            expVal = expVal * 10 + keel::as<keel::i32>(s[idx] - '0');
            if (expVal > 308) expVal = 308;
            ++idx;
        }
        acc *= keel::pow(10.0, keel::as<keel::f64>(expNeg ? -expVal : expVal));
    }
    while (idx < s.size() && (s[idx] == ' ' || s[idx] == '\t' || s[idx] == '%' || (s[idx] >= 'a' && s[idx] <= 'z') || (s[idx] >= 'A' && s[idx] <= 'Z'))) {
        ++idx;
    }
    if (!keel::is_finite(acc)) return false;
    outVal = neg ? -acc : acc;
    return true;
}

[[nodiscard]] keel::String FormatNumericFieldValue(keel::f64 v, keel::StringRef printfFmt) {
    // Support common "%.Nf", "%.Ng", "%d" display formats or clean compact fallback.
    for (keel::usize i = 0u; i + 1u < printfFmt.size(); ++i) {
        if (printfFmt[i] != '%') continue;
        keel::usize p = i + 1u;
        if (p < printfFmt.size() && printfFmt[p] == '.') {
            ++p;
            keel::i32 prec = 0;
            bool hasPrec = false;
            while (p < printfFmt.size() && printfFmt[p] >= '0' && printfFmt[p] <= '9') {
                prec = prec * 10 + keel::as<keel::i32>(printfFmt[p] - '0');
                hasPrec = true;
                ++p;
            }
            if (hasPrec && p < printfFmt.size() && (printfFmt[p] == 'f' || printfFmt[p] == 'F')) {
                keel::String num;
                switch (keel::clamp(prec, 0, 6)) {
                    case 0: num = keel::format("{:.0f}", v); break;
                    case 1: num = keel::format("{:.1f}", v); break;
                    case 2: num = keel::format("{:.2f}", v); break;
                    case 3: num = keel::format("{:.3f}", v); break;
                    case 4: num = keel::format("{:.4f}", v); break;
                    case 5: num = keel::format("{:.5f}", v); break;
                    default: num = keel::format("{:.6f}", v); break;
                }
                keel::String out;
                if (i > 0u) out.append(printfFmt.substr(0u, i));
                out.append(num.as_ref());
                if (p + 1u < printfFmt.size()) {
                    keel::StringRef tail = printfFmt.substr(p + 1u);
                    if (tail == "%%") out.push_back('%');
                    else out.append(tail);
                }
                return out;
            }
        } else if (printfFmt[p] == 'd' || printfFmt[p] == 'i') {
            keel::String out;
            if (i > 0u) out.append(printfFmt.substr(0u, i));
            out.append(keel::format("{}", keel::round_i64(v)).as_ref());
            if (p + 1u < printfFmt.size()) out.append(printfFmt.substr(p + 1u));
            return out;
        }
    }
    if (keel::abs(v - keel::round(v)) < 1e-9 && keel::abs(v) < 1.0e12) {
        return keel::format("{}", keel::round_i64(v));
    }
    return keel::format("{:.4g}", v);
}

void Solve1DTracks(
    keel::f32 availSpan,
    keel::f32 gap,
    keel::f32 leadPad,
    keel::f32 trailPad,
    keel::ArrayRef<UiTrackView> specs,
    keel::usize trackCount,
    const keel::i32* spanStarts0,
    const keel::i32* spanEnds0,
    const keel::f32* itemIntrinsics,
    keel::usize itemCount,
    keel::Array<keel::f32>& outOffsets,
    keel::Array<keel::f32>& outSizes
) {
    outOffsets.assign(trackCount, 0.0f);
    outSizes.assign(trackCount, 0.0f);
    if (trackCount == 0u) return;

    auto modeAt = [&](keel::usize t) noexcept -> UiTrackMode {
        return (t < specs.size()) ? specs[t].mode : UiTrackMode::Weighted;
    };
    auto valAt = [&](keel::usize t) noexcept -> keel::f32 {
        return (t < specs.size()) ? specs[t].value : 1.0f;
    };

    // 1. Fixed tracks + single-cell 'fit' tracks.
    for (keel::usize t = 0u; t < trackCount; ++t) {
        const UiTrackMode m = modeAt(t);
        if (m == UiTrackMode::FixedPx) {
            outSizes[t] = keel::max(0.0f, valAt(t));
        }
    }
    for (keel::usize i = 0u; i < itemCount; ++i) {
        if (spanStarts0[i] != spanEnds0[i]) continue;
        const keel::usize t = keel::as<keel::usize>(spanStarts0[i]);
        if (t < trackCount && modeAt(t) == UiTrackMode::Fit) {
            outSizes[t] = keel::max(outSizes[t], itemIntrinsics[i]);
        }
    }

    // 2. Multi-track spans covering 'fit' tracks without weighted tracks.
    for (keel::usize i = 0u; i < itemCount; ++i) {
        if (spanStarts0[i] >= spanEnds0[i]) continue;
        const keel::usize s0 = keel::as<keel::usize>(spanStarts0[i]);
        const keel::usize s1 = keel::min(trackCount - 1u, keel::as<keel::usize>(spanEnds0[i]));
        bool anyWeighted = false;
        keel::usize fitCount = 0u;
        keel::f32 currentSum = gap * keel::as<keel::f32>(s1 - s0);
        for (keel::usize t = s0; t <= s1; ++t) {
            currentSum += outSizes[t];
            if (modeAt(t) == UiTrackMode::Weighted) anyWeighted = true;
            else if (modeAt(t) == UiTrackMode::Fit) ++fitCount;
        }
        if (!anyWeighted && fitCount > 0u && itemIntrinsics[i] > currentSum) {
            const keel::f32 addEach = (itemIntrinsics[i] - currentSum) / keel::as<keel::f32>(fitCount);
            for (keel::usize t = s0; t <= s1; ++t) {
                if (modeAt(t) == UiTrackMode::Fit) outSizes[t] += addEach;
            }
        }
    }

    // 3. Distribute remaining space across Weighted ('Nx') tracks.
    const keel::f32 totalGaps = (trackCount > 1u) ? (gap * keel::as<keel::f32>(trackCount - 1u)) : 0.0f;
    keel::f32 usedNonWeighted = leadPad + trailPad + totalGaps;
    keel::f32 weightSum = 0.0f;
    for (keel::usize t = 0u; t < trackCount; ++t) {
        if (modeAt(t) == UiTrackMode::Weighted) {
            weightSum += keel::max(0.001f, valAt(t));
        } else {
            usedNonWeighted += outSizes[t];
        }
    }
    const keel::f32 rem = keel::max(0.0f, availSpan - usedNonWeighted);
    if (weightSum > 0.0f) {
        for (keel::usize t = 0u; t < trackCount; ++t) {
            if (modeAt(t) == UiTrackMode::Weighted) {
                outSizes[t] = rem * (keel::max(0.001f, valAt(t)) / weightSum);
            }
        }
    }

    // 4. Prefix-sum track offsets.
    keel::f32 cursor = leadPad;
    for (keel::usize t = 0u; t < trackCount; ++t) {
        outOffsets[t] = cursor;
        cursor += outSizes[t] + gap;
    }
}

Vec2 EstimateUiNodeIntrinsicSize(
    keel::ArrayRef<UiNodeView> allNodes,
    keel::i32 figNodeId,
    const UiNodeView& node,
    ICanvas* canvas,
    keel::u32 depth = 0u
) {
    if (depth > 10u) return Vec2(100.0f, 24.0f);
    const keel::f32 fs = keel::max(9.0f, node.fontSize);
    auto measureTxt = [&](keel::StringRef s) -> Vec2 {
        if (s.empty()) return Vec2(0.0f, fs * 1.35f);
        if (canvas != nullptr) return canvas->MeasureText(s, fs);
        return Vec2(keel::as<keel::f32>(s.size()) * fs * 0.58f, fs * 1.35f);
    };

    switch (node.kind) {
        case UiWidgetKind::Lamp:
            return Vec2(20.0f, 20.0f);
        case UiWidgetKind::Slider:
        case UiWidgetKind::RangeSlider:
            return (node.orientation == 1u) ? Vec2(36.0f, 130.0f) : Vec2(140.0f, 26.0f);
        case UiWidgetKind::Switch:
        case UiWidgetKind::ToggleSwitch:
        case UiWidgetKind::RockerSwitch: {
            keel::f32 w = 52.0f;
            if (node.items.size() >= 2u) {
                w += measureTxt(node.items[0u]).x + measureTxt(node.items[1u]).x + 16.0f;
            }
            return Vec2(keel::max(72.0f, w), 24.0f);
        }
        case UiWidgetKind::Label:
        case UiWidgetKind::Hyperlink: {
            // Split multi-line label on '\n'
            keel::f32 maxLineW = 16.0f;
            keel::u32 lineCount = 1u;
            keel::usize segStart = 0u;
            for (keel::usize i = 0u; i <= node.text.size(); ++i) {
                if (i == node.text.size() || node.text[i] == '\n') {
                    const keel::StringRef line = node.text.substr(segStart, i - segStart);
                    maxLineW = keel::max(maxLineW, measureTxt(line).x);
                    if (i < node.text.size()) ++lineCount;
                    segStart = i + 1u;
                }
            }
            return Vec2(maxLineW + 6.0f, keel::max(22.0f, keel::as<keel::f32>(lineCount) * fs * 1.38f + 2.0f));
        }
        case UiWidgetKind::CheckBox:
        case UiWidgetKind::RadioButton: {
            const Vec2 tsz = measureTxt(node.text);
            return Vec2(keel::max(28.0f, tsz.x + 26.0f), keel::max(22.0f, tsz.y + 4.0f));
        }
        case UiWidgetKind::Button:
        case UiWidgetKind::StateButton:
        case UiWidgetKind::ToggleButton: {
            const Vec2 tsz = measureTxt(node.text);
            return Vec2(keel::max(72.0f, tsz.x + 24.0f), keel::max(26.0f, tsz.y + 8.0f));
        }
        case UiWidgetKind::EditFieldText:
        case UiWidgetKind::EditFieldNumeric:
        case UiWidgetKind::Spinner:
        case UiWidgetKind::DropDown:
            return Vec2(110.0f, 24.0f);
        case UiWidgetKind::ListBox:
        case UiWidgetKind::TextArea:
            return Vec2(140.0f, 84.0f);
        case UiWidgetKind::Html:
            return Vec2(260.0f, 240.0f);
        case UiWidgetKind::Table:
            return Vec2(240.0f, 140.0f);
        case UiWidgetKind::Tree:
        case UiWidgetKind::CheckBoxTree:
            return Vec2(180.0f, 150.0f);
        case UiWidgetKind::Axes:
            return Vec2(260.0f, 185.0f);
        case UiWidgetKind::Image:
            return Vec2(
                node.imageWidth > 0u ? keel::as<keel::f32>(node.imageWidth) : 100.0f,
                node.imageHeight > 0u ? keel::as<keel::f32>(node.imageHeight) : 100.0f
            );
        case UiWidgetKind::GridLayout: {
            keel::Array<keel::i32> r0, r1, c0, c1;
            keel::Array<keel::f32> iw, ih;
            keel::usize maxR = keel::max<keel::usize>(1u, node.rowTracks.size());
            keel::usize maxC = keel::max<keel::usize>(1u, node.colTracks.size());
            for (keel::usize i = 0u; i < allNodes.size(); ++i) {
                const UiNodeView& ch = allNodes[i];
                if (!ch.visible || !IsLayoutChildKind(ch.kind) || !IsParentMatch(ch.parentId, node.nodeId, figNodeId)) continue;
                const keel::i32 rs = keel::max(1, ch.gridRowStart);
                const keel::i32 re = keel::max(rs, ch.gridRowEnd);
                const keel::i32 cs = keel::max(1, ch.gridColStart);
                const keel::i32 ce = keel::max(cs, ch.gridColEnd);
                maxR = keel::max(maxR, keel::as<keel::usize>(re));
                maxC = keel::max(maxC, keel::as<keel::usize>(ce));
                const Vec2 csz = EstimateUiNodeIntrinsicSize(allNodes, figNodeId, ch, canvas, depth + 1u);
                r0.push_back(rs - 1);
                r1.push_back(re - 1);
                c0.push_back(cs - 1);
                c1.push_back(ce - 1);
                iw.push_back(csz.x);
                ih.push_back(csz.y);
            }
            keel::Array<keel::f32> colOff, colSz, rowOff, rowSz;
            // Assign minimal 32px floor to weighted columns/rows when estimating intrinsic size of a 'fit'-wrapped grid.
            Solve1DTracks(0.0f, node.colSpacing, node.padLeft, node.padRight, node.colTracks, maxC,
                          c0.data(), c1.data(), iw.data(), iw.size(), colOff, colSz);
            Solve1DTracks(0.0f, node.rowSpacing, node.padTop, node.padBottom, node.rowTracks, maxR,
                          r0.data(), r1.data(), ih.data(), ih.size(), rowOff, rowSz);
            keel::f32 sumW = node.padLeft + node.padRight + (maxC > 1u ? node.colSpacing * keel::as<keel::f32>(maxC - 1u) : 0.0f);
            for (keel::usize c = 0u; c < maxC; ++c) {
                const UiTrackMode m = (c < node.colTracks.size()) ? node.colTracks[c].mode : UiTrackMode::Weighted;
                sumW += (m == UiTrackMode::Weighted) ? 48.0f : colSz[c];
            }
            keel::f32 sumH = node.padTop + node.padBottom + (maxR > 1u ? node.rowSpacing * keel::as<keel::f32>(maxR - 1u) : 0.0f);
            for (keel::usize r = 0u; r < maxR; ++r) {
                const UiTrackMode m = (r < node.rowTracks.size()) ? node.rowTracks[r].mode : UiTrackMode::Weighted;
                sumH += (m == UiTrackMode::Weighted) ? 26.0f : rowSz[r];
            }
            return Vec2(keel::max(40.0f, sumW), keel::max(26.0f, sumH));
        }
        case UiWidgetKind::Panel:
        case UiWidgetKind::ButtonGroup: {
            const keel::f32 hdr = node.title.empty() ? 0.0f : kPanelHeaderHeightDp;
            const keel::f32 bw = node.borderOn ? 2.0f : 0.0f;
            for (keel::usize i = 0u; i < allNodes.size(); ++i) {
                const UiNodeView& ch = allNodes[i];
                if (ch.visible && ch.kind == UiWidgetKind::GridLayout && IsParentMatch(ch.parentId, node.nodeId, figNodeId)) {
                    const Vec2 gsz = EstimateUiNodeIntrinsicSize(allNodes, figNodeId, ch, canvas, depth + 1u);
                    return Vec2(gsz.x + bw, gsz.y + hdr + bw);
                }
            }
            return Vec2(keel::max(80.0f, node.posWidth), keel::max(40.0f, node.posHeight));
        }
        case UiWidgetKind::TabGroup:
            return Vec2(keel::max(140.0f, node.posWidth), keel::max(100.0f, node.posHeight));
        default:
            return Vec2(keel::max(40.0f, node.posWidth), keel::max(22.0f, node.posHeight));
    }
}

struct StageChildSlot {
    const UiNodeView* view = nullptr;
    detail::Node* slotNode = nullptr;
};

struct UiClientStagePayload {
    keel::ArrayRef<UiNodeView> allNodes{};
    keel::i32 figNodeId = -1;
    keel::i32 containerNodeId = -1;
    bool isGridContainer = false;
    const UiNodeView* gridView = nullptr;
    ICanvas* canvas = nullptr;
    StageChildSlot* slots = nullptr;
    keel::usize slotCount = 0u;
    keel::f32 scrollOffsetY = 0.0f;
};

Vec2 MeasureUiClientStage(
    const detail::Node* node,
    keel::f32 availableWidth,
    ICanvas* /*canvas*/,
    const UiTheme& /*theme*/
) noexcept {
    if (node == nullptr) return Vec2(0.0f, 0.0f);
    const keel::f32 w = (node->widthMode == SizeMode::Fixed && node->fixedWidth > 0.0f)
        ? node->fixedWidth
        : keel::max(64.0f, availableWidth);
    const keel::f32 h = (node->heightMode == SizeMode::Fixed && node->fixedHeight > 0.0f)
        ? node->fixedHeight
        : 64.0f;
    return Vec2(w, h);
}

void ArrangeUiClientStage(
    detail::Node* stageNode,
    const Rect& availableRect,
    const UiTheme& theme
) noexcept {
    if (stageNode == nullptr) return;
    stageNode->computedRect = availableRect;
    auto* payload = stageNode->As<UiClientStagePayload>();
    if (payload == nullptr || payload->slotCount == 0u) return;

    const keel::f32 cw = keel::max(0.0f, availableRect.w);
    const keel::f32 ch = keel::max(0.0f, availableRect.h);

    if (payload->isGridContainer && payload->gridView != nullptr) {
        const UiNodeView& g = *payload->gridView;
        const keel::usize n = payload->slotCount;
        keel::Array<keel::i32> r0, r1, c0, c1;
        keel::Array<keel::f32> iw, ih;
        r0.reserve(n); r1.reserve(n); c0.reserve(n); c1.reserve(n);
        iw.reserve(n); ih.reserve(n);

        keel::usize maxR = keel::max<keel::usize>(1u, g.rowTracks.size());
        keel::usize maxC = keel::max<keel::usize>(1u, g.colTracks.size());

        for (keel::usize i = 0u; i < n; ++i) {
            const UiNodeView& item = *payload->slots[i].view;
            const keel::i32 rs = keel::max(1, item.gridRowStart);
            const keel::i32 re = keel::max(rs, item.gridRowEnd);
            const keel::i32 cs = keel::max(1, item.gridColStart);
            const keel::i32 ce = keel::max(cs, item.gridColEnd);
            maxR = keel::max(maxR, keel::as<keel::usize>(re));
            maxC = keel::max(maxC, keel::as<keel::usize>(ce));
            const Vec2 isz = EstimateUiNodeIntrinsicSize(payload->allNodes, payload->figNodeId, item, payload->canvas);
            r0.push_back(rs - 1);
            r1.push_back(re - 1);
            c0.push_back(cs - 1);
            c1.push_back(ce - 1);
            iw.push_back(isz.x);
            ih.push_back(isz.y);
        }

        keel::Array<keel::f32> colOff, colSz, rowOff, rowSz;
        Solve1DTracks(cw, g.colSpacing, g.padLeft, g.padRight, g.colTracks, maxC,
                      c0.data(), c1.data(), iw.data(), n, colOff, colSz);
        Solve1DTracks(ch, g.rowSpacing, g.padTop, g.padBottom, g.rowTracks, maxR,
                      r0.data(), r1.data(), ih.data(), n, rowOff, rowSz);

        for (keel::usize i = 0u; i < n; ++i) {
            detail::Node* slotNode = payload->slots[i].slotNode;
            if (slotNode == nullptr) continue;
            const keel::usize cs0 = keel::as<keel::usize>(c0[i]);
            const keel::usize ce0 = keel::min(maxC - 1u, keel::as<keel::usize>(c1[i]));
            const keel::usize rs0 = keel::as<keel::usize>(r0[i]);
            const keel::usize re0 = keel::min(maxR - 1u, keel::as<keel::usize>(r1[i]));

            const keel::f32 lx = colOff[cs0];
            const keel::f32 ly = rowOff[rs0];
            const keel::f32 lw = (colOff[ce0] + colSz[ce0]) - lx;
            const keel::f32 lh = (rowOff[re0] + rowSz[re0]) - ly;

            const Rect slotRect(
                keel::round(availableRect.x + lx),
                keel::round(availableRect.y + ly - payload->scrollOffsetY),
                keel::max(0.0f, keel::round(lw)),
                keel::max(0.0f, keel::round(lh))
            );
            slotNode->widthMode = SizeMode::Fixed;
            slotNode->fixedWidth = slotRect.w;
            slotNode->heightMode = SizeMode::Fixed;
            slotNode->fixedHeight = slotRect.h;
            slotNode->computedRect = slotRect;
            detail::Solver::Arrange(slotNode, slotRect, theme, payload->canvas);
        }
        return;
    }

    // Position-based client container (Figure, UiPanel, UiTab, UiButtonGroup)
    for (keel::usize i = 0u; i < payload->slotCount; ++i) {
        const UiNodeView& item = *payload->slots[i].view;
        detail::Node* slotNode = payload->slots[i].slotNode;
        if (slotNode == nullptr) continue;

        Rect localR{};
        if (item.kind == UiWidgetKind::GridLayout) {
            localR = Rect(0.0f, 0.0f, cw, ch);
        } else {
            keel::f32 lx = item.posLeft;
            keel::f32 lb = item.posBottom;
            keel::f32 lw = item.posWidth;
            keel::f32 lh = item.posHeight;
            if (item.normalizedUnits) {
                lx *= cw;
                lb *= ch;
                lw *= cw;
                lh *= ch;
            }
            if (item.kind == UiWidgetKind::Slider || item.kind == UiWidgetKind::RangeSlider) {
                if (item.orientation == 1u) lw = keel::max(lw, 28.0f);
                else lh = keel::max(lh, 24.0f);
            }
            const keel::f32 ly = ch - (lb + lh);
            localR = Rect(lx, ly, keel::max(0.0f, lw), keel::max(0.0f, lh));
        }

        const Rect slotRect(
            keel::round(availableRect.x + localR.x),
            keel::round(availableRect.y + localR.y - payload->scrollOffsetY),
            keel::max(0.0f, keel::round(localR.w)),
            keel::max(0.0f, keel::round(localR.h))
        );
        slotNode->widthMode = SizeMode::Fixed;
        slotNode->fixedWidth = slotRect.w;
        slotNode->heightMode = SizeMode::Fixed;
        slotNode->fixedHeight = slotRect.h;
        slotNode->computedRect = slotRect;
        detail::Solver::Arrange(slotNode, slotRect, theme, payload->canvas);
    }
}

void EmitMenuChildrenRecursive(
    Context& ui,
    MenuScope& menu,
    keel::ArrayRef<UiNodeView> allNodes,
    keel::i32 parentMenuId,
    keel::i32 figNodeId,
    keel::Optional<IFigureHost&> host
) {
    for (keel::usize i = 0u; i < allNodes.size(); ++i) {
        const UiNodeView& item = allNodes[i];
        if (!item.visible || item.kind != UiWidgetKind::Menu || item.parentId != parentMenuId) continue;
        auto idGuard = ui.IdScope(item.nodeId);
        if (item.separatorBefore) {
            menu.Separator();
        }
        bool hasSubItems = false;
        for (keel::usize j = 0u; j < allNodes.size(); ++j) {
            if (allNodes[j].visible && allNodes[j].kind == UiWidgetKind::Menu && allNodes[j].parentId == item.nodeId) {
                hasSubItems = true;
                break;
            }
        }
        if (hasSubItems) {
            MenuItemOptions sopts;
            sopts.disabled = !item.enabled;
            if (auto sub = menu.SubMenu(item.text, sopts)) {
                EmitMenuChildrenRecursive(ui, sub, allNodes, item.nodeId, figNodeId, host);
            }
        } else {
            MenuItemOptions iopts;
            iopts.disabled = !item.enabled;
            if (!item.accelerator.empty()) {
                iopts.shortcut = ui.Format("Ctrl+{}", item.accelerator);
            }
            if (item.checked) {
                iopts.icon = Icon::Check();
            }
            if (menu.Item(item.text, iopts)) {
                if (host.has_value()) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::MenuSelected;
                    ev.figNodeId = figNodeId;
                    ev.nodeId = item.nodeId;
                    host->DispatchUiEvent(ev);
                }
            }
        }
    }
}

void AttachNodeContextMenuIfAny(
    Context& ui,
    const Response& anchorRes,
    const UiNodeView& node,
    keel::ArrayRef<UiNodeView> allNodes,
    keel::i32 figNodeId,
    keel::Optional<IFigureHost&> host
) {
    if (node.contextMenuId <= 0) return;
    const UiNodeView* cmNode = FindUiNode(allNodes, node.contextMenuId);
    if (cmNode == nullptr || cmNode->kind != UiWidgetKind::ContextMenu) return;
    if (auto cm = ContextMenuOnRightClick(ui, anchorRes, {.size = UiSize::Sm})) {
        EmitMenuChildrenRecursive(ui, cm, allNodes, cmNode->nodeId, figNodeId, host);
    }
}

/// Non-owning sub-canvas guard hosting an embedded `Context` inside `destClip` of an already-active parent `ICanvas`.
/// Keeps `MeasureText` unscaled in the virtual `[0..virtualW, 0..virtualH]` design coordinate space before `Begin()`,
/// and delegates all vector/text/clip/shader primitives through the parent backend's native `PushTransform(Transform2D)`.
class SubCanvasScope final : public ICanvas {
public:
    SubCanvasScope(
        ICanvas& inner,
        Rect destClip,
        Transform2D transform,
        keel::f32 virtualW,
        keel::f32 virtualH,
        bool suppressDraw
    ) noexcept
        : m_inner(inner)
        , m_destClip(destClip)
        , m_transform(transform)
        , m_virtualW(virtualW)
        , m_virtualH(virtualH)
        , m_suppressDraw(suppressDraw) {}

    ~SubCanvasScope() override {
        CloseScope();
    }

    SubCanvasScope(const SubCanvasScope&) = delete;
    SubCanvasScope& operator=(const SubCanvasScope&) = delete;

    void Begin(keel::u32 /*width*/, keel::u32 /*height*/, keel::f32 /*scale*/ = 1.0f) override {
        if (m_suppressDraw || m_active) return;
        m_inner.PushClip(m_destClip);
        if (!m_transform.IsIdentity()) {
            m_inner.PushTransform(m_transform);
            m_pushedTransform = true;
        }
        m_active = true;
    }

    void End() override {
        CloseScope();
    }

    [[nodiscard]] keel::f32 GetScale() const noexcept override { return m_inner.GetScale(); }
    [[nodiscard]] Transform2D GetPixelTransform() const noexcept override { return m_inner.GetPixelTransform(); }
    void SetScale(keel::f32 /*scale*/) override {}
    void PushTransform(const Transform2D& t) override {
        if (!m_suppressDraw) m_inner.PushTransform(t);
    }
    void PopTransform() override {
        if (!m_suppressDraw) m_inner.PopTransform();
    }
    [[nodiscard]] keel::StringRef GetBackendName() const noexcept override { return m_inner.GetBackendName(); }

    void Clear(Color color, keel::Optional<Rect> rect = keel::kNullOpt) override {
        if (m_suppressDraw) return;
        const Rect fillRect = rect.has_value() ? *rect : Rect(0.0f, 0.0f, m_virtualW, m_virtualH);
        m_inner.DrawRect(fillRect, color);
    }
    [[nodiscard]] bool SupportsRoundedClip() const noexcept override { return m_inner.SupportsRoundedClip(); }
    void PushClip(Rect clipRect) override {
        if (!m_suppressDraw) m_inner.PushClip(clipRect);
    }
    void PushRoundedClip(Rect clipRect, keel::f32 cornerRadius) override {
        if (!m_suppressDraw) m_inner.PushRoundedClip(clipRect, cornerRadius);
    }
    void PopClip() override {
        if (!m_suppressDraw) m_inner.PopClip();
    }

    void DrawRect(Rect rect, Color fill) override {
        if (!m_suppressDraw) m_inner.DrawRect(rect, fill);
    }
    void DrawRoundRect(Rect rect, keel::f32 radius, Color fill, Color stroke = Color(0, 0, 0, 0), keel::f32 strokeWidth = 0.0f) override {
        if (!m_suppressDraw) m_inner.DrawRoundRect(rect, radius, fill, stroke, strokeWidth);
    }
    void DrawShadow(Rect rect, keel::f32 cornerRadius, keel::f32 blurRadius, Vec2 offset = {0.0f, 4.0f}, Color color = Color(0, 0, 0, 96), keel::f32 spread = 0.0f) override {
        if (!m_suppressDraw) m_inner.DrawShadow(rect, cornerRadius, blurRadius, offset, color, spread);
    }
    [[nodiscard]] bool SupportsBackdropBlur() const noexcept override { return m_inner.SupportsBackdropBlur(); }
    void DrawGlassRect(Rect rect, keel::f32 radius, const GlassParams& params) override {
        if (!m_suppressDraw) m_inner.DrawGlassRect(rect, radius, params);
    }
    void DrawGradientRoundRect(
        Rect rect,
        keel::f32 radius,
        const Gradient& fill,
        Color stroke = Color(0, 0, 0, 0),
        keel::f32 strokeWidth = 0.0f,
        keel::Optional<const Gradient&> strokeGradient = keel::kNullOpt
    ) override {
        if (!m_suppressDraw) m_inner.DrawGradientRoundRect(rect, radius, fill, stroke, strokeWidth, strokeGradient);
    }

    Vec2 MeasureText(keel::StringRef text, keel::f32 fontSize) override {
        const ICanvas::ScopedDefaultFont fontScope(&m_inner, GetDefaultFontStyle());
        return m_inner.MeasureText(text, fontSize);
    }
    Vec2 MeasureTextStyled(keel::StringRef text, keel::f32 fontSize, FontStyle style) override {
        const ICanvas::ScopedDefaultFont fontScope(&m_inner, style);
        return m_inner.MeasureTextStyled(text, fontSize, style);
    }
    [[nodiscard]] keel::f32 GetLineHeight(keel::f32 fontSize) override {
        const ICanvas::ScopedDefaultFont fontScope(&m_inner, GetDefaultFontStyle());
        return m_inner.GetLineHeight(fontSize);
    }
    void DrawText(keel::StringRef text, Vec2 pos, keel::f32 fontSize, Color color) override {
        if (m_suppressDraw) return;
        const ICanvas::ScopedDefaultFont fontScope(&m_inner, GetDefaultFontStyle());
        m_inner.DrawText(text, pos, fontSize, color);
    }
    void DrawTextStyled(keel::StringRef text, Vec2 pos, keel::f32 fontSize, Color color, FontStyle style, keel::f32 angleDeg = 0.0f) override {
        if (!m_suppressDraw) m_inner.DrawTextStyled(text, pos, fontSize, color, style, angleDeg);
    }
    void DrawTextBox(keel::StringRef text, Rect bounds, keel::f32 fontSize, Color color, keel::f32 alignX = 0.0f, keel::f32 alignY = 0.5f) override {
        if (m_suppressDraw) return;
        const ICanvas::ScopedDefaultFont fontScope(&m_inner, GetDefaultFontStyle());
        m_inner.DrawTextBox(text, bounds, fontSize, color, alignX, alignY);
    }
    void DrawTextBoxStyled(keel::StringRef text, Rect bounds, keel::f32 fontSize, Color color, FontStyle style, keel::f32 alignX = 0.0f, keel::f32 alignY = 0.5f) override {
        if (!m_suppressDraw) m_inner.DrawTextBoxStyled(text, bounds, fontSize, color, style, alignX, alignY);
    }

    void DrawLine(Vec2 p1, Vec2 p2, Color color, keel::f32 strokeWidth = 1.0f) override {
        if (!m_suppressDraw) m_inner.DrawLine(p1, p2, color, strokeWidth);
    }
    void DrawArc(Vec2 center, keel::f32 radius, keel::f32 startAngleRad, keel::f32 endAngleRad, Color color, keel::f32 strokeWidth = 1.5f, bool roundCaps = true) override {
        if (!m_suppressDraw) m_inner.DrawArc(center, radius, startAngleRad, endAngleRad, color, strokeWidth, roundCaps);
    }
    void DrawTriangle(Vec2 p1, Vec2 p2, Vec2 p3, Color fill, Color stroke = Color(0, 0, 0, 0), keel::f32 strokeWidth = 0.0f) override {
        if (!m_suppressDraw) m_inner.DrawTriangle(p1, p2, p3, fill, stroke, strokeWidth);
    }
    void DrawTriangles(keel::ArrayRef<ColoredVertex2D> vertices) override {
        if (!m_suppressDraw) m_inner.DrawTriangles(vertices);
    }
    void DrawScene3D(const Scene3DPassDesc& scene) override {
        if (!m_suppressDraw) m_inner.DrawScene3D(scene);
    }
    void DrawPath(const VectorPath& path, const PathPaint& paint) override {
        if (!m_suppressDraw) m_inner.DrawPath(path, paint);
    }
    Vec2 GetImageSize(keel::StringRef source) override { return m_inner.GetImageSize(source); }
    bool DrawImage(keel::StringRef source, Rect destRect, keel::f32 cornerRadius = 0.0f, keel::u8 opacity = 255u) override {
        return m_suppressDraw ? false : m_inner.DrawImage(source, destRect, cornerRadius, opacity);
    }
    bool DrawImageMask(keel::StringRef source, Rect destRect, Color tint, keel::f32 cornerRadius = 0.0f) override {
        return m_suppressDraw ? false : m_inner.DrawImageMask(source, destRect, tint, cornerRadius);
    }
    bool DrawPixels(PixelRef pixels, Rect destRect, keel::f32 cornerRadius = 0.0f, keel::u8 opacity = 255u) override {
        return m_suppressDraw ? false : m_inner.DrawPixels(pixels, destRect, cornerRadius, opacity);
    }
    [[nodiscard]] bool IsCachedPixelsValid(keel::u64 cacheKey, keel::u64 generation, keel::u32 width = 0u, keel::u32 height = 0u) const noexcept override {
        return m_inner.IsCachedPixelsValid(cacheKey, generation, width, height);
    }
    bool DrawCachedPixels(keel::u64 cacheKey, keel::u64 generation, PixelRef pixels, Rect destRect, keel::f32 cornerRadius = 0.0f, keel::u8 opacity = 255u) override {
        return m_suppressDraw ? false : m_inner.DrawCachedPixels(cacheKey, generation, pixels, destRect, cornerRadius, opacity);
    }
    void DrawTexture(keel::u64 textureId, Rect destRect, keel::Optional<Rect> srcRect = keel::kNullOpt, Color tint = Color(255, 255, 255, 255)) override {
        if (!m_suppressDraw) m_inner.DrawTexture(textureId, destRect, srcRect, tint);
    }

private:
    void CloseScope() noexcept {
        if (!m_active) return;
        if (m_pushedTransform) {
            m_inner.PopTransform();
            m_pushedTransform = false;
        }
        m_inner.PopClip();
        m_active = false;
    }

    ICanvas& m_inner;
    Rect m_destClip{};
    Transform2D m_transform{};
    keel::f32 m_virtualW = 0.0f;
    keel::f32 m_virtualH = 0.0f;
    bool m_suppressDraw = false;
    bool m_active = false;
    bool m_pushedTransform = false;
};

} // namespace

void UiFigurePresenter::Reset() noexcept {
    m_lastFigNodeId = -1;
    m_figMouseDragging = false;
    m_lastFigMousePt = Vec2{-1.0f, -1.0f};
    m_axesCanvases.clear();
    m_controlStates.clear();
}

FigureCanvas& UiFigurePresenter::GetOrCreateAxesCanvas(keel::i32 axesNodeId) {
    for (keel::usize i = 0u; i < m_axesCanvases.size(); ++i) {
        if (m_axesCanvases[i].axesNodeId == axesNodeId && m_axesCanvases[i].canvas) {
            return *m_axesCanvases[i].canvas;
        }
    }
    EmbeddedAxesSlot slot;
    slot.axesNodeId = axesNodeId;
    slot.canvas = keel::make_unique<FigureCanvas>();
    FigureCanvas& ref = *slot.canvas;
    m_axesCanvases.push_back(keel::move(slot));
    return ref;
}

UiFigurePresenter::ControlStateEntry& UiFigurePresenter::GetOrCreateControlState(keel::i32 figNodeId, keel::i32 nodeId) {
    for (keel::usize i = 0u; i < m_controlStates.size(); ++i) {
        if (m_controlStates[i].figNodeId == figNodeId && m_controlStates[i].nodeId == nodeId) {
            return m_controlStates[i];
        }
    }
    m_controlStates.push_back(ControlStateEntry{});
    ControlStateEntry& st = m_controlStates.back();
    st.figNodeId = figNodeId;
    st.nodeId = nodeId;
    return st;
}

void UiFigurePresenter::Render(
    Context& ui,
    const FigureSceneView& rawScene,
    const UiFigurePresenterOptions& opts
) {
    if (rawScene.figNodeId != m_lastFigNodeId) {
        m_lastFigNodeId = rawScene.figNodeId;
        m_figMouseDragging = false;
        m_lastFigMousePt = Vec2{-1.0f, -1.0f};
        m_axesCanvases.clear();
        m_controlStates.clear();
    }

    const Color figBg = rawScene.bgColor;
    const bool isDarkFig = figBg.IsDarkSurface();
    const Color appAccent = isDarkFig ? Color(28u, 134u, 214u, 255u) : Color(0u, 114u, 189u, 255u);
    const Color panelBorderCol = isDarkFig ? Color(62u, 70u, 86u, 255u) : Color(196u, 196u, 196u, 255u);
    const Color panelDividerCol = isDarkFig ? Color(52u, 58u, 72u, 255u) : Color(216u, 216u, 216u, 255u);
    const Color defaultInkCol = isDarkFig ? Color(230u, 235u, 242u, 255u) : Color(33u, 33u, 33u, 255u);

    auto zoneGuard = ui.Zone(ZoneOptions{
        .mode = isDarkFig ? ThemeMode::Dark : ThemeMode::Light,
        .accent = appAccent,
        .radiusScale = 0.55f,
        .shadowIntensity = 0.08f
    });

    auto dispatch = [&](const UiEventPayload& ev) {
        if (opts.host.has_value()) {
            opts.host->DispatchUiEvent(ev);
            ui.RequestRepaint(2);
        }
    };
    bool anyHtmlPointerCaptured = false;

    auto renderTreeChildrenRecursive = [&](auto& self, TreeViewScope& treeScope, keel::i32 parentTreeId, bool isCheckboxTree, keel::i32 selectedTreeNodeId, keel::u32 depth) -> void {
        if (depth > 16u) return;
        for (keel::usize i = 0u; i < rawScene.uiNodes.size(); ++i) {
            const UiNodeView& tn = rawScene.uiNodes[i];
            if (!tn.visible || tn.kind != UiWidgetKind::TreeNode || tn.parentId != parentTreeId) continue;
            auto idScope = ui.IdScope(tn.nodeId);

            bool hasChildNodes = false;
            for (keel::usize j = 0u; j < rawScene.uiNodes.size(); ++j) {
                if (rawScene.uiNodes[j].visible && rawScene.uiNodes[j].kind == UiWidgetKind::TreeNode &&
                    rawScene.uiNodes[j].parentId == tn.nodeId) {
                    hasChildNodes = true;
                    break;
                }
            }

            TreeItemOptions tiOpts;
            tiOpts.text = tn.text;
            tiOpts.selected = (tn.nodeId == selectedTreeNodeId);
            tiOpts.disabled = !tn.enabled;
            bool checkedLocal = tn.checked;
            if (isCheckboxTree) {
                tiOpts.checked = checkedLocal;
            }

            if (hasChildNodes) {
                bool openLocal = tn.expanded;
                auto itemScope = treeScope.Item(openLocal, tiOpts);
                if (itemScope.toggled && openLocal != tn.expanded) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SetTreeNodeExpanded;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = tn.nodeId;
                    ev.boolVal = openLocal;
                    dispatch(ev);
                }
                if (isCheckboxTree && itemScope.checkChanged) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::ToggleTreeNodeCheck;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = tn.nodeId;
                    ev.boolVal = checkedLocal;
                    dispatch(ev);
                }
                if (itemScope.response.clicked && !itemScope.toggled && !itemScope.checkChanged) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SelectTreeNode;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = tn.nodeId;
                    dispatch(ev);
                }
                AttachNodeContextMenuIfAny(ui, itemScope.response, tn, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                if (itemScope) {
                    self(self, treeScope, tn.nodeId, isCheckboxTree, selectedTreeNodeId, depth + 1u);
                }
            } else {
                auto leafScope = treeScope.Leaf(tiOpts);
                if (isCheckboxTree && leafScope.checkChanged) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::ToggleTreeNodeCheck;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = tn.nodeId;
                    ev.boolVal = checkedLocal;
                    dispatch(ev);
                }
                if (leafScope.response.clicked && !leafScope.checkChanged) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SelectTreeNode;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = tn.nodeId;
                    dispatch(ev);
                }
                AttachNodeContextMenuIfAny(ui, leafScope.response, tn, rawScene.uiNodes, rawScene.figNodeId, opts.host);
            }
        }
    };

    auto renderWidgetOrContainer = [&](auto& self, const UiNodeView& node, Color surfaceBg, keel::u32 depth) -> void {
        if (depth > 14u) return;
        const UiTheme& theme = ui.GetTheme();
        const ThemePalette& pal = theme.palette;
        const Color nodeBg = node.hasBgColor ? node.bgColor : surfaceBg;
        const Color nodeFg = node.hasFgColor ? node.fgColor : defaultInkCol;
        const FontStyle nodeFontStyle = (node.fontBold && node.fontItalic) ? FontStyle::BoldItalic
            : (node.fontBold ? FontStyle::Bold : (node.fontItalic ? FontStyle::Italic : FontStyle::Regular));

        auto emitClientStage = [&](keel::i32 containerId, bool isGrid, const UiNodeView* gridPtr, Color stageBg) {
            keel::Array<const UiNodeView*> visChildren;
            for (keel::usize i = 0u; i < rawScene.uiNodes.size(); ++i) {
                const UiNodeView& ch = rawScene.uiNodes[i];
                if (!ch.visible || !IsLayoutChildKind(ch.kind)) continue;
                if (!IsParentMatch(ch.parentId, containerId, rawScene.figNodeId)) continue;
                visChildren.push_back(&ch);
            }

            if (auto stageScope = Box(ui, {
                .direction = FlexDirection::Column,
                .gap = 0.0f,
                .padding = Padding::All(0.0f),
                .width = SizeMode::Stretch,
                .height = SizeMode::Stretch,
                .background = StateColor{stageBg},
                .clipChildren = true
            })) {
                detail::Node* stageNode = stageScope.GetNode();
                StageChildSlot* slotSlice = visChildren.empty()
                    ? nullptr
                    : ui.GetArena().alloc_array<StageChildSlot>(visChildren.size());

                for (keel::usize i = 0u; i < visChildren.size(); ++i) {
                    const UiNodeView& childView = *visChildren[i];
                    auto childIdGuard = ui.IdScope(childView.nodeId);

                    const bool centerVertically = (
                        childView.kind == UiWidgetKind::CheckBox ||
                        childView.kind == UiWidgetKind::RadioButton ||
                        childView.kind == UiWidgetKind::Switch ||
                        childView.kind == UiWidgetKind::ToggleSwitch ||
                        childView.kind == UiWidgetKind::RockerSwitch ||
                        ((childView.kind == UiWidgetKind::Slider || childView.kind == UiWidgetKind::RangeSlider) && childView.orientation == 0u)
                    );
                    const bool centerHorizontally = (
                        (childView.kind == UiWidgetKind::Slider || childView.kind == UiWidgetKind::RangeSlider) && childView.orientation == 1u
                    );

                    if (auto slotScope = Box(ui, {
                        .direction = FlexDirection::Column,
                        .gap = 0.0f,
                        .padding = Padding::All(0.0f),
                        .align = centerHorizontally ? Alignment::Center : Alignment::Stretch,
                        .justify = centerVertically ? Justify::Center : Justify::Start,
                        .width = SizeMode::Stretch,
                        .height = SizeMode::Stretch,
                        .clipChildren = true
                    })) {
                        slotSlice[i].view = &childView;
                        slotSlice[i].slotNode = slotScope.GetNode();
                        self(self, childView, stageBg, depth + 1u);
                    }
                }

                if (stageNode != nullptr) {
                    auto* payload = ui.AllocPayload<UiClientStagePayload>(UiClientStagePayload{
                        .allNodes = rawScene.uiNodes,
                        .figNodeId = rawScene.figNodeId,
                        .containerNodeId = containerId,
                        .isGridContainer = isGrid,
                        .gridView = gridPtr,
                        .canvas = ui.GetCanvas(),
                        .slots = slotSlice,
                        .slotCount = visChildren.size(),
                        .scrollOffsetY = 0.0f
                    });
                    stageNode->SetPayload(payload);
                    stageNode->measureFn = &MeasureUiClientStage;
                    stageNode->arrangeFn = &ArrangeUiClientStage;
                }
            }
        };

        switch (node.kind) {
            case UiWidgetKind::GridLayout: {
                emitClientStage(node.nodeId, true, &node, nodeBg);
                break;
            }

            case UiWidgetKind::Panel:
            case UiWidgetKind::ButtonGroup: {
                const Border bdr = node.borderOn
                    ? Border::Solid(1.0f, StateColor{panelBorderCol}, 2.5f)
                    : Border::None();
                if (auto panelBox = Box(ui, {
                    .direction = FlexDirection::Column,
                    .gap = 0.0f,
                    .padding = Padding::All(0.0f),
                    .width = SizeMode::Stretch,
                    .height = SizeMode::Stretch,
                    .background = StateColor{nodeBg},
                    .border = bdr,
                    .clipChildren = true,
                    .disabled = !node.enabled
                })) {
                    if (!node.title.empty()) {
                        const keel::StringRef titleRef = ui.AllocString(node.title);
                        const keel::f32 tfs = keel::clamp(node.fontSize, 9.0f, 22.0f);
                        const keel::f32 ax = (node.titlePosition == 1u) ? 0.5f : ((node.titlePosition == 2u) ? 1.0f : 0.0f);
                        const Color hdrBg = isDarkFig
                            ? Color(keel::as<keel::u8>(keel::min<keel::u32>(255u, nodeBg.r + 8u)),
                                    keel::as<keel::u8>(keel::min<keel::u32>(255u, nodeBg.g + 8u)),
                                    keel::as<keel::u8>(keel::min<keel::u32>(255u, nodeBg.b + 10u)), 255u)
                            : Color(keel::as<keel::u8>(keel::max<keel::i32>(0, keel::as<keel::i32>(nodeBg.r) - 6)),
                                    keel::as<keel::u8>(keel::max<keel::i32>(0, keel::as<keel::i32>(nodeBg.g) - 6)),
                                    keel::as<keel::u8>(keel::max<keel::i32>(0, keel::as<keel::i32>(nodeBg.b) - 6)), 255u);
                        const Response hdrRes = CanvasWidget(
                            ui,
                            {
                                .intrinsicSize = Vec2(80.0f, kPanelHeaderHeightDp),
                                .contentHash = keel::hash_args(node.nodeId, titleRef, tfs, node.fontBold, node.titlePosition, nodeFg, hdrBg),
                                .width = SizeMode::Stretch,
                                .height = kPanelHeaderHeightDp
                            },
                            [titleRef, tfs, ax, nodeFontStyle, nodeFg, hdrBg, panelDividerCol](ICanvas& canvas, Rect bounds, const Response&, const UiTheme&) {
                                canvas.DrawRect(bounds, hdrBg);
                                canvas.DrawLine(
                                    Vec2(bounds.x, bounds.Bottom() - 0.5f),
                                    Vec2(bounds.Right(), bounds.Bottom() - 0.5f),
                                    panelDividerCol,
                                    1.0f
                                );
                                const Rect textR(bounds.x + 8.0f, bounds.y + 1.0f, keel::max(4.0f, bounds.w - 16.0f), bounds.h - 2.0f);
                                canvas.DrawTextBoxStyled(titleRef, textR, tfs, nodeFg, nodeFontStyle, ax, 0.5f);
                            }
                        );
                        AttachNodeContextMenuIfAny(ui, hdrRes, node, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                    }
                    emitClientStage(node.nodeId, false, nullptr, nodeBg);
                }
                break;
            }

            case UiWidgetKind::TabGroup: {
                keel::Array<const UiNodeView*> tabs;
                keel::Array<TabItem> tabItems;
                keel::i32 activeTabIdx = 0;
                for (keel::usize i = 0u; i < rawScene.uiNodes.size(); ++i) {
                    const UiNodeView& ch = rawScene.uiNodes[i];
                    if (ch.visible && ch.kind == UiWidgetKind::Tab && ch.parentId == node.nodeId) {
                        if (ch.nodeId == node.selectedNodeId) {
                            activeTabIdx = keel::as<keel::i32>(tabs.size());
                        }
                        tabs.push_back(&ch);
                        TabItem ti;
                        ti.text = ch.title.empty() ? keel::StringRef("Tab") : ch.title;
                        if (!ch.tooltip.empty()) ti.tooltip = ch.tooltip;
                        tabItems.push_back(ti);
                    }
                }

                if (auto tgBox = Box(ui, {
                    .direction = FlexDirection::Column,
                    .gap = 0.0f,
                    .padding = Padding::All(0.0f),
                    .width = SizeMode::Stretch,
                    .height = SizeMode::Stretch,
                    .background = StateColor{surfaceBg},
                    .border = Border::Solid(1.0f, StateColor{panelBorderCol}, 2.5f),
                    .clipChildren = true
                })) {
                    if (!tabs.empty()) {
                        keel::i32 selIdx = activeTabIdx;
                        TabBarOptions tbOpts;
                        tbOpts.style = TabBarStyle::Card;
                        tbOpts.size = UiSize::Sm;
                        tbOpts.showSeparator = true;
                        const TabBarResponse tbRes = TabBar(ui, selIdx, tabItems.as_ref(), tbOpts);
                        if (tbRes.changed && selIdx >= 0 && keel::as<keel::usize>(selIdx) < tabs.size()) {
                            UiEventPayload ev;
                            ev.kind = UiEventKind::SelectTab;
                            ev.figNodeId = rawScene.figNodeId;
                            ev.nodeId = tabs[keel::as<keel::usize>(selIdx)]->nodeId;
                            ev.index1 = selIdx + 1;
                            dispatch(ev);
                        }
                        const UiNodeView& activeTab = *tabs[keel::as<keel::usize>(keel::clamp<keel::i32>(activeTabIdx, 0, keel::as<keel::i32>(tabs.size()) - 1))];
                        const Color tabBg = activeTab.hasBgColor ? activeTab.bgColor : surfaceBg;
                        emitClientStage(activeTab.nodeId, false, nullptr, tabBg);
                    }
                }
                break;
            }

            case UiWidgetKind::Axes: {
                const AxesSceneView* axPtr = FindAxesNode(rawScene.axes, node.nodeId);
                if (axPtr == nullptr) {
                    keel::discard(Box(ui, {
                        .width = SizeMode::Stretch,
                        .height = SizeMode::Stretch,
                        .background = StateColor{surfaceBg}
                    }));
                    break;
                }
                AxesSceneView singleAx = *axPtr;
                singleAx.posLeft = 0.02;
                singleAx.posBottom = 0.02;
                singleAx.posWidth = 0.96;
                singleAx.posHeight = 0.96;
                singleAx.posIsOuterSlot = true;

                AxesSceneView* axSlice = ui.GetArena().alloc_array<AxesSceneView>(1u);
                axSlice[0u] = singleAx;

                FigureSceneView singleScene = rawScene;
                singleScene.isUiFigure = false;
                singleScene.uiNodes = {};
                singleScene.uiDialogs = {};
                singleScene.annotations = {};
                singleScene.superTitle = {};
                singleScene.superTitleVisible = false;
                singleScene.bgColor = surfaceBg;
                singleScene.currentAxesId = singleAx.nodeId;
                singleScene.axes = keel::ArrayRef<AxesSceneView>(axSlice, 1u);

                if (opts.offscreenPreview) {
                    const FigureSceneView* scenePtr = ui.AllocPayload<FigureSceneView>(singleScene);
                    const bool skipMeasurePaint = opts.measureOnly;
                    keel::discard(CanvasWidget(
                        ui,
                        {
                            .intrinsicSize = Vec2(260.0f, 185.0f),
                            .contentHash = keel::hash_args(node.nodeId, rawScene.sceneGeneration, surfaceBg),
                            .width = SizeMode::Stretch,
                            .height = SizeMode::Stretch
                        },
                        [scenePtr, skipMeasurePaint](ICanvas& canvas, Rect bounds, const Response&, const UiTheme&) {
                            if (skipMeasurePaint || bounds.w < 8.0f || bounds.h < 8.0f) return;
                            keel::Arena localArena(256u * 1024u);
                            const FigureSceneView fin = SceneFinalizer::FinalizeFigure(
                                *scenePtr,
                                localArena,
                                keel::max<keel::u32>(64u, keel::as<keel::u32>(bounds.w)),
                                true
                            );
                            AxesInteractiveState st;
                            st.axesNodeId = fin.axes[0u].nodeId;
                            st.SyncFromSceneIfIdle(fin.axes[0u]);
                            const keel::ArrayRef<AxesInteractiveState> stRef(&st, 1u);
                            Rect superR{};
                            keel::Array<ResolvedAxesBox> boxes;
                            AxesLayout::ComputeFigureLayout(fin, stRef, bounds, &canvas, superR, boxes);
                            FigurePainter::PaintBaseScene(canvas, bounds, fin, stRef, boxes.as_ref(), superR);
                        }
                    ));
                } else {
                    FigureCanvas& axCanvas = GetOrCreateAxesCanvas(singleAx.nodeId);
                    FigureCanvasOptions copts;
                    copts.showToolbar = false;
                    copts.hostConnected = opts.hostConnected;
                    copts.disableDragInteraction = rawScene.hasWindowMouseCallbacks;
                    copts.width = SizeMode::Stretch;
                    copts.height = SizeMode::Stretch;
                    copts.border = Border{.width = 0.0f, .radius = 0.0f};
                    copts.host = opts.host;
                    keel::discard(axCanvas.Render(ui, singleScene, copts));
                }
                break;
            }

            case UiWidgetKind::Button:
            case UiWidgetKind::StateButton:
            case UiWidgetKind::ToggleButton: {
                ButtonOptions bopts;
                bopts.text = UiText(node.text, node.hasFgColor ? StateColor{node.fgColor} : StateColor{});
                bopts.align = (node.hAlign == 0u) ? Alignment::Start : ((node.hAlign == 2u) ? Alignment::End : Alignment::Center);
                bopts.disabled = !node.enabled;
                bopts.size = UiSize::Sm;
                bopts.width = SizeMode::Stretch;
                bopts.height = SizeMode::Stretch;
                if (!node.tooltip.empty()) bopts.tooltip = node.tooltip;
                if (node.kind == UiWidgetKind::StateButton || node.kind == UiWidgetKind::ToggleButton) {
                    bopts.active = node.boolVal;
                    if (node.boolVal && !node.hasBgColor) {
                        bopts.variant = UiVariant::Primary;
                    }
                }
                if (node.hasBgColor) {
                    bopts.background = StateColor{node.bgColor};
                }
                const Response res = Button(ui, bopts);
                AttachNodeContextMenuIfAny(ui, res, node, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                if (res.clicked) {
                    UiEventPayload ev;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    if (node.kind == UiWidgetKind::Button) {
                        ev.kind = UiEventKind::ButtonPush;
                    } else {
                        ev.kind = UiEventKind::ToggleValue;
                        ev.boolVal = !node.boolVal;
                    }
                    dispatch(ev);
                }
                break;
            }

            case UiWidgetKind::Label: {
                const keel::StringRef txtRef = ui.AllocString(node.text);
                const keel::f32 fs = keel::clamp(node.fontSize, 8.0f, 48.0f);
                const keel::f32 ax = (node.hAlign == 1u) ? 0.5f : ((node.hAlign == 2u) ? 1.0f : 0.0f);
                const keel::f32 ay = (node.vAlign == 0u) ? 0.0f : ((node.vAlign == 2u) ? 1.0f : 0.5f);
                const bool paintBg = node.hasBgColor;
                const bool wordWrap = node.wordWrap;
                CanvasWidgetOptions cwOpts;
                cwOpts.intrinsicSize = Vec2(80.0f, 22.0f);
                cwOpts.contentHash = keel::hash_args(node.nodeId, txtRef, fs, ax, ay, nodeFontStyle, nodeFg, paintBg, nodeBg, wordWrap);
                cwOpts.width = SizeMode::Stretch;
                cwOpts.height = SizeMode::Stretch;
                cwOpts.disabled = !node.enabled;
                if (!node.tooltip.empty()) cwOpts.tooltip = node.tooltip;

                const bool labelDisabled = !node.enabled;
                const Response res = CanvasWidget(
                    ui,
                    cwOpts,
                    [txtRef, fs, ax, ay, nodeFontStyle, nodeFg, paintBg, nodeBg, wordWrap, labelDisabled](ICanvas& canvas, Rect bounds, const Response&, const UiTheme&) {
                        if (paintBg) {
                            canvas.DrawRect(bounds, nodeBg);
                        }
                        if (txtRef.empty() || bounds.w < 2.0f || bounds.h < 2.0f) return;
                        const Color ink = labelDisabled ? nodeFg.WithAlpha(128u) : nodeFg;
                        const Rect padR(bounds.x + 2.0f, bounds.y + 1.0f, keel::max(2.0f, bounds.w - 4.0f), keel::max(2.0f, bounds.h - 2.0f));

                        // Split explicit '\n' lines and optionally soft-wrap words to padR.w
                        keel::Array<keel::String> lines;
                        keel::usize segStart = 0u;
                        for (keel::usize i = 0u; i <= txtRef.size(); ++i) {
                            if (i < txtRef.size() && txtRef[i] != '\n') continue;
                            const keel::StringRef para = txtRef.substr(segStart, i - segStart);
                            segStart = i + 1u;
                            if (!wordWrap || para.empty() || canvas.MeasureTextStyled(para, fs, nodeFontStyle).x <= padR.w + 1.0f) {
                                lines.push_back(keel::String::from(para));
                                continue;
                            }
                            keel::String curLine;
                            keel::usize wPos = 0u;
                            while (wPos < para.size()) {
                                while (wPos < para.size() && para[wPos] == ' ') ++wPos;
                                if (wPos >= para.size()) break;
                                keel::usize wEnd = wPos;
                                while (wEnd < para.size() && para[wEnd] != ' ') ++wEnd;
                                const keel::StringRef word = para.substr(wPos, wEnd - wPos);
                                keel::String cand = curLine.empty()
                                    ? keel::String::from(word)
                                    : keel::format("{} {}", curLine, word);
                                if (!curLine.empty() && canvas.MeasureTextStyled(cand.as_ref(), fs, nodeFontStyle).x > padR.w) {
                                    lines.push_back(keel::move(curLine));
                                    curLine = keel::String::from(word);
                                } else {
                                    curLine = keel::move(cand);
                                }
                                wPos = wEnd;
                            }
                            if (!curLine.empty()) lines.push_back(keel::move(curLine));
                        }

                        if (lines.size() <= 1u) {
                            const keel::StringRef single = lines.empty() ? txtRef : lines[0u].as_ref();
                            canvas.DrawTextBoxStyled(single, padR, fs, ink, nodeFontStyle, ax, ay);
                        } else {
                            const keel::f32 lineH = keel::max(fs * 1.28f, canvas.GetLineHeight(fs));
                            const keel::f32 blockH = keel::as<keel::f32>(lines.size()) * lineH;
                            const keel::f32 startY = padR.y + keel::max(0.0f, (padR.h - blockH) * ay);
                            for (keel::usize li = 0u; li < lines.size(); ++li) {
                                const Rect lr(padR.x, startY + keel::as<keel::f32>(li) * lineH, padR.w, lineH);
                                if (lr.y > padR.Bottom()) break;
                                canvas.DrawTextBoxStyled(lines[li].as_ref(), lr, fs, ink, nodeFontStyle, ax, 0.5f);
                            }
                        }
                    }
                );
                AttachNodeContextMenuIfAny(ui, res, node, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                break;
            }

            case UiWidgetKind::Hyperlink: {
                const keel::StringRef txtRef = ui.AllocString(node.text.empty() ? node.url : node.text);
                const keel::f32 fs = keel::clamp(node.fontSize, 8.0f, 36.0f);
                const keel::f32 ax = (node.hAlign == 1u) ? 0.5f : ((node.hAlign == 2u) ? 1.0f : 0.0f);
                const Color linkCol = node.hasFgColor ? node.fgColor : appAccent;
                CanvasWidgetOptions cwOpts;
                cwOpts.intrinsicSize = Vec2(90.0f, 22.0f);
                cwOpts.cursor = CursorType::Pointer;
                cwOpts.contentHash = keel::hash_args(node.nodeId, txtRef, fs, linkCol);
                cwOpts.width = SizeMode::Stretch;
                cwOpts.height = SizeMode::Stretch;
                cwOpts.disabled = !node.enabled;
                if (!node.tooltip.empty()) cwOpts.tooltip = node.tooltip;
                else if (!node.url.empty()) cwOpts.tooltip = node.url;

                const bool linkDisabled = !node.enabled;
                const Response res = CanvasWidget(
                    ui,
                    cwOpts,
                    [txtRef, fs, ax, nodeFontStyle, linkCol, linkDisabled](ICanvas& canvas, Rect bounds, const Response& st, const UiTheme&) {
                        const Color c = linkDisabled ? linkCol.WithAlpha(120u) : linkCol;
                        canvas.DrawTextBoxStyled(txtRef, bounds, fs, c, nodeFontStyle, ax, 0.5f);
                        if (st.hovered && !linkDisabled && !txtRef.empty()) {
                            const Vec2 tsz = canvas.MeasureTextStyled(txtRef, fs, nodeFontStyle);
                            const keel::f32 ux = bounds.x + (bounds.w - tsz.x) * ax;
                            const keel::f32 uy = bounds.Center().y + fs * 0.48f;
                            canvas.DrawLine(Vec2(ux, uy), Vec2(ux + keel::min(bounds.w, tsz.x), uy), c, 1.0f);
                        }
                    }
                );
                if (res.clicked) {
                    if (!node.url.empty()) ui.OpenUrl(node.url);
                    UiEventPayload ev;
                    ev.kind = UiEventKind::ButtonPush;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    dispatch(ev);
                }
                break;
            }

            case UiWidgetKind::CheckBox: {
                bool checked = node.boolVal;
                CheckboxOptions copts;
                copts.disabled = !node.enabled;
                copts.size = UiSize::Sm;
                if (!node.tooltip.empty()) copts.tooltip = node.tooltip;
                const Response res = Checkbox(ui, UiText(node.text, node.hasFgColor ? StateColor{node.fgColor} : StateColor{}), checked, copts);
                AttachNodeContextMenuIfAny(ui, res, node, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                if (res.changed) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::ToggleValue;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.boolVal = checked;
                    dispatch(ev);
                }
                break;
            }

            case UiWidgetKind::RadioButton: {
                bool selected = node.boolVal;
                RadioOptions ropts;
                ropts.disabled = !node.enabled;
                ropts.size = UiSize::Sm;
                if (!node.tooltip.empty()) ropts.tooltip = node.tooltip;
                const Response res = Radio(ui, UiText(node.text, node.hasFgColor ? StateColor{node.fgColor} : StateColor{}), selected, ropts);
                AttachNodeContextMenuIfAny(ui, res, node, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                if (res.clicked && !node.boolVal) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::ToggleValue;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.boolVal = true;
                    dispatch(ev);
                }
                break;
            }

            case UiWidgetKind::Switch:
            case UiWidgetKind::ToggleSwitch:
            case UiWidgetKind::RockerSwitch: {
                bool onState = (node.selectedIndex1 >= 2);
                SwitchOptions sopts;
                sopts.disabled = !node.enabled;
                sopts.size = UiSize::Sm;
                sopts.symmetric = true;
                if (node.items.size() >= 1u) sopts.textLeft = node.items[0u];
                if (node.items.size() >= 2u) sopts.textRight = node.items[1u];
                if (!node.tooltip.empty()) sopts.tooltip = node.tooltip;
                const Response res = Switch(ui, onState, sopts);
                AttachNodeContextMenuIfAny(ui, res, node, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                if (res.changed) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SelectIndex;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.index1 = onState ? 2 : 1;
                    dispatch(ev);
                }
                break;
            }

            case UiWidgetKind::Slider: {
                ControlStateEntry& cst = GetOrCreateControlState(rawScene.figNodeId, node.nodeId);
                if (!cst.initialized || (!cst.wasActive && keel::abs(cst.lastSceneScalar - node.scalarVal) > 1e-12)) {
                    cst.liveScalar = node.scalarVal;
                    cst.lastSceneScalar = node.scalarVal;
                    cst.initialized = true;
                }
                const keel::f64 lo = node.minVal;
                const keel::f64 hi = (node.maxVal > node.minVal) ? node.maxVal : (node.minVal + 1.0);
                SliderOptions sopts;
                sopts.orientation = (node.orientation == 1u) ? Orientation::Vertical : Orientation::Horizontal;
                sopts.disabled = !node.enabled;
                sopts.size = UiSize::Sm;
                sopts.showValue = false;
                if (sopts.orientation == Orientation::Horizontal) {
                    sopts.width = SizeMode::Stretch;
                } else {
                    sopts.height = SizeMode::Stretch;
                }
                if (!node.tooltip.empty()) sopts.tooltip = node.tooltip;

                Response res{};
                if (sopts.orientation == Orientation::Horizontal) {
                    if (auto sldCol = Column(ui, {.gap = 1.0f, .width = SizeMode::Stretch})) {
                        res = Slider(ui, cst.liveScalar, lo, hi, sopts);
                        const Color tickCol = isDarkFig ? Color(175u, 182u, 194u, 150u) : Color(100u, 108u, 120u, 165u);
                        keel::discard(CanvasWidget(
                            ui,
                            {
                                .intrinsicSize = Vec2(80.0f, 6.0f),
                                .contentHash = keel::hash_args(node.nodeId, tickCol),
                                .width = SizeMode::Stretch,
                                .height = 6.0f
                            },
                            [tickCol](ICanvas& canvas, Rect bounds, const Response&, const UiTheme&) {
                                const keel::f32 x0 = bounds.x + 7.0f;
                                const keel::f32 x1 = bounds.Right() - 7.0f;
                                if (x1 <= x0 + 8.0f) return;
                                constexpr keel::u32 kSub = 20u;
                                for (keel::u32 i = 0u; i <= kSub; ++i) {
                                    const keel::f32 tx = x0 + (x1 - x0) * (keel::as<keel::f32>(i) / keel::as<keel::f32>(kSub));
                                    const bool major = (i % 4u) == 0u;
                                    canvas.DrawLine(Vec2(tx, bounds.y), Vec2(tx, bounds.y + (major ? 5.0f : 3.0f)), tickCol, 1.0f);
                                }
                            }
                        ));
                    }
                } else {
                    res = Slider(ui, cst.liveScalar, lo, hi, sopts);
                }
                const bool nowActive = res.pressed || (ui.GetActiveId() == res.id);
                if (res.changed) {
                    if (nowActive) {
                        UiEventPayload ev;
                        ev.kind = UiEventKind::ChangingScalar;
                        ev.figNodeId = rawScene.figNodeId;
                        ev.nodeId = node.nodeId;
                        ev.scalarVal = cst.liveScalar;
                        dispatch(ev);
                    } else {
                        cst.lastSceneScalar = cst.liveScalar;
                        UiEventPayload ev;
                        ev.kind = UiEventKind::SetScalar;
                        ev.figNodeId = rawScene.figNodeId;
                        ev.nodeId = node.nodeId;
                        ev.scalarVal = cst.liveScalar;
                        dispatch(ev);
                    }
                } else if (cst.wasActive && !nowActive) {
                    cst.lastSceneScalar = cst.liveScalar;
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SetScalar;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.scalarVal = cst.liveScalar;
                    dispatch(ev);
                }
                cst.wasActive = nowActive;
                break;
            }

            case UiWidgetKind::RangeSlider: {
                ControlStateEntry& cst = GetOrCreateControlState(rawScene.figNodeId, node.nodeId);
                if (!cst.initialized ||
                    (!cst.wasActive && (keel::abs(cst.lastSceneScalar - node.scalarVal) > 1e-12 ||
                                        keel::abs(cst.lastSceneScalar2 - node.scalarVal2) > 1e-12))) {
                    cst.liveScalar = node.scalarVal;
                    cst.liveScalar2 = node.scalarVal2;
                    cst.lastSceneScalar = node.scalarVal;
                    cst.lastSceneScalar2 = node.scalarVal2;
                    cst.initialized = true;
                }
                const keel::f64 lo = node.minVal;
                const keel::f64 hi = (node.maxVal > node.minVal) ? node.maxVal : (node.minVal + 1.0);
                RangeSliderOptions ropts;
                ropts.orientation = (node.orientation == 1u) ? Orientation::Vertical : Orientation::Horizontal;
                ropts.disabled = !node.enabled;
                ropts.size = UiSize::Sm;
                ropts.showValue = false;
                if (ropts.orientation == Orientation::Horizontal) ropts.width = SizeMode::Stretch;
                else ropts.height = SizeMode::Stretch;
                if (!node.tooltip.empty()) ropts.tooltip = node.tooltip;
                const Response res = RangeSlider(ui, cst.liveScalar, cst.liveScalar2, lo, hi, ropts);
                const bool nowActive = res.pressed || (ui.GetActiveId() == res.id);
                if ((res.changed && !nowActive) || (cst.wasActive && !nowActive)) {
                    cst.lastSceneScalar = cst.liveScalar;
                    cst.lastSceneScalar2 = cst.liveScalar2;
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SetRange;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.scalarVal = cst.liveScalar;
                    ev.scalarVal2 = cst.liveScalar2;
                    dispatch(ev);
                }
                cst.wasActive = nowActive;
                break;
            }

            case UiWidgetKind::Spinner: {
                keel::f64 val = node.scalarVal;
                SpinBoxOptions sbOpts;
                if (keel::is_finite(node.minVal)) sbOpts.min = node.minVal;
                if (keel::is_finite(node.maxVal)) sbOpts.max = node.maxVal;
                sbOpts.step = (node.stepVal > 0.0) ? node.stepVal : 1.0;
                sbOpts.readOnly = !node.editable;
                sbOpts.disabled = !node.enabled;
                sbOpts.size = UiSize::Sm;
                sbOpts.width = SizeMode::Stretch;
                sbOpts.height = SizeMode::Stretch;
                if (!node.tooltip.empty()) sbOpts.tooltip = node.tooltip;
                const Response res = SpinBox(ui, val, sbOpts);
                if (res.changed) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SetScalar;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.scalarVal = val;
                    dispatch(ev);
                }
                break;
            }

            case UiWidgetKind::EditFieldText: {
                ControlStateEntry& cst = GetOrCreateControlState(rawScene.figNodeId, node.nodeId);
                if (!cst.initialized || (!cst.wasFocused && cst.lastSceneText.as_ref() != node.text)) {
                    cst.editText = keel::String::from(node.text);
                    cst.lastSceneText = keel::String::from(node.text);
                    cst.initialized = true;
                }
                InputFieldOptions iopts;
                if (!node.placeholder.empty()) iopts.placeholder = node.placeholder;
                if (!node.tooltip.empty()) iopts.tooltip = node.tooltip;
                iopts.readOnly = !node.editable;
                iopts.disabled = !node.enabled;
                iopts.size = UiSize::Sm;
                iopts.width = SizeMode::Stretch;
                iopts.height = SizeMode::Stretch;
                if (node.hasBgColor) iopts.background = StateColor{node.bgColor};
                const Response res = InputField(ui, cst.editText, iopts);
                AttachNodeContextMenuIfAny(ui, res, node, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                if (res.changed) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::ChangingText;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.textVal = cst.editText.clone();
                    dispatch(ev);
                }
                if (res.submitted || (cst.wasFocused && !res.focused && cst.editText.as_ref() != cst.lastSceneText.as_ref())) {
                    cst.lastSceneText = cst.editText.clone();
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SetText;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.textVal = cst.editText.clone();
                    dispatch(ev);
                }
                cst.wasFocused = res.focused;
                break;
            }

            case UiWidgetKind::EditFieldNumeric: {
                ControlStateEntry& cst = GetOrCreateControlState(rawScene.figNodeId, node.nodeId);
                const keel::String formatted = FormatNumericFieldValue(node.scalarVal, node.valueFormat);
                if (!cst.initialized || (!cst.wasFocused && keel::abs(cst.lastSceneScalar - node.scalarVal) > 1e-12)) {
                    cst.editText = formatted.clone();
                    cst.lastSceneScalar = node.scalarVal;
                    cst.initialized = true;
                }
                InputFieldOptions iopts;
                iopts.filter = InputFilter::Decimal;
                iopts.readOnly = !node.editable;
                iopts.disabled = !node.enabled;
                iopts.size = UiSize::Sm;
                iopts.width = SizeMode::Stretch;
                iopts.height = SizeMode::Stretch;
                if (!node.tooltip.empty()) iopts.tooltip = node.tooltip;
                if (node.hasBgColor) iopts.background = StateColor{node.bgColor};
                const Response res = InputField(ui, cst.editText, iopts);
                if (res.submitted || (cst.wasFocused && !res.focused)) {
                    keel::f64 parsed = node.scalarVal;
                    if (TryParseScalarF64(cst.editText.as_ref(), parsed)) {
                        if (keel::is_finite(node.minVal) && parsed < node.minVal) parsed = node.minVal;
                        if (keel::is_finite(node.maxVal) && parsed > node.maxVal) parsed = node.maxVal;
                        if (keel::abs(parsed - cst.lastSceneScalar) > 1e-12) {
                            cst.lastSceneScalar = parsed;
                            UiEventPayload ev;
                            ev.kind = UiEventKind::SetScalar;
                            ev.figNodeId = rawScene.figNodeId;
                            ev.nodeId = node.nodeId;
                            ev.scalarVal = parsed;
                            dispatch(ev);
                        }
                        cst.editText = FormatNumericFieldValue(parsed, node.valueFormat);
                    } else {
                        cst.editText = formatted.clone();
                    }
                }
                cst.wasFocused = res.focused;
                break;
            }

            case UiWidgetKind::TextArea: {
                ControlStateEntry& cst = GetOrCreateControlState(rawScene.figNodeId, node.nodeId);
                if (!cst.initialized || (!cst.wasFocused && cst.lastSceneText.as_ref() != node.text)) {
                    cst.editText = keel::String::from(node.text);
                    cst.lastSceneText = keel::String::from(node.text);
                    cst.initialized = true;
                }
                TextAreaOptions taOpts;
                if (!node.placeholder.empty()) taOpts.placeholder = node.placeholder;
                if (!node.tooltip.empty()) taOpts.tooltip = node.tooltip;
                taOpts.readOnly = !node.editable;
                taOpts.showLineNumbers = false;
                taOpts.showIndentGuides = false;
                taOpts.monospace = node.fontMonospace;
                taOpts.wordWrap = node.wordWrap;
                taOpts.disabled = !node.enabled;
                taOpts.size = UiSize::Sm;
                taOpts.width = SizeMode::Stretch;
                taOpts.height = SizeMode::Stretch;
                if (node.hasBgColor) taOpts.background = StateColor{node.bgColor};
                const TextAreaResponse res = TextArea(ui, cst.editText, taOpts);
                if ((cst.wasFocused && !res.focused) && cst.editText.as_ref() != cst.lastSceneText.as_ref()) {
                    cst.lastSceneText = cst.editText.clone();
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SetText;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.textVal = cst.editText.clone();
                    dispatch(ev);
                }
                cst.wasFocused = res.focused;
                break;
            }

            case UiWidgetKind::Html: {
                const keel::StringRef resolvedSrc = !node.htmlSource.empty() ? node.htmlSource : node.text;
                IHtmlSurfaceProvider* htmlProv = GetDefaultHtmlSurfaceProvider();
                if (htmlProv != nullptr && htmlProv->IsAvailable() && !resolvedSrc.empty()) {
                    ControlStateEntry& cst = GetOrCreateControlState(rawScene.figNodeId, node.nodeId);
                    const keel::u64 surfaceId =
                        (keel::as<keel::u64>(keel::as<keel::u32>(rawScene.figNodeId)) << 32u) |
                        keel::as<keel::u32>(node.nodeId);
                    const keel::StringRef srcArena = ui.AllocString(resolvedSrc);
                    const keel::StringRef dataArena = ui.AllocString(node.htmlDataJson);
                    UiHtmlEventView* evArena = nullptr;
                    const keel::usize evCount = node.htmlEvents.size();
                    if (evCount > 0u) {
                        evArena = ui.GetArena().alloc_array<UiHtmlEventView>(evCount);
                        for (keel::usize ei = 0u; ei < evCount; ++ei) {
                            evArena[ei].seq = node.htmlEvents[ei].seq;
                            evArena[ei].name = ui.AllocString(node.htmlEvents[ei].name);
                            evArena[ei].dataJson = ui.AllocString(node.htmlEvents[ei].dataJson);
                        }
                    }
                    const keel::ArrayRef<UiHtmlEventView> evSlice(evArena, evCount);

                    PixelRef latestPx{};
                    keel::u64 latestGen = 0u;
                    keel::discard(htmlProv->ReadPixelsAbgr(surfaceId, latestPx, latestGen));

                    const keel::f32 effScale = (opts.offscreenPixelScale > 0.0f)
                        ? keel::clamp(opts.offscreenPixelScale, 1.0f, 4.0f)
                        : keel::max(1.0f, ui.GetPixelsPerDp() * ui.CurrentSpace().scale);
                    CanvasWidgetOptions cwOpts;
                    cwOpts.intrinsicSize = Vec2(260.0f, 240.0f);
                    cwOpts.focusable = node.enabled && !opts.offscreenPreview;
                    cwOpts.contentHash = keel::hash_args(
                        node.nodeId, surfaceId, latestGen, srcArena, dataArena, evCount, nodeBg
                    );
                    cwOpts.width = SizeMode::Stretch;
                    cwOpts.height = SizeMode::Stretch;
                    cwOpts.disabled = !node.enabled;
                    if (!node.tooltip.empty()) cwOpts.tooltip = node.tooltip;

                    const bool isMeasurePass = opts.measureOnly;
                    const bool isThumbPreview = opts.offscreenPreview && !opts.offscreenExport;
                    const bool isExportPass = opts.offscreenPreview && opts.offscreenExport;
                    bool* needFirstFrameSync = ui.AllocPayload<bool>(false);

                    const Response res = CanvasWidget(
                        ui,
                        cwOpts,
                        [htmlProv, surfaceId, srcArena, dataArena, evSlice, effScale, nodeBg,
                         isMeasurePass, isThumbPreview, isExportPass, needFirstFrameSync](
                            ICanvas& canvas, Rect bounds, const Response&, const UiTheme&
                        ) {
                            if (isMeasurePass || bounds.w < 4.0f || bounds.h < 4.0f) return;

                            PixelRef px{};
                            keel::u64 frameGen = 0u;
                            const bool hasExistingFrame =
                                htmlProv->ReadPixelsAbgr(surfaceId, px, frameGen) &&
                                !px.Empty() && frameGen > 0u;

                            // Never resize/fight an existing live interactive WebView2 surface from a background gallery preview!
                            const bool shouldSyncHere =
                                isExportPass ||
                                (isThumbPreview && !hasExistingFrame) ||
                                (*needFirstFrameSync);

                            if (shouldSyncHere) {
                                const keel::u32 physW = keel::clamp<keel::u32>(
                                    keel::as<keel::u32>(keel::round(bounds.w * effScale)), 16u, 4096u
                                );
                                const keel::u32 physH = keel::clamp<keel::u32>(
                                    keel::as<keel::u32>(keel::round(bounds.h * effScale)), 16u, 4096u
                                );
                                htmlProv->SyncSurface(surfaceId, srcArena, physW, physH, effScale);
                                if (!dataArena.empty()) {
                                    htmlProv->SetDataJson(surfaceId, dataArena);
                                }
                                for (keel::usize ei = 0u; ei < evSlice.size(); ++ei) {
                                    htmlProv->PostEventToHtml(
                                        surfaceId,
                                        evSlice[ei].seq,
                                        evSlice[ei].name,
                                        evSlice[ei].dataJson
                                    );
                                }
                            }

                            if (htmlProv->ReadPixelsAbgr(surfaceId, px, frameGen) &&
                                !px.Empty() && frameGen > 0u) {
                                keel::discard(canvas.DrawCachedPixels(surfaceId, frameGen, px, bounds));
                            } else {
                                canvas.DrawRect(bounds, nodeBg);
                            }
                        }
                    );

                    if (!opts.offscreenPreview) {
                        const Rect prevBounds = ui.GetPrevFrameBounds(res.id);
                        if (prevBounds.w >= 4.0f && prevBounds.h >= 4.0f) {
                            const bool activeDragInHtml = cst.wasActive && ui.IsMouseDown(MouseButton::Left);
                            if (!activeDragInHtml) {
                                const keel::u32 physW = keel::clamp<keel::u32>(
                                    keel::as<keel::u32>(keel::round(prevBounds.w * effScale)), 16u, 4096u
                                );
                                const keel::u32 physH = keel::clamp<keel::u32>(
                                    keel::as<keel::u32>(keel::round(prevBounds.h * effScale)), 16u, 4096u
                                );
                                htmlProv->SyncSurface(surfaceId, srcArena, physW, physH, effScale);
                            }
                            if (!dataArena.empty()) {
                                htmlProv->SetDataJson(surfaceId, dataArena);
                            }
                            for (keel::usize ei = 0u; ei < evSlice.size(); ++ei) {
                                if (evSlice[ei].seq == 0u || evSlice[ei].seq > cst.lastPostedHtmlSeq) {
                                    htmlProv->PostEventToHtml(
                                        surfaceId,
                                        evSlice[ei].seq,
                                        evSlice[ei].name,
                                        evSlice[ei].dataJson
                                    );
                                    if (evSlice[ei].seq > cst.lastPostedHtmlSeq) {
                                        cst.lastPostedHtmlSeq = evSlice[ei].seq;
                                    }
                                }
                            }

                            if (node.enabled) {
                                const Vec2 mouseDp = ui.GetMousePos();
                                const Vec2 localPx(
                                    (mouseDp.x - prevBounds.x) * effScale,
                                    (mouseDp.y - prevBounds.y) * effScale
                                );
                                if (res.hovered) {
                                    if (ui.IsMouseClicked(MouseButton::Left)) {
                                        const Vec2 pressDp = ui.GetMousePressPos();
                                        const Vec2 pressPx(
                                            (pressDp.x - prevBounds.x) * effScale,
                                            (pressDp.y - prevBounds.y) * effScale
                                        );
                                        ui.RequestFocus(res.id);
                                        cst.wasActive = true;
                                        htmlProv->SendPointer(surfaceId, HtmlPointerAction::Move, pressPx, MouseButton::Left);
                                        htmlProv->SendPointer(surfaceId, HtmlPointerAction::Down, pressPx, MouseButton::Left);
                                        if (keel::abs(localPx.x - pressPx.x) > 0.25f ||
                                            keel::abs(localPx.y - pressPx.y) > 0.25f) {
                                            htmlProv->SendPointer(surfaceId, HtmlPointerAction::Move, localPx, MouseButton::Left);
                                        }
                                        cst.lastHtmlMousePx = localPx;
                                    } else if (!cst.htmlWasHovered ||
                                               keel::abs(localPx.x - cst.lastHtmlMousePx.x) > 0.25f ||
                                               keel::abs(localPx.y - cst.lastHtmlMousePx.y) > 0.25f) {
                                        htmlProv->SendPointer(surfaceId, HtmlPointerAction::Move, localPx, MouseButton::Left);
                                        cst.lastHtmlMousePx = localPx;
                                    }
                                    if (ui.IsMouseClicked(MouseButton::Right)) {
                                        htmlProv->SendPointer(surfaceId, HtmlPointerAction::Down, localPx, MouseButton::Right);
                                    }
                                    const Vec2 wheel = ui.GetMouseWheel();
                                    if (keel::abs(wheel.x) > 1e-4f || keel::abs(wheel.y) > 1e-4f) {
                                        htmlProv->SendWheel(surfaceId, localPx, wheel);
                                        ui.ConsumeMouseWheel();
                                    }
                                } else if (cst.wasActive && ui.IsMouseDown(MouseButton::Left)) {
                                    if (keel::abs(localPx.x - cst.lastHtmlMousePx.x) > 0.25f ||
                                        keel::abs(localPx.y - cst.lastHtmlMousePx.y) > 0.25f) {
                                        htmlProv->SendPointer(surfaceId, HtmlPointerAction::Move, localPx, MouseButton::Left);
                                        cst.lastHtmlMousePx = localPx;
                                    }
                                } else if (cst.htmlWasHovered && !cst.wasActive) {
                                    htmlProv->SendPointer(surfaceId, HtmlPointerAction::Leave, localPx, MouseButton::Left);
                                }
                                if (cst.wasActive && (ui.IsMouseReleased(MouseButton::Left) || !ui.IsMouseDown(MouseButton::Left))) {
                                    htmlProv->SendPointer(surfaceId, HtmlPointerAction::Up, localPx, MouseButton::Left);
                                    if (!res.hovered) {
                                        htmlProv->SendPointer(surfaceId, HtmlPointerAction::Leave, localPx, MouseButton::Left);
                                    }
                                    cst.wasActive = false;
                                }
                                if (res.hovered && ui.IsMouseReleased(MouseButton::Right)) {
                                    htmlProv->SendPointer(surfaceId, HtmlPointerAction::Up, localPx, MouseButton::Right);
                                }
                                cst.htmlWasHovered = res.hovered;
                                if (res.hovered || cst.wasActive) {
                                    anyHtmlPointerCaptured = true;
                                }

                                if (res.focused) {
                                    ui.RegisterCustomTextEdit(res.id, true, false);
                                    ui.ProcessPendingKeys([&](Key k, KeyModifiers mods) -> bool {
                                        htmlProv->SendKey(surfaceId, k, mods, true);
                                        htmlProv->SendKey(surfaceId, k, mods, false);
                                        return true;
                                    });
                                    const keel::Array<keel::String> txtChunks = ui.ConsumePendingTextInput();
                                    for (keel::usize ti = 0u; ti < txtChunks.size(); ++ti) {
                                        htmlProv->SendText(surfaceId, txtChunks[ti].as_ref());
                                    }
                                }
                            }
                        } else {
                            *needFirstFrameSync = true;
                        }
                    }

                    if (!opts.offscreenPreview) {
                        keel::Array<HtmlIncomingEvent> incoming;
                        htmlProv->DrainIncomingEvents(surfaceId, incoming);
                        for (keel::usize ii = 0u; ii < incoming.size(); ++ii) {
                            UiEventPayload ev;
                            ev.figNodeId = rawScene.figNodeId;
                            ev.nodeId = node.nodeId;
                            if (incoming[ii].kind == HtmlIncomingEventKind::DataChanged) {
                                ev.kind = UiEventKind::HtmlDataChanged;
                                ev.jsonVal = incoming[ii].dataJson.clone();
                            } else {
                                ev.kind = UiEventKind::HtmlEvent;
                                ev.textVal = incoming[ii].name.clone();
                                ev.jsonVal = incoming[ii].dataJson.clone();
                            }
                            dispatch(ev);
                        }
                        if (latestGen == 0u || htmlProv->HasPendingFrames()) {
                            ui.RequestRepaint(2);
                        }
                    }
                    AttachNodeContextMenuIfAny(ui, res, node, rawScene.uiNodes, rawScene.figNodeId, opts.host);
                } else {
                    if (auto fbCard = Box(ui, {
                        .direction = FlexDirection::Column,
                        .gap = 8.0f,
                        .padding = Padding::All(12.0f),
                        .align = Alignment::Center,
                        .justify = Justify::Center,
                        .width = SizeMode::Stretch,
                        .height = SizeMode::Stretch,
                        .background = StateColor{nodeBg},
                        .border = Border::Solid(1.0f, StateColor{panelBorderCol}, 3.0f)
                    })) {
                        keel::StringRef labelText = node.text.empty() ? resolvedSrc : node.text;
                        for (keel::usize si = labelText.size(); si > 0u; --si) {
                            if (labelText[si - 1u] == '/' || labelText[si - 1u] == '\\') {
                                labelText = labelText.substr(si);
                                break;
                            }
                        }
                        keel::discard(Text(ui, UiText(
                            labelText.empty() ? keel::StringRef("uihtml") : labelText,
                            TextRole::TitleSmall
                        )));
                        keel::discard(Text(ui, UiText(
                            "System WebView unavailable — open interactive panel in browser",
                            TextRole::BodySmall,
                            UiVariant::Muted
                        )));
                        const keel::StringRef openTarget = !node.url.empty() ? node.url : resolvedSrc;
                        if (!openTarget.empty()) {
                            ButtonOptions bopts;
                            bopts.text = "Open in Browser";
                            bopts.size = UiSize::Sm;
                            bopts.variant = UiVariant::Primary;
                            bopts.disabled = !node.enabled;
                            if (Button(ui, bopts).clicked) {
                                ui.OpenUrl(openTarget);
                            }
                        }
                    }
                }
                break;
            }

            case UiWidgetKind::DropDown: {
                keel::usize selIdx = (node.selectedIndex1 > 0)
                    ? keel::as<keel::usize>(node.selectedIndex1 - 1)
                    : 0u;
                if (!node.items.empty() && selIdx >= node.items.size()) {
                    selIdx = node.items.size() - 1u;
                }
                SelectOptions sopts;
                sopts.searchable = node.editable;
                sopts.disabled = !node.enabled;
                sopts.size = UiSize::Sm;
                sopts.width = SizeMode::Stretch;
                sopts.height = SizeMode::Stretch;
                if (!node.placeholder.empty()) sopts.placeholder = node.placeholder;
                if (!node.tooltip.empty()) sopts.tooltip = node.tooltip;
                if (node.hasBgColor) sopts.background = StateColor{node.bgColor};
                const Response res = Select(ui, selIdx, node.items, sopts);
                if (res.changed && selIdx < node.items.size()) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::SelectIndex;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    ev.index1 = keel::as<keel::i32>(selIdx) + 1;
                    dispatch(ev);
                }
                break;
            }

            case UiWidgetKind::ListBox: {
                const Color lbBg = node.hasBgColor ? node.bgColor : pal.inputBackground;
                if (auto lbWell = Box(ui, {
                    .direction = FlexDirection::Column,
                    .gap = 0.0f,
                    .padding = Padding::All(0.0f),
                    .width = SizeMode::Stretch,
                    .height = SizeMode::Stretch,
                    .background = StateColor{lbBg},
                    .border = Border::Solid(1.0f, StateColor{pal.inputBorder}, 2.5f),
                    .clipChildren = true,
                    .disabled = !node.enabled
                })) {
                    if (auto sc = ScrollArea(ui, {
                        .gap = 1.0f,
                        .padding = Padding::All(2.0f),
                        .width = SizeMode::Stretch,
                        .height = SizeMode::Stretch,
                        .size = UiSize::Sm
                    })) {
                        for (keel::usize idx = 0u; idx < node.items.size(); ++idx) {
                            const keel::i32 idx1 = keel::as<keel::i32>(idx) + 1;
                            bool isSel = (idx1 == node.selectedIndex1);
                            if (node.multiselect && !node.selectedIndices1.empty()) {
                                isSel = false;
                                for (keel::usize k = 0u; k < node.selectedIndices1.size(); ++k) {
                                    if (node.selectedIndices1[k] == idx1) { isSel = true; break; }
                                }
                            }
                            ui.PushId(idx1);
                            ButtonOptions ropts;
                            ropts.text = node.items[idx];
                            ropts.align = Alignment::Start;
                            ropts.active = isSel;
                            ropts.style = isSel ? ButtonStyle::Soft : ButtonStyle::Ghost;
                            ropts.variant = isSel ? UiVariant::Primary : UiVariant::Default;
                            ropts.size = UiSize::Xs;
                            ropts.width = SizeMode::Stretch;
                            ropts.disabled = !node.enabled;
                            if (Button(ui, ropts).clicked) {
                                UiEventPayload ev;
                                ev.kind = UiEventKind::SelectIndex;
                                ev.figNodeId = rawScene.figNodeId;
                                ev.nodeId = node.nodeId;
                                ev.index1 = idx1;
                                if (node.multiselect && ui.GetKeyModifiers().ctrl) {
                                    bool toggledOff = false;
                                    for (keel::usize k = 0u; k < node.selectedIndices1.size(); ++k) {
                                        if (node.selectedIndices1[k] == idx1) toggledOff = true;
                                        else ev.multiIndices1.push_back(node.selectedIndices1[k]);
                                    }
                                    if (!toggledOff) ev.multiIndices1.push_back(idx1);
                                }
                                dispatch(ev);
                            }
                            ui.PopId();
                        }
                    }
                }
                break;
            }

            case UiWidgetKind::Lamp: {
                const Color lampCol = node.hasBgColor ? node.bgColor : Color(51u, 199u, 89u, 255u);
                CanvasWidgetOptions cwOpts;
                cwOpts.intrinsicSize = Vec2(20.0f, 20.0f);
                cwOpts.contentHash = keel::hash_args(node.nodeId, lampCol, node.enabled);
                cwOpts.width = SizeMode::Stretch;
                cwOpts.height = SizeMode::Stretch;
                if (!node.tooltip.empty()) cwOpts.tooltip = node.tooltip;
                keel::discard(CanvasWidget(
                    ui,
                    cwOpts,
                    [lampCol, isDarkFig, enabled = node.enabled](ICanvas& canvas, Rect bounds, const Response&, const UiTheme&) {
                        const keel::f32 d = keel::max(8.0f, keel::min(bounds.w, bounds.h) - 4.0f);
                        const keel::f32 r = d * 0.5f;
                        const Vec2 c = bounds.Center();
                        const Color fill = enabled ? lampCol : lampCol.WithAlpha(100u);
                        // Soft outer halo
                        if (enabled) {
                            canvas.DrawRoundRect(Rect(c.x - r - 2.0f, c.y - r - 2.0f, d + 4.0f, d + 4.0f), r + 2.0f, fill.WithAlpha(48u));
                        }
                        const Color rim = isDarkFig ? Color(255u, 255u, 255u, 70u) : Color(0u, 0u, 0u, 70u);
                        canvas.DrawRoundRect(Rect(c.x - r, c.y - r, d, d), r, fill, rim, 1.0f);
                        // Specular highlight dot
                        const keel::f32 hr = keel::max(1.5f, r * 0.34f);
                        canvas.DrawRoundRect(Rect(c.x - r * 0.42f, c.y - r * 0.45f, hr * 2.0f, hr * 1.6f), hr, Color(255u, 255u, 255u, enabled ? 135u : 60u));
                    }
                ));
                break;
            }

            case UiWidgetKind::Table: {
                ControlStateEntry& cst = GetOrCreateControlState(rawScene.figNodeId, node.nodeId);
                const keel::usize nCols = keel::as<keel::usize>(node.tableCols);
                const keel::usize nRows = keel::as<keel::usize>(node.tableRows);
                const bool hasCustomRowNames = !node.tableRowNames.empty();

                keel::Array<TableColumn> cols;
                cols.reserve(nCols + (hasCustomRowNames ? 1u : 0u));
                if (hasCustomRowNames) {
                    TableColumn rnCol;
                    rnCol.title = "";
                    rnCol.width = 76.0f;
                    rnCol.minWidth = 44.0f;
                    rnCol.resizable = true;
                    cols.push_back(rnCol);
                }
                for (keel::usize c = 0u; c < nCols; ++c) {
                    TableColumn tc;
                    tc.title = (c < node.tableColNames.size()) ? node.tableColNames[c] : ui.Format("Col {}", c + 1u);
                    const keel::f32 cw = (c < node.tableColWidths.size()) ? node.tableColWidths[c] : 0.0f;
                    if (cw > 0.0f) {
                        tc.width = cw;
                    } else {
                        tc.width = 0.0f;
                        tc.flex = 1.0f;
                    }
                    tc.minWidth = 48.0f;
                    tc.sortable = node.tableColumnSortable;
                    tc.resizable = true;
                    cols.push_back(tc);
                }

                if (cols.empty()) {
                    TableColumn emptyCol;
                    emptyCol.title = "Data";
                    emptyCol.flex = 1.0f;
                    cols.push_back(emptyCol);
                }

                TableOptions topts;
                topts.totalRows = nRows;
                topts.striped = node.tableStriped;
                topts.gridLines = true;
                topts.showRowNumbers = node.tableRowNumbered && !hasCustomRowNames;
                topts.selectable = true;
                topts.multiSelect = node.multiselect;
                topts.disabled = !node.enabled;
                topts.size = UiSize::Sm;
                topts.width = SizeMode::Stretch;
                topts.height = SizeMode::Stretch;
                if (!node.tooltip.empty()) topts.tooltip = node.tooltip;

                if (auto tbl = Table(ui, cst.tableState, cols.as_ref(), topts)) {
                    while (auto row = tbl.NextRow()) {
                        const keel::usize r = row.RowIndex();
                        if (hasCustomRowNames) {
                            const keel::StringRef rn = (r < node.tableRowNames.size()) ? node.tableRowNames[r] : ui.Format("{}", r + 1u);
                            tbl.TextCell(UiText(rn, TextRole::LabelSmall, UiVariant::Muted));
                        }
                        for (keel::usize c = 0u; c < nCols; ++c) {
                            const keel::usize flatIdx = r * nCols + c;
                            const keel::StringRef cellStr = (flatIdx < node.tableCells.size()) ? node.tableCells[flatIdx] : keel::StringRef{};
                            const bool colEditable = node.enabled && (c < node.tableColEditable.size()) && (node.tableColEditable[c] != 0u);
                            keel::f64 dummyNum = 0.0;
                            const bool isNumericCell = !cellStr.empty() && TryParseScalarF64(cellStr, dummyNum);

                            if (cellStr == "true" || cellStr == "false") {
                                if (auto cell = tbl.Cell({.align = Alignment::Center})) {
                                    ui.PushId(keel::as<keel::i32>(r * 4096u + c));
                                    bool bval = (cellStr == "true");
                                    CheckboxOptions cbOpts;
                                    cbOpts.size = UiSize::Xs;
                                    cbOpts.disabled = !colEditable;
                                    if (Checkbox(ui, bval, cbOpts).changed && colEditable) {
                                        UiEventPayload ev;
                                        ev.kind = UiEventKind::EditTableCell;
                                        ev.figNodeId = rawScene.figNodeId;
                                        ev.nodeId = node.nodeId;
                                        ev.row1 = keel::as<keel::i32>(r) + 1;
                                        ev.col1 = keel::as<keel::i32>(c) + 1;
                                        ev.textVal = keel::String::from(bval ? "true" : "false");
                                        dispatch(ev);
                                    }
                                    ui.PopId();
                                }
                            } else if (colEditable && cst.editTableRow == keel::as<keel::i32>(r) && cst.editTableCol == keel::as<keel::i32>(c)) {
                                if (auto cell = tbl.Cell()) {
                                    ui.PushId(keel::as<keel::i32>(r * 4096u + c));
                                    InputFieldOptions cOpts;
                                    cOpts.size = UiSize::Xs;
                                    cOpts.width = SizeMode::Stretch;
                                    cOpts.selectAllOnFocus = true;
                                    const Response er = InputField(ui, cst.cellEditBuf, cOpts);
                                    if (cst.cellEditFocusPending) {
                                        ui.RequestFocus(er.id);
                                        cst.cellEditFocusPending = false;
                                    } else if (er.submitted || !er.focused) {
                                        UiEventPayload ev;
                                        ev.kind = UiEventKind::EditTableCell;
                                        ev.figNodeId = rawScene.figNodeId;
                                        ev.nodeId = node.nodeId;
                                        ev.row1 = keel::as<keel::i32>(r) + 1;
                                        ev.col1 = keel::as<keel::i32>(c) + 1;
                                        ev.textVal = cst.cellEditBuf.clone();
                                        cst.editTableRow = -1;
                                        cst.editTableCol = -1;
                                        dispatch(ev);
                                    }
                                    ui.PopId();
                                }
                            } else if (colEditable) {
                                if (auto cell = tbl.Cell()) {
                                    ui.PushId(keel::as<keel::i32>(r * 4096u + c));
                                    ButtonOptions cellBtn;
                                    cellBtn.text = cellStr;
                                    cellBtn.align = isNumericCell ? Alignment::End : Alignment::Start;
                                    cellBtn.style = ButtonStyle::Ghost;
                                    cellBtn.size = UiSize::Xs;
                                    cellBtn.width = SizeMode::Stretch;
                                    const Response cr = Button(ui, cellBtn);
                                    if (cr.doubleClicked) {
                                        cst.editTableRow = keel::as<keel::i32>(r);
                                        cst.editTableCol = keel::as<keel::i32>(c);
                                        cst.cellEditBuf = keel::String::from(cellStr);
                                        cst.cellEditFocusPending = true;
                                        ui.RequestRepaint(2);
                                    } else if (cr.clicked) {
                                        UiEventPayload ev;
                                        ev.kind = UiEventKind::SelectTableCells;
                                        ev.figNodeId = rawScene.figNodeId;
                                        ev.nodeId = node.nodeId;
                                        ev.row1 = keel::as<keel::i32>(r) + 1;
                                        ev.col1 = keel::as<keel::i32>(c) + 1;
                                        dispatch(ev);
                                    }
                                    ui.PopId();
                                }
                            } else if (isNumericCell) {
                                if (auto cell = tbl.Cell({.align = Alignment::End})) {
                                    keel::discard(Text(ui, cellStr));
                                }
                            } else {
                                tbl.TextCell(cellStr);
                            }
                        }
                    }

                    if (tbl.SelectionChanged() && tbl.SelectedRow() >= 0) {
                        UiEventPayload ev;
                        ev.kind = UiEventKind::SelectTableCells;
                        ev.figNodeId = rawScene.figNodeId;
                        ev.nodeId = node.nodeId;
                        ev.row1 = tbl.SelectedRow() + 1;
                        ev.col1 = 1;
                        dispatch(ev);
                    }
                }
                break;
            }

            case UiWidgetKind::Tree:
            case UiWidgetKind::CheckBoxTree: {
                TreeViewOptions tvOpts;
                tvOpts.guides = TreeGuides::Connected;
                tvOpts.selectionStyle = TreeSelectionStyle::Indicator;
                tvOpts.multiSelect = node.multiselect;
                tvOpts.disabled = !node.enabled;
                tvOpts.size = UiSize::Sm;
                tvOpts.width = SizeMode::Stretch;
                tvOpts.height = SizeMode::Stretch;
                if (node.hasBgColor) tvOpts.background = StateColor{node.bgColor};
                if (auto tree = TreeView(ui, tvOpts)) {
                    renderTreeChildrenRecursive(
                        renderTreeChildrenRecursive,
                        tree,
                        node.nodeId,
                        node.kind == UiWidgetKind::CheckBoxTree,
                        node.selectedNodeId,
                        0u
                    );
                }
                break;
            }

            case UiWidgetKind::Image: {
                const keel::ArrayRef<keel::u32> px = node.imageAbgrPixels;
                const keel::u32 iw = node.imageWidth;
                const keel::u32 ih = node.imageHeight;
                const keel::u8 scaleMethod = node.imageScaleMethod;
                CanvasWidgetOptions cwOpts;
                cwOpts.intrinsicSize = Vec2(
                    iw > 0u ? keel::as<keel::f32>(iw) : 100.0f,
                    ih > 0u ? keel::as<keel::f32>(ih) : 100.0f
                );
                cwOpts.contentHash = keel::hash_args(node.nodeId, iw, ih, px.size(), scaleMethod);
                cwOpts.width = SizeMode::Stretch;
                cwOpts.height = SizeMode::Stretch;
                if (!node.tooltip.empty()) cwOpts.tooltip = node.tooltip;

                const Response res = CanvasWidget(
                    ui,
                    cwOpts,
                    [px, iw, ih, scaleMethod, panelBorderCol](ICanvas& canvas, Rect bounds, const Response&, const UiTheme& th) {
                        if (px.empty() || iw == 0u || ih == 0u) {
                            canvas.DrawRoundRect(bounds, 2.0f, th.palette.surface, panelBorderCol, 1.0f);
                            canvas.DrawTextBox("Image", bounds, 11.0f, th.palette.textMuted, 0.5f, 0.5f);
                            return;
                        }
                        Rect dst = bounds;
                        const keel::f32 srcW = keel::as<keel::f32>(iw);
                        const keel::f32 srcH = keel::as<keel::f32>(ih);
                        if (scaleMethod == 0u && bounds.w > 1.0f && bounds.h > 1.0f) { // fit
                            const keel::f32 s = keel::min(bounds.w / srcW, bounds.h / srcH);
                            const keel::f32 dw = srcW * s;
                            const keel::f32 dh = srcH * s;
                            dst = Rect(bounds.x + (bounds.w - dw) * 0.5f, bounds.y + (bounds.h - dh) * 0.5f, dw, dh);
                        } else if (scaleMethod == 1u && bounds.w > 1.0f && bounds.h > 1.0f) { // fill
                            const keel::f32 s = keel::max(bounds.w / srcW, bounds.h / srcH);
                            const keel::f32 dw = srcW * s;
                            const keel::f32 dh = srcH * s;
                            dst = Rect(bounds.x + (bounds.w - dw) * 0.5f, bounds.y + (bounds.h - dh) * 0.5f, dw, dh);
                        } else if (scaleMethod == 3u) { // none
                            dst = Rect(bounds.x + (bounds.w - srcW) * 0.5f, bounds.y + (bounds.h - srcH) * 0.5f, srcW, srcH);
                        }
                        keel::discard(canvas.DrawPixels(PixelRef(px, iw, ih), dst));
                    }
                );
                if (res.clicked) {
                    UiEventPayload ev;
                    ev.kind = UiEventKind::ImageClicked;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = node.nodeId;
                    dispatch(ev);
                }
                break;
            }

            default:
                break;
        }
    };

    // ── Root UI Figure Window Shell ────────────────────────────────────────
    bool hasTopMenus = false;
    keel::Array<const UiNodeView*> topToolbars;
    for (keel::usize i = 0u; i < rawScene.uiNodes.size(); ++i) {
        const UiNodeView& n = rawScene.uiNodes[i];
        if (!n.visible) continue;
        if (n.kind == UiWidgetKind::Menu && IsParentMatch(n.parentId, rawScene.figNodeId, rawScene.figNodeId)) {
            hasTopMenus = true;
        } else if (n.kind == UiWidgetKind::Toolbar && IsParentMatch(n.parentId, rawScene.figNodeId, rawScene.figNodeId)) {
            topToolbars.push_back(&n);
        }
    }

    if (auto figShell = Box(ui, {
        .direction = FlexDirection::Column,
        .gap = 0.0f,
        .padding = Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .background = StateColor{figBg},
        .border = opts.border,
        .clipChildren = true,
        .confinePopups = true
    })) {
        // 1. Optional uimenu Bar
        if (hasTopMenus) {
            if (auto mb = MenuBar(ui, {.style = MenuBarStyle::Header, .size = UiSize::Sm})) {
                for (keel::usize i = 0u; i < rawScene.uiNodes.size(); ++i) {
                    const UiNodeView& m = rawScene.uiNodes[i];
                    if (!m.visible || m.kind != UiWidgetKind::Menu ||
                        !IsParentMatch(m.parentId, rawScene.figNodeId, rawScene.figNodeId)) {
                        continue;
                    }
                    auto idGuard = ui.IdScope(m.nodeId);
                    bool hasChildren = false;
                    for (keel::usize j = 0u; j < rawScene.uiNodes.size(); ++j) {
                        if (rawScene.uiNodes[j].visible && rawScene.uiNodes[j].kind == UiWidgetKind::Menu &&
                            rawScene.uiNodes[j].parentId == m.nodeId) {
                            hasChildren = true;
                            break;
                        }
                    }
                    if (auto menuScope = mb.Menu(m.text.empty() ? keel::StringRef("Menu") : m.text)) {
                        if (hasChildren) {
                            EmitMenuChildrenRecursive(ui, menuScope, rawScene.uiNodes, m.nodeId, rawScene.figNodeId, opts.host);
                        } else if (menuScope.Item(m.text, {.disabled = !m.enabled})) {
                            UiEventPayload ev;
                            ev.kind = UiEventKind::MenuSelected;
                            ev.figNodeId = rawScene.figNodeId;
                            ev.nodeId = m.nodeId;
                            dispatch(ev);
                        }
                    }
                }
            }
        }

        // 2. Optional uitoolbar Strips
        for (keel::usize ti = 0u; ti < topToolbars.size(); ++ti) {
            const UiNodeView& tbNode = *topToolbars[ti];
            auto tbId = ui.IdScope(tbNode.nodeId);
            if (auto tb = Toolbar(ui, {
                .style = ToolbarStyle::Header,
                .overflow = ToolbarOverflow::AutoCompact,
                .size = UiSize::Sm
            })) {
                for (keel::usize i = 0u; i < rawScene.uiNodes.size(); ++i) {
                    const UiNodeView& tool = rawScene.uiNodes[i];
                    if (!tool.visible || tool.parentId != tbNode.nodeId) continue;
                    if (tool.kind != UiWidgetKind::PushTool && tool.kind != UiWidgetKind::ToggleTool) continue;
                    auto toolId = ui.IdScope(tool.nodeId);
                    if (tool.separatorBefore) {
                        tb.Separator();
                    }
                    ToolButtonOptions topts;
                    topts.text = tool.text;
                    if (topts.text.text.empty()) {
                        topts.icon = (tool.kind == UiWidgetKind::ToggleTool) ? Icon::Settings() : Icon::Refresh();
                        topts.square = true;
                    }
                    if (!tool.tooltip.empty()) topts.tooltip = tool.tooltip;
                    topts.disabled = !tool.enabled;
                    if (tool.kind == UiWidgetKind::PushTool) {
                        if (tb.Action(topts).clicked) {
                            UiEventPayload ev;
                            ev.kind = UiEventKind::ToolClicked;
                            ev.figNodeId = rawScene.figNodeId;
                            ev.nodeId = tool.nodeId;
                            dispatch(ev);
                        }
                    } else {
                        bool active = tool.boolVal;
                        if (tb.Toggle(active, topts).changed) {
                            UiEventPayload ev;
                            ev.kind = UiEventKind::ToggleValue;
                            ev.figNodeId = rawScene.figNodeId;
                            ev.nodeId = tool.nodeId;
                            ev.boolVal = active;
                            dispatch(ev);
                        }
                    }
                }
            }
        }

        // 3. Main Client Area (GridLayout or Absolute Position Stage)
        UiNodeView rootDummy{};
        rootDummy.nodeId = rawScene.figNodeId;
        rootDummy.kind = UiWidgetKind::Panel;
        rootDummy.borderOn = false;
        rootDummy.hasBgColor = true;
        rootDummy.bgColor = figBg;
        renderWidgetOrContainer(renderWidgetOrContainer, rootDummy, figBg, 0u);

        // 3b. Optional Figure-Level WindowButton*Fcn Pointer Dispatch (e.g. 3D camera orbit)
        if (!opts.offscreenPreview && rawScene.hasWindowMouseCallbacks && figShell.GetNode() != nullptr) {
            const Rect figRect = ui.GetPrevFrameBounds(figShell.GetNode()->id);
            if (figRect.w > 16.0f && figRect.h > 16.0f) {
                const Vec2 mp = ui.GetMousePos();
                const keel::f64 refW = (rawScene.figWidth > 32.0) ? rawScene.figWidth : keel::as<keel::f64>(figRect.w);
                const keel::f64 refH = (rawScene.figHeight > 32.0) ? rawScene.figHeight : keel::as<keel::f64>(figRect.h);
                const keel::f64 fx = keel::as<keel::f64>(mp.x - figRect.x) * (refW / keel::as<keel::f64>(figRect.w)) + 1.0;
                const keel::f64 fy = keel::as<keel::f64>(figRect.Bottom() - mp.y) * (refH / keel::as<keel::f64>(figRect.h)) + 1.0;

                if (!anyHtmlPointerCaptured &&
                    !ui.GetActiveId().IsValid() &&
                    ui.IsMouseClicked(MouseButton::Left) &&
                    figRect.Contains(mp) &&
                    rawScene.uiDialogs.empty() &&
                    !ui.IsPointInOpenPopup(ui.CurrentSpace().Apply(mp))) {
                    m_figMouseDragging = true;
                    m_lastFigMousePt = mp;
                    UiEventPayload ev;
                    ev.kind = UiEventKind::FigureMouseDown;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = rawScene.figNodeId;
                    ev.scalarVal = fx;
                    ev.scalarVal2 = fy;
                    dispatch(ev);
                } else if (m_figMouseDragging && ui.IsMouseDown(MouseButton::Left)) {
                    if (keel::abs(mp.x - m_lastFigMousePt.x) > 0.5f ||
                        keel::abs(mp.y - m_lastFigMousePt.y) > 0.5f) {
                        m_lastFigMousePt = mp;
                        UiEventPayload ev;
                        ev.kind = UiEventKind::FigureMouseMove;
                        ev.figNodeId = rawScene.figNodeId;
                        ev.nodeId = rawScene.figNodeId;
                        ev.scalarVal = fx;
                        ev.scalarVal2 = fy;
                        dispatch(ev);
                    }
                } else if (m_figMouseDragging && !ui.IsMouseDown(MouseButton::Left)) {
                    m_figMouseDragging = false;
                    UiEventPayload ev;
                    ev.kind = UiEventKind::FigureMouseUp;
                    ev.figNodeId = rawScene.figNodeId;
                    ev.nodeId = rawScene.figNodeId;
                    ev.scalarVal = fx;
                    ev.scalarVal2 = fy;
                    dispatch(ev);
                }
            }
        }

        // 4. Active Modal Dialog Overlays (uialert, uiconfirm, uiprogressdlg)
        if (!rawScene.uiDialogs.empty()) {
            const UiDialogView& dlg = rawScene.uiDialogs.back();
            auto dlgId = ui.IdScope(dlg.dialogId);
            bool modalOpen = true;
            ModalOptions mopts;
            mopts.confineToParent = true;
            mopts.closeOnBackdrop = false;
            mopts.closeOnEscape = (dlg.kind != UiDialogKind::Progress);
            auto modal = Modal(ui, modalOpen, mopts);
            if (modal.closedByUser && dlg.kind != UiDialogKind::Progress) {
                UiEventPayload ev;
                ev.kind = UiEventKind::DialogDismiss;
                ev.figNodeId = rawScene.figNodeId;
                ev.dialogId = dlg.dialogId;
                ev.index1 = keel::max(1, dlg.cancelOption);
                dispatch(ev);
            }
            if (modal) {
                if (auto card = Card(ui, {
                    .gap = 12.0f,
                    .padding = Padding::All(16.0f),
                    .width = 360.0f,
                    .height = SizeMode::Fit,
                    .surface = SurfaceRole::Popup
                })) {
                    if (auto hdr = Row(ui, {.gap = 8.0f, .align = Alignment::Center})) {
                        UiVariant iconVar = UiVariant::Info;
                        Icon dlgIcon = Icon::Info();
                        if (dlg.icon == "error") { iconVar = UiVariant::Danger; dlgIcon = Icon::Error(); }
                        else if (dlg.icon == "warning") { iconVar = UiVariant::Warning; dlgIcon = Icon::Warning(); }
                        else if (dlg.icon == "success") { iconVar = UiVariant::Success; dlgIcon = Icon::Check(); }
                        else if (dlg.icon == "question") { iconVar = UiVariant::Primary; dlgIcon = Icon::Info(); }
                        keel::discard(Button(ui, {
                            .icon = dlgIcon,
                            .square = true,
                            .focusable = false,
                            .size = UiSize::Sm,
                            .style = ButtonStyle::Soft,
                            .variant = iconVar
                        }));
                        keel::discard(Text(ui, UiText(
                            dlg.title.empty() ? keel::StringRef("Dialog") : dlg.title,
                            TextRole::TitleSmall
                        )));
                    }

                    if (!dlg.message.empty()) {
                        keel::discard(Text(ui, UiText(dlg.message, TextRole::BodyMedium)));
                    }

                    if (dlg.kind == UiDialogKind::Progress) {
                        ProgressBarOptions popts;
                        popts.indeterminate = dlg.indeterminate;
                        popts.showValue = !dlg.indeterminate;
                        popts.size = UiSize::Sm;
                        popts.variant = UiVariant::Primary;
                        keel::discard(ProgressBar(ui, keel::clamp(dlg.progressValue, 0.0, 1.0), popts));

                        if (dlg.cancelable) {
                            if (auto btnRow = Row(ui, {.gap = 8.0f, .justify = Justify::End})) {
                                if (Button(ui, dlg.cancelText.empty() ? keel::StringRef("Cancel") : dlg.cancelText, {.size = UiSize::Sm}).clicked) {
                                    UiEventPayload ev;
                                    ev.kind = UiEventKind::ProgressCancel;
                                    ev.figNodeId = rawScene.figNodeId;
                                    ev.dialogId = dlg.dialogId;
                                    dispatch(ev);
                                }
                            }
                        }
                    } else {
                        if (auto btnRow = Row(ui, {.gap = 8.0f, .justify = Justify::End})) {
                            if (dlg.options.empty()) {
                                if (Button(ui, "OK", {.size = UiSize::Sm, .style = ButtonStyle::Solid, .variant = UiVariant::Primary}).clicked) {
                                    UiEventPayload ev;
                                    ev.kind = UiEventKind::DialogDismiss;
                                    ev.figNodeId = rawScene.figNodeId;
                                    ev.dialogId = dlg.dialogId;
                                    ev.index1 = 1;
                                    dispatch(ev);
                                }
                            } else {
                                for (keel::usize oi = 0u; oi < dlg.options.size(); ++oi) {
                                    const keel::i32 optIdx1 = keel::as<keel::i32>(oi) + 1;
                                    const bool isPrimary = (optIdx1 == dlg.defaultOption);
                                    ui.PushId(optIdx1);
                                    ButtonOptions bopts;
                                    bopts.text = dlg.options[oi];
                                    bopts.size = UiSize::Sm;
                                    bopts.style = isPrimary ? ButtonStyle::Solid : ButtonStyle::Default;
                                    bopts.variant = isPrimary ? UiVariant::Primary : UiVariant::Default;
                                    if (Button(ui, bopts).clicked) {
                                        UiEventPayload ev;
                                        ev.kind = UiEventKind::DialogDismiss;
                                        ev.figNodeId = rawScene.figNodeId;
                                        ev.dialogId = dlg.dialogId;
                                        ev.index1 = optIdx1;
                                        ev.textVal = keel::String::from(dlg.options[oi]);
                                        dispatch(ev);
                                    }
                                    ui.PopId();
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

void UiFigurePresenter::PaintOffscreen(
    ICanvas& canvas,
    Rect bounds,
    const FigureSceneView& rawScene,
    bool allowUpscale
) {
    if (bounds.w < 8.0f || bounds.h < 8.0f) return;

    const keel::f32 refW = (rawScene.figWidth > 64.0) ? keel::as<keel::f32>(rawScene.figWidth) : bounds.w;
    const keel::f32 refH = (rawScene.figHeight > 64.0) ? keel::as<keel::f32>(rawScene.figHeight) : bounds.h;
    const keel::f32 rawFit = keel::max(0.02f, keel::min(bounds.w / refW, bounds.h / refH));
    const keel::f32 fitScale = allowUpscale ? rawFit : keel::min(rawFit, 1.0f);

    const keel::f32 destW = refW * fitScale;
    const keel::f32 destH = refH * fitScale;
    const keel::f32 destX = bounds.x + (bounds.w - destW) * 0.5f;
    const keel::f32 destY = bounds.y + (bounds.h - destH) * 0.5f;
    const Rect destRect(destX, destY, destW, destH);
    const Rect clippedDest = destRect.Intersect(bounds);
    if (clippedDest.w <= 0.5f || clippedDest.h <= 0.5f) return;

    const Transform2D viewXf{fitScale, Vec2{destX, destY}};

    SubCanvasScope measureCanvas(canvas, clippedDest, viewXf, refW, refH, true);
    SubCanvasScope paintCanvas(canvas, clippedDest, viewXf, refW, refH, false);

    Context offCtx;
    offCtx.SetDirtyRectEnabled(false);
    offCtx.SetClearColor(rawScene.bgColor);
    offCtx.BindCanvas(&measureCanvas);

    UiFigurePresenter presenter;
    UiFigurePresenterOptions popts;
    popts.hostConnected = false;
    popts.offscreenPreview = true;
    popts.offscreenExport = allowUpscale;
    popts.measureOnly = true;
    popts.offscreenPixelScale = keel::clamp(
        keel::max(1.0f, fitScale * keel::max(1.0f, canvas.GetScale())),
        1.0f,
        4.0f
    );
    popts.width = SizeMode::Stretch;
    popts.height = SizeMode::Stretch;

    offCtx.BeginFrame(Vec2(refW, refH), 1.0f, 1.0f);
    presenter.Render(offCtx, rawScene, popts);
    offCtx.EndFrame(measureCanvas);

    popts.measureOnly = false;
    offCtx.BindCanvas(&paintCanvas);
    offCtx.BeginFrame(Vec2(refW, refH), 1.0f, 1.0f);
    presenter.Render(offCtx, rawScene, popts);
    offCtx.EndFrame(paintCanvas);

    const bool hasLetterbox = !allowUpscale &&
        ((destW + 1.5f < bounds.w) || (destH + 1.5f < bounds.h));
    if (hasLetterbox) {
        const Color frameBorder = rawScene.bgColor.IsDarkSurface()
            ? Color(140u, 152u, 172u, 76u)
            : Color(110u, 118u, 132u, 88u);
        canvas.PushClip(bounds);
        canvas.DrawRoundRect(destRect, 0.0f, Color(0u, 0u, 0u, 0u), frameBorder, 1.0f);
        canvas.PopClip();
    }
}

} // namespace guikit::plot

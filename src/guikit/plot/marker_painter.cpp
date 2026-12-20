#include "guikit/plot/marker_painter.hpp"

#include "keel/math.h"

namespace guikit::plot {

void MarkerPainter::DrawStyledSegment(
    ICanvas& canvas,
    Vec2 p0,
    Vec2 p1,
    LineStyle style,
    Color color,
    keel::f32 width_px
) {
    if (style == LineStyle::None || color.a == 0u || width_px <= 0.0f) {
        return;
    }
    if (style == LineStyle::Solid) {
        canvas.DrawLine(p0, p1, color, width_px);
        return;
    }

    const keel::f32 dx = p1.x - p0.x;
    const keel::f32 dy = p1.y - p0.y;
    const keel::f32 len = keel::sqrt(dx * dx + dy * dy);
    if (len < 0.5f) {
        return;
    }
    const keel::f32 ux = dx / len;
    const keel::f32 uy = dy / len;

    if (style == LineStyle::Dashed || style == LineStyle::Dotted) {
        const keel::f32 on_px = (style == LineStyle::Dashed)
            ? keel::max(5.0f, width_px * 4.5f)
            : keel::max(1.8f, width_px * 1.4f);
        const keel::f32 off_px = (style == LineStyle::Dashed)
            ? keel::max(3.5f, width_px * 3.0f)
            : keel::max(2.8f, width_px * 2.2f);
        keel::f32 d = 0.0f;
        while (d < len) {
            const keel::f32 d1 = keel::min(len, d + on_px);
            canvas.DrawLine(
                Vec2(p0.x + ux * d, p0.y + uy * d),
                Vec2(p0.x + ux * d1, p0.y + uy * d1),
                color,
                width_px
            );
            d += on_px + off_px;
        }
        return;
    }

    // Dash-Dot ('-.')
    const keel::f32 dash_px = keel::max(6.0f, width_px * 5.0f);
    const keel::f32 gap_px = keel::max(2.5f, width_px * 2.2f);
    const keel::f32 dot_px = keel::max(1.8f, width_px * 1.4f);
    keel::f32 d = 0.0f;
    bool dash_phase = true;
    while (d < len) {
        const keel::f32 seg = dash_phase ? dash_px : dot_px;
        const keel::f32 d1 = keel::min(len, d + seg);
        canvas.DrawLine(
            Vec2(p0.x + ux * d, p0.y + uy * d),
            Vec2(p0.x + ux * d1, p0.y + uy * d1),
            color,
            width_px
        );
        d += seg + gap_px;
        dash_phase = !dash_phase;
    }
}

void MarkerPainter::DrawStyledPolyline(
    ICanvas& canvas,
    keel::ArrayRef<Vec2> pts,
    LineStyle style,
    Color color,
    keel::f32 width_px
) {
    if (pts.size() < 2u || style == LineStyle::None || color.a == 0u) {
        return;
    }
    if (style == LineStyle::Solid) {
        VectorPath path;
        path.Reserve(pts.size(), pts.size());
        path.MoveTo(pts[0u]);
        for (keel::usize i = 1u; i < pts.size(); ++i) {
            path.LineTo(pts[i]);
        }
        PathPaint paint{};
        paint.strokeColor = color;
        paint.strokeWidthPx = width_px;
        paint.renderStroke = true;
        canvas.DrawPath(path, paint);
        return;
    }

    keel::f32 pat[4] = {};
    keel::usize patCount = 0u;
    if (style == LineStyle::Dashed) {
        pat[0u] = keel::max(5.0f, width_px * 4.5f);
        pat[1u] = keel::max(3.5f, width_px * 3.0f);
        patCount = 2u;
    } else if (style == LineStyle::Dotted) {
        pat[0u] = keel::max(1.8f, width_px * 1.4f);
        pat[1u] = keel::max(2.8f, width_px * 2.2f);
        patCount = 2u;
    } else {
        // Dash-Dot ('-.')
        pat[0u] = keel::max(6.0f, width_px * 5.0f);
        pat[1u] = keel::max(2.5f, width_px * 2.2f);
        pat[2u] = keel::max(1.8f, width_px * 1.4f);
        pat[3u] = keel::max(2.5f, width_px * 2.2f);
        patCount = 4u;
    }

    VectorPath path;
    path.Reserve(pts.size() * 2u, pts.size());

    keel::usize patIdx = 0u;
    keel::f32 patRem = pat[0u];
    bool penDown = false;

    for (keel::usize i = 0u; i + 1u < pts.size(); ++i) {
        const Vec2 p0 = pts[i];
        const Vec2 p1 = pts[i + 1u];
        const keel::f32 dx = p1.x - p0.x;
        const keel::f32 dy = p1.y - p0.y;
        const keel::f32 segLen = keel::sqrt(dx * dx + dy * dy);
        if (segLen <= 1e-4f) {
            continue;
        }
        const keel::f32 ux = dx / segLen;
        const keel::f32 uy = dy / segLen;
        Vec2 cur = p0;
        keel::f32 segRem = segLen;
        while (segRem > 1e-4f) {
            const keel::f32 step = keel::min(segRem, patRem);
            const Vec2 next(cur.x + ux * step, cur.y + uy * step);
            const bool drawOn = ((patIdx & 1u) == 0u);
            if (drawOn) {
                if (!penDown) {
                    path.MoveTo(cur);
                    penDown = true;
                }
                path.LineTo(next);
            } else {
                penDown = false;
            }
            cur = next;
            segRem -= step;
            patRem -= step;
            if (patRem <= 1e-4f) {
                patIdx = (patIdx + 1u) % patCount;
                patRem = pat[patIdx];
                if ((patIdx & 1u) != 0u) {
                    penDown = false;
                }
            }
        }
    }

    if (!path.Empty()) {
        PathPaint paint{};
        paint.strokeColor = color;
        paint.strokeWidthPx = width_px;
        paint.renderStroke = true;
        canvas.DrawPath(path, paint);
    }
}

void MarkerPainter::DrawMarker(
    ICanvas& canvas,
    Vec2 c,
    keel::StringRef marker,
    keel::f32 r,
    Color edgeColor,
    bool draw_edge,
    Color faceColor,
    bool draw_face,
    keel::f32 stroke_px
) {
    if (marker.empty() || r <= 0.2f) return;
    const char m = marker[0u];
    const Color stroke = draw_edge ? edgeColor : Color(0u, 0u, 0u, 0u);
    const Color fill = draw_face ? faceColor : Color(0u, 0u, 0u, 0u);
    const keel::f32 sw = draw_edge ? stroke_px : 0.0f;

    switch (m) {
    case '.': {
        const keel::f32 dr = keel::max(1.6f, r * 0.55f);
        const Color dc = draw_edge ? edgeColor : faceColor;
        canvas.DrawRoundRect(Rect(c.x - dr, c.y - dr, dr * 2.0f, dr * 2.0f), dr, dc);
        break;
    }
    case 'o': {
        canvas.DrawRoundRect(Rect(c.x - r, c.y - r, r * 2.0f, r * 2.0f), r, fill, stroke, sw);
        break;
    }
    case 's': {
        canvas.DrawRoundRect(Rect(c.x - r, c.y - r, r * 2.0f, r * 2.0f), 0.0f, fill, stroke, sw);
        break;
    }
    case '+': {
        const Color lc = draw_edge ? edgeColor : faceColor;
        canvas.DrawLine(Vec2(c.x - r, c.y), Vec2(c.x + r, c.y), lc, keel::max(1.0f, stroke_px));
        canvas.DrawLine(Vec2(c.x, c.y - r), Vec2(c.x, c.y + r), lc, keel::max(1.0f, stroke_px));
        break;
    }
    case 'x': {
        const keel::f32 d = r * 0.75f;
        const Color lc = draw_edge ? edgeColor : faceColor;
        canvas.DrawLine(Vec2(c.x - d, c.y - d), Vec2(c.x + d, c.y + d), lc, keel::max(1.0f, stroke_px));
        canvas.DrawLine(Vec2(c.x - d, c.y + d), Vec2(c.x + d, c.y - d), lc, keel::max(1.0f, stroke_px));
        break;
    }
    case '*': {
        const keel::f32 d = r * 0.72f;
        const Color lc = draw_edge ? edgeColor : faceColor;
        const keel::f32 lw = keel::max(1.0f, stroke_px);
        canvas.DrawLine(Vec2(c.x - r, c.y), Vec2(c.x + r, c.y), lc, lw);
        canvas.DrawLine(Vec2(c.x, c.y - r), Vec2(c.x, c.y + r), lc, lw);
        canvas.DrawLine(Vec2(c.x - d, c.y - d), Vec2(c.x + d, c.y + d), lc, lw);
        canvas.DrawLine(Vec2(c.x - d, c.y + d), Vec2(c.x + d, c.y - d), lc, lw);
        break;
    }
    case 'd': {
        VectorPath p;
        p.MoveTo(Vec2(c.x, c.y - r * 1.15f));
        p.LineTo(Vec2(c.x + r * 0.9f, c.y));
        p.LineTo(Vec2(c.x, c.y + r * 1.15f));
        p.LineTo(Vec2(c.x - r * 0.9f, c.y));
        p.Close();
        PathPaint paint{};
        paint.fillColor = fill;
        paint.strokeColor = stroke;
        paint.strokeWidthPx = sw;
        paint.renderFill = draw_face;
        paint.renderStroke = draw_edge;
        canvas.DrawPath(p, paint);
        break;
    }
    case '^': {
        canvas.DrawTriangle(
            Vec2(c.x, c.y - r),
            Vec2(c.x + r * 0.95f, c.y + r * 0.8f),
            Vec2(c.x - r * 0.95f, c.y + r * 0.8f),
            fill, stroke, sw
        );
        break;
    }
    case 'v': {
        canvas.DrawTriangle(
            Vec2(c.x, c.y + r),
            Vec2(c.x - r * 0.95f, c.y - r * 0.8f),
            Vec2(c.x + r * 0.95f, c.y - r * 0.8f),
            fill, stroke, sw
        );
        break;
    }
    case '<': {
        canvas.DrawTriangle(
            Vec2(c.x - r, c.y),
            Vec2(c.x + r * 0.8f, c.y - r * 0.95f),
            Vec2(c.x + r * 0.8f, c.y + r * 0.95f),
            fill, stroke, sw
        );
        break;
    }
    case '>': {
        canvas.DrawTriangle(
            Vec2(c.x + r, c.y),
            Vec2(c.x - r * 0.8f, c.y + r * 0.95f),
            Vec2(c.x - r * 0.8f, c.y - r * 0.95f),
            fill, stroke, sw
        );
        break;
    }
    case 'p':
    case 'h': {
        const keel::usize n_pts = (m == 'p') ? 10u : 12u;
        VectorPath p;
        for (keel::usize k = 0u; k < n_pts; ++k) {
            const keel::f32 rad = ((k % 2u) == 0u) ? (r * 1.15f) : (r * 0.5f);
            const keel::f32 ang = -0.5f * keel::kPiF + (2.0f * keel::kPiF * keel::as<keel::f32>(k)) / keel::as<keel::f32>(n_pts);
            const Vec2 pt(c.x + rad * keel::cos(ang), c.y + rad * keel::sin(ang));
            if (k == 0u) p.MoveTo(pt);
            else p.LineTo(pt);
        }
        p.Close();
        PathPaint paint{};
        paint.fillColor = fill;
        paint.strokeColor = stroke;
        paint.strokeWidthPx = sw;
        paint.renderFill = draw_face;
        paint.renderStroke = draw_edge;
        canvas.DrawPath(p, paint);
        break;
    }
    default:
        canvas.DrawRoundRect(Rect(c.x - r, c.y - r, r * 2.0f, r * 2.0f), r, fill, stroke, sw);
        break;
    }
}

} // namespace guikit::plot

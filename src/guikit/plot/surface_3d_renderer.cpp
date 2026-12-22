#include "guikit/plot/surface_3d_renderer.hpp"

#include "keel/algo.h"
#include "keel/math.h"
#include "keel/static_array.h"
#include "guikit/plot/cartesian_2d_renderer.hpp"
#include "guikit/plot/marker_painter.hpp"
#include "guikit/plot/tick_engine.hpp"
#include "guikit/text/text_util.hpp"

namespace guikit::plot {

namespace {

struct Vec3 {
    keel::f64 x = 0.0;
    keel::f64 y = 0.0;
    keel::f64 z = 0.0;
};

[[nodiscard]] Vec3 sub3(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
[[nodiscard]] keel::f64 dot3(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
[[nodiscard]] Vec3 cross3(Vec3 a, Vec3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

[[nodiscard]] Color shadeColor(Color c, keel::f64 factor) noexcept {
    if (factor <= 0.0) {
        return Color(0u, 0u, 0u, c.a);
    }
    if (factor <= 1.0) {
        return Color::Lerp(Color(0u, 0u, 0u, c.a), c, keel::as<keel::f32>(factor));
    }
    return c.Lighten(keel::clamp(keel::as<keel::f32>((factor - 1.0) * 0.5), 0.0f, 0.35f));
}

struct Camera3D {
    Vec3 right_u{};
    Vec3 up_v{};
    Vec3 view_dir{}; // Points FROM scene TOWARD observer (higher dot = closer to camera)
    Vec3 box_half{0.5, 0.5, 0.5};
    Vec2 center_px{};
    keel::f32 scale_px = 100.0f;

    keel::f64 xLo = 0.0, xHi = 1.0;
    keel::f64 yLo = 0.0, yHi = 1.0;
    keel::f64 zLo = 0.0, zHi = 1.0;
    bool xLog = false, yLog = false, zLog = false;
    bool x_rev = false, y_rev = false, z_rev = false;

    [[nodiscard]] static keel::f64 normCoord(keel::f64 v, keel::f64 lo, keel::f64 hi, bool is_log, bool is_rev, keel::f64 half_ext) noexcept {
        keel::f64 t = 0.5;
        if (is_log) {
            if (v <= 0.0) return keel::Limits<keel::f64>::quiet_nan();
            const keel::f64 l0 = keel::log10(keel::max(1e-300, lo));
            const keel::f64 l1 = keel::log10(keel::max(1e-299, hi));
            t = (l1 > l0) ? ((keel::log10(v) - l0) / (l1 - l0)) : 0.5;
        } else {
            t = (hi > lo) ? ((v - lo) / (hi - lo)) : 0.5;
        }
        if (is_rev) t = 1.0 - t;
        return (t - 0.5) * 2.0 * half_ext;
    }

    [[nodiscard]] Vec3 dataToCube(keel::f64 dx, keel::f64 dy, keel::f64 dz) const noexcept {
        return {
            normCoord(dx, xLo, xHi, xLog, x_rev, box_half.x),
            normCoord(dy, yLo, yHi, yLog, y_rev, box_half.y),
            normCoord(dz, zLo, zHi, zLog, z_rev, box_half.z)
        };
    }

    [[nodiscard]] Vec2 projectCube(Vec3 p, keel::f64* out_depth = nullptr) const noexcept {
        const keel::f64 sx = dot3(p, right_u);
        const keel::f64 sy = dot3(p, up_v);
        if (out_depth != nullptr) {
            *out_depth = dot3(p, view_dir);
        }
        return {
            center_px.x + keel::as<keel::f32>(sx) * scale_px,
            center_px.y - keel::as<keel::f32>(sy) * scale_px
        };
    }
};

[[nodiscard]] Camera3D buildCamera3D(
    const AxesSceneView& ax,
    const AxesInteractiveState& st,
    Rect pr
) noexcept {
    Camera3D cam;
    cam.xLo = st.xLo; cam.xHi = st.xHi;
    cam.yLo = st.yLo; cam.yHi = st.yHi;
    cam.zLo = st.zLo; cam.zHi = st.zHi;
    cam.xLog = ax.xLog; cam.yLog = ax.yLog; cam.zLog = ax.zLog;
    cam.x_rev = ax.xReverse; cam.y_rev = ax.yReverse; cam.z_rev = ax.zReverse;

    if (ax.hasPba) {
        const keel::f64 m = keel::max(1e-9, keel::max(ax.pbaX, keel::max(ax.pbaY, ax.pbaZ)));
        cam.box_half = {0.5 * (ax.pbaX / m), 0.5 * (ax.pbaY / m), 0.5 * (ax.pbaZ / m)};
    } else {
        cam.box_half = {0.5, 0.5, 0.42};
    }

    const keel::f64 az = keel::deg_to_rad(st.viewAz);
    const keel::f64 el = keel::deg_to_rad(st.viewEl);
    const keel::f64 ca = keel::cos(az), sa = keel::sin(az);
    const keel::f64 ce = keel::cos(el), se = keel::sin(el);

    cam.right_u = {ca, sa, 0.0};
    cam.up_v = {-se * sa, se * ca, ce};
    cam.view_dir = {ce * sa, -ce * ca, se};

    keel::f64 u_min = 1e9, u_max = -1e9;
    keel::f64 v_min = 1e9, v_max = -1e9;
    for (keel::i32 ix = -1; ix <= 1; ix += 2) {
        for (keel::i32 iy = -1; iy <= 1; iy += 2) {
            for (keel::i32 iz = -1; iz <= 1; iz += 2) {
                const Vec3 c{
                    keel::as<keel::f64>(ix) * cam.box_half.x,
                    keel::as<keel::f64>(iy) * cam.box_half.y,
                    keel::as<keel::f64>(iz) * cam.box_half.z
                };
                const keel::f64 u = dot3(c, cam.right_u);
                const keel::f64 v = dot3(c, cam.up_v);
                u_min = keel::min(u_min, u); u_max = keel::max(u_max, u);
                v_min = keel::min(v_min, v); v_max = keel::max(v_max, v);
            }
        }
    }

    const keel::f64 span_u = keel::max(0.25, u_max - u_min);
    const keel::f64 span_v = keel::max(0.25, v_max - v_min);
    const keel::f32 pad_x = keel::min(44.0f, pr.w * 0.16f);
    const keel::f32 pad_y = keel::min(38.0f, pr.h * 0.15f);
    const keel::f32 avail_w = keel::max(24.0f, pr.w - 2.0f * pad_x);
    const keel::f32 avail_h = keel::max(24.0f, pr.h - 2.0f * pad_y);

    cam.scale_px = keel::min(avail_w / keel::as<keel::f32>(span_u), avail_h / keel::as<keel::f32>(span_v));
    cam.center_px = {
        pr.x + pr.w * 0.5f - keel::as<keel::f32>(0.5 * (u_min + u_max)) * cam.scale_px,
        pr.y + pr.h * 0.5f + keel::as<keel::f32>(0.5 * (v_min + v_max)) * cam.scale_px
    };
    return cam;
}

[[nodiscard]] keel::f64 gridCoordX3D(const SeriesSceneView& s, keel::usize r, keel::usize c, keel::usize cols) noexcept {
    if (s.x.size() >= (r + 1u) * cols) return s.x[r * cols + c];
    if (c < s.x.size()) return s.x[c];
    return keel::as<keel::f64>(c + 1u);
}

[[nodiscard]] keel::f64 gridCoordY3D(const SeriesSceneView& s, keel::usize r, keel::usize c, keel::usize cols) noexcept {
    if (s.y.size() >= (r + 1u) * cols) return s.y[r * cols + c];
    if (r < s.y.size()) return s.y[r];
    return keel::as<keel::f64>(r + 1u);
}

enum class PrimKind : keel::u8 {
    Quad = 0,
    Segment = 1,
    Marker = 2
};

struct Prim3D {
    PrimKind kind = PrimKind::Quad;
    keel::f64 depth = 0.0;
    keel::u8 count = 4u;
    keel::StaticArray<Vec2, 4> pts{};
    Color fill{0u, 0u, 0u, 0u};
    Color stroke{0u, 0u, 0u, 0u};
    keel::f32 stroke_w = 0.75f;
    keel::f32 marker_rad = 3.0f;
    LineStyle lineStyle = LineStyle::Solid;
    keel::StringRef marker_sym{};
    bool draw_fill = false;
    bool draw_stroke = false;
};

void emitBox3DPrism(
    const Camera3D& cam,
    const Vec3& light_dir,
    keel::f64 x0, keel::f64 x1,
    keel::f64 y0, keel::f64 y1,
    keel::f64 z0, keel::f64 z1,
    Color base_col,
    Color edge_col,
    keel::Array<Prim3D>& out_prims
) {
    const Vec3 c[8] = {
        cam.dataToCube(x0, y0, z0),
        cam.dataToCube(x1, y0, z0),
        cam.dataToCube(x1, y1, z0),
        cam.dataToCube(x0, y1, z0),
        cam.dataToCube(x0, y0, z1),
        cam.dataToCube(x1, y0, z1),
        cam.dataToCube(x1, y1, z1),
        cam.dataToCube(x0, y1, z1)
    };
    for (keel::usize i = 0u; i < 8u; ++i) {
        if (!keel::is_finite(c[i].x) || !keel::is_finite(c[i].y) || !keel::is_finite(c[i].z)) return;
    }

    constexpr keel::usize kFaces[6][4] = {
        {4u, 5u, 6u, 7u}, // +Z top
        {0u, 3u, 2u, 1u}, // -Z bottom
        {1u, 2u, 6u, 5u}, // +X
        {0u, 4u, 7u, 3u}, // -X
        {3u, 7u, 6u, 2u}, // +Y
        {0u, 1u, 5u, 4u}  // -Y
    };
    const Vec3 normals[6] = {
        {0.0, 0.0, 1.0}, {0.0, 0.0, -1.0},
        {1.0, 0.0, 0.0}, {-1.0, 0.0, 0.0},
        {0.0, 1.0, 0.0}, {0.0, -1.0, 0.0}
    };

    for (keel::usize f = 0u; f < 6u; ++f) {
        if (dot3(normals[f], cam.view_dir) <= -0.05) continue;
        Prim3D p;
        p.kind = PrimKind::Quad;
        p.count = 4u;
        keel::f64 dsum = 0.0;
        for (keel::usize k = 0u; k < 4u; ++k) {
            keel::f64 dp = 0.0;
            p.pts[k] = cam.projectCube(c[kFaces[f][k]], &dp);
            dsum += dp;
        }
        p.depth = dsum * 0.25;
        const keel::f64 shade = 0.72 + 0.28 * keel::max(0.0, dot3(normals[f], light_dir));
        p.fill = shadeColor(base_col, shade);
        p.stroke = edge_col;
        p.stroke_w = 0.7f;
        p.draw_fill = true;
        p.draw_stroke = (edge_col.a > 0u);
        out_prims.push_back(p);
    }
}

} // namespace

void Surface3DRenderer::DrawAxes3D(
    ICanvas& canvas,
    const AxesSceneView& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    bool is_active_axes,
    Color fig_bg,
    Color active_accent
) {
    const Rect pr = box.plotRect;
    if (pr.w <= 12.0f || pr.h <= 12.0f) return;

    const Camera3D cam = buildCamera3D(ax, state, pr);
    const bool dark = IsDarkFigureSurface(fig_bg);
    const Color wall_bg_xy = dark ? Color(24u, 28u, 36u, 255u) : Color(250u, 251u, 253u, 255u);
    const Color wall_bg_side = dark ? Color(28u, 33u, 42u, 255u) : Color(244u, 246u, 249u, 255u);
    const Color box_edge_col = dark ? Color(150u, 160u, 178u, 210u) : Color(60u, 66u, 76u, 200u);
    const Color grid_col = ResolveFigureSubtleStroke(wall_bg_xy, ResolveGridMajorAlphaByte(ax.gridAlpha, dark));
    const Color grid_minor_col = ResolveFigureSubtleStroke(wall_bg_xy, ResolveGridMinorAlphaByte(ax.gridAlpha, dark));
    const Color txt_col = ResolveFigureInk(fig_bg);
    const keel::f32 fs = box.tickFontSize;

    const keel::f64 hx = cam.box_half.x;
    const keel::f64 hy = cam.box_half.y;
    const keel::f64 hz = cam.box_half.z;

    // Determine which 3 cube walls are at the back (outward normal pointing away from viewer)
    const keel::f64 back_x = (cam.view_dir.x >= 0.0) ? -hx : hx;
    const keel::f64 front_x = -back_x;
    const keel::f64 back_y = (cam.view_dir.y >= 0.0) ? -hy : hy;
    const keel::f64 front_y = -back_y;
    const keel::f64 back_z = (cam.view_dir.z >= 0.0) ? -hz : hz;

    VectorPath wall_path;
    wall_path.Reserve(6u, 5u);

    auto drawCubeQuad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Color fill, Color stroke) {
        wall_path.Clear();
        const Vec2 ring[4] = {
            cam.projectCube(a),
            cam.projectCube(b),
            cam.projectCube(c),
            cam.projectCube(d)
        };
        wall_path.AddClosedRing(keel::ArrayRef<Vec2>(ring, 4u));
        canvas.DrawPath(wall_path, PathPaint{
            .fillColor = fill,
            .strokeColor = stroke,
            .strokeWidthPx = 0.85f,
            .renderFill = (fill.a > 0u),
            .renderStroke = (stroke.a > 0u)
        });
    };

    // 1. Back 3 walls of 3D Plot Box
    if (ax.visible) {
        drawCubeQuad({-hx, -hy, back_z}, {hx, -hy, back_z}, {hx, hy, back_z}, {-hx, hy, back_z}, wall_bg_xy, box_edge_col);
        drawCubeQuad({back_x, -hy, -hz}, {back_x, hy, -hz}, {back_x, hy, hz}, {back_x, -hy, hz}, wall_bg_side, box_edge_col);
        drawCubeQuad({-hx, back_y, -hz}, {hx, back_y, -hz}, {hx, back_y, hz}, {-hx, back_y, hz}, wall_bg_side, box_edge_col);
    }

    // 2. Compute X, Y, Z Ticks & Draw 3D Grid Lines on Back Walls
    const ComputedAxisTicks xTicks = ax.xLog
        ? TickEngine::ComputeLog10(state.xLo, state.xHi, pr.w * 0.6f, ax.xTicks, ax.xTickLabels)
        : TickEngine::ComputeLinear(state.xLo, state.xHi, pr.w * 0.6f, true, ax.xTicks, ax.xTickLabels);
    const ComputedAxisTicks yTicks = ax.yLog
        ? TickEngine::ComputeLog10(state.yLo, state.yHi, pr.w * 0.6f, ax.yTicks, ax.yTickLabels)
        : TickEngine::ComputeLinear(state.yLo, state.yHi, pr.w * 0.6f, true, ax.yTicks, ax.yTickLabels);
    const ComputedAxisTicks zTicks = ax.zLog
        ? TickEngine::ComputeLog10(state.zLo, state.zHi, pr.h * 0.6f, ax.zTicks, ax.zTickLabels)
        : TickEngine::ComputeLinear(state.zLo, state.zHi, pr.h * 0.6f, false, ax.zTicks, ax.zTickLabels);

    auto drawGrid3D = [&](Vec3 a, Vec3 b) {
        const Vec2 pa = cam.projectCube(a);
        const Vec2 pb = cam.projectCube(b);
        if (ax.gridLineStyle == LineStyle::Solid) {
            canvas.DrawLine(pa, pb, grid_col, 0.8f);
        } else if (ax.gridLineStyle != LineStyle::None) {
            MarkerPainter::DrawStyledSegment(canvas, pa, pb, ax.gridLineStyle, grid_col, 0.8f);
        }
    };

    if (ax.visible && ax.xMinorGrid) {
        for (keel::usize i = 0u; i < xTicks.minorValues.size(); ++i) {
            const keel::f64 cx = Camera3D::normCoord(xTicks.minorValues[i], state.xLo, state.xHi, ax.xLog, ax.xReverse, hx);
            if (!keel::is_finite(cx)) continue;
            MarkerPainter::DrawStyledSegment(canvas, cam.projectCube({cx, -hy, back_z}), cam.projectCube({cx, hy, back_z}), LineStyle::Dotted, grid_minor_col, 0.7f);
            MarkerPainter::DrawStyledSegment(canvas, cam.projectCube({cx, back_y, -hz}), cam.projectCube({cx, back_y, hz}), LineStyle::Dotted, grid_minor_col, 0.7f);
        }
    }
    if (ax.visible && ax.yMinorGrid) {
        for (keel::usize i = 0u; i < yTicks.minorValues.size(); ++i) {
            const keel::f64 cy = Camera3D::normCoord(yTicks.minorValues[i], state.yLo, state.yHi, ax.yLog, ax.yReverse, hy);
            if (!keel::is_finite(cy)) continue;
            MarkerPainter::DrawStyledSegment(canvas, cam.projectCube({-hx, cy, back_z}), cam.projectCube({hx, cy, back_z}), LineStyle::Dotted, grid_minor_col, 0.7f);
            MarkerPainter::DrawStyledSegment(canvas, cam.projectCube({back_x, cy, -hz}), cam.projectCube({back_x, cy, hz}), LineStyle::Dotted, grid_minor_col, 0.7f);
        }
    }
    if (ax.visible && ax.zMinorGrid) {
        for (keel::usize i = 0u; i < zTicks.minorValues.size(); ++i) {
            const keel::f64 cz = Camera3D::normCoord(zTicks.minorValues[i], state.zLo, state.zHi, ax.zLog, ax.zReverse, hz);
            if (!keel::is_finite(cz)) continue;
            MarkerPainter::DrawStyledSegment(canvas, cam.projectCube({back_x, -hy, cz}), cam.projectCube({back_x, hy, cz}), LineStyle::Dotted, grid_minor_col, 0.7f);
            MarkerPainter::DrawStyledSegment(canvas, cam.projectCube({-hx, back_y, cz}), cam.projectCube({hx, back_y, cz}), LineStyle::Dotted, grid_minor_col, 0.7f);
        }
    }

    if (ax.visible && ax.xGrid) {
        for (keel::usize i = 0u; i < xTicks.majorValues.size(); ++i) {
            const keel::f64 cx = Camera3D::normCoord(xTicks.majorValues[i], state.xLo, state.xHi, ax.xLog, ax.xReverse, hx);
            if (!keel::is_finite(cx)) continue;
            drawGrid3D({cx, -hy, back_z}, {cx, hy, back_z});
            drawGrid3D({cx, back_y, -hz}, {cx, back_y, hz});
        }
    }
    if (ax.visible && ax.yGrid) {
        for (keel::usize i = 0u; i < yTicks.majorValues.size(); ++i) {
            const keel::f64 cy = Camera3D::normCoord(yTicks.majorValues[i], state.yLo, state.yHi, ax.yLog, ax.yReverse, hy);
            if (!keel::is_finite(cy)) continue;
            drawGrid3D({-hx, cy, back_z}, {hx, cy, back_z});
            drawGrid3D({back_x, cy, -hz}, {back_x, cy, hz});
        }
    }
    if (ax.visible && ax.zGrid) {
        for (keel::usize i = 0u; i < zTicks.majorValues.size(); ++i) {
            const keel::f64 cz = Camera3D::normCoord(zTicks.majorValues[i], state.zLo, state.zHi, ax.zLog, ax.zReverse, hz);
            if (!keel::is_finite(cz)) continue;
            drawGrid3D({back_x, -hy, cz}, {back_x, hy, cz});
            drawGrid3D({-hx, back_y, cz}, {hx, back_y, cz});
        }
    }

    // 3. Assemble & Depth-Sort All 3D Primitives (Painter's Algorithm)
    keel::Array<Prim3D> prims;
    prims.reserve(4096u);

    // Headlight slightly above-right of camera for crisp surface relief shading
    Vec3 light_dir{
        cam.view_dir.x + 0.35 * cam.right_u.x + 0.45 * cam.up_v.x,
        cam.view_dir.y + 0.35 * cam.right_u.y + 0.45 * cam.up_v.y,
        cam.view_dir.z + 0.35 * cam.right_u.z + 0.45 * cam.up_v.z
    };
    const keel::f64 l_norm = keel::sqrt(keel::max(1e-12, dot3(light_dir, light_dir)));
    light_dir.x /= l_norm; light_dir.y /= l_norm; light_dir.z /= l_norm;

    const keel::f64 clo = ax.cLo;
    const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (clo + 1.0);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible) continue;

        const keel::u8 alpha = keel::as<keel::u8>(
            keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
        );

        switch (s.kind) {
        case ChartKind::Surface: {
            const keel::usize rows = keel::as<keel::usize>(s.gridRows);
            const keel::usize cols = keel::as<keel::usize>(s.gridCols);
            if (rows < 2u || cols < 2u || s.z.size() < rows * cols) break;

            const bool has_fill = (s.faceMode != ColorMode::None) && (alpha > 0u);
            const bool has_edge = (s.edgeMode != ColorMode::None) && (s.lineStyle != LineStyle::None);
            const bool is_shaded_surf = (s.faceMode == ColorMode::Flat || s.faceMode == ColorMode::Interp);

            for (keel::usize r = 0u; r + 1u < rows; ++r) {
                for (keel::usize c = 0u; c + 1u < cols; ++c) {
                    const keel::usize i00 = r * cols + c;
                    const keel::usize i01 = r * cols + (c + 1u);
                    const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                    const keel::usize i10 = (r + 1u) * cols + c;
                    const keel::f64 z00 = s.z[i00], z01 = s.z[i01], z11 = s.z[i11], z10 = s.z[i10];
                    if (!keel::is_finite(z00) || !keel::is_finite(z01) || !keel::is_finite(z11) || !keel::is_finite(z10)) {
                        continue;
                    }

                    const Vec3 v00 = cam.dataToCube(gridCoordX3D(s, r, c, cols), gridCoordY3D(s, r, c, cols), z00);
                    const Vec3 v01 = cam.dataToCube(gridCoordX3D(s, r, c + 1u, cols), gridCoordY3D(s, r, c + 1u, cols), z01);
                    const Vec3 v11 = cam.dataToCube(gridCoordX3D(s, r + 1u, c + 1u, cols), gridCoordY3D(s, r + 1u, c + 1u, cols), z11);
                    const Vec3 v10 = cam.dataToCube(gridCoordX3D(s, r + 1u, c, cols), gridCoordY3D(s, r + 1u, c, cols), z10);
                    if (!keel::is_finite(v00.z) || !keel::is_finite(v01.z) || !keel::is_finite(v11.z) || !keel::is_finite(v10.z)) {
                        continue;
                    }

                    keel::f64 d0 = 0.0, d1 = 0.0, d2 = 0.0, d3 = 0.0;
                    Prim3D p;
                    p.kind = PrimKind::Quad;
                    p.count = 4u;
                    p.pts[0u] = cam.projectCube(v00, &d0);
                    p.pts[1u] = cam.projectCube(v01, &d1);
                    p.pts[2u] = cam.projectCube(v11, &d2);
                    p.pts[3u] = cam.projectCube(v10, &d3);
                    p.depth = 0.25 * (d0 + d1 + d2 + d3);

                    const keel::f64 cv = (!s.cdata.empty() && i00 < s.cdata.size())
                        ? (s.faceMode == ColorMode::Interp
                            ? 0.25 * (s.cdata[i00] + s.cdata[i01] + s.cdata[i11] + s.cdata[i10])
                            : s.cdata[i00])
                        : (0.25 * (z00 + z01 + z11 + z10));

                    if (has_fill) {
                        Color fc = (s.faceMode == ColorMode::Fixed)
                            ? WithPlotAlpha(s.faceColor, alpha)
                            : SampleColormapLut(ax.colormapLut, cv, clo, chi, alpha);
                        if (is_shaded_surf) {
                            const Vec3 nrm = cross3(sub3(v01, v00), sub3(v10, v00));
                            const keel::f64 nl = keel::sqrt(dot3(nrm, nrm));
                            if (nl > 1e-12) {
                                const keel::f64 ndotl = keel::abs(dot3(nrm, light_dir)) / nl;
                                fc = shadeColor(fc, 0.76 + 0.26 * ndotl);
                            }
                        }
                        p.fill = fc;
                        p.draw_fill = true;
                    }
                    if (has_edge) {
                        p.stroke = (s.edgeMode == ColorMode::Fixed)
                            ? WithPlotAlpha(s.edgeColor, (rows > 80u || cols > 80u) ? 115u : 195u)
                            : SampleColormapLut(ax.colormapLut, cv, clo, chi, 240u);
                        p.stroke_w = keel::max(0.55f, s.lineWidth * 0.75f);
                        p.draw_stroke = true;
                    }
                    prims.push_back(p);
                }
            }
            break;
        }

        case ChartKind::Contour: {
            const keel::usize rows = keel::as<keel::usize>(s.gridRows);
            const keel::usize cols = keel::as<keel::usize>(s.gridCols);
            if (rows < 2u || cols < 2u || s.z.size() < rows * cols) break;

            keel::Array<keel::f64> levels;
            if (!s.aux1.empty()) {
                for (keel::usize i = 0u; i < s.aux1.size(); ++i) {
                    if (keel::is_finite(s.aux1[i])) levels.push_back(s.aux1[i]);
                }
            } else {
                const keel::f64 zmin = s.cMin, zmax = (s.cMax > s.cMin) ? s.cMax : (s.cMin + 1.0);
                for (keel::usize i = 1u; i <= 8u; ++i) {
                    levels.push_back(zmin + (zmax - zmin) * keel::as<keel::f64>(i) / 9.0);
                }
            }

            const keel::f32 lw = keel::max(0.85f, s.lineWidth);
            for (keel::usize li = 0u; li < levels.size(); ++li) {
                const keel::f64 lv = levels[li];
                const keel::f64 z_plane = s.contourAtZMin ? state.zLo : lv;
                const Color lc = SampleColormapLut(ax.colormapLut, lv, clo, chi, 240u);

                for (keel::usize r = 0u; r + 1u < rows; ++r) {
                    for (keel::usize c = 0u; c + 1u < cols; ++c) {
                        const keel::f64 z0 = s.z[r * cols + c];
                        const keel::f64 z1 = s.z[r * cols + (c + 1u)];
                        const keel::f64 z2 = s.z[(r + 1u) * cols + (c + 1u)];
                        const keel::f64 z3 = s.z[(r + 1u) * cols + c];
                        if (!keel::is_finite(z0) || !keel::is_finite(z1) || !keel::is_finite(z2) || !keel::is_finite(z3)) continue;

                        keel::u32 mask = 0u;
                        if (z0 >= lv) mask |= 1u;
                        if (z1 >= lv) mask |= 2u;
                        if (z2 >= lv) mask |= 4u;
                        if (z3 >= lv) mask |= 8u;
                        if (mask == 0u || mask == 15u) continue;

                        const Vec3 p0 = cam.dataToCube(gridCoordX3D(s, r, c, cols), gridCoordY3D(s, r, c, cols), z_plane);
                        const Vec3 p1 = cam.dataToCube(gridCoordX3D(s, r, c + 1u, cols), gridCoordY3D(s, r, c + 1u, cols), z_plane);
                        const Vec3 p2 = cam.dataToCube(gridCoordX3D(s, r + 1u, c + 1u, cols), gridCoordY3D(s, r + 1u, c + 1u, cols), z_plane);
                        const Vec3 p3 = cam.dataToCube(gridCoordX3D(s, r + 1u, c, cols), gridCoordY3D(s, r + 1u, c, cols), z_plane);

                        auto lerp3 = [&](Vec3 a, Vec3 b, keel::f64 za, keel::f64 zb) -> Vec3 {
                            const keel::f64 dz = zb - za;
                            const keel::f64 t = (keel::abs(dz) > 1e-15) ? keel::clamp((lv - za) / dz, 0.0, 1.0) : 0.5;
                            return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
                        };
                        auto emitSeg3 = [&](Vec3 a, Vec3 b) {
                            keel::f64 da = 0.0, db = 0.0;
                            Prim3D seg;
                            seg.kind = PrimKind::Segment;
                            seg.count = 2u;
                            seg.pts[0u] = cam.projectCube(a, &da);
                            seg.pts[1u] = cam.projectCube(b, &db);
                            seg.depth = 0.5 * (da + db) - (s.contourAtZMin ? 0.002 : 0.0);
                            seg.stroke = lc;
                            seg.stroke_w = lw;
                            seg.lineStyle = s.lineStyle;
                            seg.draw_stroke = true;
                            prims.push_back(seg);
                        };

                        const Vec3 eb = lerp3(p0, p1, z0, z1);
                        const Vec3 er = lerp3(p1, p2, z1, z2);
                        const Vec3 et = lerp3(p3, p2, z3, z2);
                        const Vec3 el_pt = lerp3(p0, p3, z0, z3);

                        switch (mask) {
                        case 1u: case 14u: emitSeg3(el_pt, eb); break;
                        case 2u: case 13u: emitSeg3(eb, er); break;
                        case 3u: case 12u: emitSeg3(el_pt, er); break;
                        case 4u: case 11u: emitSeg3(er, et); break;
                        case 6u: case 9u:  emitSeg3(eb, et); break;
                        case 7u: case 8u:  emitSeg3(el_pt, et); break;
                        case 5u: emitSeg3(el_pt, eb); emitSeg3(er, et); break;
                        case 10u: emitSeg3(el_pt, et); emitSeg3(eb, er); break;
                        default: break;
                        }
                    }
                }
            }
            break;
        }

        case ChartKind::Histogram2: {
            const keel::usize nbx = keel::as<keel::usize>(s.gridRows);
            const keel::usize nby = keel::as<keel::usize>(s.gridCols);
            if (nbx == 0u || nby == 0u || s.aux1.size() < nbx + 1u || s.aux2.size() < nby + 1u || s.z.size() < nbx * nby) break;
            const Color ec(32u, 36u, 44u, 150u);
            for (keel::usize r = 0u; r < nbx; ++r) {
                for (keel::usize c = 0u; c < nby; ++c) {
                    const keel::f64 cnt = s.z[r * nby + c];
                    if (!keel::is_finite(cnt) || cnt <= 0.0) continue;
                    const Color fc = SampleColormapLut(ax.colormapLut, cnt, clo, chi, keel::max<keel::u8>(180u, alpha));
                    emitBox3DPrism(
                        cam, light_dir,
                        s.aux1[r], s.aux1[r + 1u],
                        s.aux2[c], s.aux2[c + 1u],
                        keel::max(0.0, state.zLo), cnt,
                        fc, ec, prims
                    );
                }
            }
            break;
        }

        case ChartKind::Patch: {
            const keel::usize vpf = keel::max<keel::usize>(1u, keel::as<keel::usize>(s.gridRows));
            const keel::usize nf = (s.gridCols > 0u) ? keel::as<keel::usize>(s.gridCols) : (s.x.size() / vpf);
            const bool has_fill = (s.faceMode != ColorMode::None) && (alpha > 0u);
            const bool has_edge = (s.edgeMode != ColorMode::None) && (s.lineStyle != LineStyle::None);

            keel::Array<Vec2> proj_ring;
            for (keel::usize f = 0u; f < nf; ++f) {
                proj_ring.clear();
                keel::f64 dsum = 0.0;
                const keel::usize base = f * vpf;
                for (keel::usize k = 0u; k < vpf && (base + k) < s.x.size() && (base + k) < s.y.size(); ++k) {
                    const keel::f64 xv = s.x[base + k];
                    const keel::f64 yv = s.y[base + k];
                    const keel::f64 zv = (base + k < s.z.size()) ? s.z[base + k] : 0.0;
                    if (!keel::is_finite(xv) || !keel::is_finite(yv) || !keel::is_finite(zv)) continue;
                    const Vec3 cp = cam.dataToCube(xv, yv, zv);
                    if (!keel::is_finite(cp.x) || !keel::is_finite(cp.y) || !keel::is_finite(cp.z)) continue;
                    keel::f64 dp = 0.0;
                    proj_ring.push_back(cam.projectCube(cp, &dp));
                    dsum += dp;
                }
                if (proj_ring.size() < 3u) continue;
                const keel::f64 fdepth = dsum / keel::as<keel::f64>(proj_ring.size());

                const Color fc = (s.faceMode == ColorMode::Fixed || s.cdata.empty())
                    ? WithPlotAlpha(s.faceColor, alpha)
                    : SampleColormapLut(ax.colormapLut, (f < s.cdata.size()) ? s.cdata[f] : s.cdata[0u], clo, chi, alpha);
                const Color ec = has_edge ? WithPlotAlpha(s.edgeColor, 225u) : Color(0u, 0u, 0u, 0u);

                // Fan-triangulate faces with > 4 vertices so `Prim3D` stays compact & zero-alloc
                if (proj_ring.size() <= 4u) {
                    Prim3D p;
                    p.kind = PrimKind::Quad;
                    p.count = keel::as<keel::u8>(proj_ring.size());
                    for (keel::usize k = 0u; k < proj_ring.size(); ++k) p.pts[k] = proj_ring[k];
                    p.depth = fdepth;
                    p.fill = fc;
                    p.stroke = ec;
                    p.stroke_w = keel::max(0.7f, s.lineWidth);
                    p.draw_fill = has_fill;
                    p.draw_stroke = has_edge;
                    prims.push_back(p);
                } else {
                    for (keel::usize k = 1u; k + 1u < proj_ring.size(); ++k) {
                        Prim3D tri;
                        tri.kind = PrimKind::Quad;
                        tri.count = 3u;
                        tri.pts[0u] = proj_ring[0u];
                        tri.pts[1u] = proj_ring[k];
                        tri.pts[2u] = proj_ring[k + 1u];
                        tri.depth = fdepth;
                        tri.fill = fc;
                        tri.stroke = fc;
                        tri.stroke_w = 0.5f;
                        tri.draw_fill = has_fill;
                        tri.draw_stroke = has_fill;
                        prims.push_back(tri);
                    }
                    if (has_edge) {
                        for (keel::usize k = 0u; k < proj_ring.size(); ++k) {
                            Prim3D es;
                            es.kind = PrimKind::Segment;
                            es.count = 2u;
                            es.pts[0u] = proj_ring[k];
                            es.pts[1u] = proj_ring[(k + 1u) % proj_ring.size()];
                            es.depth = fdepth + 0.0005;
                            es.stroke = ec;
                            es.stroke_w = keel::max(0.75f, s.lineWidth);
                            es.draw_stroke = true;
                            prims.push_back(es);
                        }
                    }
                }
            }
            break;
        }

        case ChartKind::Line: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            const Color lcol = WithPlotAlpha(s.color, 245u);
            const keel::f32 lw = keel::max(1.0f, s.lineWidth);

            if (s.lineStyle != LineStyle::None) {
                for (keel::usize i = 0u; i + 1u < n; ++i) {
                    const keel::f64 z0 = (i < s.z.size()) ? s.z[i] : 0.0;
                    const keel::f64 z1 = (i + 1u < s.z.size()) ? s.z[i + 1u] : 0.0;
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(z0) ||
                        !keel::is_finite(s.x[i + 1u]) || !keel::is_finite(s.y[i + 1u]) || !keel::is_finite(z1)) {
                        continue;
                    }
                    const Vec3 c0 = cam.dataToCube(s.x[i], s.y[i], z0);
                    const Vec3 c1 = cam.dataToCube(s.x[i + 1u], s.y[i + 1u], z1);
                    if (!keel::is_finite(c0.x) || !keel::is_finite(c1.x)) continue;
                    keel::f64 d0 = 0.0, d1 = 0.0;
                    Prim3D seg;
                    seg.kind = PrimKind::Segment;
                    seg.count = 2u;
                    seg.pts[0u] = cam.projectCube(c0, &d0);
                    seg.pts[1u] = cam.projectCube(c1, &d1);
                    seg.depth = 0.5 * (d0 + d1) + 0.001;
                    seg.stroke = lcol;
                    seg.stroke_w = lw;
                    seg.lineStyle = s.lineStyle;
                    seg.draw_stroke = true;
                    prims.push_back(seg);
                }
            }
            if (!s.marker.empty()) {
                const bool fill_mk = (s.markerFaceMode == ColorMode::Fixed || s.markerFaceMode == ColorMode::Auto);
                const Color mf = (s.markerFaceMode == ColorMode::Fixed) ? WithPlotAlpha(s.markerFaceColor) : lcol;
                const keel::usize stride = (s.isPreDecimated && n > 512u) ? (n / 256u) : 1u;
                for (keel::usize i = 0u; i < n; i += stride) {
                    const keel::f64 zv = (i < s.z.size()) ? s.z[i] : 0.0;
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(zv)) continue;
                    keel::f64 dp = 0.0;
                    Prim3D mp;
                    mp.kind = PrimKind::Marker;
                    mp.pts[0u] = cam.projectCube(cam.dataToCube(s.x[i], s.y[i], zv), &dp);
                    mp.depth = dp + 0.002;
                    mp.marker_sym = s.marker;
                    mp.marker_rad = 0.5f * s.markerSize;
                    mp.stroke = lcol;
                    mp.fill = mf;
                    mp.stroke_w = lw;
                    mp.draw_stroke = true;
                    mp.draw_fill = fill_mk;
                    prims.push_back(mp);
                }
            }
            break;
        }

        case ChartKind::Scatter: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            const keel::StringRef mk = s.marker.empty() ? keel::StringRef("o") : s.marker;
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 zv = (i < s.z.size()) ? s.z[i] : 0.0;
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(zv)) continue;
                keel::f64 dp = 0.0;
                Prim3D mp;
                mp.kind = PrimKind::Marker;
                mp.pts[0u] = cam.projectCube(cam.dataToCube(s.x[i], s.y[i], zv), &dp);
                mp.depth = dp + 0.002;
                mp.marker_sym = mk;
                keel::f32 diam = keel::clamp(s.markerSize, 3.0f, 36.0f);
                if (i < s.sizes.size() && keel::is_finite(s.sizes[i]) && s.sizes[i] > 0.0) {
                    diam = keel::clamp(keel::as<keel::f32>(keel::sqrt(s.sizes[i])) * 1.15f, 2.0f, 52.0f);
                }
                mp.marker_rad = 0.5f * diam;
                Color pc = WithPlotAlpha(s.color, keel::max<keel::u8>(40u, alpha));
                if (s.cdataCols == 3u && (i * 3u + 2u) < s.cdata.size()) {
                    pc = Color(
                        keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 0u] * 255.0), keel::i64(0), keel::i64(255))),
                        keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 1u] * 255.0), keel::i64(0), keel::i64(255))),
                        keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 2u] * 255.0), keel::i64(0), keel::i64(255))),
                        keel::max<keel::u8>(40u, alpha)
                    );
                } else if (s.cdataCols == 1u && i < s.cdata.size()) {
                    pc = SampleColormapLut(ax.colormapLut, s.cdata[i], clo, chi, keel::max<keel::u8>(40u, alpha));
                }
                mp.stroke = pc;
                mp.fill = Color(pc.r, pc.g, pc.b, 190u);
                mp.stroke_w = keel::max(1.0f, s.lineWidth);
                mp.draw_stroke = (s.markerEdgeMode != ColorMode::None);
                mp.draw_fill = (s.markerFaceMode != ColorMode::None);
                prims.push_back(mp);
            }
            break;
        }

        case ChartKind::Stem: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            const Color col = WithPlotAlpha(s.color, 240u);
            const keel::StringRef mk = s.marker.empty() ? keel::StringRef("o") : s.marker;
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 zv = (i < s.z.size()) ? s.z[i] : 0.0;
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(zv)) continue;
                keel::f64 d0 = 0.0, d1 = 0.0;
                const Vec2 p_base = cam.projectCube(cam.dataToCube(s.x[i], s.y[i], s.baseValue), &d0);
                const Vec2 p_tip = cam.projectCube(cam.dataToCube(s.x[i], s.y[i], zv), &d1);

                Prim3D seg;
                seg.kind = PrimKind::Segment;
                seg.count = 2u;
                seg.pts[0u] = p_base;
                seg.pts[1u] = p_tip;
                seg.depth = 0.5 * (d0 + d1);
                seg.stroke = col;
                seg.stroke_w = keel::max(1.0f, s.lineWidth);
                seg.lineStyle = s.lineStyle;
                seg.draw_stroke = true;
                prims.push_back(seg);

                Prim3D mp;
                mp.kind = PrimKind::Marker;
                mp.pts[0u] = p_tip;
                mp.depth = d1 + 0.002;
                mp.marker_sym = mk;
                mp.marker_rad = 0.5f * s.markerSize;
                mp.stroke = col;
                mp.fill = col;
                mp.stroke_w = 1.2f;
                mp.draw_stroke = true;
                mp.draw_fill = (s.markerFaceMode == ColorMode::Fixed);
                prims.push_back(mp);
            }
            break;
        }

        case ChartKind::Quiver: {
            const keel::usize n = keel::min(keel::min(s.x.size(), s.y.size()), keel::min(s.aux1.size(), s.aux2.size()));
            const Color col = WithPlotAlpha(s.color, 240u);
            const keel::f32 lw = keel::max(1.0f, s.lineWidth);
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 z0 = (i < s.z.size()) ? s.z[i] : 0.0;
                const keel::f64 wv = (i < s.sizes.size()) ? s.sizes[i] : 0.0;
                const keel::f64 u = s.aux1[i] * s.quiverScale;
                const keel::f64 v = s.aux2[i] * s.quiverScale;
                const keel::f64 w = wv * s.quiverScale;
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(z0)) continue;
                keel::f64 d0 = 0.0, d1 = 0.0;
                const Vec2 p0 = cam.projectCube(cam.dataToCube(s.x[i], s.y[i], z0), &d0);
                const Vec2 p1 = cam.projectCube(cam.dataToCube(s.x[i] + u, s.y[i] + v, z0 + w), &d1);
                Prim3D seg;
                seg.kind = PrimKind::Segment;
                seg.count = 2u;
                seg.pts[0u] = p0;
                seg.pts[1u] = p1;
                seg.depth = 0.5 * (d0 + d1);
                seg.stroke = col;
                seg.stroke_w = lw;
                seg.draw_stroke = true;
                prims.push_back(seg);
            }
            break;
        }

        default:
            break;
        }
    }

    keel::sort(prims.begin(), prims.end(), [](const Prim3D& a, const Prim3D& b) noexcept {
        return a.depth < b.depth;
    });

    canvas.PushClip(pr);
    VectorPath qpath;
    qpath.Reserve(6u, 5u);

    for (keel::usize i = 0u; i < prims.size(); ++i) {
        const Prim3D& p = prims[i];
        if (p.kind == PrimKind::Quad) {
            qpath.Clear();
            qpath.AddClosedRing(keel::ArrayRef<Vec2>(p.pts.data(), p.count));
            // Subtle anti-seam fill stroke when edge is off so surfaces never show hairline cracks
            const bool anti_seam = p.draw_fill && !p.draw_stroke && (p.fill.a >= 245u);
            canvas.DrawPath(qpath, PathPaint{
                .fillColor = p.fill,
                .strokeColor = p.draw_stroke ? p.stroke : p.fill,
                .strokeWidthPx = p.draw_stroke ? p.stroke_w : (anti_seam ? 0.45f : 0.0f),
                .renderFill = p.draw_fill,
                .renderStroke = p.draw_stroke || anti_seam
            });
        } else if (p.kind == PrimKind::Segment) {
            MarkerPainter::DrawStyledSegment(canvas, p.pts[0u], p.pts[1u], p.lineStyle, p.stroke, p.stroke_w);
        } else if (p.kind == PrimKind::Marker) {
            MarkerPainter::DrawMarker(
                canvas, p.pts[0u], p.marker_sym, p.marker_rad,
                p.stroke, p.draw_stroke, p.fill, p.draw_fill, p.stroke_w
            );
        }
    }

    // 3D `text(x, y, z, str)` labels
    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible || s.kind != ChartKind::Text || s.x.empty() || s.y.empty() || s.label.empty()) continue;
        const keel::f64 zv = (!s.z.empty()) ? s.z[0u] : 0.0;
        const Vec2 tp = cam.projectCube(cam.dataToCube(s.x[0u], s.y[0u], zv));
        const keel::f32 tfs = keel::clamp(s.fontSize, 8.0f, 22.0f);
        canvas.DrawText(s.label, {tp.x, tp.y - tfs * 0.5f}, tfs, AdaptNeutralInkForSurface(WithPlotAlpha(s.color), fig_bg));
    }
    canvas.PopClip();

    // Optional front wireframe cube edges when Box is enabled
    if (ax.visible && ax.boxOn) {
        const Color front_col = box_edge_col.WithAlpha(110u);
        const keel::f64 front_z = -back_z;
        canvas.DrawLine(cam.projectCube({-hx, front_y, front_z}), cam.projectCube({hx, front_y, front_z}), front_col, 0.8f);
        canvas.DrawLine(cam.projectCube({front_x, -hy, front_z}), cam.projectCube({front_x, hy, front_z}), front_col, 0.8f);
        canvas.DrawLine(cam.projectCube({front_x, front_y, -hz}), cam.projectCube({front_x, front_y, hz}), front_col, 0.8f);
    }

    // 4. Outward Axis Spine Rulers, Ticks & Axis Titles (`xLabel`, `yLabel`, `zLabel`, `title`)
    if (ax.visible) {
    const Vec2 box_c = cam.projectCube({0.0, 0.0, 0.0});
    auto drawAxisTicks3D = [&](Vec3 p_start, Vec3 p_end, Vec3 out_step, const ComputedAxisTicks& ticks,
                               keel::f64 lo, keel::f64 hi, bool is_log, bool is_rev, keel::f64 half_ext,
                               keel::i32 vary_axis, keel::StringRef axis_title) {
        canvas.DrawLine(cam.projectCube(p_start), cam.projectCube(p_end), box_edge_col, 1.1f);
        for (keel::usize i = 0u; i < ticks.majorValues.size() && i < ticks.majorLabels.size(); ++i) {
            const keel::f64 c_val = Camera3D::normCoord(ticks.majorValues[i], lo, hi, is_log, is_rev, half_ext);
            if (!keel::is_finite(c_val)) continue;
            Vec3 base = p_start;
            if (vary_axis == 0) base.x = c_val;
            else if (vary_axis == 1) base.y = c_val;
            else base.z = c_val;

            const Vec2 s0 = cam.projectCube(base);
            const Vec2 s1 = cam.projectCube({base.x + out_step.x, base.y + out_step.y, base.z + out_step.z});
            canvas.DrawLine(s0, s1, box_edge_col, 1.0f);

            Vec2 dir{s1.x - s0.x, s1.y - s0.y};
            const keel::f32 dl = keel::sqrt(dir.x * dir.x + dir.y * dir.y);
            if (dl > 0.2f) { dir.x /= dl; dir.y /= dl; }
            else {
                dir = {s0.x - box_c.x, s0.y - box_c.y};
                const keel::f32 cl = keel::max(1.0f, keel::sqrt(dir.x * dir.x + dir.y * dir.y));
                dir.x /= cl; dir.y /= cl;
            }
            if (box.showTickLabels) {
                const Vec2 lp{s1.x + dir.x * 12.0f, s1.y + dir.y * 8.0f};
                const keel::StringRef tlbl = ticks.majorLabels[i];
                const keel::f32 tfs = fs * 0.88f;
                const keel::f32 ttw = canvas.MeasureText(tlbl, tfs).x;
                const keel::f32 tbh = keel::max(12.0f, tfs * 1.25f);
                canvas.DrawTextBox(tlbl, Rect(lp.x - ttw * 0.5f - 1.0f, lp.y - tbh * 0.5f, ttw + 2.0f, tbh), tfs, txt_col, 0.5f, 0.5f);
            }
        }

        if (box.showAxisLabels && !axis_title.empty()) {
            const Vec3 mid{
                0.5 * (p_start.x + p_end.x) + out_step.x * 4.2,
                0.5 * (p_start.y + p_end.y) + out_step.y * 4.2,
                0.5 * (p_start.z + p_end.z) + out_step.z * 4.2
            };
            const Vec2 mp = cam.projectCube(mid);
            const keel::f32 afs = box.labelFontSize;
            const auto trunc_at = TextUtil::TruncateWithEllipsis(axis_title, keel::max(24.0f, pr.w * 0.75f), afs, &canvas);
            if (!trunc_at.empty()) {
                const keel::f32 atw = canvas.MeasureText(trunc_at.as_ref(), afs).x;
                const keel::f32 abh = keel::max(14.0f, afs * 1.3f);
                canvas.DrawTextBoxStyled(trunc_at.as_ref(), Rect(mp.x - atw * 0.5f - 1.0f, mp.y - abh * 0.5f, atw + 2.0f, abh), afs, txt_col, FontStyle::Regular, 0.5f, 0.5f);
            }
        }
    };

    const keel::f64 tick_len = 0.035;
    // X ruler along `(x, front_y, back_z)` extending outward in `front_y`
    drawAxisTicks3D(
        {-hx, front_y, back_z}, {hx, front_y, back_z},
        {0.0, (front_y >= 0.0 ? tick_len : -tick_len), 0.0},
        xTicks, state.xLo, state.xHi, ax.xLog, ax.xReverse, hx, 0, ax.xLabelVisible ? ax.xLabel : keel::StringRef{}
    );
    // Y ruler along `(front_x, y, back_z)` extending outward in `front_x`
    drawAxisTicks3D(
        {front_x, -hy, back_z}, {front_x, hy, back_z},
        {(front_x >= 0.0 ? tick_len : -tick_len), 0.0, 0.0},
        yTicks, state.yLo, state.yHi, ax.yLog, ax.yReverse, hy, 1, ax.yLabelVisible ? ax.yLabel : keel::StringRef{}
    );
    // Z ruler along leftmost silhouette vertical edge `(left_x, left_y, z)`:
    // Pick between `(back_x, front_y)` and `(front_x, back_y)` whichever projects further left on screen!
    const Vec2 cand_a = cam.projectCube({back_x, front_y, 0.0});
    const Vec2 cand_b = cam.projectCube({front_x, back_y, 0.0});
    const keel::f64 zx = (cand_a.x <= cand_b.x) ? back_x : front_x;
    const keel::f64 zy = (cand_a.x <= cand_b.x) ? front_y : back_y;
    drawAxisTicks3D(
        {zx, zy, -hz}, {zx, zy, hz},
        {(zx == front_x ? (front_x >= 0.0 ? tick_len : -tick_len) : 0.0),
         (zy == front_y ? (front_y >= 0.0 ? tick_len : -tick_len) : 0.0),
         0.0},
        zTicks, state.zLo, state.zHi, ax.zLog, ax.zReverse, hz, 2, ax.zLabelVisible ? ax.zLabel : keel::StringRef{}
    );
    }

    for (keel::usize i = 0u; i < ax.series.size(); ++i) {
        const SeriesSceneView& s = ax.series[i];
        if (!s.visible || s.kind != ChartKind::Text || s.x.empty() || s.y.empty() || s.label.empty()) continue;
        const keel::f64 dz = s.z.empty() ? 0.0 : s.z[0u];
        if (!keel::is_finite(s.x[0u]) || !keel::is_finite(s.y[0u]) || !keel::is_finite(dz)) continue;
        const Vec3 cp = cam.dataToCube(s.x[0u], s.y[0u], dz);
        if (!keel::is_finite(cp.x) || !keel::is_finite(cp.y) || !keel::is_finite(cp.z)) continue;
        SeriesSceneView adapted = s;
        adapted.color = AdaptNeutralInkForSurface(s.color, fig_bg);
        Cartesian2DRenderer::DrawTextAtScreenPoint(canvas, adapted, cam.projectCube(cp), pr);
    }

    if (is_active_axes) {
        canvas.DrawRoundRect(pr, 2.0f, Color(0u, 0u, 0u, 0u), active_accent.WithAlpha(120u), 1.2f);
    }

    if (box.showTitle && ax.titleVisible && !ax.title.empty()) {
        const bool has_cell = (box.cellBoundRect.w > 8.0f && box.cellBoundRect.h > 8.0f);
        const keel::f32 max_w = (box.maxTitleWidth > 4.0f) ? box.maxTitleWidth : keel::max(pr.w, box.outerRect.w);
        const keel::f32 tfs = box.titleFontSize;
        auto trunc = TextUtil::TruncateWithEllipsis(ax.title, max_w, tfs, &canvas);
        if (!trunc.empty()) {
            keel::f32 tw = canvas.MeasureTextStyled(trunc.as_ref(), tfs, FontStyle::Bold).x;
            if (tw > max_w && max_w > 12.0f) {
                trunc = TextUtil::TruncateWithEllipsis(ax.title, max_w * (max_w / tw) * 0.98f, tfs, &canvas);
                tw = canvas.MeasureTextStyled(trunc.as_ref(), tfs, FontStyle::Bold).x;
            }
            const keel::f32 th = tfs * 1.25f;
            keel::f32 tx = pr.Center().x - tw * 0.5f;
            keel::f32 ty = pr.y - th - 3.0f;
            if (has_cell) {
                tx = keel::clamp(tx, box.cellBoundRect.x + 3.0f, keel::max(box.cellBoundRect.x + 3.0f, box.cellBoundRect.Right() - 3.0f - tw));
                ty = keel::max(box.cellBoundRect.y + 1.0f, ty);
            }
            canvas.DrawTextBoxStyled(
                trunc.as_ref(),
                Rect(tx, ty, tw + 2.0f, th),
                tfs,
                txt_col,
                FontStyle::Bold,
                0.0f,
                0.5f
            );
        }
    }
}

} // namespace guikit::plot

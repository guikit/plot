#include "guikit/plot/surface_3d_renderer.hpp"
#include "guikit/plot/plot_simd.hpp"

#include "keel/algo.h"
#include "keel/arena.h"
#include "keel/hash.h"
#include "keel/hash_map.h"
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

[[nodiscard]] Vec3 add3(Vec3 a, Vec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
[[nodiscard]] Vec3 sub3(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
[[nodiscard]] keel::f64 dot3(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
[[nodiscard]] Vec3 cross3(Vec3 a, Vec3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
[[nodiscard]] Vec3 normalize3(Vec3 v) noexcept {
    const keel::f64 len = keel::sqrt(dot3(v, v));
    if (len <= 1e-12) return {0.0, 0.0, 1.0};
    return {v.x / len, v.y / len, v.z / len};
}

[[nodiscard]] Color applyBlinnPhong(Color base, Vec3 normal, Vec3 light_dir, Vec3 view_dir) noexcept {
    const keel::f64 nl = keel::sqrt(dot3(normal, normal));
    if (nl <= 1e-12) return base;
    const Vec3 n{normal.x / nl, normal.y / nl, normal.z / nl};
    keel::f64 ndotl = dot3(n, light_dir);
    Vec3 nf = n;
    if (ndotl < 0.0) {
        ndotl = -ndotl;
        nf = {-n.x, -n.y, -n.z};
    }
    const Vec3 h = normalize3(add3(light_dir, view_dir));
    const keel::f64 ndoth = keel::max(0.0, dot3(nf, h));
    const keel::f64 ndoth2 = ndoth * ndoth;
    const keel::f64 ndoth4 = ndoth2 * ndoth2;
    const keel::f64 ndoth16 = ndoth4 * ndoth4 * ndoth4 * ndoth4;
    const keel::f64 spec = 0.14 * ndoth16 * ndoth4; // power 20 specular highlight
    const keel::f64 diff = 0.62 + 0.36 * ndotl;

    const keel::f64 r = keel::clamp(keel::as<keel::f64>(base.r) * diff + 255.0 * spec, 0.0, 255.0);
    const keel::f64 g = keel::clamp(keel::as<keel::f64>(base.g) * diff + 255.0 * spec, 0.0, 255.0);
    const keel::f64 b = keel::clamp(keel::as<keel::f64>(base.b) * diff + 255.0 * spec, 0.0, 255.0);
    return Color(
        keel::as<keel::u8>(keel::round_i64(r)),
        keel::as<keel::u8>(keel::round_i64(g)),
        keel::as<keel::u8>(keel::round_i64(b)),
        base.a
    );
}

struct PreparedLight3D {
    bool infinite = true;
    Vec3 dir_or_pos{}; // Unit direction if infinite, world position if local
    Vec3 half_vec{};   // Precomputed normalize3(dir + view_dir) if infinite
    keel::f64 r = 1.0;
    keel::f64 g = 1.0;
    keel::f64 b = 1.0;
};

[[nodiscard]] keel::f64 fastSpecPow(keel::f64 base, keel::f64 expVal, keel::u32 intExp, bool isIntExp) noexcept {
    if (base <= 0.002) return 0.0;
    if (isIntExp) {
        keel::f64 res = 1.0;
        keel::f64 cur = base;
        keel::u32 e = intExp;
        while (e > 0u) {
            if ((e & 1u) != 0u) res *= cur;
            cur *= cur;
            e >>= 1u;
        }
        return res;
    }
    return keel::pow(base, expVal);
}

[[nodiscard]] Color applyMultiLightPhong(
    Color base,
    Vec3 normal,
    Vec3 world_pt,
    Vec3 view_dir,
    keel::ArrayRef<PreparedLight3D> lights,
    const SeriesSceneView& ser,
    keel::u32 intSpExp,
    bool isIntSpExp
) noexcept {
    if (ser.faceLightingNone) return base;
    const keel::f64 nl2 = dot3(normal, normal);
    if (nl2 <= 1e-24) return base;
    const keel::f64 invNl = 1.0 / keel::sqrt(nl2);
    Vec3 fn{normal.x * invNl, normal.y * invNl, normal.z * invNl};
    if (dot3(fn, view_dir) < 0.0) {
        fn = {-fn.x, -fn.y, -fn.z};
    }
    const keel::f64 br = keel::as<keel::f64>(base.r) * (1.0 / 255.0);
    const keel::f64 bg = keel::as<keel::f64>(base.g) * (1.0 / 255.0);
    const keel::f64 bb = keel::as<keel::f64>(base.b) * (1.0 / 255.0);
    const keel::f64 ka = keel::as<keel::f64>(ser.ambientStrength);
    const keel::f64 kd = keel::as<keel::f64>(ser.diffuseStrength);
    const keel::f64 ks = keel::as<keel::f64>(ser.specularStrength);
    const keel::f64 spExp = keel::max(1.0, keel::as<keel::f64>(ser.specularExponent));
    keel::f64 accR = br * ka, accG = bg * ka, accB = bb * ka;
    for (keel::usize i = 0u; i < lights.size(); ++i) {
        const PreparedLight3D& lt = lights[i];
        Vec3 ld = lt.dir_or_pos;
        if (!lt.infinite) {
            const Vec3 lraw{lt.dir_or_pos.x - world_pt.x, lt.dir_or_pos.y - world_pt.y, lt.dir_or_pos.z - world_pt.z};
            const keel::f64 ll2 = dot3(lraw, lraw);
            if (ll2 <= 1e-24) continue;
            const keel::f64 invLl = 1.0 / keel::sqrt(ll2);
            ld = {lraw.x * invLl, lraw.y * invLl, lraw.z * invLl};
        }
        const keel::f64 ndotl = dot3(fn, ld);
        if (ndotl > 0.0) {
            const keel::f64 diff = kd * ndotl;
            accR += br * lt.r * diff;
            accG += bg * lt.g * diff;
            accB += bb * lt.b * diff;
            if (ks > 0.0) {
                const Vec3 h = lt.infinite ? lt.half_vec : normalize3(add3(ld, view_dir));
                const keel::f64 ndoth = dot3(fn, h);
                if (ndoth > 0.002) {
                    const keel::f64 sp = ks * fastSpecPow(ndoth, spExp, intSpExp, isIntSpExp) * 0.55;
                    accR += lt.r * sp;
                    accG += lt.g * sp;
                    accB += lt.b * sp;
                }
            }
        }
    }
    return Color(
        keel::as<keel::u8>(keel::clamp(keel::round_i64(accR * 255.0), keel::i64(0), keel::i64(255))),
        keel::as<keel::u8>(keel::clamp(keel::round_i64(accG * 255.0), keel::i64(0), keel::i64(255))),
        keel::as<keel::u8>(keel::clamp(keel::round_i64(accB * 255.0), keel::i64(0), keel::i64(255))),
        base.a
    );
}

[[nodiscard]] Color rgb01ToColor(keel::f64 r, keel::f64 g, keel::f64 b, keel::u8 a) noexcept {
    return Color(
        keel::as<keel::u8>(keel::clamp(keel::round_i64(r * 255.0), keel::i64(0), keel::i64(255))),
        keel::as<keel::u8>(keel::clamp(keel::round_i64(g * 255.0), keel::i64(0), keel::i64(255))),
        keel::as<keel::u8>(keel::clamp(keel::round_i64(b * 255.0), keel::i64(0), keel::i64(255))),
        a
    );
}

[[nodiscard]] Color shadeColorSimple(Color c, keel::f64 factor) noexcept {
    if (factor <= 0.0) return Color(0u, 0u, 0u, c.a);
    if (factor <= 1.0) return Color::Lerp(Color(0u, 0u, 0u, c.a), c, keel::as<keel::f32>(factor));
    return c.Lighten(keel::clamp(keel::as<keel::f32>((factor - 1.0) * 0.5), 0.0f, 0.35f));
}

struct Camera3D {
    Vec3 right_u{};
    Vec3 up_v{};
    Vec3 view_dir{}; // Points FROM scene TOWARD observer (higher dot = closer to camera)
    Vec3 box_half{0.5, 0.5, 0.5};
    Vec2 center_px{};
    keel::f32 scale_px = 100.0f;
    keel::f64 depth_min = -1.0;
    keel::f64 depth_max = 1.0;
    keel::f64 depth_inv_span = 0.5;

    keel::f64 xLo = 0.0, xHi = 1.0;
    keel::f64 yLo = 0.0, yHi = 1.0;
    keel::f64 zLo = 0.0, zHi = 1.0;
    bool xLog = false, yLog = false, zLog = false;
    bool x_rev = false, y_rev = false, z_rev = false;
    bool direct_world = false;
    bool perspective = false;
    keel::f64 cam_dist = 0.0;
    Vec3 cam_target{};
    Vec3 inv_dar{1.0, 1.0, 1.0};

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
        if (direct_world) {
            return {
                (dx - cam_target.x) * inv_dar.x,
                (dy - cam_target.y) * inv_dar.y,
                (dz - cam_target.z) * inv_dar.z
            };
        }
        return {
            normCoord(dx, xLo, xHi, xLog, x_rev, box_half.x),
            normCoord(dy, yLo, yHi, yLog, y_rev, box_half.y),
            normCoord(dz, zLo, zHi, zLog, z_rev, box_half.z)
        };
    }

    [[nodiscard]] keel::f32 normDepth(keel::f64 raw_d) const noexcept {
        const keel::f64 t = (raw_d - depth_min) * depth_inv_span;
        return keel::as<keel::f32>(keel::clamp(-0.92 + t * 1.84, -0.96, 0.96));
    }

    [[nodiscard]] Vec2 projectCube(Vec3 p, keel::f32* out_norm_depth = nullptr) const noexcept {
        const keel::f64 sx = dot3(p, right_u);
        const keel::f64 sy = dot3(p, up_v);
        const keel::f64 raw_d = dot3(p, view_dir);
        if (out_norm_depth != nullptr) {
            *out_norm_depth = normDepth(raw_d);
        }
        keel::f64 persp = 1.0;
        if (perspective && cam_dist > 1e-6) {
            persp = cam_dist / keel::max(cam_dist * 0.05, cam_dist - raw_d);
        }
        return {
            center_px.x + keel::as<keel::f32>(sx * persp) * scale_px,
            center_px.y - keel::as<keel::f32>(sy * persp) * scale_px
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

    if (ax.hasExplicitCamera &&
        keel::abs(st.viewAz - ax.viewAz) < 1e-5 &&
        keel::abs(st.viewEl - ax.viewEl) < 1e-5) {
        cam.direct_world = true;
        const keel::f64 darX = (ax.hasDataAspect && ax.darX > 0.0) ? ax.darX : 1.0;
        const keel::f64 darY = (ax.hasDataAspect && ax.darY > 0.0) ? ax.darY : 1.0;
        const keel::f64 darZ = (ax.hasDataAspect && ax.darZ > 0.0) ? ax.darZ : 1.0;
        cam.inv_dar = {1.0 / darX, 1.0 / darY, 1.0 / darZ};
        cam.cam_target = {ax.camTarget[0], ax.camTarget[1], ax.camTarget[2]};
        const Vec3 dv{
            (ax.camPos[0] - ax.camTarget[0]) * cam.inv_dar.x,
            (ax.camPos[1] - ax.camTarget[1]) * cam.inv_dar.y,
            (ax.camPos[2] - ax.camTarget[2]) * cam.inv_dar.z
        };
        const keel::f64 dist = keel::max(1e-9, keel::sqrt(dot3(dv, dv)));
        cam.perspective = ax.perspective;
        cam.cam_dist = dist;
        cam.view_dir = {dv.x / dist, dv.y / dist, dv.z / dist};
        Vec3 upRaw{ax.camUp[0] * cam.inv_dar.x, ax.camUp[1] * cam.inv_dar.y, ax.camUp[2] * cam.inv_dar.z};
        Vec3 rRaw = cross3(upRaw, cam.view_dir);
        if (dot3(rRaw, rRaw) <= 1e-12) {
            rRaw = cross3({0.0, 0.0, 1.0}, cam.view_dir);
        }
        cam.right_u = normalize3(rRaw);
        cam.up_v = normalize3(cross3(cam.view_dir, cam.right_u));

        keel::f64 d_min = 1e12, d_max = -1e12;
        for (keel::i32 c = 0; c < 8; ++c) {
            const Vec3 p = cam.dataToCube(
                (c & 1) ? cam.xHi : cam.xLo,
                (c & 2) ? cam.yHi : cam.yLo,
                (c & 4) ? cam.zHi : cam.zLo
            );
            const keel::f64 d = dot3(p, cam.view_dir);
            d_min = keel::min(d_min, d);
            d_max = keel::max(d_max, d);
        }
        const keel::f64 d_pad = keel::max(1.0, (d_max - d_min) * 0.65);
        cam.depth_min = d_min - d_pad;
        cam.depth_max = d_max + d_pad;
        cam.depth_inv_span = 1.0 / keel::max(1e-6, cam.depth_max - cam.depth_min);
        cam.box_half = ax.clip3D
            ? Vec3{
                keel::max(0.5, 0.5 * (cam.xHi - cam.xLo) * cam.inv_dar.x),
                keel::max(0.5, 0.5 * (cam.yHi - cam.yLo) * cam.inv_dar.y),
                keel::max(0.5, 0.5 * (cam.zHi - cam.zLo) * cam.inv_dar.z)
            }
            : Vec3{1e12, 1e12, 1e12};

        const keel::f64 vaRad = keel::deg_to_rad(keel::clamp(ax.camViewAngle, 0.1, 175.0));
        const keel::f64 span = keel::max(1e-6, 2.0 * dist * keel::tan(0.5 * vaRad));
        const keel::f32 pad_x = ax.visible ? keel::min(48.0f, pr.w * 0.08f) : 0.0f;
        const keel::f32 pad_y = ax.visible ? keel::min(38.0f, pr.h * 0.08f) : 0.0f;
        const keel::f32 avail_w = keel::max(16.0f, pr.w - 2.0f * pad_x);
        const keel::f32 avail_h = keel::max(16.0f, pr.h - 2.0f * pad_y);
        const keel::f32 base_scale = keel::min(avail_w, avail_h) / keel::as<keel::f32>(span);
        const keel::f32 zoom_f = keel::clamp(keel::as<keel::f32>(st.zoom3D), 0.25f, 16.0f);
        cam.scale_px = base_scale * zoom_f;
        cam.center_px = {
            pr.x + pr.w * 0.5f + keel::as<keel::f32>(st.pan3DX) * pr.w,
            pr.y + pr.h * 0.5f + keel::as<keel::f32>(st.pan3DY) * pr.h
        };
        return cam;
    }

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
    keel::f64 d_min = 1e9, d_max = -1e9;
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
                const keel::f64 d = dot3(c, cam.view_dir);
                u_min = keel::min(u_min, u); u_max = keel::max(u_max, u);
                v_min = keel::min(v_min, v); v_max = keel::max(v_max, v);
                d_min = keel::min(d_min, d); d_max = keel::max(d_max, d);
            }
        }
    }
    cam.depth_min = d_min;
    cam.depth_max = d_max;
    cam.depth_inv_span = 1.0 / keel::max(1e-6, d_max - d_min);

    if (ax.perspective) {
        const keel::f64 vaRad = keel::deg_to_rad(keel::clamp(ax.camViewAngle, 1.0, 150.0));
        const keel::f64 baseSpan = keel::max(0.25, keel::max(u_max - u_min, v_max - v_min));
        cam.perspective = true;
        cam.cam_dist = keel::max(d_max * 1.45 + 0.35, 0.5 * baseSpan / keel::tan(0.5 * vaRad));
        u_min = 1e9; u_max = -1e9;
        v_min = 1e9; v_max = -1e9;
        for (keel::i32 ix = -1; ix <= 1; ix += 2) {
            for (keel::i32 iy = -1; iy <= 1; iy += 2) {
                for (keel::i32 iz = -1; iz <= 1; iz += 2) {
                    const Vec3 c{
                        keel::as<keel::f64>(ix) * cam.box_half.x,
                        keel::as<keel::f64>(iy) * cam.box_half.y,
                        keel::as<keel::f64>(iz) * cam.box_half.z
                    };
                    const keel::f64 d = dot3(c, cam.view_dir);
                    const keel::f64 persp = cam.cam_dist / keel::max(cam.cam_dist * 0.05, cam.cam_dist - d);
                    const keel::f64 u = dot3(c, cam.right_u) * persp;
                    const keel::f64 v = dot3(c, cam.up_v) * persp;
                    u_min = keel::min(u_min, u); u_max = keel::max(u_max, u);
                    v_min = keel::min(v_min, v); v_max = keel::max(v_max, v);
                }
            }
        }
    }

    const keel::f64 span_u = keel::max(0.25, u_max - u_min);
    const keel::f64 span_v = keel::max(0.25, v_max - v_min);
    const keel::f32 pad_x = keel::min(78.0f, keel::min(keel::max(44.0f, pr.w * 0.085f), pr.w * 0.16f));
    const keel::f32 pad_y = keel::min(56.0f, keel::min(keel::max(38.0f, pr.h * 0.08f), pr.h * 0.15f));
    const keel::f32 avail_w = keel::max(24.0f, pr.w - 2.0f * pad_x);
    const keel::f32 avail_h = keel::max(24.0f, pr.h - 2.0f * pad_y);

    const keel::f32 base_scale = keel::min(avail_w / keel::as<keel::f32>(span_u), avail_h / keel::as<keel::f32>(span_v));
    const keel::f32 zoom_f = keel::clamp(keel::as<keel::f32>(st.zoom3D), 0.25f, 16.0f);
    cam.scale_px = base_scale * zoom_f;
    cam.center_px = {
        pr.x + pr.w * 0.5f + keel::as<keel::f32>(st.pan3DX) * pr.w - keel::as<keel::f32>(0.5 * (u_min + u_max)) * cam.scale_px,
        pr.y + pr.h * 0.5f + keel::as<keel::f32>(st.pan3DY) * pr.h + keel::as<keel::f32>(0.5 * (v_min + v_max)) * cam.scale_px
    };
    return cam;
}

[[nodiscard]] keel::f64 gridCoordX3D(const SeriesSceneView& s, keel::usize r, keel::usize c, keel::usize cols) noexcept {
    const keel::usize rows = keel::as<keel::usize>(s.gridRows);
    if (rows >= 2u && r < rows && s.x.size() >= rows * cols) return s.x[r * cols + c];
    if (c < s.x.size()) return s.x[c];
    return keel::as<keel::f64>(c + 1u);
}

[[nodiscard]] keel::f64 gridCoordY3D(const SeriesSceneView& s, keel::usize r, keel::usize c, keel::usize cols) noexcept {
    const keel::usize rows = keel::as<keel::usize>(s.gridRows);
    if (rows >= 2u && r < rows && s.y.size() >= rows * cols) return s.y[r * cols + c];
    if (r < s.y.size()) return s.y[r];
    return keel::as<keel::f64>(r + 1u);
}

struct TranslucentTri3D {
    Vertex3D v0, v1, v2;
    keel::f32 depth = 0.0f;
};

void emitStyledLine3D(
    Vec2 p0, Vec2 p1,
    keel::f32 d0, keel::f32 d1,
    LineStyle style,
    Color col,
    keel::f32 width,
    keel::Array<Line3D>& out_lines
) {
    if (col.a == 0u || style == LineStyle::None) return;
    if (style == LineStyle::Solid) {
        out_lines.push_back(Line3D{p0, p1, d0, d1, width, col});
        return;
    }
    const keel::f32 dx = p1.x - p0.x;
    const keel::f32 dy = p1.y - p0.y;
    const keel::f32 len = keel::hypot(dx, dy);
    if (len < 0.5f) return;

    keel::f32 dash_on = 6.0f, gap1 = 4.0f, dot_on = 0.0f, gap2 = 0.0f;
    if (style == LineStyle::Dotted) {
        dash_on = keel::max(1.2f, width * 1.1f);
        gap1 = keel::max(2.6f, width * 2.2f);
    } else if (style == LineStyle::DashDot) {
        dash_on = keel::max(6.0f, width * 4.5f);
        gap1 = keel::max(3.0f, width * 2.2f);
        dot_on = keel::max(1.2f, width * 1.1f);
        gap2 = gap1;
    }
    const keel::f32 period = dash_on + gap1 + dot_on + gap2;
    keel::f32 t = 0.0f;
    while (t < len) {
        const keel::f32 s0 = t;
        const keel::f32 s1 = keel::min(len, t + dash_on);
        if (s1 > s0) {
            const keel::f32 f0 = s0 / len;
            const keel::f32 f1 = s1 / len;
            out_lines.push_back(Line3D{
                {p0.x + dx * f0, p0.y + dy * f0},
                {p0.x + dx * f1, p0.y + dy * f1},
                d0 + (d1 - d0) * f0,
                d0 + (d1 - d0) * f1,
                width,
                col
            });
        }
        if (dot_on > 0.0f) {
            const keel::f32 m0 = t + dash_on + gap1;
            const keel::f32 m1 = keel::min(len, m0 + dot_on);
            if (m0 < len && m1 > m0) {
                const keel::f32 f0 = m0 / len;
                const keel::f32 f1 = m1 / len;
                out_lines.push_back(Line3D{
                    {p0.x + dx * f0, p0.y + dy * f0},
                    {p0.x + dx * f1, p0.y + dy * f1},
                    d0 + (d1 - d0) * f0,
                    d0 + (d1 - d0) * f1,
                    width,
                    col
                });
            }
        }
        t += period;
    }
}

constexpr keel::StaticArray<Vec2, 8> kUnitCircle8{{
    {1.0f, 0.0f},
    {0.70710678f, 0.70710678f},
    {0.0f, 1.0f},
    {-0.70710678f, 0.70710678f},
    {-1.0f, 0.0f},
    {-0.70710678f, -0.70710678f},
    {0.0f, -1.0f},
    {0.70710678f, -0.70710678f},
}};

constexpr keel::StaticArray<Vec2, 10> kUnitCircle10{{
    {1.0f, 0.0f},
    {0.80901699f, 0.58778525f},
    {0.30901699f, 0.95105652f},
    {-0.30901699f, 0.95105652f},
    {-0.80901699f, 0.58778525f},
    {-1.0f, 0.0f},
    {-0.80901699f, -0.58778525f},
    {-0.30901699f, -0.95105652f},
    {0.30901699f, -0.95105652f},
    {0.80901699f, -0.58778525f},
}};

constexpr keel::StaticArray<Vec2, 14> kUnitCircle14{{
    {1.0f, 0.0f},
    {0.90096887f, 0.43388374f},
    {0.62348980f, 0.78183148f},
    {0.22252093f, 0.97492791f},
    {-0.22252093f, 0.97492791f},
    {-0.62348980f, 0.78183148f},
    {-0.90096887f, 0.43388374f},
    {-1.0f, 0.0f},
    {-0.90096887f, -0.43388374f},
    {-0.62348980f, -0.78183148f},
    {-0.22252093f, -0.97492791f},
    {0.22252093f, -0.97492791f},
    {0.62348980f, -0.78183148f},
    {0.90096887f, -0.43388374f},
}};

constexpr keel::StaticArray<Vec2, 5> kUnitPentagon5{{
    {0.0f, -1.0f},
    {0.95105652f, -0.30901699f},
    {0.58778525f, 0.80901699f},
    {-0.58778525f, 0.80901699f},
    {-0.95105652f, -0.30901699f},
}};

constexpr keel::StaticArray<Vec2, 6> kUnitHexagon6{{
    {0.0f, -1.0f},
    {0.86602540f, -0.5f},
    {0.86602540f, 0.5f},
    {0.0f, 1.0f},
    {-0.86602540f, 0.5f},
    {-0.86602540f, -0.5f},
}};

void emitMarker3D(
    Vec2 center,
    keel::f32 depth,
    keel::StringRef sym,
    keel::f32 rad,
    Color stroke,
    bool draw_stroke,
    Color fill,
    bool draw_fill,
    keel::f32 stroke_w,
    keel::Array<Vertex3D>& opaque_verts,
    keel::Array<keel::u32>& opaque_idx,
    keel::Array<Line3D>& lines,
    keel::Array<TranslucentTri3D>& trans_tris
) {
    if (rad <= 0.25f) return;
    const keel::f32 md = keel::clamp(depth + 0.004f, -0.96f, 0.96f);
    const keel::f32 ld = keel::clamp(depth + 0.0055f, -0.96f, 0.96f);
    const char ch = sym.empty() ? 'o' : sym[0u];

    auto emitConvexFan = [&](const Vec2* pts, keel::usize npts, Color col) {
        if (col.a == 0u || npts < 3u) return;
        if (col.a >= 250u) {
            const keel::u32 base = keel::as<keel::u32>(opaque_verts.size());
            for (keel::usize k = 0u; k < npts; ++k) {
                opaque_verts.push_back(Vertex3D{pts[k], md, col});
            }
            for (keel::usize k = 1u; k + 1u < npts; ++k) {
                opaque_idx.push_back(base);
                opaque_idx.push_back(base + keel::as<keel::u32>(k));
                opaque_idx.push_back(base + keel::as<keel::u32>(k + 1u));
            }
        } else {
            const Vertex3D v0{pts[0u], md, col};
            for (keel::usize k = 1u; k + 1u < npts; ++k) {
                trans_tris.push_back(TranslucentTri3D{
                    v0, Vertex3D{pts[k], md, col}, Vertex3D{pts[k + 1u], md, col}, md
                });
            }
        }
    };

    if (ch == '+' || ch == 'x' || ch == '*') {
        if (!draw_stroke && !draw_fill) return;
        const Color col = draw_stroke ? stroke : fill;
        if (ch == '+' || ch == '*') {
            lines.push_back(Line3D{{center.x - rad, center.y}, {center.x + rad, center.y}, ld, ld, stroke_w, col});
            lines.push_back(Line3D{{center.x, center.y - rad}, {center.x, center.y + rad}, ld, ld, stroke_w, col});
        }
        if (ch == 'x' || ch == '*') {
            const keel::f32 d = rad * 0.7071f;
            lines.push_back(Line3D{{center.x - d, center.y - d}, {center.x + d, center.y + d}, ld, ld, stroke_w, col});
            lines.push_back(Line3D{{center.x - d, center.y + d}, {center.x + d, center.y - d}, ld, ld, stroke_w, col});
        }
        return;
    }

    if (ch == '.') {
        const keel::f32 r = keel::max(1.6f, rad * 0.55f);
        const Color col = draw_fill ? fill : stroke;
        keel::StaticArray<Vec2, 8> pts{};
        for (keel::usize k = 0u; k < kUnitCircle8.size(); ++k) {
            pts[k] = {center.x + r * kUnitCircle8[k].x, center.y + r * kUnitCircle8[k].y};
        }
        emitConvexFan(pts.data(), kUnitCircle8.size(), col);
        return;
    }

    keel::StaticArray<Vec2, 16> ring{};
    keel::usize count = 0u;
    if (ch == 's') {
        const keel::f32 s = rad * 0.88f;
        ring[0u] = {center.x - s, center.y - s};
        ring[1u] = {center.x + s, center.y - s};
        ring[2u] = {center.x + s, center.y + s};
        ring[3u] = {center.x - s, center.y + s};
        count = 4u;
    } else if (ch == 'd') {
        ring[0u] = {center.x, center.y - rad};
        ring[1u] = {center.x + rad * 0.82f, center.y};
        ring[2u] = {center.x, center.y + rad};
        ring[3u] = {center.x - rad * 0.82f, center.y};
        count = 4u;
    } else if (ch == '^') {
        ring[0u] = {center.x, center.y - rad};
        ring[1u] = {center.x + rad * 0.92f, center.y + rad * 0.72f};
        ring[2u] = {center.x - rad * 0.92f, center.y + rad * 0.72f};
        count = 3u;
    } else if (ch == 'v') {
        ring[0u] = {center.x, center.y + rad};
        ring[1u] = {center.x - rad * 0.92f, center.y - rad * 0.72f};
        ring[2u] = {center.x + rad * 0.92f, center.y - rad * 0.72f};
        count = 3u;
    } else if (ch == '>') {
        ring[0u] = {center.x + rad, center.y};
        ring[1u] = {center.x - rad * 0.72f, center.y - rad * 0.92f};
        ring[2u] = {center.x - rad * 0.72f, center.y + rad * 0.92f};
        count = 3u;
    } else if (ch == '<') {
        ring[0u] = {center.x - rad, center.y};
        ring[1u] = {center.x + rad * 0.72f, center.y + rad * 0.92f};
        ring[2u] = {center.x + rad * 0.72f, center.y - rad * 0.92f};
        count = 3u;
    } else if (ch == 'p') {
        for (keel::usize k = 0u; k < kUnitPentagon5.size(); ++k) {
            ring[k] = {center.x + rad * kUnitPentagon5[k].x, center.y + rad * kUnitPentagon5[k].y};
        }
        count = kUnitPentagon5.size();
    } else if (ch == 'h') {
        for (keel::usize k = 0u; k < kUnitHexagon6.size(); ++k) {
            ring[k] = {center.x + rad * kUnitHexagon6[k].x, center.y + rad * kUnitHexagon6[k].y};
        }
        count = kUnitHexagon6.size();
    } else if (rad <= 3.5f) {
        for (keel::usize k = 0u; k < kUnitCircle8.size(); ++k) {
            ring[k] = {center.x + rad * kUnitCircle8[k].x, center.y + rad * kUnitCircle8[k].y};
        }
        count = kUnitCircle8.size();
    } else if (rad <= 7.0f) {
        for (keel::usize k = 0u; k < kUnitCircle10.size(); ++k) {
            ring[k] = {center.x + rad * kUnitCircle10[k].x, center.y + rad * kUnitCircle10[k].y};
        }
        count = kUnitCircle10.size();
    } else {
        for (keel::usize k = 0u; k < kUnitCircle14.size(); ++k) {
            ring[k] = {center.x + rad * kUnitCircle14[k].x, center.y + rad * kUnitCircle14[k].y};
        }
        count = kUnitCircle14.size();
    }

    if (draw_fill && fill.a > 0u) {
        emitConvexFan(ring.data(), count, fill);
    }
    const bool redundantSameColorEdge =
        draw_fill && (fill.a >= 250u) && (rad <= 4.5f) &&
        (stroke.r == fill.r) && (stroke.g == fill.g) && (stroke.b == fill.b);
    if (draw_stroke && stroke.a > 0u && !redundantSameColorEdge) {
        for (keel::usize k = 0u; k < count; ++k) {
            lines.push_back(Line3D{ring[k], ring[(k + 1u) % count], ld, ld, stroke_w, stroke});
        }
    }
}

void emitQuad3D(
    const Vertex3D& v0, const Vertex3D& v1, const Vertex3D& v2, const Vertex3D& v3,
    keel::Array<Vertex3D>& opaque_verts,
    keel::Array<keel::u32>& opaque_idx,
    keel::Array<TranslucentTri3D>& trans_tris
) {
    if (v0.color.a >= 250u && v1.color.a >= 250u && v2.color.a >= 250u && v3.color.a >= 250u) {
        const keel::u32 base = keel::as<keel::u32>(opaque_verts.size());
        opaque_verts.push_back(v0);
        opaque_verts.push_back(v1);
        opaque_verts.push_back(v2);
        opaque_verts.push_back(v3);
        opaque_idx.push_back(base + 0u); opaque_idx.push_back(base + 1u); opaque_idx.push_back(base + 2u);
        opaque_idx.push_back(base + 0u); opaque_idx.push_back(base + 2u); opaque_idx.push_back(base + 3u);
    } else if (v0.color.a > 0u || v1.color.a > 0u || v2.color.a > 0u || v3.color.a > 0u) {
        const keel::f32 d = 0.25f * (v0.depth + v1.depth + v2.depth + v3.depth);
        trans_tris.push_back(TranslucentTri3D{v0, v1, v2, d});
        trans_tris.push_back(TranslucentTri3D{v0, v2, v3, d});
    }
}

void emitBox3DPrism(
    const Camera3D& cam,
    const Vec3& light_dir,
    keel::f64 x0, keel::f64 x1,
    keel::f64 y0, keel::f64 y1,
    keel::f64 z0, keel::f64 z1,
    Color base_col,
    Color edge_col,
    keel::Array<Vertex3D>& opaque_verts,
    keel::Array<keel::u32>& opaque_idx,
    keel::Array<Line3D>& lines,
    keel::Array<TranslucentTri3D>& trans_tris
) {
    const Vec3 c[8] = {
        cam.dataToCube(x0, y0, z0), cam.dataToCube(x1, y0, z0),
        cam.dataToCube(x1, y1, z0), cam.dataToCube(x0, y1, z0),
        cam.dataToCube(x0, y0, z1), cam.dataToCube(x1, y0, z1),
        cam.dataToCube(x1, y1, z1), cam.dataToCube(x0, y1, z1)
    };
    for (keel::usize i = 0u; i < 8u; ++i) {
        if (!keel::is_finite(c[i].x) || !keel::is_finite(c[i].y) || !keel::is_finite(c[i].z)) return;
    }

    Vec2 pc[8]{};
    keel::f32 dc[8]{};
    for (keel::usize i = 0u; i < 8u; ++i) {
        pc[i] = cam.projectCube(c[i], &dc[i]);
    }

    constexpr keel::usize kFaces[6][4] = {
        {4u, 5u, 6u, 7u}, {0u, 3u, 2u, 1u},
        {1u, 2u, 6u, 5u}, {0u, 4u, 7u, 3u},
        {3u, 7u, 6u, 2u}, {0u, 1u, 5u, 4u}
    };
    const Vec3 normals[6] = {
        {0.0, 0.0, 1.0}, {0.0, 0.0, -1.0},
        {1.0, 0.0, 0.0}, {-1.0, 0.0, 0.0},
        {0.0, 1.0, 0.0}, {0.0, -1.0, 0.0}
    };

    for (keel::usize f = 0u; f < 6u; ++f) {
        if (dot3(normals[f], cam.view_dir) <= -0.05) continue;
        const keel::f64 shade = 0.72 + 0.28 * keel::max(0.0, dot3(normals[f], light_dir));
        const Color fc = shadeColorSimple(base_col, shade);
        const keel::usize* fi = kFaces[f];
        emitQuad3D(
            Vertex3D{pc[fi[0u]], dc[fi[0u]], fc},
            Vertex3D{pc[fi[1u]], dc[fi[1u]], fc},
            Vertex3D{pc[fi[2u]], dc[fi[2u]], fc},
            Vertex3D{pc[fi[3u]], dc[fi[3u]], fc},
            opaque_verts, opaque_idx, trans_tris
        );
        if (edge_col.a > 0u) {
            for (keel::usize k = 0u; k < 4u; ++k) {
                const keel::usize a = fi[k];
                const keel::usize b = fi[(k + 1u) & 3u];
                lines.push_back(Line3D{pc[a], pc[b], dc[a] + 0.002f, dc[b] + 0.002f, 0.75f, edge_col});
            }
        }
    }
}

[[nodiscard]] keel::f32 cross2D(Vec2 a, Vec2 b, Vec2 c) noexcept {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

[[nodiscard]] bool pointInTri2D(Vec2 p, Vec2 a, Vec2 b, Vec2 c) noexcept {
    const keel::f32 d1 = cross2D(a, b, p);
    const keel::f32 d2 = cross2D(b, c, p);
    const keel::f32 d3 = cross2D(c, a, p);
    const bool has_neg = (d1 < 0.0f) || (d2 < 0.0f) || (d3 < 0.0f);
    const bool has_pos = (d1 > 0.0f) || (d2 > 0.0f) || (d3 > 0.0f);
    return !(has_neg && has_pos);
}

void triangulatePolygon3D(
    keel::ArrayRef<Vertex3D> ring,
    keel::Array<Vertex3D>& opaque_verts,
    keel::Array<keel::u32>& opaque_idx,
    keel::Array<TranslucentTri3D>& trans_tris,
    keel::Array<keel::usize>& idx_scratch
) {
    const keel::usize n_in = ring.size();
    if (n_in < 3u) return;

    auto emitTri = [&](const Vertex3D& a, const Vertex3D& b, const Vertex3D& c) {
        if (a.color.a >= 250u && b.color.a >= 250u && c.color.a >= 250u) {
            const keel::u32 base = keel::as<keel::u32>(opaque_verts.size());
            opaque_verts.push_back(a);
            opaque_verts.push_back(b);
            opaque_verts.push_back(c);
            opaque_idx.push_back(base + 0u);
            opaque_idx.push_back(base + 1u);
            opaque_idx.push_back(base + 2u);
        } else if (a.color.a > 0u || b.color.a > 0u || c.color.a > 0u) {
            const keel::f32 d = (a.depth + b.depth + c.depth) * (1.0f / 3.0f);
            trans_tris.push_back(TranslucentTri3D{a, b, c, d});
        }
    };

    if (n_in == 3u) {
        emitTri(ring[0u], ring[1u], ring[2u]);
        return;
    }
    if (n_in == 4u) {
        emitTri(ring[0u], ring[1u], ring[2u]);
        emitTri(ring[0u], ring[2u], ring[3u]);
        return;
    }

    // 2D projected ear-clipping preserves true 3D vertex depths & colors on non-convex polygons (e.g. waterfall curtains)
    keel::f64 area2 = 0.0;
    for (keel::usize i = 0u; i < n_in; ++i) {
        const Vec2& p0 = ring[i].pos;
        const Vec2& p1 = ring[(i + 1u) % n_in].pos;
        area2 += keel::as<keel::f64>(p0.x) * p1.y - keel::as<keel::f64>(p1.x) * p0.y;
    }
    const keel::f32 winding = (area2 >= 0.0) ? 1.0f : -1.0f;

    idx_scratch.clear();
    idx_scratch.reserve(n_in);
    for (keel::usize i = 0u; i < n_in; ++i) idx_scratch.push_back(i);

    keel::usize guard = n_in * n_in;
    while (idx_scratch.size() > 3u && guard-- > 0u) {
        bool clipped = false;
        const keel::usize n = idx_scratch.size();
        for (keel::usize i = 0u; i < n; ++i) {
            const keel::usize ia = idx_scratch[(i + n - 1u) % n];
            const keel::usize ib = idx_scratch[i];
            const keel::usize ic = idx_scratch[(i + 1u) % n];
            const Vec2& a = ring[ia].pos;
            const Vec2& b = ring[ib].pos;
            const Vec2& c = ring[ic].pos;
            if (cross2D(a, b, c) * winding <= 1e-5f) continue;

            bool contains_any = false;
            for (keel::usize j = 0u; j < n; ++j) {
                if (j == i || j == (i + n - 1u) % n || j == (i + 1u) % n) continue;
                if (pointInTri2D(ring[idx_scratch[j]].pos, a, b, c)) {
                    contains_any = true;
                    break;
                }
            }
            if (!contains_any) {
                emitTri(ring[ia], ring[ib], ring[ic]);
                for (keel::usize k = i + 1u; k < n; ++k) idx_scratch[k - 1u] = idx_scratch[k];
                idx_scratch.pop_back();
                clipped = true;
                break;
            }
        }
        if (!clipped) break;
    }
    if (idx_scratch.size() == 3u) {
        emitTri(ring[idx_scratch[0u]], ring[idx_scratch[1u]], ring[idx_scratch[2u]]);
    }
}

constexpr keel::f64 kCubeClipEps = 1e-5;
constexpr keel::u8 kOutXMin = 1u;
constexpr keel::u8 kOutXMax = 2u;
constexpr keel::u8 kOutYMin = 4u;
constexpr keel::u8 kOutYMax = 8u;
constexpr keel::u8 kOutZMin = 16u;
constexpr keel::u8 kOutZMax = 32u;

[[nodiscard]] keel::u8 cubeOutcode(Vec3 p, Vec3 bh) noexcept {
    keel::u8 code = 0u;
    if (p.x < -bh.x - kCubeClipEps) code |= kOutXMin;
    else if (p.x > bh.x + kCubeClipEps) code |= kOutXMax;
    if (p.y < -bh.y - kCubeClipEps) code |= kOutYMin;
    else if (p.y > bh.y + kCubeClipEps) code |= kOutYMax;
    if (p.z < -bh.z - kCubeClipEps) code |= kOutZMin;
    else if (p.z > bh.z + kCubeClipEps) code |= kOutZMax;
    return code;
}

[[nodiscard]] bool clipSegmentToCube(
    Vec3 a, Vec3 b, Vec3 bh,
    Vec3& outA, Vec3& outB,
    keel::f64* outT0 = nullptr, keel::f64* outT1 = nullptr
) noexcept {
    const keel::f64 d[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
    const keel::f64 p0[3] = {a.x, a.y, a.z};
    const keel::f64 lo[3] = {-bh.x, -bh.y, -bh.z};
    const keel::f64 hi[3] = {bh.x, bh.y, bh.z};
    keel::f64 t0 = 0.0;
    keel::f64 t1 = 1.0;
    for (keel::usize axis = 0u; axis < 3u; ++axis) {
        if (keel::abs(d[axis]) < 1e-15) {
            if (p0[axis] < lo[axis] - kCubeClipEps || p0[axis] > hi[axis] + kCubeClipEps) {
                return false;
            }
        } else {
            keel::f64 ta = (lo[axis] - p0[axis]) / d[axis];
            keel::f64 tb = (hi[axis] - p0[axis]) / d[axis];
            if (ta > tb) {
                const keel::f64 tmp = ta; ta = tb; tb = tmp;
            }
            if (ta > t0) t0 = ta;
            if (tb < t1) t1 = tb;
            if (t0 > t1) return false;
        }
    }
    if (outT0 != nullptr) *outT0 = t0;
    if (outT1 != nullptr) *outT1 = t1;
    outA = {a.x + d[0] * t0, a.y + d[1] * t0, a.z + d[2] * t0};
    outB = {a.x + d[0] * t1, a.y + d[1] * t1, a.z + d[2] * t1};
    return true;
}

struct CubeColVert {
    Vec3 pos{};
    keel::f32 r = 0.0f;
    keel::f32 g = 0.0f;
    keel::f32 b = 0.0f;
    keel::f32 a = 255.0f;
};

[[nodiscard]] CubeColVert makeCubeColVert(Vec3 pos, Color col) noexcept {
    return CubeColVert{
        pos,
        keel::as<keel::f32>(col.r),
        keel::as<keel::f32>(col.g),
        keel::as<keel::f32>(col.b),
        keel::as<keel::f32>(col.a)
    };
}

[[nodiscard]] Color cubeColVertColor(const CubeColVert& v) noexcept {
    return Color(
        keel::as<keel::u8>(keel::clamp(keel::round_i64(keel::as<keel::f64>(v.r)), keel::i64(0), keel::i64(255))),
        keel::as<keel::u8>(keel::clamp(keel::round_i64(keel::as<keel::f64>(v.g)), keel::i64(0), keel::i64(255))),
        keel::as<keel::u8>(keel::clamp(keel::round_i64(keel::as<keel::f64>(v.b)), keel::i64(0), keel::i64(255))),
        keel::as<keel::u8>(keel::clamp(keel::round_i64(keel::as<keel::f64>(v.a)), keel::i64(0), keel::i64(255)))
    );
}

[[nodiscard]] CubeColVert lerpCubeColVert(const CubeColVert& a, const CubeColVert& b, keel::f64 t) noexcept {
    const keel::f32 tf = keel::as<keel::f32>(t);
    return CubeColVert{
        {a.pos.x + (b.pos.x - a.pos.x) * t, a.pos.y + (b.pos.y - a.pos.y) * t, a.pos.z + (b.pos.z - a.pos.z) * t},
        a.r + (b.r - a.r) * tf,
        a.g + (b.g - a.g) * tf,
        a.b + (b.b - a.b) * tf,
        a.a + (b.a - a.a) * tf
    };
}

[[nodiscard]] keel::usize clipPolygonToCube(
    const CubeColVert* inVerts,
    keel::usize inCount,
    Vec3 bh,
    keel::StaticArray<CubeColVert, 24>& outVerts
) noexcept {
    if (inCount < 3u) return 0u;
    keel::StaticArray<CubeColVert, 24> bufA{};
    keel::StaticArray<CubeColVert, 24> bufB{};
    keel::usize n = keel::min(inCount, keel::usize(24u));
    for (keel::usize i = 0u; i < n; ++i) bufA[i] = inVerts[i];

    auto clipAxisPlane = [](const keel::StaticArray<CubeColVert, 24>& src, keel::usize srcN,
                            keel::StaticArray<CubeColVert, 24>& dst,
                            keel::usize axis, keel::f64 bound, keel::f64 sign) noexcept -> keel::usize {
        if (srcN == 0u) return 0u;
        auto coord = [axis](const Vec3& p) noexcept -> keel::f64 {
            return (axis == 0u) ? p.x : ((axis == 1u) ? p.y : p.z);
        };
        keel::usize outN = 0u;
        CubeColVert prev = src[srcN - 1u];
        keel::f64 prevD = (coord(prev.pos) - bound) * sign;
        bool prevIn = (prevD >= -kCubeClipEps);
        for (keel::usize i = 0u; i < srcN; ++i) {
            const CubeColVert cur = src[i];
            const keel::f64 curD = (coord(cur.pos) - bound) * sign;
            const bool curIn = (curD >= -kCubeClipEps);
            if (curIn) {
                if (!prevIn && outN < 24u) {
                    const keel::f64 denom = prevD - curD;
                    const keel::f64 t = (keel::abs(denom) > 1e-15) ? keel::clamp(prevD / denom, 0.0, 1.0) : 0.0;
                    dst[outN++] = lerpCubeColVert(prev, cur, t);
                }
                if (outN < 24u) dst[outN++] = cur;
            } else if (prevIn && outN < 24u) {
                const keel::f64 denom = prevD - curD;
                const keel::f64 t = (keel::abs(denom) > 1e-15) ? keel::clamp(prevD / denom, 0.0, 1.0) : 0.0;
                dst[outN++] = lerpCubeColVert(prev, cur, t);
            }
            prev = cur;
            prevD = curD;
            prevIn = curIn;
        }
        return outN;
    };

    n = clipAxisPlane(bufA, n, bufB, 0u, -bh.x, 1.0);
    n = clipAxisPlane(bufB, n, bufA, 0u, bh.x, -1.0);
    n = clipAxisPlane(bufA, n, bufB, 1u, -bh.y, 1.0);
    n = clipAxisPlane(bufB, n, bufA, 1u, bh.y, -1.0);
    n = clipAxisPlane(bufA, n, bufB, 2u, -bh.z, 1.0);
    n = clipAxisPlane(bufB, n, outVerts, 2u, bh.z, -1.0);
    return (n >= 3u) ? n : 0u;
}

void emitClippedCubePoly(
    const Camera3D& cam,
    const CubeColVert* verts,
    keel::usize count,
    keel::Array<Vertex3D>& opaque_verts,
    keel::Array<keel::u32>& opaque_idx,
    keel::Array<TranslucentTri3D>& trans_tris
) {
    if (count < 3u) return;
    keel::StaticArray<Vertex3D, 24> pv{};
    bool all_opaque = true;
    bool any_visible = false;
    for (keel::usize i = 0u; i < count; ++i) {
        keel::f32 dp = 0.0f;
        const Vec2 sp = cam.projectCube(verts[i].pos, &dp);
        const Color col = cubeColVertColor(verts[i]);
        if (col.a < 250u) all_opaque = false;
        if (col.a > 0u) any_visible = true;
        pv[i] = Vertex3D{sp, dp, col};
    }
    if (!any_visible) return;
    if (all_opaque) {
        const keel::u32 base = keel::as<keel::u32>(opaque_verts.size());
        for (keel::usize i = 0u; i < count; ++i) opaque_verts.push_back(pv[i]);
        for (keel::usize i = 1u; i + 1u < count; ++i) {
            opaque_idx.push_back(base);
            opaque_idx.push_back(base + keel::as<keel::u32>(i));
            opaque_idx.push_back(base + keel::as<keel::u32>(i + 1u));
        }
    } else {
        for (keel::usize i = 1u; i + 1u < count; ++i) {
            const keel::f32 d = (pv[0u].depth + pv[i].depth + pv[i + 1u].depth) * (1.0f / 3.0f);
            trans_tris.push_back(TranslucentTri3D{pv[0u], pv[i], pv[i + 1u], d});
        }
    }
}

void emitClippedLine3D(
    const Camera3D& cam,
    Vec3 a, Vec3 b,
    keel::f32 bias,
    LineStyle style,
    Color col,
    keel::f32 width,
    keel::Array<Line3D>& out_lines
) {
    const keel::u8 oa = cubeOutcode(a, cam.box_half);
    const keel::u8 ob = cubeOutcode(b, cam.box_half);
    if ((oa & ob) != 0u) return;
    Vec3 ca = a;
    Vec3 cb = b;
    if ((oa | ob) != 0u && !clipSegmentToCube(a, b, cam.box_half, ca, cb)) return;
    keel::f32 da = 0.0f, db = 0.0f;
    const Vec2 pa = cam.projectCube(ca, &da);
    const Vec2 pb = cam.projectCube(cb, &db);
    emitStyledLine3D(pa, pb, da + bias, db + bias, style, col, width, out_lines);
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
    auto resolveFixed3DFaceColor = [&](const SeriesSceneView& ser, keel::u8 a) noexcept -> Color {
        if ((ser.edgeMode == ColorMode::Flat || ser.edgeMode == ColorMode::Interp) &&
            ser.faceColor.r >= 250u && ser.faceColor.g >= 250u && ser.faceColor.b >= 250u) {
            return WithPlotAlpha(wall_bg_xy, a);
        }
        return WithPlotAlpha(ser.faceColor, a);
    };
    const Color wall_bg_side = dark ? Color(28u, 33u, 42u, 255u) : Color(244u, 246u, 249u, 255u);
    const Color box_edge_col = dark ? Color(150u, 160u, 178u, 210u) : Color(60u, 66u, 76u, 200u);
    const Color grid_col = ResolveFigureSubtleStroke(wall_bg_xy, ResolveGridMajorAlphaByte(ax.gridAlpha, dark));
    const Color grid_minor_col = ResolveFigureSubtleStroke(wall_bg_xy, ResolveGridMinorAlphaByte(ax.gridAlpha, dark));
    const Color txt_col = ResolveFigureInk(fig_bg);
    const keel::f32 fs = box.tickFontSize;

    const keel::f64 hx = cam.box_half.x;
    const keel::f64 hy = cam.box_half.y;
    const keel::f64 hz = cam.box_half.z;

    const keel::f64 back_x = (cam.view_dir.x >= 0.0) ? -hx : hx;
    const keel::f64 front_x = -back_x;
    const keel::f64 back_y = (cam.view_dir.y >= 0.0) ? -hy : hy;
    const keel::f64 front_y = -back_y;
    const keel::f64 back_z = (cam.view_dir.z >= 0.0) ? -hz : hz;

    Rect clipRect3D = (box.cellBoundRect.w > 8.0f && box.cellBoundRect.h > 8.0f)
        ? box.cellBoundRect
        : Rect(pr.x - 28.0f, pr.y, pr.w + 52.0f, pr.h + 24.0f);
    const keel::f32 minClipTop = pr.y - 2.0f;
    if (clipRect3D.y < minClipTop) {
        const keel::f32 delta = minClipTop - clipRect3D.y;
        clipRect3D.y = minClipTop;
        clipRect3D.h = keel::max(4.0f, clipRect3D.h - delta);
    }
    if (box.hasColorbar && box.colorbarRect.w > 2.0f && box.colorbarRect.h > 2.0f) {
        if (box.colorbarHorizontal) {
            const keel::f32 maxBottom = box.colorbarRect.y - 4.0f;
            if (clipRect3D.Bottom() > maxBottom) {
                clipRect3D.h = keel::max(4.0f, maxBottom - clipRect3D.y);
            }
        } else {
            const keel::f32 maxRight = box.colorbarRect.x - 4.0f;
            if (clipRect3D.Right() > maxRight) {
                clipRect3D.w = keel::max(4.0f, maxRight - clipRect3D.x);
            }
        }
    }
    canvas.PushClip(clipRect3D);

    // 1. Back 3 walls of 3D Plot Box (single batched DrawTriangles call, zero DrawPath)
    if (ax.visible) {
        keel::StaticArray<ColoredVertex2D, 18> wall_tris{};
        keel::usize wt = 0u;
        auto pushWallQuad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Color fill) {
            const Vec2 pa = cam.projectCube(a);
            const Vec2 pb = cam.projectCube(b);
            const Vec2 pc = cam.projectCube(c);
            const Vec2 pd = cam.projectCube(d);
            wall_tris[wt++] = ColoredVertex2D{pa, fill};
            wall_tris[wt++] = ColoredVertex2D{pb, fill};
            wall_tris[wt++] = ColoredVertex2D{pc, fill};
            wall_tris[wt++] = ColoredVertex2D{pa, fill};
            wall_tris[wt++] = ColoredVertex2D{pc, fill};
            wall_tris[wt++] = ColoredVertex2D{pd, fill};
        };
        pushWallQuad({-hx, -hy, back_z}, {hx, -hy, back_z}, {hx, hy, back_z}, {-hx, hy, back_z}, wall_bg_xy);
        pushWallQuad({back_x, -hy, -hz}, {back_x, hy, -hz}, {back_x, hy, hz}, {back_x, -hy, hz}, wall_bg_side);
        pushWallQuad({-hx, back_y, -hz}, {hx, back_y, -hz}, {hx, back_y, hz}, {-hx, back_y, hz}, wall_bg_side);
        canvas.DrawTriangles(keel::ArrayRef<ColoredVertex2D>(wall_tris.data(), wt));

        auto drawWallBorder = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
            const Vec2 pa = cam.projectCube(a);
            const Vec2 pb = cam.projectCube(b);
            const Vec2 pc = cam.projectCube(c);
            const Vec2 pd = cam.projectCube(d);
            canvas.DrawLine(pa, pb, box_edge_col, 0.85f);
            canvas.DrawLine(pb, pc, box_edge_col, 0.85f);
            canvas.DrawLine(pc, pd, box_edge_col, 0.85f);
            canvas.DrawLine(pd, pa, box_edge_col, 0.85f);
        };
        drawWallBorder({-hx, -hy, back_z}, {hx, -hy, back_z}, {hx, hy, back_z}, {-hx, hy, back_z});
        drawWallBorder({back_x, -hy, -hz}, {back_x, hy, -hz}, {back_x, hy, hz}, {back_x, -hy, hz});
        drawWallBorder({-hx, back_y, -hz}, {hx, back_y, -hz}, {hx, back_y, hz}, {-hx, back_y, hz});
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

    // 3. Build unified hardware depth-buffered 3D scene pass (scratch arena eliminates per-frame malloc/free)
    keel::ArenaTemp scratch = keel::get_scratch();
    keel::Allocator* scratchAlloc = scratch.allocator();

    keel::Array<Vertex3D> opaque_verts(scratchAlloc);
    keel::Array<keel::u32> opaque_idx(scratchAlloc);
    keel::Array<Line3D> lines_3d(scratchAlloc);
    keel::Array<TranslucentTri3D> trans_tris(scratchAlloc);

    // Headlight slightly above-right of camera for crisp scientific relief shading
    const Vec3 light_dir = normalize3({
        cam.view_dir.x + 0.35 * cam.right_u.x + 0.45 * cam.up_v.x,
        cam.view_dir.y + 0.35 * cam.right_u.y + 0.45 * cam.up_v.y,
        cam.view_dir.z + 0.35 * cam.right_u.z + 0.45 * cam.up_v.z
    });
    keel::Array<PreparedLight3D> prep_lights(scratchAlloc);
    bool any_local_light = false;
    if (!ax.lights.empty()) {
        prep_lights.reserve(ax.lights.size());
        for (keel::usize li = 0u; li < ax.lights.size(); ++li) {
            const Light3DView& lt = ax.lights[li];
            PreparedLight3D pl;
            pl.infinite = lt.infinite;
            pl.r = lt.color[0];
            pl.g = lt.color[1];
            pl.b = lt.color[2];
            if (lt.infinite) {
                const Vec3 lraw{lt.dir[0], lt.dir[1], lt.dir[2]};
                const keel::f64 ll = keel::sqrt(dot3(lraw, lraw));
                if (ll <= 1e-12) continue;
                pl.dir_or_pos = {lraw.x / ll, lraw.y / ll, lraw.z / ll};
                pl.half_vec = normalize3(add3(pl.dir_or_pos, cam.view_dir));
            } else {
                pl.dir_or_pos = {lt.dir[0], lt.dir[1], lt.dir[2]};
                any_local_light = true;
            }
            prep_lights.push_back(pl);
        }
    }
    const Vec3 world_scale = cam.direct_world
        ? Vec3{
            1.0 / keel::max(1e-12, cam.inv_dar.x),
            1.0 / keel::max(1e-12, cam.inv_dar.y),
            1.0 / keel::max(1e-12, cam.inv_dar.z)
        }
        : Vec3{1.0, 1.0, 1.0};

    keel::u32 cur_int_sp_exp = 10u;
    bool cur_is_int_sp_exp = true;
    auto updateSeriesSpecExp = [&](const SeriesSceneView& ser) noexcept {
        const keel::f64 spExp = keel::max(1.0, keel::as<keel::f64>(ser.specularExponent));
        const keel::i64 rounded = keel::round_i64(spExp);
        if (rounded >= 1 && rounded <= 128 && keel::abs(spExp - keel::as<keel::f64>(rounded)) < 1e-4) {
            cur_int_sp_exp = keel::as<keel::u32>(rounded);
            cur_is_int_sp_exp = true;
        } else {
            cur_int_sp_exp = 0u;
            cur_is_int_sp_exp = false;
        }
    };

    auto shade3DFace = [&](Color baseCol, Vec3 nrm, Vec3 cubePt, const SeriesSceneView& ser) noexcept -> Color {
        if (ser.faceLightingNone) return baseCol;
        if (!prep_lights.empty()) {
            const Vec3 worldPt = (cam.direct_world && any_local_light)
                ? Vec3{
                    cubePt.x * world_scale.x + cam.cam_target.x,
                    cubePt.y * world_scale.y + cam.cam_target.y,
                    cubePt.z * world_scale.z + cam.cam_target.z
                }
                : cubePt;
            return applyMultiLightPhong(
                baseCol, nrm, worldPt, cam.view_dir, prep_lights.as_ref(), ser, cur_int_sp_exp, cur_is_int_sp_exp
            );
        }
        return applyBlinnPhong(baseCol, nrm, light_dir, cam.view_dir);
    };

    const keel::f64 clo = ax.cLo;
    const keel::f64 chi = (ax.cHi > ax.cLo) ? ax.cHi : (clo + 1.0);

    // Reusable scratch buffers across series
    keel::Array<Vec3> grid_cube(scratchAlloc);
    keel::Array<Vec2> grid_px(scratchAlloc);
    keel::Array<keel::f32> grid_depth(scratchAlloc);
    keel::Array<keel::u8> grid_valid(scratchAlloc);
    keel::Array<keel::u8> grid_outcode(scratchAlloc);
    keel::Array<Vec3> grid_nrm(scratchAlloc);
    keel::Array<keel::u32> grid_vert_map(scratchAlloc);
    keel::Array<Color> grid_vcol(scratchAlloc);
    keel::Array<Vertex3D> patch_ring(scratchAlloc);
    keel::Array<Vec3> patch_cube(scratchAlloc);
    keel::Array<Color> patch_col(scratchAlloc);
    keel::Array<keel::f64> patch_cval(scratchAlloc);
    keel::Array<keel::f64> patch_raw_z(scratchAlloc);
    keel::Array<keel::usize> ear_idx(scratchAlloc);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const SeriesSceneView& s = ax.series[si];
        if (!s.visible) continue;
        updateSeriesSpecExp(s);

        const keel::u8 alpha = keel::as<keel::u8>(
            keel::clamp(keel::round_i64(keel::as<keel::f64>(s.faceAlpha) * 255.0), keel::i64(0), keel::i64(255))
        );

        switch (s.kind) {
        case ChartKind::Surface: {
            const keel::usize rows = keel::as<keel::usize>(s.gridRows);
            const keel::usize cols = keel::as<keel::usize>(s.gridCols);
            const keel::usize total = rows * cols;
            const bool has_z = (s.z.size() >= total);
            const bool has_rgb_cdata = (s.cdataCols == 3u && s.cdata.size() >= total * 3u);
            const bool has_cdata = !has_rgb_cdata && (!s.cdata.empty() && s.cdata.size() >= total);
            if (rows < 2u || cols < 2u || (!has_z && !has_cdata && !has_rgb_cdata)) break;
            auto zAt = [&](keel::usize idx) noexcept -> keel::f64 {
                return has_z ? s.z[idx] : 0.0;
            };

            const bool has_fill = (s.faceMode != ColorMode::None) && (alpha > 0u);
            const bool has_edge = (s.edgeMode != ColorMode::None) && (s.lineStyle != LineStyle::None);
            const bool is_interp = (s.faceMode == ColorMode::Interp);
            const bool is_shaded = !s.faceLightingNone &&
                                   (s.faceMode == ColorMode::Flat || s.faceMode == ColorMode::Interp || !ax.lights.empty());

            grid_cube.resize(total);
            grid_px.resize(total);
            grid_depth.resize(total);
            grid_valid.resize(total);
            grid_outcode.resize(total);
            keel::u8 any_outcode = 0u;

            if (cam.direct_world && has_z && !ax.clip3D && s.x.size() >= total && s.y.size() >= total) {
                keel::mem_zero(grid_outcode.data(), total);
                const keel::f64 tx = cam.cam_target.x, ty = cam.cam_target.y, tz = cam.cam_target.z;
                const keel::f64 idxX = cam.inv_dar.x, idxY = cam.inv_dar.y, idxZ = cam.inv_dar.z;
                const keel::f64 rux = cam.right_u.x, ruy = cam.right_u.y, ruz = cam.right_u.z;
                const keel::f64 uvx = cam.up_v.x, uvy = cam.up_v.y, uvz = cam.up_v.z;
                const keel::f64 vdx = cam.view_dir.x, vdy = cam.view_dir.y, vdz = cam.view_dir.z;
                const keel::f64 dMin = cam.depth_min, dInv = cam.depth_inv_span;
                const keel::f32 cpx = cam.center_px.x, cpy = cam.center_px.y, sc = cam.scale_px;
                const bool isPersp = cam.perspective && (cam.cam_dist > 1e-6);
                const keel::f64 camDist = cam.cam_dist;
                const keel::f64 minDist = camDist * 0.05;
                const keel::f64* xp = s.x.data();
                const keel::f64* yp = s.y.data();
                const keel::f64* zp = s.z.data();
                for (keel::usize idx = 0u; idx < total; ++idx) {
                    const keel::f64 xv = xp[idx];
                    const keel::f64 yv = yp[idx];
                    const keel::f64 zv = zp[idx];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv) || !keel::is_finite(zv)) {
                        grid_valid[idx] = 0u;
                        continue;
                    }
                    const keel::f64 cx = (xv - tx) * idxX;
                    const keel::f64 cy = (yv - ty) * idxY;
                    const keel::f64 cz = (zv - tz) * idxZ;
                    grid_cube[idx] = Vec3{cx, cy, cz};
                    const keel::f64 sx = cx * rux + cy * ruy + cz * ruz;
                    const keel::f64 sy = cx * uvx + cy * uvy + cz * uvz;
                    const keel::f64 rawD = cx * vdx + cy * vdy + cz * vdz;
                    const keel::f64 dt = (rawD - dMin) * dInv;
                    grid_depth[idx] = keel::as<keel::f32>(keel::clamp(-0.92 + dt * 1.84, -0.96, 0.96));
                    const keel::f64 persp = isPersp ? (camDist / keel::max(minDist, camDist - rawD)) : 1.0;
                    grid_px[idx] = Vec2{
                        cpx + keel::as<keel::f32>(sx * persp) * sc,
                        cpy - keel::as<keel::f32>(sy * persp) * sc
                    };
                    grid_valid[idx] = 1u;
                }
            } else
#if defined(GUIKIT_PLOT_WITH_HIGHWAY) && GUIKIT_PLOT_WITH_HIGHWAY
            if (!cam.direct_world && !cam.perspective && !cam.xLog && !cam.yLog && !cam.zLog && has_z &&
                (cam.xHi > cam.xLo) && (cam.yHi > cam.yLo) && (cam.zHi > cam.zLo) &&
                (s.x.size() >= total || s.x.size() >= cols) &&
                (s.y.size() >= total || s.y.size() >= rows)) {
                keel::ArenaTemp p3Scratch = keel::get_scratch();
                keel::Array<keel::f64> rCubeX(p3Scratch.allocator());
                keel::Array<keel::f64> rCubeY(p3Scratch.allocator());
                keel::Array<keel::f64> rCubeZ(p3Scratch.allocator());
                rCubeX.resize(cols);
                rCubeY.resize(cols);
                rCubeZ.resize(cols);
                const bool xIs1D = (s.x.size() < total);
                const bool yIs1D = (s.y.size() < total);
                const keel::f64 invX = 1.0 / (cam.xHi - cam.xLo);
                const keel::f64 invZ = 1.0 / (cam.zHi - cam.zLo);
                for (keel::usize r = 0u; r < rows; ++r) {
                    const keel::usize rOff = r * cols;
                    if (yIs1D && keel::is_finite(s.y[r])) {
                        const keel::f64 yNorm = Camera3D::normCoord(s.y[r], cam.yLo, cam.yHi, false, cam.y_rev, cam.box_half.y);
                        detail::ProjectGrid3DLinearRowHwy(
                            xIs1D ? s.x.data() : (s.x.data() + rOff), xIs1D, s.y[r],
                            s.z.data() + rOff, cols,
                            cam.xLo, invX, cam.box_half.x, cam.x_rev,
                            yNorm,
                            cam.zLo, invZ, cam.box_half.z, cam.z_rev,
                            cam.right_u.x, cam.right_u.y,
                            cam.up_v.x, cam.up_v.y, cam.up_v.z,
                            cam.view_dir.x, cam.view_dir.y, cam.view_dir.z,
                            cam.depth_min, cam.depth_inv_span,
                            cam.center_px.x, cam.center_px.y, cam.scale_px,
                            cam.box_half.x, cam.box_half.y, cam.box_half.z,
                            rCubeX.data(), rCubeY.data(), rCubeZ.data(),
                            grid_px.data() + rOff, grid_depth.data() + rOff,
                            grid_valid.data() + rOff, grid_outcode.data() + rOff,
                            any_outcode
                        );
                        for (keel::usize c = 0u; c < cols; ++c) {
                            grid_cube[rOff + c] = {rCubeX[c], rCubeY[c], rCubeZ[c]};
                        }
                    } else {
                        for (keel::usize c = 0u; c < cols; ++c) {
                            const keel::usize idx = rOff + c;
                            const keel::f64 zv = zAt(idx);
                            if (!keel::is_finite(zv)) {
                                grid_valid[idx] = 0u;
                                grid_outcode[idx] = 0u;
                                continue;
                            }
                            const Vec3 cp = cam.dataToCube(gridCoordX3D(s, r, c, cols), gridCoordY3D(s, r, c, cols), zv);
                            if (!keel::is_finite(cp.x) || !keel::is_finite(cp.y) || !keel::is_finite(cp.z)) {
                                grid_valid[idx] = 0u;
                                grid_outcode[idx] = 0u;
                                continue;
                            }
                            grid_cube[idx] = cp;
                            grid_px[idx] = cam.projectCube(cp, &grid_depth[idx]);
                            grid_valid[idx] = 1u;
                            const keel::u8 oc = ax.clip3D ? cubeOutcode(cp, cam.box_half) : 0u;
                            grid_outcode[idx] = oc;
                            any_outcode |= oc;
                        }
                    }
                }
            } else
#endif
            {
                for (keel::usize r = 0u; r < rows; ++r) {
                    for (keel::usize c = 0u; c < cols; ++c) {
                        const keel::usize idx = r * cols + c;
                        const keel::f64 zv = zAt(idx);
                        if (!keel::is_finite(zv)) {
                            grid_valid[idx] = 0u;
                            grid_outcode[idx] = 0u;
                            continue;
                        }
                        const Vec3 cp = cam.dataToCube(gridCoordX3D(s, r, c, cols), gridCoordY3D(s, r, c, cols), zv);
                        if (!keel::is_finite(cp.x) || !keel::is_finite(cp.y) || !keel::is_finite(cp.z)) {
                            grid_valid[idx] = 0u;
                            grid_outcode[idx] = 0u;
                            continue;
                        }
                        grid_cube[idx] = cp;
                        grid_px[idx] = cam.projectCube(cp, &grid_depth[idx]);
                        grid_valid[idx] = 1u;
                        const keel::u8 oc = ax.clip3D ? cubeOutcode(cp, cam.box_half) : 0u;
                        grid_outcode[idx] = oc;
                        any_outcode |= oc;
                    }
                }
            }

            if (has_fill) {
                const bool use_gouraud_mesh =
                    (is_interp || (s.faceMode == ColorMode::Fixed && is_shaded && s.faceLightingGouraud)) &&
                    (alpha >= 250u);
                if (use_gouraud_mesh) {
                    // Area-weighted quad diagonal vertex normals + periodic seam/apex welding + shared-vertex Gouraud mesh
                    grid_nrm.assign(total, Vec3{0.0, 0.0, 0.0});
                    grid_vert_map.resize(total);
                    if (any_outcode != 0u) grid_vcol.resize(total);
                    opaque_verts.reserve(opaque_verts.size() + total);
                    opaque_idx.reserve(opaque_idx.size() + (rows - 1u) * (cols - 1u) * 6u);

                    for (keel::usize r = 0u; r + 1u < rows; ++r) {
                        for (keel::usize c = 0u; c + 1u < cols; ++c) {
                            const keel::usize i00 = r * cols + c;
                            const keel::usize i01 = r * cols + (c + 1u);
                            const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                            const keel::usize i10 = (r + 1u) * cols + c;
                            if (!grid_valid[i00] || !grid_valid[i01] || !grid_valid[i11] || !grid_valid[i10]) continue;
                            const Vec3 fn = cross3(
                                sub3(grid_cube[i11], grid_cube[i00]),
                                sub3(grid_cube[i10], grid_cube[i01])
                            );
                            grid_nrm[i00] = add3(grid_nrm[i00], fn);
                            grid_nrm[i01] = add3(grid_nrm[i01], fn);
                            grid_nrm[i11] = add3(grid_nrm[i11], fn);
                            grid_nrm[i10] = add3(grid_nrm[i10], fn);
                        }
                    }

                    if (cols >= 3u) {
                        for (keel::usize r = 0u; r < rows; ++r) {
                            const keel::usize iFirst = r * cols;
                            const keel::usize iLast = r * cols + (cols - 1u);
                            if (!grid_valid[iFirst] || !grid_valid[iLast]) continue;
                            const Vec3 dSeam = sub3(grid_cube[iFirst], grid_cube[iLast]);
                            if (dot3(dSeam, dSeam) <= 1e-16) {
                                bool entireRowCollapsed = (r == 0u || r + 1u == rows);
                                if (entireRowCollapsed) {
                                    for (keel::usize c = 1u; c + 1u < cols; ++c) {
                                        if (!grid_valid[r * cols + c]) { entireRowCollapsed = false; break; }
                                        const Vec3 dp = sub3(grid_cube[r * cols + c], grid_cube[iFirst]);
                                        if (dot3(dp, dp) > 1e-16) { entireRowCollapsed = false; break; }
                                    }
                                }
                                if (entireRowCollapsed) {
                                    Vec3 poleSum{0.0, 0.0, 0.0};
                                    for (keel::usize c = 0u; c < cols; ++c) {
                                        poleSum = add3(poleSum, grid_nrm[r * cols + c]);
                                    }
                                    for (keel::usize c = 0u; c < cols; ++c) {
                                        grid_nrm[r * cols + c] = poleSum;
                                    }
                                } else {
                                    const Vec3 merged = add3(grid_nrm[iFirst], grid_nrm[iLast]);
                                    grid_nrm[iFirst] = merged;
                                    grid_nrm[iLast] = merged;
                                }
                            }
                        }
                    }

                    const Color fixedBaseCol = resolveFixed3DFaceColor(s, alpha);
                    for (keel::usize r = 0u; r < rows; ++r) {
                        for (keel::usize c = 0u; c < cols; ++c) {
                            const keel::usize idx = r * cols + c;
                            if (!grid_valid[idx]) {
                                grid_vert_map[idx] = 0u;
                                continue;
                            }
                            const Vec3 nrm = grid_nrm[idx];
                            Color vc = !is_interp
                                ? fixedBaseCol
                                : (has_rgb_cdata
                                    ? rgb01ToColor(s.cdata[idx * 3u], s.cdata[idx * 3u + 1u], s.cdata[idx * 3u + 2u], alpha)
                                    : SampleColormapLut(ax.colormapLut, has_cdata ? s.cdata[idx] : zAt(idx), clo, chi, alpha));
                            if (is_shaded) {
                                vc = shade3DFace(vc, nrm, grid_cube[idx], s);
                            }
                            if (any_outcode != 0u) grid_vcol[idx] = vc;
                            grid_vert_map[idx] = keel::as<keel::u32>(opaque_verts.size());
                            opaque_verts.push_back(Vertex3D{grid_px[idx], grid_depth[idx], vc});
                        }
                    }

                    if (any_outcode == 0u) {
                        for (keel::usize r = 0u; r + 1u < rows; ++r) {
                            for (keel::usize c = 0u; c + 1u < cols; ++c) {
                                const keel::usize i00 = r * cols + c;
                                const keel::usize i01 = r * cols + (c + 1u);
                                const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                                const keel::usize i10 = (r + 1u) * cols + c;
                                if (!grid_valid[i00] || !grid_valid[i01] || !grid_valid[i11] || !grid_valid[i10]) continue;
                                opaque_idx.push_back(grid_vert_map[i00]);
                                opaque_idx.push_back(grid_vert_map[i01]);
                                opaque_idx.push_back(grid_vert_map[i11]);
                                opaque_idx.push_back(grid_vert_map[i00]);
                                opaque_idx.push_back(grid_vert_map[i11]);
                                opaque_idx.push_back(grid_vert_map[i10]);
                            }
                        }
                    } else {
                        keel::StaticArray<CubeColVert, 24> clipped{};
                        for (keel::usize r = 0u; r + 1u < rows; ++r) {
                            for (keel::usize c = 0u; c + 1u < cols; ++c) {
                                const keel::usize i00 = r * cols + c;
                                const keel::usize i01 = r * cols + (c + 1u);
                                const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                                const keel::usize i10 = (r + 1u) * cols + c;
                                if (!grid_valid[i00] || !grid_valid[i01] || !grid_valid[i11] || !grid_valid[i10]) continue;
                                const keel::u8 ocAnd = grid_outcode[i00] & grid_outcode[i01] & grid_outcode[i11] & grid_outcode[i10];
                                if (ocAnd != 0u) continue;
                                const keel::u8 ocOr = grid_outcode[i00] | grid_outcode[i01] | grid_outcode[i11] | grid_outcode[i10];
                                if (ocOr == 0u) {
                                    opaque_idx.push_back(grid_vert_map[i00]);
                                    opaque_idx.push_back(grid_vert_map[i01]);
                                    opaque_idx.push_back(grid_vert_map[i11]);
                                    opaque_idx.push_back(grid_vert_map[i00]);
                                    opaque_idx.push_back(grid_vert_map[i11]);
                                    opaque_idx.push_back(grid_vert_map[i10]);
                                } else {
                                    const CubeColVert q[4] = {
                                        makeCubeColVert(grid_cube[i00], grid_vcol[i00]),
                                        makeCubeColVert(grid_cube[i01], grid_vcol[i01]),
                                        makeCubeColVert(grid_cube[i11], grid_vcol[i11]),
                                        makeCubeColVert(grid_cube[i10], grid_vcol[i10])
                                    };
                                    const keel::usize nClip = clipPolygonToCube(q, 4u, cam.box_half, clipped);
                                    if (nClip >= 3u) emitClippedCubePoly(cam, clipped.data(), nClip, opaque_verts, opaque_idx, trans_tris);
                                }
                            }
                        }
                    }
                } else {
                    if (alpha >= 250u) {
                        opaque_verts.reserve(opaque_verts.size() + (rows - 1u) * (cols - 1u) * 4u);
                        opaque_idx.reserve(opaque_idx.size() + (rows - 1u) * (cols - 1u) * 6u);
                    }
                    keel::StaticArray<CubeColVert, 24> clipped{};
                    for (keel::usize r = 0u; r + 1u < rows; ++r) {
                        for (keel::usize c = 0u; c + 1u < cols; ++c) {
                            const keel::usize i00 = r * cols + c;
                            const keel::usize i01 = r * cols + (c + 1u);
                            const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                            const keel::usize i10 = (r + 1u) * cols + c;
                            if (!grid_valid[i00] || !grid_valid[i01] || !grid_valid[i11] || !grid_valid[i10]) continue;
                            const keel::u8 ocAnd = grid_outcode[i00] & grid_outcode[i01] & grid_outcode[i11] & grid_outcode[i10];
                            if (ocAnd != 0u) continue;
                            const keel::u8 ocOr = grid_outcode[i00] | grid_outcode[i01] | grid_outcode[i11] | grid_outcode[i10];

                            // Diagonal cross product handles degenerate cone apex quads where i01 == i00!
                            const Vec3 nrm = cross3(sub3(grid_cube[i11], grid_cube[i00]), sub3(grid_cube[i10], grid_cube[i01]));
                            if (is_interp) {
                                auto vColor = [&](keel::usize idx) -> Color {
                                    Color vc = has_rgb_cdata
                                        ? rgb01ToColor(s.cdata[idx * 3u], s.cdata[idx * 3u + 1u], s.cdata[idx * 3u + 2u], alpha)
                                        : SampleColormapLut(ax.colormapLut, has_cdata ? s.cdata[idx] : zAt(idx), clo, chi, alpha);
                                    return is_shaded ? shade3DFace(vc, nrm, grid_cube[idx], s) : vc;
                                };
                                const Color c00 = vColor(i00), c01 = vColor(i01), c11 = vColor(i11), c10 = vColor(i10);
                                if (ocOr == 0u) {
                                    emitQuad3D(
                                        Vertex3D{grid_px[i00], grid_depth[i00], c00},
                                        Vertex3D{grid_px[i01], grid_depth[i01], c01},
                                        Vertex3D{grid_px[i11], grid_depth[i11], c11},
                                        Vertex3D{grid_px[i10], grid_depth[i10], c10},
                                        opaque_verts, opaque_idx, trans_tris
                                    );
                                } else {
                                    const CubeColVert q[4] = {
                                        makeCubeColVert(grid_cube[i00], c00),
                                        makeCubeColVert(grid_cube[i01], c01),
                                        makeCubeColVert(grid_cube[i11], c11),
                                        makeCubeColVert(grid_cube[i10], c10)
                                    };
                                    const keel::usize nClip = clipPolygonToCube(q, 4u, cam.box_half, clipped);
                                    if (nClip >= 3u) emitClippedCubePoly(cam, clipped.data(), nClip, opaque_verts, opaque_idx, trans_tris);
                                }
                            } else {
                                Color fc;
                                if (s.faceMode == ColorMode::Fixed) {
                                    fc = resolveFixed3DFaceColor(s, alpha);
                                } else if (has_rgb_cdata) {
                                    fc = rgb01ToColor(s.cdata[i00 * 3u], s.cdata[i00 * 3u + 1u], s.cdata[i00 * 3u + 2u], alpha);
                                } else {
                                    const keel::f64 cv = has_cdata ? s.cdata[i00] : (0.25 * (zAt(i00) + zAt(i01) + zAt(i11) + zAt(i10)));
                                    fc = SampleColormapLut(ax.colormapLut, cv, clo, chi, alpha);
                                }
                                if (is_shaded) {
                                    fc = shade3DFace(fc, nrm, grid_cube[i00], s);
                                }
                                if (ocOr == 0u) {
                                    emitQuad3D(
                                        Vertex3D{grid_px[i00], grid_depth[i00], fc},
                                        Vertex3D{grid_px[i01], grid_depth[i01], fc},
                                        Vertex3D{grid_px[i11], grid_depth[i11], fc},
                                        Vertex3D{grid_px[i10], grid_depth[i10], fc},
                                        opaque_verts, opaque_idx, trans_tris
                                    );
                                } else {
                                    const CubeColVert q[4] = {
                                        makeCubeColVert(grid_cube[i00], fc),
                                        makeCubeColVert(grid_cube[i01], fc),
                                        makeCubeColVert(grid_cube[i11], fc),
                                        makeCubeColVert(grid_cube[i10], fc)
                                    };
                                    const keel::usize nClip = clipPolygonToCube(q, 4u, cam.box_half, clipped);
                                    if (nClip >= 3u) emitClippedCubePoly(cam, clipped.data(), nClip, opaque_verts, opaque_idx, trans_tris);
                                }
                            }
                        }
                    }
                }
            }

            if (has_edge) {
                const keel::f32 ew = keel::max(0.55f, s.lineWidth * 0.78f);
                const keel::u8 ea = (rows > 80u || cols > 80u) ? 120u : 210u;
                const keel::f32 bias = has_fill ? 0.0028f : 0.0f;
                const bool flat_edge = (s.edgeMode != ColorMode::Fixed);
                lines_3d.reserve(lines_3d.size() + rows * (cols - 1u) + (rows - 1u) * cols);

                auto emitEdge = [&](keel::usize a, keel::usize b) {
                    if (!grid_valid[a] || !grid_valid[b]) return;
                    const keel::u8 oa = grid_outcode[a];
                    const keel::u8 ob = grid_outcode[b];
                    if ((oa & ob) != 0u) return;
                    const Color ec = flat_edge
                        ? SampleColormapLut(ax.colormapLut, 0.5 * ((has_cdata ? s.cdata[a] : s.z[a]) + (has_cdata ? s.cdata[b] : s.z[b])), clo, chi, 240u)
                        : WithPlotAlpha(s.edgeColor, ea);
                    if ((oa | ob) == 0u) {
                        emitStyledLine3D(grid_px[a], grid_px[b], grid_depth[a] + bias, grid_depth[b] + bias, s.lineStyle, ec, ew, lines_3d);
                    } else {
                        emitClippedLine3D(cam, grid_cube[a], grid_cube[b], bias, s.lineStyle, ec, ew, lines_3d);
                    }
                };

                // Deduplicated horizontal edges
                for (keel::usize r = 0u; r < rows; ++r) {
                    for (keel::usize c = 0u; c + 1u < cols; ++c) {
                        emitEdge(r * cols + c, r * cols + (c + 1u));
                    }
                }
                // Deduplicated vertical edges
                for (keel::usize r = 0u; r + 1u < rows; ++r) {
                    for (keel::usize c = 0u; c < cols; ++c) {
                        emitEdge(r * cols + c, (r + 1u) * cols + c);
                    }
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
                const keel::f64 zmin = s.cMin;
                const keel::f64 zmax = (s.cMax > s.cMin) ? s.cMax : (s.cMin + 1.0);
                for (keel::usize i = 1u; i <= 8u; ++i) {
                    levels.push_back(zmin + (zmax - zmin) * keel::as<keel::f64>(i) / 9.0);
                }
            }

            const keel::f32 lw = keel::max(0.95f, s.lineWidth);
            const keel::f32 bias = s.contourAtZMin ? -0.001f : 0.003f;
            for (keel::usize li = 0u; li < levels.size(); ++li) {
                const keel::f64 lv = levels[li];
                const keel::f64 z_plane = s.contourAtZMin ? state.zLo : lv;
                const Color lc = SampleColormapLut(ax.colormapLut, lv, clo, chi, 245u);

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
                            emitClippedLine3D(cam, a, b, bias, s.lineStyle, lc, lw, lines_3d);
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
            const Color ec(32u, 36u, 44u, 165u);
            for (keel::usize r = 0u; r < nbx; ++r) {
                for (keel::usize c = 0u; c < nby; ++c) {
                    const keel::f64 cnt = s.z[r * nby + c];
                    if (!keel::is_finite(cnt) || cnt <= 0.0) continue;
                    const keel::f64 bx0 = keel::max(s.aux1[r], state.xLo);
                    const keel::f64 bx1 = keel::min(s.aux1[r + 1u], state.xHi);
                    const keel::f64 by0 = keel::max(s.aux2[c], state.yLo);
                    const keel::f64 by1 = keel::min(s.aux2[c + 1u], state.yHi);
                    const keel::f64 bz0 = keel::max(0.0, state.zLo);
                    const keel::f64 bz1 = keel::min(cnt, state.zHi);
                    if (bx1 <= bx0 || by1 <= by0 || bz1 <= bz0) continue;
                    const Color fc = SampleColormapLut(ax.colormapLut, cnt, clo, chi, keel::max<keel::u8>(200u, alpha));
                    emitBox3DPrism(
                        cam, light_dir,
                        bx0, bx1, by0, by1, bz0, bz1,
                        fc, ec, opaque_verts, opaque_idx, lines_3d, trans_tris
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
            const bool per_vertex_rgb = (s.cdataCols == 3u && !s.cdata.empty() && s.cdata.size() >= s.x.size() * 3u);
            const bool per_face_rgb = (!per_vertex_rgb && s.cdataCols == 3u && s.cdata.size() >= nf * 3u);
            const bool per_vertex_c = (!per_vertex_rgb && s.cdataCols <= 1u && !s.cdata.empty() && s.cdata.size() == s.x.size());
            const bool per_face_c = (!per_vertex_rgb && !per_face_rgb && !per_vertex_c && !s.cdata.empty() && s.cdata.size() >= nf);
            const bool color_face_by_data = (s.faceMode == ColorMode::Interp || s.faceMode == ColorMode::Flat);
            const bool flat_edge = (s.edgeMode == ColorMode::Flat || s.edgeMode == ColorMode::Interp);
            const bool use_smooth_patch_nrm =
                has_fill && !s.faceLightingNone && s.faceLightingGouraud &&
                (color_face_by_data || !ax.lights.empty()) &&
                vpf >= 3u && vpf <= 4u && nf >= 4u;

            const keel::usize nCoord = keel::min(s.x.size(), s.y.size());
            keel::Array<Vec3> patch_all_cube(scratchAlloc);
            keel::Array<keel::u8> patch_all_valid(scratchAlloc);
            patch_all_cube.resize(nCoord);
            patch_all_valid.resize(nCoord);
            keel::f64 maxAbs = 0.0;
            for (keel::usize i = 0u; i < nCoord; ++i) {
                const keel::f64 xv = s.x[i];
                const keel::f64 yv = s.y[i];
                const keel::f64 zv = (i < s.z.size()) ? s.z[i] : 0.0;
                if (!keel::is_finite(xv) || !keel::is_finite(yv) || !keel::is_finite(zv)) {
                    patch_all_valid[i] = 0u;
                    continue;
                }
                const Vec3 cp = cam.dataToCube(xv, yv, zv);
                if (!keel::is_finite(cp.x) || !keel::is_finite(cp.y) || !keel::is_finite(cp.z)) {
                    patch_all_valid[i] = 0u;
                    continue;
                }
                patch_all_cube[i] = cp;
                patch_all_valid[i] = 1u;
                if (use_smooth_patch_nrm) {
                    maxAbs = keel::max(maxAbs, keel::max(keel::abs(cp.x), keel::max(keel::abs(cp.y), keel::abs(cp.z))));
                }
            }

            const Color fixedPatchCol = resolveFixed3DFaceColor(s, alpha);
            const bool can_use_indexed_gouraud_patch =
                use_smooth_patch_nrm && !has_edge && !ax.clip3D && (alpha >= 250u) &&
                (!color_face_by_data || per_vertex_rgb || per_vertex_c || (!per_face_rgb && !per_face_c));

            if (can_use_indexed_gouraud_patch && nCoord > 0u) {
                const keel::f64 patch_quant_scale = (maxAbs > 1e-18) ? (1.0e6 / maxAbs) : 1.0e6;
                keel::HashMap<keel::u64, keel::u32> vert_to_slot(scratchAlloc);
                keel::Array<Vec3> slot_cube(scratchAlloc);
                keel::Array<Color> slot_col(scratchAlloc);
                keel::Array<Vec3> slot_nrm(scratchAlloc);
                keel::Array<keel::u32> vert_slot(scratchAlloc);
                const keel::usize estUnique = keel::max<keel::usize>(16u, nf);
                vert_to_slot.reserve(estUnique);
                slot_cube.reserve(estUnique);
                slot_col.reserve(estUnique);
                slot_nrm.reserve(estUnique);
                vert_slot.assign(nCoord, 0xFFFF'FFFFu);

                for (keel::usize i = 0u; i < nCoord; ++i) {
                    if (!patch_all_valid[i]) continue;
                    const Vec3 cp = patch_all_cube[i];
                    Color vc = fixedPatchCol;
                    if (color_face_by_data) {
                        const keel::f64 zv = (i < s.z.size()) ? s.z[i] : 0.0;
                        if (per_vertex_rgb) {
                            const keel::usize ci = i * 3u;
                            vc = rgb01ToColor(s.cdata[ci], s.cdata[ci + 1u], s.cdata[ci + 2u], alpha);
                        } else if (per_vertex_c) {
                            const keel::f64 cv = keel::is_finite(s.cdata[i]) ? s.cdata[i] : zv;
                            vc = SampleColormapLut(ax.colormapLut, cv, clo, chi, alpha);
                        } else if (!s.z.empty()) {
                            vc = SampleColormapLut(ax.colormapLut, zv, clo, chi, alpha);
                        } else if (!s.cdata.empty()) {
                            vc = SampleColormapLut(ax.colormapLut, s.cdata[0u], clo, chi, alpha);
                        }
                    }
                    const keel::u64 cpack = (keel::as<keel::u64>(vc.r) << 24u) |
                                            (keel::as<keel::u64>(vc.g) << 16u) |
                                            (keel::as<keel::u64>(vc.b) << 8u) |
                                            keel::as<keel::u64>(vc.a);
                    const keel::u64 key = keel::hash_args(
                        keel::round_i64(cp.x * patch_quant_scale),
                        keel::round_i64(cp.y * patch_quant_scale),
                        keel::round_i64(cp.z * patch_quant_scale),
                        cpack
                    );
                    const keel::u32 nextSlot = keel::as<keel::u32>(slot_nrm.size());
                    auto ins = vert_to_slot.try_insert(key, nextSlot);
                    if (ins.inserted) {
                        slot_cube.push_back(cp);
                        slot_col.push_back(vc);
                        slot_nrm.push_back(Vec3{0.0, 0.0, 0.0});
                        vert_slot[i] = nextSlot;
                    } else if (ins.value != nullptr) {
                        vert_slot[i] = *ins.value;
                    }
                }

                Vec3 fpts[4]{};
                keel::u32 fslots[4]{};
                for (keel::usize f = 0u; f < nf; ++f) {
                    const keel::usize base = f * vpf;
                    keel::usize vc_cnt = 0u;
                    for (keel::usize k = 0u; k < vpf && (base + k) < nCoord; ++k) {
                        const keel::usize idx = base + k;
                        if (!patch_all_valid[idx]) continue;
                        fpts[vc_cnt] = patch_all_cube[idx];
                        fslots[vc_cnt] = vert_slot[idx];
                        ++vc_cnt;
                    }
                    if (vc_cnt < 3u) continue;
                    const Vec3 fn = (vc_cnt >= 4u)
                        ? cross3(sub3(fpts[2u], fpts[0u]), sub3(fpts[3u], fpts[1u]))
                        : cross3(sub3(fpts[1u], fpts[0u]), sub3(fpts[2u], fpts[0u]));
                    for (keel::usize k = 0u; k < vc_cnt; ++k) {
                        const keel::u32 sl = fslots[k];
                        if (sl >= slot_nrm.size()) continue;
                        bool dupInFace = false;
                        for (keel::usize j = 0u; j < k; ++j) {
                            if (fslots[j] == sl) { dupInFace = true; break; }
                        }
                        if (!dupInFace) {
                            slot_nrm[sl] = add3(slot_nrm[sl], fn);
                        }
                    }
                }

                const keel::usize nSlots = slot_nrm.size();
                const keel::u32 baseGpuVert = keel::as<keel::u32>(opaque_verts.size());
                opaque_verts.reserve(opaque_verts.size() + nSlots);
                opaque_idx.reserve(opaque_idx.size() + nf * ((vpf >= 4u) ? 6u : 3u));
                const bool doShade = !s.faceLightingNone && (color_face_by_data || !prep_lights.empty());
                for (keel::usize sl = 0u; sl < nSlots; ++sl) {
                    Color shaded = slot_col[sl];
                    if (doShade && dot3(slot_nrm[sl], slot_nrm[sl]) > 1e-24) {
                        shaded = shade3DFace(shaded, slot_nrm[sl], slot_cube[sl], s);
                    }
                    keel::f32 dp = 0.0f;
                    const Vec2 sp = cam.projectCube(slot_cube[sl], &dp);
                    opaque_verts.push_back(Vertex3D{sp, dp, shaded});
                }

                keel::u32 gIdx[4]{};
                for (keel::usize f = 0u; f < nf; ++f) {
                    const keel::usize base = f * vpf;
                    keel::usize vc_cnt = 0u;
                    for (keel::usize k = 0u; k < vpf && (base + k) < nCoord; ++k) {
                        const keel::usize idx = base + k;
                        if (!patch_all_valid[idx]) continue;
                        const keel::u32 sl = vert_slot[idx];
                        if (sl >= nSlots) continue;
                        gIdx[vc_cnt++] = baseGpuVert + sl;
                    }
                    if (vc_cnt == 3u) {
                        opaque_idx.push_back(gIdx[0u]);
                        opaque_idx.push_back(gIdx[1u]);
                        opaque_idx.push_back(gIdx[2u]);
                    } else if (vc_cnt >= 4u) {
                        opaque_idx.push_back(gIdx[0u]);
                        opaque_idx.push_back(gIdx[1u]);
                        opaque_idx.push_back(gIdx[2u]);
                        opaque_idx.push_back(gIdx[0u]);
                        opaque_idx.push_back(gIdx[2u]);
                        opaque_idx.push_back(gIdx[3u]);
                    }
                }
                break;
            }

            keel::Array<Vec3> smooth_patch_nrms(scratchAlloc);
            keel::Array<keel::u32> patch_nrm_slot(scratchAlloc);
            if (use_smooth_patch_nrm && nCoord > 0u) {
                const keel::f64 patch_quant_scale = (maxAbs > 1e-18) ? (1.0e6 / maxAbs) : 1.0e6;
                keel::HashMap<keel::u64, keel::u32> vert_to_slot(scratchAlloc);
                vert_to_slot.reserve(nf * 2u);
                smooth_patch_nrms.reserve(nf * 2u);
                patch_nrm_slot.assign(nCoord, 0xFFFF'FFFFu);

                for (keel::usize i = 0u; i < nCoord; ++i) {
                    if (!patch_all_valid[i]) continue;
                    const Vec3 cp = patch_all_cube[i];
                    const keel::u64 key = keel::hash_args(
                        keel::round_i64(cp.x * patch_quant_scale),
                        keel::round_i64(cp.y * patch_quant_scale),
                        keel::round_i64(cp.z * patch_quant_scale)
                    );
                    const keel::u32 nextSlot = keel::as<keel::u32>(smooth_patch_nrms.size());
                    auto ins = vert_to_slot.try_insert(key, nextSlot);
                    if (ins.inserted) {
                        smooth_patch_nrms.push_back(Vec3{0.0, 0.0, 0.0});
                        patch_nrm_slot[i] = nextSlot;
                    } else if (ins.value != nullptr) {
                        patch_nrm_slot[i] = *ins.value;
                    }
                }

                Vec3 fpts[4]{};
                keel::u32 fslots[4]{};
                for (keel::usize f = 0u; f < nf; ++f) {
                    const keel::usize base = f * vpf;
                    keel::usize vc_cnt = 0u;
                    for (keel::usize k = 0u; k < vpf && (base + k) < nCoord; ++k) {
                        const keel::usize idx = base + k;
                        if (!patch_all_valid[idx]) continue;
                        fpts[vc_cnt] = patch_all_cube[idx];
                        fslots[vc_cnt] = patch_nrm_slot[idx];
                        ++vc_cnt;
                    }
                    if (vc_cnt < 3u) continue;
                    const Vec3 fn = (vc_cnt >= 4u)
                        ? cross3(sub3(fpts[2u], fpts[0u]), sub3(fpts[3u], fpts[1u]))
                        : cross3(sub3(fpts[1u], fpts[0u]), sub3(fpts[2u], fpts[0u]));
                    for (keel::usize k = 0u; k < vc_cnt; ++k) {
                        const keel::u32 sl = fslots[k];
                        if (sl >= smooth_patch_nrms.size()) continue;
                        bool dupInFace = false;
                        for (keel::usize j = 0u; j < k; ++j) {
                            if (fslots[j] == sl) { dupInFace = true; break; }
                        }
                        if (!dupInFace) {
                            smooth_patch_nrms[sl] = add3(smooth_patch_nrms[sl], fn);
                        }
                    }
                }
            }

            keel::u32 face_slots[4]{};
            for (keel::usize f = 0u; f < nf; ++f) {
                patch_ring.clear();
                patch_cube.clear();
                patch_col.clear();
                patch_cval.clear();
                patch_raw_z.clear();
                const keel::usize base = f * vpf;
                Vec3 face_p0{}, face_p1{}, face_p2{};
                keel::usize valid_cnt = 0u;
                keel::u8 faceOcOr = 0u;
                keel::u8 faceOcAnd = 0x3Fu;
                for (keel::usize k = 0u; k < vpf && (base + k) < nCoord; ++k) {
                    const keel::usize idx = base + k;
                    if (!patch_all_valid[idx]) continue;
                    const keel::f64 zv = (idx < s.z.size()) ? s.z[idx] : 0.0;
                    const Vec3 cp = patch_all_cube[idx];
                    if (valid_cnt == 0u) face_p0 = cp;
                    else if (valid_cnt == 1u) face_p1 = cp;
                    else if (valid_cnt == 2u) face_p2 = cp;
                    if (use_smooth_patch_nrm && valid_cnt < 4u) {
                        face_slots[valid_cnt] = patch_nrm_slot[idx];
                    }
                    ++valid_cnt;

                    const keel::u8 oc = ax.clip3D ? cubeOutcode(cp, cam.box_half) : 0u;
                    faceOcOr |= oc;
                    faceOcAnd &= oc;

                    Color vc = fixedPatchCol;
                    if (color_face_by_data) {
                        if (per_vertex_rgb) {
                            const keel::usize ci = idx * 3u;
                            vc = rgb01ToColor(s.cdata[ci], s.cdata[ci + 1u], s.cdata[ci + 2u], alpha);
                        } else if (per_face_rgb) {
                            const keel::usize ci = f * 3u;
                            vc = rgb01ToColor(s.cdata[ci], s.cdata[ci + 1u], s.cdata[ci + 2u], alpha);
                        } else if (per_vertex_c) {
                            const keel::f64 cv = keel::is_finite(s.cdata[idx]) ? s.cdata[idx] : zv;
                            vc = SampleColormapLut(ax.colormapLut, cv, clo, chi, alpha);
                        } else if (per_face_c) {
                            vc = SampleColormapLut(ax.colormapLut, s.cdata[f], clo, chi, alpha);
                        } else if (!s.z.empty()) {
                            vc = SampleColormapLut(ax.colormapLut, zv, clo, chi, alpha);
                        } else if (!s.cdata.empty()) {
                            vc = SampleColormapLut(ax.colormapLut, s.cdata[0u], clo, chi, alpha);
                        }
                    }
                    keel::f64 ev = zv;
                    if (per_vertex_c) {
                        ev = s.cdata[idx];
                    } else if (per_face_c) {
                        ev = s.cdata[f];
                    }
                    patch_cube.push_back(cp);
                    patch_col.push_back(vc);
                    patch_cval.push_back(ev);
                    patch_raw_z.push_back(zv);
                }
                if (patch_cube.size() < 3u || faceOcAnd != 0u) continue;

                if (has_fill && !s.faceLightingNone && (color_face_by_data || !prep_lights.empty()) && valid_cnt >= 3u && vpf <= 4u) {
                    const Vec3 nrm = (patch_cube.size() >= 4u)
                        ? cross3(sub3(patch_cube[2u], patch_cube[0u]), sub3(patch_cube[3u], patch_cube[1u]))
                        : cross3(sub3(face_p1, face_p0), sub3(face_p2, face_p0));
                    for (keel::usize k = 0u; k < patch_col.size(); ++k) {
                        Vec3 use_nrm = nrm;
                        if (use_smooth_patch_nrm && k < 4u) {
                            const keel::u32 sl = face_slots[k];
                            if (sl < smooth_patch_nrms.size()) {
                                const Vec3 sn = smooth_patch_nrms[sl];
                                if (dot3(sn, sn) > 1e-24) {
                                    use_nrm = sn;
                                }
                            }
                        }
                        patch_col[k] = shade3DFace(patch_col[k], use_nrm, patch_cube[k], s);
                    }
                }

                if (faceOcOr == 0u) {
                    for (keel::usize k = 0u; k < patch_cube.size(); ++k) {
                        keel::f32 dp = 0.0f;
                        const Vec2 sp = cam.projectCube(patch_cube[k], &dp);
                        patch_ring.push_back(Vertex3D{sp, dp, patch_col[k]});
                    }
                    if (has_fill) {
                        triangulatePolygon3D(patch_ring.as_ref(), opaque_verts, opaque_idx, trans_tris, ear_idx);
                    }
                    if (has_edge) {
                        const keel::f32 ew = keel::max(0.75f, s.lineWidth);
                        const keel::f32 bias = has_fill ? 0.0025f : 0.0f;
                        for (keel::usize k = 0u; k < patch_ring.size(); ++k) {
                            const keel::usize kn = (k + 1u) % patch_ring.size();
                            Color ec = WithPlotAlpha(s.edgeColor, 225u);
                            if (flat_edge) {
                                const keel::f64 c0 = patch_cval[k];
                                if (!keel::is_finite(c0)) continue;
                                const keel::f64 c1 = keel::is_finite(patch_cval[kn]) ? patch_cval[kn] : patch_raw_z[kn];
                                ec = SampleColormapLut(ax.colormapLut, 0.5 * (c0 + c1), clo, chi, 245u);
                            }
                            const Vertex3D& a = patch_ring[k];
                            const Vertex3D& b = patch_ring[kn];
                            emitStyledLine3D(a.pos, b.pos, a.depth + bias, b.depth + bias, s.lineStyle, ec, ew, lines_3d);
                        }
                    }
                } else {
                    if (has_fill) {
                        if (patch_cube.size() <= 24u) {
                            keel::StaticArray<CubeColVert, 24> inV{};
                            keel::StaticArray<CubeColVert, 24> clipped{};
                            for (keel::usize k = 0u; k < patch_cube.size(); ++k) {
                                inV[k] = makeCubeColVert(patch_cube[k], patch_col[k]);
                            }
                            const keel::usize nClip = clipPolygonToCube(inV.data(), patch_cube.size(), cam.box_half, clipped);
                            if (nClip >= 3u) emitClippedCubePoly(cam, clipped.data(), nClip, opaque_verts, opaque_idx, trans_tris);
                        } else {
                            // Clip triangulated fan/faces against cube for large arbitrary patches
                            for (keel::usize k = 1u; k + 1u < patch_cube.size(); ++k) {
                                const CubeColVert tri[3] = {
                                    makeCubeColVert(patch_cube[0u], patch_col[0u]),
                                    makeCubeColVert(patch_cube[k], patch_col[k]),
                                    makeCubeColVert(patch_cube[k + 1u], patch_col[k + 1u])
                                };
                                keel::StaticArray<CubeColVert, 24> clipped{};
                                const keel::usize nClip = clipPolygonToCube(tri, 3u, cam.box_half, clipped);
                                if (nClip >= 3u) emitClippedCubePoly(cam, clipped.data(), nClip, opaque_verts, opaque_idx, trans_tris);
                            }
                        }
                    }
                    if (has_edge) {
                        const keel::f32 ew = keel::max(0.75f, s.lineWidth);
                        const keel::f32 bias = has_fill ? 0.0025f : 0.0f;
                        for (keel::usize k = 0u; k < patch_cube.size(); ++k) {
                            const keel::usize kn = (k + 1u) % patch_cube.size();
                            Color ec = WithPlotAlpha(s.edgeColor, 225u);
                            if (flat_edge) {
                                const keel::f64 c0 = patch_cval[k];
                                if (!keel::is_finite(c0)) continue;
                                const keel::f64 c1 = keel::is_finite(patch_cval[kn]) ? patch_cval[kn] : patch_raw_z[kn];
                                ec = SampleColormapLut(ax.colormapLut, 0.5 * (c0 + c1), clo, chi, 245u);
                            }
                            emitClippedLine3D(cam, patch_cube[k], patch_cube[kn], bias, s.lineStyle, ec, ew, lines_3d);
                        }
                    }
                }
            }
            break;
        }

        case ChartKind::Line: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;
            const Color lcol = WithPlotAlpha(s.color, 250u);
            const keel::f32 lw = keel::max(1.0f, s.lineWidth);

            if (s.lineStyle != LineStyle::None) {
                if (n > 64u) {
                    lines_3d.reserve(lines_3d.size() + n);
                }
                for (keel::usize i = 0u; i + 1u < n; ++i) {
                    const keel::f64 z0 = (i < s.z.size()) ? s.z[i] : 0.0;
                    const keel::f64 z1 = (i + 1u < s.z.size()) ? s.z[i + 1u] : 0.0;
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(z0) ||
                        !keel::is_finite(s.x[i + 1u]) || !keel::is_finite(s.y[i + 1u]) || !keel::is_finite(z1)) continue;
                    const Vec3 c0 = cam.dataToCube(s.x[i], s.y[i], z0);
                    const Vec3 c1 = cam.dataToCube(s.x[i + 1u], s.y[i + 1u], z1);
                    if (!keel::is_finite(c0.x) || !keel::is_finite(c1.x)) continue;
                    emitClippedLine3D(cam, c0, c1, 0.002f, s.lineStyle, lcol, lw, lines_3d);
                }
            }
            if (!s.marker.empty()) {
                const bool fill_mk = (s.markerFaceMode == ColorMode::Fixed || s.markerFaceMode == ColorMode::Auto);
                const Color mf = (s.markerFaceMode == ColorMode::Fixed) ? WithPlotAlpha(s.markerFaceColor) : lcol;
                const keel::usize stride = (s.isPreDecimated && n > 512u) ? (n / 256u) : 1u;
                for (keel::usize i = 0u; i < n; i += stride) {
                    const keel::f64 zv = (i < s.z.size()) ? s.z[i] : 0.0;
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(zv)) continue;
                    const Vec3 cp = cam.dataToCube(s.x[i], s.y[i], zv);
                    if (!keel::is_finite(cp.x) || !keel::is_finite(cp.y) || !keel::is_finite(cp.z) || cubeOutcode(cp, cam.box_half) != 0u) continue;
                    keel::f32 dp = 0.0f;
                    const Vec2 mp = cam.projectCube(cp, &dp);
                    emitMarker3D(mp, dp, s.marker, 0.5f * s.markerSize, lcol, true, mf, fill_mk, lw, opaque_verts, opaque_idx, lines_3d, trans_tris);
                }
            }
            break;
        }

        case ChartKind::Scatter: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            const keel::StringRef mk = s.marker.empty() ? keel::StringRef("o") : s.marker;
            const keel::u8 effAlpha = keel::max<keel::u8>(40u, alpha);
            if (n > 64u) {
                if (s.markerFaceMode != ColorMode::None) {
                    if (effAlpha >= 250u) {
                        opaque_verts.reserve(opaque_verts.size() + n * 10u);
                        opaque_idx.reserve(opaque_idx.size() + n * 24u);
                    } else {
                        trans_tris.reserve(trans_tris.size() + n * 8u);
                    }
                }
                if (s.markerEdgeMode != ColorMode::None &&
                    (s.markerFaceMode == ColorMode::None || s.markerEdgeMode == ColorMode::Fixed || s.markerSize > 9.0f)) {
                    lines_3d.reserve(lines_3d.size() + n * 8u);
                }
            }
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 zv = (i < s.z.size()) ? s.z[i] : 0.0;
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(zv)) continue;
                const Vec3 cp = cam.dataToCube(s.x[i], s.y[i], zv);
                if (!keel::is_finite(cp.x) || !keel::is_finite(cp.y) || !keel::is_finite(cp.z) || cubeOutcode(cp, cam.box_half) != 0u) continue;
                keel::f32 dp = 0.0f;
                const Vec2 mp = cam.projectCube(cp, &dp);
                keel::f32 diam = keel::clamp(s.markerSize, 3.0f, 36.0f);
                if (i < s.sizes.size() && keel::is_finite(s.sizes[i]) && s.sizes[i] > 0.0) {
                    diam = keel::clamp(keel::as<keel::f32>(keel::sqrt(s.sizes[i])) * 1.15f, 2.0f, 52.0f);
                }
                Color pc = WithPlotAlpha(s.color, effAlpha);
                if (s.cdataCols == 3u && (i * 3u + 2u) < s.cdata.size()) {
                    pc = Color(
                        keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 0u] * 255.0), keel::i64(0), keel::i64(255))),
                        keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 1u] * 255.0), keel::i64(0), keel::i64(255))),
                        keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 2u] * 255.0), keel::i64(0), keel::i64(255))),
                        effAlpha
                    );
                } else if (s.cdataCols == 1u && i < s.cdata.size()) {
                    pc = SampleColormapLut(ax.colormapLut, s.cdata[i], clo, chi, effAlpha);
                }
                const Color edge_col = (s.markerEdgeMode == ColorMode::Fixed) ? WithPlotAlpha(s.markerEdgeColor, effAlpha) : pc;
                const Color fill_col = (s.markerFaceMode == ColorMode::Fixed) ? WithPlotAlpha(s.markerFaceColor, effAlpha) : Color(pc.r, pc.g, pc.b, effAlpha);
                emitMarker3D(
                    mp, dp, mk, 0.5f * diam,
                    edge_col, (s.markerEdgeMode != ColorMode::None),
                    fill_col, (s.markerFaceMode != ColorMode::None),
                    keel::max(0.9f, s.lineWidth),
                    opaque_verts, opaque_idx, lines_3d, trans_tris
                );
            }
            break;
        }

        case ChartKind::Stem: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            const Color col = WithPlotAlpha(s.color, 245u);
            const keel::StringRef mk = s.marker.empty() ? keel::StringRef("o") : s.marker;
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 zv = (i < s.z.size()) ? s.z[i] : 0.0;
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(zv)) continue;
                const Vec3 c_base = cam.dataToCube(s.x[i], s.y[i], s.baseValue);
                const Vec3 c_tip = cam.dataToCube(s.x[i], s.y[i], zv);
                if (!keel::is_finite(c_base.x) || !keel::is_finite(c_tip.x)) continue;
                emitClippedLine3D(cam, c_base, c_tip, 0.0f, s.lineStyle, col, keel::max(1.0f, s.lineWidth), lines_3d);
                if (cubeOutcode(c_tip, cam.box_half) == 0u) {
                    keel::f32 d1 = 0.0f;
                    const Vec2 p_tip = cam.projectCube(c_tip, &d1);
                    emitMarker3D(
                        p_tip, d1, mk, 0.5f * s.markerSize,
                        col, true, col, (s.markerFaceMode == ColorMode::Fixed || s.markerFaceMode == ColorMode::Auto),
                        1.15f, opaque_verts, opaque_idx, lines_3d, trans_tris
                    );
                }
            }
            break;
        }

        case ChartKind::Quiver: {
            const keel::usize n = keel::min(keel::min(s.x.size(), s.y.size()), keel::min(s.aux1.size(), s.aux2.size()));
            if (n == 0u) break;
            keel::f64 eff_scale = s.quiverScale;
            if (s.quiverAutoscale) {
                keel::f64 qxmin = keel::Limits<keel::f64>::infinity(), qxmax = -keel::Limits<keel::f64>::infinity();
                keel::f64 qymin = keel::Limits<keel::f64>::infinity(), qymax = -keel::Limits<keel::f64>::infinity();
                keel::f64 qzmin = keel::Limits<keel::f64>::infinity(), qzmax = -keel::Limits<keel::f64>::infinity();
                keel::f64 len_sq_sum = 0.0;
                keel::usize valid_n = 0u;
                for (keel::usize i = 0u; i < n; ++i) {
                    const keel::f64 z0 = (i < s.z.size()) ? s.z[i] : 0.0;
                    const keel::f64 wv = (i < s.sizes.size()) ? s.sizes[i] : 0.0;
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(z0) ||
                        !keel::is_finite(s.aux1[i]) || !keel::is_finite(s.aux2[i]) || !keel::is_finite(wv)) continue;
                    qxmin = keel::min(qxmin, s.x[i]); qxmax = keel::max(qxmax, s.x[i]);
                    qymin = keel::min(qymin, s.y[i]); qymax = keel::max(qymax, s.y[i]);
                    qzmin = keel::min(qzmin, z0); qzmax = keel::max(qzmax, z0);
                    len_sq_sum += s.aux1[i] * s.aux1[i] + s.aux2[i] * s.aux2[i] + wv * wv;
                    ++valid_n;
                }
                if (valid_n > 0u && len_sq_sum > 1e-24) {
                    const keel::f64 side = keel::max(1.0, keel::pow(keel::as<keel::f64>(valid_n), 1.0 / 3.0) - 1.0);
                    const keel::f64 dx = (qxmax > qxmin) ? ((qxmax - qxmin) / side) : 1.0;
                    const keel::f64 dy = (qymax > qymin) ? ((qymax - qymin) / side) : 1.0;
                    const keel::f64 dz = (qzmax > qzmin) ? ((qzmax - qzmin) / side) : 1.0;
                    keel::f64 norm_sq = 0.0;
                    for (keel::usize i = 0u; i < n; ++i) {
                        const keel::f64 wv = (i < s.sizes.size()) ? s.sizes[i] : 0.0;
                        if (!keel::is_finite(s.aux1[i]) || !keel::is_finite(s.aux2[i]) || !keel::is_finite(wv)) continue;
                        const keel::f64 nu = s.aux1[i] / keel::max(1e-12, dx);
                        const keel::f64 nv = s.aux2[i] / keel::max(1e-12, dy);
                        const keel::f64 nw = wv / keel::max(1e-12, dz);
                        norm_sq += nu * nu + nv * nv + nw * nw;
                    }
                    const keel::f64 rms = keel::sqrt(norm_sq / keel::as<keel::f64>(valid_n));
                    if (rms > 1e-12) {
                        eff_scale = s.quiverScale / rms;
                    }
                }
            }
            const Color col = WithPlotAlpha(s.color, 245u);
            const keel::f32 lw = keel::max(1.0f, s.lineWidth);
            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 z0 = (i < s.z.size()) ? s.z[i] : 0.0;
                const keel::f64 wv = (i < s.sizes.size()) ? s.sizes[i] : 0.0;
                const keel::f64 u = s.aux1[i] * eff_scale;
                const keel::f64 v = s.aux2[i] * eff_scale;
                const keel::f64 w = wv * eff_scale;
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || !keel::is_finite(z0)) continue;
                const Vec3 c0 = cam.dataToCube(s.x[i], s.y[i], z0);
                const Vec3 c1 = cam.dataToCube(s.x[i] + u, s.y[i] + v, z0 + w);
                if (!keel::is_finite(c0.x) || !keel::is_finite(c1.x)) continue;
                emitClippedLine3D(cam, c0, c1, 0.002f, LineStyle::Solid, col, lw, lines_3d);

                // 3D arrowhead wings oriented perpendicular to shaft and facing the camera
                if (cubeOutcode(c1, cam.box_half) == 0u) {
                    const Vec3 diff = sub3(c1, c0);
                    const keel::f64 slen = keel::sqrt(dot3(diff, diff));
                    if (slen > 1e-4) {
                        const Vec3 dir{diff.x / slen, diff.y / slen, diff.z / slen};
                        Vec3 side = cross3(dir, cam.view_dir);
                        if (dot3(side, side) < 1e-6) {
                            side = cross3(dir, cam.up_v);
                        }
                        side = normalize3(side);
                        const keel::f64 hl = keel::min(slen * 0.34, 0.085);
                        const keel::f64 hw = hl * 0.40;
                        const Vec3 head_base{c1.x - dir.x * hl, c1.y - dir.y * hl, c1.z - dir.z * hl};
                        const Vec3 w_a{head_base.x + side.x * hw, head_base.y + side.y * hw, head_base.z + side.z * hw};
                        const Vec3 w_b{head_base.x - side.x * hw, head_base.y - side.y * hw, head_base.z - side.z * hw};
                        emitClippedLine3D(cam, c1, w_a, 0.0025f, LineStyle::Solid, col, lw, lines_3d);
                        emitClippedLine3D(cam, c1, w_b, 0.0025f, LineStyle::Solid, col, lw, lines_3d);
                    }
                }
            }
            break;
        }

        default:
            break;
        }
    }

    // Sort translucent triangles back-to-front once for clean alpha blending over the depth buffer
    keel::Array<Vertex3D> sorted_trans(scratchAlloc);
    if (!trans_tris.empty()) {
        keel::sort(trans_tris.begin(), trans_tris.end(), [](const TranslucentTri3D& a, const TranslucentTri3D& b) noexcept {
            return a.depth < b.depth;
        });
        sorted_trans.reserve(trans_tris.size() * 3u);
        for (const TranslucentTri3D& tt : trans_tris) {
            sorted_trans.push_back(tt.v0);
            sorted_trans.push_back(tt.v1);
            sorted_trans.push_back(tt.v2);
        }
    }

    if (!opaque_verts.empty() || !lines_3d.empty() || !sorted_trans.empty()) {
        canvas.DrawScene3D(Scene3DPassDesc{
            .viewportRect = clipRect3D,
            .opaqueVertices = opaque_verts.as_ref(),
            .opaqueIndices = opaque_idx.as_ref(),
            .lines = lines_3d.as_ref(),
            .translucentTris = sorted_trans.as_ref()
        });
    }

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
            keel::f32 max_tick_w = 0.0f;
            keel::f32 max_tick_h = 0.0f;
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
                    max_tick_w = keel::max(max_tick_w, ttw);
                    max_tick_h = keel::max(max_tick_h, tbh);
                    canvas.DrawTextBox(tlbl, Rect(lp.x - ttw * 0.5f - 1.0f, lp.y - tbh * 0.5f, ttw + 2.0f, tbh), tfs, txt_col, 0.5f, 0.5f);
                }
            }

            if (box.showAxisLabels && !axis_title.empty()) {
                const Vec3 mid0{
                    0.5 * (p_start.x + p_end.x),
                    0.5 * (p_start.y + p_end.y),
                    0.5 * (p_start.z + p_end.z)
                };
                const Vec2 sMid0 = cam.projectCube(mid0);
                const Vec2 sMid1 = cam.projectCube({mid0.x + out_step.x, mid0.y + out_step.y, mid0.z + out_step.z});
                Vec2 dir{sMid1.x - sMid0.x, sMid1.y - sMid0.y};
                const keel::f32 dl = keel::sqrt(dir.x * dir.x + dir.y * dir.y);
                if (dl > 0.2f) {
                    dir.x /= dl;
                    dir.y /= dl;
                } else {
                    dir = {sMid0.x - box_c.x, sMid0.y - box_c.y};
                    const keel::f32 cl = keel::max(1.0f, keel::sqrt(dir.x * dir.x + dir.y * dir.y));
                    dir.x /= cl;
                    dir.y /= cl;
                }
                const keel::f32 afs = box.labelFontSize;
                const auto trunc_at = TextUtil::TruncateWithEllipsis(axis_title, keel::max(24.0f, pr.w * 0.75f), afs, &canvas);
                if (!trunc_at.empty()) {
                    const keel::f32 atw = canvas.MeasureText(trunc_at.as_ref(), afs).x;
                    const keel::f32 abh = keel::max(14.0f, afs * 1.3f);
                    const keel::f32 ax_dx = keel::abs(dir.x);
                    const keel::f32 ax_dy = keel::abs(dir.y);
                    const keel::f32 tick_reach = (box.showTickLabels && max_tick_w > 0.0f)
                        ? (12.0f * ax_dx + 8.0f * ax_dy + 0.5f * max_tick_w * ax_dx + 0.5f * max_tick_h * ax_dy)
                        : 2.0f;
                    const keel::f32 title_half = 0.5f * atw * ax_dx + 0.5f * abh * ax_dy;
                    const keel::f32 dist = keel::max(24.0f, tick_reach + 7.0f + title_half);
                    const Vec2 mp{sMid1.x + dir.x * dist, sMid1.y + dir.y * dist};
                    Rect lrect(mp.x - atw * 0.5f - 1.0f, mp.y - abh * 0.5f, atw + 2.0f, abh);
                    lrect.x = keel::clamp(lrect.x, clipRect3D.x + 2.0f, keel::max(clipRect3D.x + 2.0f, clipRect3D.Right() - 2.0f - lrect.w));
                    lrect.y = keel::clamp(lrect.y, clipRect3D.y + 2.0f, keel::max(clipRect3D.y + 2.0f, clipRect3D.Bottom() - 2.0f - lrect.h));
                    canvas.DrawTextBoxStyled(trunc_at.as_ref(), lrect, afs, txt_col, FontStyle::Regular, 0.5f, 0.5f);
                }
            }
        };

        const keel::f64 tick_len = 0.035;
        drawAxisTicks3D(
            {-hx, front_y, back_z}, {hx, front_y, back_z},
            {0.0, (front_y >= 0.0 ? tick_len : -tick_len), 0.0},
            xTicks, state.xLo, state.xHi, ax.xLog, ax.xReverse, hx, 0, ax.xLabelVisible ? ax.xLabel : keel::StringRef{}
        );
        drawAxisTicks3D(
            {front_x, -hy, back_z}, {front_x, hy, back_z},
            {(front_x >= 0.0 ? tick_len : -tick_len), 0.0, 0.0},
            yTicks, state.yLo, state.yHi, ax.yLog, ax.yReverse, hy, 1, ax.yLabelVisible ? ax.yLabel : keel::StringRef{}
        );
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

    canvas.PopClip();

    // 3D `text(x, y, z, str)` labels (drawn once, cleanly aligned)
    canvas.PushClip(clipRect3D);
    for (keel::usize i = 0u; i < ax.series.size(); ++i) {
        const SeriesSceneView& s = ax.series[i];
        if (!s.visible || s.kind != ChartKind::Text || s.x.empty() || s.y.empty() || s.label.empty()) continue;
        const keel::f64 dz = s.z.empty() ? 0.0 : s.z[0u];
        if (!keel::is_finite(s.x[0u]) || !keel::is_finite(s.y[0u]) || !keel::is_finite(dz)) continue;
        const Vec3 cp = cam.dataToCube(s.x[0u], s.y[0u], dz);
        if (!keel::is_finite(cp.x) || !keel::is_finite(cp.y) || !keel::is_finite(cp.z)) continue;
        if (s.textClip && cubeOutcode(cp, cam.box_half) != 0u) continue;
        SeriesSceneView adapted = s;
        adapted.color = AdaptNeutralInkForSurface(s.color, fig_bg);
        Cartesian2DRenderer::DrawTextAtScreenPoint(canvas, adapted, cam.projectCube(cp), clipRect3D);
    }
    canvas.PopClip();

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

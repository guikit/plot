#include "guikit/plot/figure_exporter.hpp"

#include "guikit/backend/i_canvas.hpp"
#include "guikit/backend/vector_backend.hpp"
#include "guikit/plot/axes_layout.hpp"
#include "guikit/plot/figure_painter.hpp"
#include "guikit/plot/scene_finalizer.hpp"
#include "guikit/plot/ui_figure_presenter.hpp"
#include "keel/algo.h"
#include "keel/arena.h"
#include "keel/array.h"
#include "keel/format.h"
#include "keel/fs.h"
#include "keel/io.h"
#include "keel/math.h"
#include "keel/string.h"

#if defined(GUIKIT_PLOT_HAS_IMAGEFILE) && GUIKIT_PLOT_HAS_IMAGEFILE
#include "keel/imagefile.h"
#endif

#if defined(GUIKIT_PLOT_HAS_TEXT) && GUIKIT_PLOT_HAS_TEXT
#include "guikit/backend/text_engine.hpp"
#endif

namespace guikit::plot {

namespace {

void AppendXmlEscaped(keel::String& out, keel::StringRef s) {
    for (keel::usize i = 0u; i < s.size(); ++i) {
        const char ch = s[i];
        switch (ch) {
            case '&': out.append("&amp;"); break;
            case '<': out.append("&lt;"); break;
            case '>': out.append("&gt;"); break;
            case '"': out.append("&quot;"); break;
            case '\'': out.append("&apos;"); break;
            default: out.push_back(ch); break;
        }
    }
}

[[nodiscard]] keel::String FormatSvgColor(Color c) {
    return keel::format("#{:02x}{:02x}{:02x}", c.r, c.g, c.b);
}

[[nodiscard]] keel::String FormatSvgOpacityAttr(keel::StringRef name, keel::u8 a) {
    if (a >= 255u) return {};
    return keel::format(" {}=\"{:.3f}\"", name, keel::as<keel::f32>(a) / 255.0f);
}

#if defined(GUIKIT_PLOT_HAS_IMAGEFILE) && GUIKIT_PLOT_HAS_IMAGEFILE
[[nodiscard]] keel::String Base64Encode(keel::ArrayRef<keel::u8> bytes) {
    static constexpr char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    keel::String out;
    out.reserve(((bytes.size() + 2u) / 3u) * 4u);
    keel::usize i = 0u;
    while (i + 2u < bytes.size()) {
        const keel::u32 v = (keel::as<keel::u32>(bytes[i]) << 16u) |
                            (keel::as<keel::u32>(bytes[i + 1u]) << 8u) |
                            keel::as<keel::u32>(bytes[i + 2u]);
        out.push_back(kChars[(v >> 18u) & 0x3Fu]);
        out.push_back(kChars[(v >> 12u) & 0x3Fu]);
        out.push_back(kChars[(v >> 6u) & 0x3Fu]);
        out.push_back(kChars[v & 0x3Fu]);
        i += 3u;
    }
    if (i < bytes.size()) {
        const keel::u32 v = (keel::as<keel::u32>(bytes[i]) << 16u) |
                            ((i + 1u < bytes.size()) ? (keel::as<keel::u32>(bytes[i + 1u]) << 8u) : 0u);
        out.push_back(kChars[(v >> 18u) & 0x3Fu]);
        out.push_back(kChars[(v >> 12u) & 0x3Fu]);
        out.push_back((i + 1u < bytes.size()) ? kChars[(v >> 6u) & 0x3Fu] : '=');
        out.push_back('=');
    }
    return out;
}
#endif

/// Minimal vector SVG recorder implementing `guikit::ICanvas` for self-contained SVG export.
class SvgCanvas final : public ICanvas {
public:
    SvgCanvas(keel::u32 widthPx, keel::u32 heightPx)
        : m_width(widthPx), m_height(heightPx) {}

    [[nodiscard]] keel::String Finish() {
        keel::String doc;
        doc.reserve(m_defs.size() + m_body.size() + 256u);
        doc.append(keel::format(
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{}\" height=\"{}\" viewBox=\"0 0 {} {}\">\n",
            m_width, m_height, m_width, m_height
        ));
        if (!m_defs.empty()) {
            doc.append("<defs>\n");
            doc.append(m_defs.as_ref());
            doc.append("</defs>\n");
        }
        doc.append(m_body.as_ref());
        doc.append("</svg>\n");
        return doc;
    }

    void Begin(keel::u32 width, keel::u32 height, keel::f32 scale = 1.0f) override {
        m_width = width;
        m_height = height;
        m_scale = scale;
        m_defs.clear();
        m_body.clear();
        m_groupStack.clear();
        m_nextClipId = 1u;
    }

    void End() override {
        while (!m_groupStack.empty()) {
            const keel::u8 tag = m_groupStack.back();
            m_groupStack.pop_back();
            if (tag != 0u) {
                m_body.append("</g>\n");
            }
        }
    }

    [[nodiscard]] keel::f32 GetScale() const noexcept override { return m_scale; }
    void SetScale(keel::f32 scale) override { m_scale = scale; }
    void PushTransform(const Transform2D& transform) override {
        if (transform.IsIdentity()) {
            m_groupStack.push_back(0u);
            return;
        }
        m_body.append(keel::format(
            "<g transform=\"translate({:.3f},{:.3f}) scale({:.5f})\">\n",
            transform.offset.x, transform.offset.y, transform.scale
        ));
        m_groupStack.push_back(1u);
    }
    void PopTransform() override {
        if (!m_groupStack.empty()) {
            const keel::u8 tag = m_groupStack.back();
            m_groupStack.pop_back();
            if (tag != 0u) {
                m_body.append("</g>\n");
            }
        }
    }
    [[nodiscard]] keel::StringRef GetBackendName() const noexcept override { return "GuiKit SVG Exporter"; }

    void Clear(Color color, keel::Optional<Rect> rect = keel::kNullOpt) override {
        const Rect r = rect.has_value()
            ? *rect
            : Rect(0.0f, 0.0f, keel::as<keel::f32>(m_width), keel::as<keel::f32>(m_height));
        DrawRect(r, color);
    }

    void PushClip(Rect clipRect) override {
        const keel::u32 id = m_nextClipId++;
        m_defs.append(keel::format(
            "<clipPath id=\"c{}\"><rect x=\"{:.2f}\" y=\"{:.2f}\" width=\"{:.2f}\" height=\"{:.2f}\"/></clipPath>\n",
            id, clipRect.x, clipRect.y, keel::max(0.0f, clipRect.w), keel::max(0.0f, clipRect.h)
        ));
        m_body.append(keel::format("<g clip-path=\"url(#c{})\">\n", id));
        m_groupStack.push_back(1u);
    }

    void PopClip() override {
        if (!m_groupStack.empty()) {
            const keel::u8 tag = m_groupStack.back();
            m_groupStack.pop_back();
            if (tag != 0u) {
                m_body.append("</g>\n");
            }
        }
    }

    void DrawRect(Rect rect, Color fill) override {
        if (fill.a == 0u || rect.w <= 0.0f || rect.h <= 0.0f) return;
        m_body.append(keel::format(
            "<rect x=\"{:.2f}\" y=\"{:.2f}\" width=\"{:.2f}\" height=\"{:.2f}\" fill=\"{}\"{}/>\n",
            rect.x, rect.y, rect.w, rect.h,
            FormatSvgColor(fill), FormatSvgOpacityAttr("fill-opacity", fill.a)
        ));
    }

    void DrawRoundRect(Rect rect, keel::f32 radius, Color fill, Color stroke = Color(0, 0, 0, 0), keel::f32 strokeWidth = 0.0f) override {
        if ((fill.a == 0u) && (stroke.a == 0u || strokeWidth <= 0.0f)) return;
        m_body.append(keel::format(
            "<rect x=\"{:.2f}\" y=\"{:.2f}\" width=\"{:.2f}\" height=\"{:.2f}\"",
            rect.x, rect.y, keel::max(0.0f, rect.w), keel::max(0.0f, rect.h)
        ));
        if (radius > 0.01f) {
            m_body.append(keel::format(" rx=\"{:.2f}\" ry=\"{:.2f}\"", radius, radius));
        }
        if (fill.a > 0u) {
            m_body.append(keel::format(" fill=\"{}\"{}", FormatSvgColor(fill), FormatSvgOpacityAttr("fill-opacity", fill.a)));
        } else {
            m_body.append(" fill=\"none\"");
        }
        if (stroke.a > 0u && strokeWidth > 0.0f) {
            m_body.append(keel::format(
                " stroke=\"{}\" stroke-width=\"{:.2f}\"{}",
                FormatSvgColor(stroke), strokeWidth, FormatSvgOpacityAttr("stroke-opacity", stroke.a)
            ));
        }
        m_body.append("/>\n");
    }

    Vec2 MeasureText(keel::StringRef text, keel::f32 fontSize) override {
        return Vec2(keel::as<keel::f32>(text.size()) * fontSize * 0.56f, fontSize * 1.25f);
    }

    [[nodiscard]] keel::f32 GetLineHeight(keel::f32 fontSize) override {
        return fontSize * 1.25f;
    }

    void DrawText(keel::StringRef text, Vec2 pos, keel::f32 fontSize, Color color) override {
        DrawTextStyled(text, pos, fontSize, color, FontStyle::Regular, 0.0f);
    }

    void DrawTextStyled(keel::StringRef text, Vec2 pos, keel::f32 fontSize, Color color, FontStyle style, keel::f32 angleDeg = 0.0f) override {
        if (text.empty() || color.a == 0u) return;
        const keel::StringRef weight = (style == FontStyle::Bold) ? " font-weight=\"bold\"" : "";
        const keel::StringRef slant = (style == FontStyle::Italic) ? " font-style=\"italic\"" : "";
        const keel::String transform = (keel::abs(angleDeg) > 0.01f)
            ? keel::format(" transform=\"rotate({:.2f} {:.2f} {:.2f})\"", angleDeg, pos.x, pos.y)
            : keel::String{};
        m_body.append(keel::format(
            "<text x=\"{:.2f}\" y=\"{:.2f}\" font-family=\"sans-serif\" font-size=\"{:.2f}\" fill=\"{}\"{}{}{}{}>",
            pos.x, pos.y + fontSize * 0.85f, fontSize, FormatSvgColor(color),
            FormatSvgOpacityAttr("fill-opacity", color.a), weight, slant, transform
        ));
        AppendXmlEscaped(m_body, text);
        m_body.append("</text>\n");
    }

    void DrawTextBox(keel::StringRef text, Rect bounds, keel::f32 fontSize, Color color, keel::f32 alignX = 0.0f, keel::f32 alignY = 0.5f) override {
        DrawTextBoxStyled(text, bounds, fontSize, color, FontStyle::Regular, alignX, alignY);
    }

    void DrawTextBoxStyled(keel::StringRef text, Rect bounds, keel::f32 fontSize, Color color, FontStyle style, keel::f32 alignX = 0.0f, keel::f32 alignY = 0.5f) override {
        if (text.empty() || color.a == 0u) return;
        const keel::f32 ax = keel::clamp(alignX, 0.0f, 1.0f);
        const keel::f32 ay = keel::clamp(alignY, 0.0f, 1.0f);
        const keel::f32 tx = bounds.x + bounds.w * ax;
        const keel::f32 ty = bounds.y + bounds.h * ay + fontSize * 0.35f;
        const keel::StringRef anchor = (ax < 0.25f) ? "start" : ((ax > 0.75f) ? "end" : "middle");
        const keel::StringRef weight = (style == FontStyle::Bold) ? " font-weight=\"bold\"" : "";
        const keel::StringRef slant = (style == FontStyle::Italic) ? " font-style=\"italic\"" : "";
        m_body.append(keel::format(
            "<text x=\"{:.2f}\" y=\"{:.2f}\" font-family=\"sans-serif\" font-size=\"{:.2f}\" text-anchor=\"{}\" fill=\"{}\"{}{}{}>",
            tx, ty, fontSize, anchor, FormatSvgColor(color),
            FormatSvgOpacityAttr("fill-opacity", color.a), weight, slant
        ));
        AppendXmlEscaped(m_body, text);
        m_body.append("</text>\n");
    }

    void DrawLine(Vec2 p1, Vec2 p2, Color color, keel::f32 strokeWidth = 1.0f) override {
        if (color.a == 0u || strokeWidth <= 0.0f) return;
        m_body.append(keel::format(
            "<line x1=\"{:.2f}\" y1=\"{:.2f}\" x2=\"{:.2f}\" y2=\"{:.2f}\" stroke=\"{}\" stroke-width=\"{:.2f}\" stroke-linecap=\"round\"{}/>\n",
            p1.x, p1.y, p2.x, p2.y, FormatSvgColor(color), strokeWidth, FormatSvgOpacityAttr("stroke-opacity", color.a)
        ));
    }

    void DrawTriangle(Vec2 p1, Vec2 p2, Vec2 p3, Color fill, Color stroke = Color(0, 0, 0, 0), keel::f32 strokeWidth = 0.0f) override {
        if (fill.a == 0u && (stroke.a == 0u || strokeWidth <= 0.0f)) return;
        m_body.append(keel::format(
            "<polygon points=\"{:.2f},{:.2f} {:.2f},{:.2f} {:.2f},{:.2f}\"",
            p1.x, p1.y, p2.x, p2.y, p3.x, p3.y
        ));
        if (fill.a > 0u) {
            m_body.append(keel::format(" fill=\"{}\"{}", FormatSvgColor(fill), FormatSvgOpacityAttr("fill-opacity", fill.a)));
        } else {
            m_body.append(" fill=\"none\"");
        }
        if (stroke.a > 0u && strokeWidth > 0.0f) {
            m_body.append(keel::format(
                " stroke=\"{}\" stroke-width=\"{:.2f}\"{}",
                FormatSvgColor(stroke), strokeWidth, FormatSvgOpacityAttr("stroke-opacity", stroke.a)
            ));
        }
        m_body.append("/>\n");
    }

    void DrawTriangles(keel::ArrayRef<ColoredVertex2D> vertices) override {
        const keel::usize nTris = vertices.size() / 3u;
        for (keel::usize t = 0u; t < nTris; ++t) {
            const ColoredVertex2D& v0 = vertices[t * 3u + 0u];
            const ColoredVertex2D& v1 = vertices[t * 3u + 1u];
            const ColoredVertex2D& v2 = vertices[t * 3u + 2u];
            const keel::u32 aSum = keel::as<keel::u32>(v0.color.a) + keel::as<keel::u32>(v1.color.a) + keel::as<keel::u32>(v2.color.a);
            const keel::u8 avgA = keel::as<keel::u8>(aSum / 3u);
            if (avgA == 0u) continue;
            const Color avgCol(
                keel::as<keel::u8>((keel::as<keel::u32>(v0.color.r) + keel::as<keel::u32>(v1.color.r) + keel::as<keel::u32>(v2.color.r)) / 3u),
                keel::as<keel::u8>((keel::as<keel::u32>(v0.color.g) + keel::as<keel::u32>(v1.color.g) + keel::as<keel::u32>(v2.color.g)) / 3u),
                keel::as<keel::u8>((keel::as<keel::u32>(v0.color.b) + keel::as<keel::u32>(v1.color.b) + keel::as<keel::u32>(v2.color.b)) / 3u),
                avgA
            );
            const keel::String hex = FormatSvgColor(avgCol);
            if (avgA >= 250u) {
                m_body.append(keel::format(
                    "<polygon points=\"{:.2f},{:.2f} {:.2f},{:.2f} {:.2f},{:.2f}\" fill=\"{}\" stroke=\"{}\" stroke-width=\"0.35\" stroke-linejoin=\"round\"/>\n",
                    v0.pos.x, v0.pos.y, v1.pos.x, v1.pos.y, v2.pos.x, v2.pos.y, hex, hex
                ));
            } else {
                m_body.append(keel::format(
                    "<polygon points=\"{:.2f},{:.2f} {:.2f},{:.2f} {:.2f},{:.2f}\" fill=\"{}\"{}/>\n",
                    v0.pos.x, v0.pos.y, v1.pos.x, v1.pos.y, v2.pos.x, v2.pos.y, hex, FormatSvgOpacityAttr("fill-opacity", avgA)
                ));
            }
        }
    }

    void DrawPath(const VectorPath& path, const PathPaint& paint) override {
        if (path.Empty()) return;
        const bool doFill = paint.renderFill && paint.fillColor.a > 0u;
        const bool doStroke = paint.renderStroke && paint.strokeColor.a > 0u && paint.strokeWidthPx > 0.0f;
        if (!doFill && !doStroke) return;

        m_body.append("<path d=\"");
        keel::usize ptIdx = 0u;
        for (keel::usize i = 0u; i < path.verbs.size(); ++i) {
            switch (path.verbs[i]) {
                case PathVerb::MoveTo:
                    if (ptIdx < path.points.size()) {
                        const Vec2 p = path.points[ptIdx++];
                        m_body.append(keel::format("M{:.2f} {:.2f} ", p.x, p.y));
                    }
                    break;
                case PathVerb::LineTo:
                    if (ptIdx < path.points.size()) {
                        const Vec2 p = path.points[ptIdx++];
                        m_body.append(keel::format("L{:.2f} {:.2f} ", p.x, p.y));
                    }
                    break;
                case PathVerb::CubicTo:
                    if (ptIdx + 2u < path.points.size()) {
                        const Vec2 c1 = path.points[ptIdx];
                        const Vec2 c2 = path.points[ptIdx + 1u];
                        const Vec2 p = path.points[ptIdx + 2u];
                        ptIdx += 3u;
                        m_body.append(keel::format("C{:.2f} {:.2f} {:.2f} {:.2f} {:.2f} {:.2f} ", c1.x, c1.y, c2.x, c2.y, p.x, p.y));
                    }
                    break;
                case PathVerb::Close:
                    m_body.append("Z ");
                    break;
            }
        }
        m_body.append("\"");
        if (doFill) {
            m_body.append(keel::format(" fill=\"{}\"{}", FormatSvgColor(paint.fillColor), FormatSvgOpacityAttr("fill-opacity", paint.fillColor.a)));
            if (paint.fillRule == FillRule::EvenOdd) {
                m_body.append(" fill-rule=\"evenodd\"");
            }
        } else {
            m_body.append(" fill=\"none\"");
        }
        if (doStroke) {
            m_body.append(keel::format(
                " stroke=\"{}\" stroke-width=\"{:.2f}\" stroke-linejoin=\"round\" stroke-linecap=\"round\"{}",
                FormatSvgColor(paint.strokeColor), paint.strokeWidthPx, FormatSvgOpacityAttr("stroke-opacity", paint.strokeColor.a)
            ));
            if (paint.dashed) {
                m_body.append(keel::format(" stroke-dasharray=\"{:.1f},{:.1f}\"", paint.dashOnPx, paint.dashOffPx));
            }
        }
        m_body.append("/>\n");
    }

    bool DrawPixels(PixelRef pixels, Rect destRect, keel::f32 /*cornerRadius*/ = 0.0f, keel::u8 opacity = 255) override {
#if defined(GUIKIT_PLOT_HAS_IMAGEFILE) && GUIKIT_PLOT_HAS_IMAGEFILE
        if (pixels.Empty() || opacity == 0u || destRect.w <= 0.0f || destRect.h <= 0.0f) {
            return false;
        }
        const keel::u32 w = pixels.Width();
        const keel::u32 h = pixels.Height();
        keel::Array<keel::u8> rgba;
        rgba.resize(keel::as<keel::usize>(w) * keel::as<keel::usize>(h) * 4u, 0u);
        for (keel::u32 y = 0u; y < h; ++y) {
            const auto row = pixels.Row(y);
            keel::u8* dst = rgba.data() + keel::as<keel::usize>(y) * keel::as<keel::usize>(w) * 4u;
            for (keel::u32 x = 0u; x < w; ++x) {
                const keel::u32 px = row[x];
                dst[x * 4u + 0u] = keel::as<keel::u8>(px & 0xFFu);
                dst[x * 4u + 1u] = keel::as<keel::u8>((px >> 8u) & 0xFFu);
                dst[x * 4u + 2u] = keel::as<keel::u8>((px >> 16u) & 0xFFu);
                dst[x * 4u + 3u] = keel::as<keel::u8>(((px >> 24u) & 0xFFu) * opacity / 255u);
            }
        }
        keel::imagefile::ImageView view;
        view.width = w;
        view.height = h;
        view.channels = 4u;
        view.sample_type = keel::imagefile::SampleType::U8;
        view.pixels = keel::ByteRef(rgba.data(), rgba.size());
        auto encoded = keel::imagefile::encode_png(view);
        if (!encoded.is_ok()) return false;
        const keel::String b64 = Base64Encode(encoded.value().as_ref());
        m_body.append(keel::format(
            "<image x=\"{:.2f}\" y=\"{:.2f}\" width=\"{:.2f}\" height=\"{:.2f}\" preserveAspectRatio=\"none\" href=\"data:image/png;base64,{}\"/>\n",
            destRect.x, destRect.y, destRect.w, destRect.h, b64
        ));
        return true;
#else
        return ICanvas::DrawPixels(pixels, destRect, 0.0f, opacity);
#endif
    }

private:
    keel::u32 m_width = 1200u;
    keel::u32 m_height = 800u;
    keel::f32 m_scale = 1.0f;
    keel::Array<keel::u8> m_groupStack{};
    keel::u32 m_nextClipId = 1u;
    keel::String m_defs{};
    keel::String m_body{};
};

#if defined(GUIKIT_PLOT_HAS_TEXT) && GUIKIT_PLOT_HAS_TEXT
TextEngine& GetExportTextEngine() {
    static TextEngine s_engine{};
    static bool s_init = false;
    if (!s_init) {
        s_init = true;
        if (s_engine.IsAvailable()) {
            keel::discard(s_engine.LoadDefaultEmbeddedFonts());
        }
    }
    return s_engine;
}
#endif

/// Compact 5x7 printable ASCII fallback glyph rows (used only when `guikit::text` is absent).
void LookupFallbackGlyph5x7(char ch, keel::u8 outRows[7]) noexcept {
    keel::u8 c = keel::as<keel::u8>(ch);
    if (c >= 'a' && c <= 'z') c = keel::as<keel::u8>(c - ('a' - 'A'));
    for (keel::usize r = 0u; r < 7u; ++r) outRows[r] = 0u;
    switch (c) {
        case '0': outRows[0]=14;outRows[1]=17;outRows[2]=19;outRows[3]=21;outRows[4]=25;outRows[5]=17;outRows[6]=14; break;
        case '1': outRows[0]=4; outRows[1]=12;outRows[2]=4; outRows[3]=4; outRows[4]=4; outRows[5]=4; outRows[6]=14; break;
        case '2': outRows[0]=14;outRows[1]=17;outRows[2]=1; outRows[3]=2; outRows[4]=4; outRows[5]=8; outRows[6]=31; break;
        case '3': outRows[0]=30;outRows[1]=1; outRows[2]=1; outRows[3]=14;outRows[4]=1; outRows[5]=1; outRows[6]=30; break;
        case '4': outRows[0]=2; outRows[1]=6; outRows[2]=10;outRows[3]=18;outRows[4]=31;outRows[5]=2; outRows[6]=2;  break;
        case '5': outRows[0]=31;outRows[1]=16;outRows[2]=30;outRows[3]=1; outRows[4]=1; outRows[5]=17;outRows[6]=14; break;
        case '6': outRows[0]=6; outRows[1]=8; outRows[2]=16;outRows[3]=30;outRows[4]=17;outRows[5]=17;outRows[6]=14; break;
        case '7': outRows[0]=31;outRows[1]=1; outRows[2]=2; outRows[3]=4; outRows[4]=8; outRows[5]=8; outRows[6]=8;  break;
        case '8': outRows[0]=14;outRows[1]=17;outRows[2]=17;outRows[3]=14;outRows[4]=17;outRows[5]=17;outRows[6]=14; break;
        case '9': outRows[0]=14;outRows[1]=17;outRows[2]=17;outRows[3]=15;outRows[4]=1; outRows[5]=2; outRows[6]=12; break;
        case '-': outRows[3]=14; break;
        case '+': outRows[1]=4; outRows[2]=4; outRows[3]=31;outRows[4]=4; outRows[5]=4;  break;
        case '.': outRows[5]=12;outRows[6]=12; break;
        case ':': outRows[2]=12;outRows[5]=12; break;
        case ' ': break;
        default:  outRows[1]=14;outRows[2]=17;outRows[3]=17;outRows[4]=17;outRows[5]=14; break;
    }
}

/// Self-contained offscreen software rasterizer implementing `guikit::ICanvas` for PNG export on any backend.
class SoftwareExportCanvas final : public ICanvas {
public:
    SoftwareExportCanvas(keel::u32 widthPx, keel::u32 heightPx)
        : m_width(widthPx), m_height(heightPx) {
        m_pixels.resize(keel::as<keel::usize>(m_width) * keel::as<keel::usize>(m_height), 0xFFFFFFFFu);
        ResetClip();
    }

    [[nodiscard]] keel::Array<keel::u32> TakePixels() noexcept {
        return keel::move(m_pixels);
    }

    void Begin(keel::u32 width, keel::u32 height, keel::f32 scale = 1.0f) override {
        m_width = width;
        m_height = height;
        m_scale = scale;
        m_pixels.resize(keel::as<keel::usize>(m_width) * keel::as<keel::usize>(m_height), 0xFFFFFFFFu);
        for (keel::usize i = 0u; i < m_pixels.size(); ++i) m_pixels[i] = 0xFFFFFFFFu;
        m_transformStack.clear();
        ResetClip();
    }

    void End() override {}
    [[nodiscard]] keel::f32 GetScale() const noexcept override { return m_scale; }
    [[nodiscard]] Transform2D GetPixelTransform() const noexcept override {
        return Transform2D{m_scale, Vec2{0.0f, 0.0f}}.Then(CurrentTransform());
    }
    void SetScale(keel::f32 scale) override { m_scale = scale; }
    void PushTransform(const Transform2D& transform) override {
        m_transformStack.push_back(CurrentTransform().Then(transform));
    }
    void PopTransform() override {
        if (!m_transformStack.empty()) {
            m_transformStack.pop_back();
        }
    }
    [[nodiscard]] keel::StringRef GetBackendName() const noexcept override { return "GuiKit Software PNG Exporter"; }

    void Clear(Color color, keel::Optional<Rect> rect = keel::kNullOpt) override {
        const Rect r = rect.has_value()
            ? *rect
            : Rect(0.0f, 0.0f, keel::as<keel::f32>(m_width), keel::as<keel::f32>(m_height));
        DrawRect(r, color);
    }

    void PushClip(Rect clipRect) override {
        const Rect xClip = CurrentTransform().Apply(clipRect);
        const Rect prev = m_clipStack.empty() ? FullClip() : m_clipStack.back();
        const keel::f32 x0 = keel::max(prev.x, xClip.x);
        const keel::f32 y0 = keel::max(prev.y, xClip.y);
        const keel::f32 x1 = keel::min(prev.Right(), xClip.Right());
        const keel::f32 y1 = keel::min(prev.Bottom(), xClip.Bottom());
        m_clipStack.push_back(Rect(x0, y0, keel::max(0.0f, x1 - x0), keel::max(0.0f, y1 - y0)));
    }

    void PopClip() override {
        if (!m_clipStack.empty()) {
            m_clipStack.pop_back();
        }
    }

    void DrawRect(Rect rect, Color fill) override {
        rect = CurrentTransform().Apply(rect);
        if (fill.a == 0u || rect.w <= 0.0f || rect.h <= 0.0f) return;
        const Rect clip = CurrentClip();
        const keel::i32 x0 = keel::clamp(keel::floor_i32(keel::max(rect.x, clip.x)), 0, keel::as<keel::i32>(m_width));
        const keel::i32 y0 = keel::clamp(keel::floor_i32(keel::max(rect.y, clip.y)), 0, keel::as<keel::i32>(m_height));
        const keel::i32 x1 = keel::clamp(keel::ceil_i32(keel::min(rect.Right(), clip.Right())), 0, keel::as<keel::i32>(m_width));
        const keel::i32 y1 = keel::clamp(keel::ceil_i32(keel::min(rect.Bottom(), clip.Bottom())), 0, keel::as<keel::i32>(m_height));
        const keel::f32 alpha = keel::as<keel::f32>(fill.a) / 255.0f;
        for (keel::i32 y = y0; y < y1; ++y) {
            for (keel::i32 x = x0; x < x1; ++x) {
                BlendPixel(x, y, fill, alpha);
            }
        }
    }

    void DrawRoundRect(Rect rect, keel::f32 radius, Color fill, Color stroke = Color(0, 0, 0, 0), keel::f32 strokeWidth = 0.0f) override {
        const Transform2D xf = CurrentTransform();
        rect = xf.Apply(rect);
        radius *= xf.scale;
        strokeWidth *= xf.scale;
        const bool doFill = fill.a > 0u;
        const bool doStroke = stroke.a > 0u && strokeWidth > 0.0f;
        if ((!doFill && !doStroke) || rect.w <= 0.0f || rect.h <= 0.0f) return;

        const Rect clip = CurrentClip();
        const keel::f32 pad = doStroke ? (strokeWidth * 0.5f + 1.5f) : 1.5f;
        const keel::i32 x0 = keel::clamp(keel::floor_i32(keel::max(rect.x - pad, clip.x)), 0, keel::as<keel::i32>(m_width));
        const keel::i32 y0 = keel::clamp(keel::floor_i32(keel::max(rect.y - pad, clip.y)), 0, keel::as<keel::i32>(m_height));
        const keel::i32 x1 = keel::clamp(keel::ceil_i32(keel::min(rect.Right() + pad, clip.Right())), 0, keel::as<keel::i32>(m_width));
        const keel::i32 yEnd = keel::clamp(keel::ceil_i32(keel::min(rect.Bottom() + pad, clip.Bottom())), 0, keel::as<keel::i32>(m_height));

        const keel::f32 hx = rect.w * 0.5f;
        const keel::f32 hy = rect.h * 0.5f;
        const keel::f32 cx = rect.x + hx;
        const keel::f32 cy = rect.y + hy;
        const keel::f32 r = keel::clamp(radius, 0.0f, keel::min(hx, hy));
        const keel::f32 halfSw = strokeWidth * 0.5f;
        const keel::f32 fillA = keel::as<keel::f32>(fill.a) / 255.0f;
        const keel::f32 strokeA = keel::as<keel::f32>(stroke.a) / 255.0f;

        for (keel::i32 y = y0; y < yEnd; ++y) {
            const keel::f32 py = keel::as<keel::f32>(y) + 0.5f;
            for (keel::i32 x = x0; x < x1; ++x) {
                const keel::f32 px = keel::as<keel::f32>(x) + 0.5f;
                const keel::f32 qx = keel::abs(px - cx) - (hx - r);
                const keel::f32 qy = keel::abs(py - cy) - (hy - r);
                const keel::f32 ox = keel::max(qx, 0.0f);
                const keel::f32 oy = keel::max(qy, 0.0f);
                const keel::f32 dist = keel::sqrt(ox * ox + oy * oy) + keel::min(keel::max(qx, qy), 0.0f) - r;

                if (doFill) {
                    const keel::f32 cov = keel::clamp(0.5f - dist, 0.0f, 1.0f);
                    if (cov > 0.002f) {
                        BlendPixel(x, y, fill, fillA * cov);
                    }
                }
                if (doStroke) {
                    const keel::f32 cov = keel::clamp(halfSw + 0.5f - keel::abs(dist), 0.0f, 1.0f);
                    if (cov > 0.002f) {
                        BlendPixel(x, y, stroke, strokeA * cov);
                    }
                }
            }
        }
    }

    Vec2 MeasureText(keel::StringRef text, keel::f32 fontSize) override {
        return MeasureTextStyled(text, fontSize, GetDefaultFontStyle());
    }

    Vec2 MeasureTextStyled(keel::StringRef text, keel::f32 fontSize, FontStyle style) override {
#if defined(GUIKIT_PLOT_HAS_TEXT) && GUIKIT_PLOT_HAS_TEXT
        TextEngine& te = GetExportTextEngine();
        if (te.IsAvailable() && te.HasFontForStyle(style)) {
            return te.MeasureText(text, fontSize * m_scale, style, FontHinting::Light);
        }
#endif
        keel::unused(style);
        return Vec2(keel::as<keel::f32>(text.size()) * fontSize * 0.58f, fontSize * 1.25f);
    }

    [[nodiscard]] keel::f32 GetLineHeight(keel::f32 fontSize) override {
        return fontSize * 1.25f;
    }

    void DrawText(keel::StringRef text, Vec2 pos, keel::f32 fontSize, Color color) override {
        DrawTextStyled(text, pos, fontSize, color, GetDefaultFontStyle(), 0.0f);
    }

    void DrawTextStyled(keel::StringRef text, Vec2 pos, keel::f32 fontSize, Color color, FontStyle style, keel::f32 angleDeg = 0.0f) override {
        if (text.empty() || color.a == 0u) return;
        const Transform2D xf = CurrentTransform();
        pos = xf.Apply(pos);
        fontSize *= xf.scale;
        const keel::f32 effScale = m_scale * xf.scale;
        const Rect clip = CurrentClip();
#if defined(GUIKIT_PLOT_HAS_TEXT) && GUIKIT_PLOT_HAS_TEXT
        TextEngine& te = GetExportTextEngine();
        if (te.IsAvailable() && te.HasFontForStyle(style)) {
            TextRenderSettings settings{};
            settings.smoothing = FontSmoothing::Grayscale;
            settings.hinting = FontHinting::Light;
            if (keel::abs(angleDeg) <= 1.0f) {
                keel::discard(te.DrawText(
                    m_pixels.data(), m_width, m_height, m_width,
                    text, pos.x, pos.y, fontSize * m_scale, color, style, clip, settings, effScale
                ));
                return;
            }
            const Vec2 sz = te.MeasureText(text, fontSize * m_scale, style, FontHinting::Light);
            const keel::u32 sw = keel::max<keel::u32>(8u, keel::as<keel::u32>(keel::ceil(sz.x) + 8.0f));
            const keel::u32 sh = keel::max<keel::u32>(8u, keel::as<keel::u32>(keel::ceil(sz.y) + 8.0f));
            keel::Array<keel::u32> tmp;
            tmp.resize(keel::as<keel::usize>(sw) * keel::as<keel::usize>(sh), 0u);
            keel::discard(te.DrawText(
                tmp.data(), sw, sh, sw,
                text, 2.0f, 2.0f, fontSize * m_scale, color, style,
                Rect(0.0f, 0.0f, keel::as<keel::f32>(sw), keel::as<keel::f32>(sh)),
                settings, effScale
            ));
            const keel::f32 rad = angleDeg * 0.01745329251994329577f;
            const keel::f32 cosA = keel::cos(rad);
            const keel::f32 sinA = keel::sin(rad);
            for (keel::u32 sy = 0u; sy < sh; ++sy) {
                for (keel::u32 sx = 0u; sx < sw; ++sx) {
                    const keel::u32 p = tmp[keel::as<keel::usize>(sy) * keel::as<keel::usize>(sw) + keel::as<keel::usize>(sx)];
                    const keel::u8 pa = keel::as<keel::u8>((p >> 24u) & 0xFFu);
                    if (pa == 0u) continue;
                    const keel::f32 lx = keel::as<keel::f32>(sx) - 2.0f;
                    const keel::f32 ly = keel::as<keel::f32>(sy) - 2.0f;
                    const keel::i32 dx = keel::round_i32(pos.x + lx * cosA - ly * sinA);
                    const keel::i32 dy = keel::round_i32(pos.y + lx * sinA + ly * cosA);
                    if (dx < 0 || dy < 0 || dx >= keel::as<keel::i32>(m_width) || dy >= keel::as<keel::i32>(m_height)) continue;
                    if (keel::as<keel::f32>(dx) < clip.x || keel::as<keel::f32>(dx) >= clip.Right() ||
                        keel::as<keel::f32>(dy) < clip.y || keel::as<keel::f32>(dy) >= clip.Bottom()) continue;
                    BlendPremulPixel(dx, dy, p);
                }
            }
            return;
        }
#endif
        keel::unused(style, angleDeg);
        DrawFallbackText(text, pos, fontSize, color, clip);
    }

    void DrawTextBox(keel::StringRef text, Rect bounds, keel::f32 fontSize, Color color, keel::f32 alignX = 0.0f, keel::f32 alignY = 0.5f) override {
        DrawTextBoxStyled(text, bounds, fontSize, color, GetDefaultFontStyle(), alignX, alignY);
    }

    void DrawTextBoxStyled(keel::StringRef text, Rect bounds, keel::f32 fontSize, Color color, FontStyle style, keel::f32 alignX = 0.0f, keel::f32 alignY = 0.5f) override {
        if (text.empty() || color.a == 0u) return;
        const Transform2D xf = CurrentTransform();
        bounds = xf.Apply(bounds);
        fontSize *= xf.scale;
        const keel::f32 effScale = m_scale * xf.scale;
        const Rect clip = CurrentClip();
#if defined(GUIKIT_PLOT_HAS_TEXT) && GUIKIT_PLOT_HAS_TEXT
        TextEngine& te = GetExportTextEngine();
        if (te.IsAvailable() && te.HasFontForStyle(style)) {
            TextRenderSettings settings{};
            settings.smoothing = FontSmoothing::Grayscale;
            settings.hinting = FontHinting::Light;
            keel::discard(te.DrawTextBox(
                m_pixels.data(), m_width, m_height, m_width,
                text, bounds, fontSize * m_scale, color, style, alignX, alignY, clip, settings, effScale
            ));
            return;
        }
#endif
        const Vec2 sz = MeasureTextStyled(text, fontSize, style);
        const Vec2 pos(
            bounds.x + (bounds.w - sz.x) * keel::clamp(alignX, 0.0f, 1.0f),
            bounds.y + (bounds.h - sz.y) * keel::clamp(alignY, 0.0f, 1.0f)
        );
        DrawFallbackText(text, pos, fontSize, color, clip);
    }

    void DrawLine(Vec2 p1, Vec2 p2, Color color, keel::f32 strokeWidth = 1.0f) override {
        const Transform2D xf = CurrentTransform();
        DrawLinePx(xf.Apply(p1), xf.Apply(p2), color, strokeWidth * xf.scale);
    }

    void DrawLinePx(Vec2 p1, Vec2 p2, Color color, keel::f32 strokeWidth) {
        if (color.a == 0u || strokeWidth <= 0.0f) return;
        const Rect clip = CurrentClip();
        const keel::f32 halfSw = keel::max(0.5f, strokeWidth * 0.5f);
        const keel::f32 pad = halfSw + 1.5f;
        const keel::i32 x0 = keel::clamp(keel::floor_i32(keel::max(keel::min(p1.x, p2.x) - pad, clip.x)), 0, keel::as<keel::i32>(m_width));
        const keel::i32 y0 = keel::clamp(keel::floor_i32(keel::max(keel::min(p1.y, p2.y) - pad, clip.y)), 0, keel::as<keel::i32>(m_height));
        const keel::i32 x1 = keel::clamp(keel::ceil_i32(keel::min(keel::max(p1.x, p2.x) + pad, clip.Right())), 0, keel::as<keel::i32>(m_width));
        const keel::i32 y1 = keel::clamp(keel::ceil_i32(keel::min(keel::max(p1.y, p2.y) + pad, clip.Bottom())), 0, keel::as<keel::i32>(m_height));

        const keel::f32 dx = p2.x - p1.x;
        const keel::f32 dy = p2.y - p1.y;
        const keel::f32 lenSq = dx * dx + dy * dy;
        const keel::f32 baseA = keel::as<keel::f32>(color.a) / 255.0f;

        for (keel::i32 y = y0; y < y1; ++y) {
            const keel::f32 py = keel::as<keel::f32>(y) + 0.5f;
            for (keel::i32 x = x0; x < x1; ++x) {
                const keel::f32 px = keel::as<keel::f32>(x) + 0.5f;
                keel::f32 dist = 0.0f;
                if (lenSq < 1e-6f) {
                    const keel::f32 ex = px - p1.x;
                    const keel::f32 ey = py - p1.y;
                    dist = keel::sqrt(ex * ex + ey * ey);
                } else {
                    const keel::f32 t = keel::clamp(((px - p1.x) * dx + (py - p1.y) * dy) / lenSq, 0.0f, 1.0f);
                    const keel::f32 ex = px - (p1.x + dx * t);
                    const keel::f32 ey = py - (p1.y + dy * t);
                    dist = keel::sqrt(ex * ex + ey * ey);
                }
                const keel::f32 cov = keel::clamp(halfSw + 0.5f - dist, 0.0f, 1.0f);
                if (cov > 0.002f) {
                    BlendPixel(x, y, color, baseA * cov);
                }
            }
        }
    }

    void DrawTriangle(Vec2 p1, Vec2 p2, Vec2 p3, Color fill, Color stroke = Color(0, 0, 0, 0), keel::f32 strokeWidth = 0.0f) override {
        const Transform2D xf = CurrentTransform();
        p1 = xf.Apply(p1);
        p2 = xf.Apply(p2);
        p3 = xf.Apply(p3);
        strokeWidth *= xf.scale;
        if (fill.a > 0u) {
            const Rect clip = CurrentClip();
            const keel::f32 minX = keel::min(p1.x, keel::min(p2.x, p3.x));
            const keel::f32 maxX = keel::max(p1.x, keel::max(p2.x, p3.x));
            const keel::f32 minY = keel::min(p1.y, keel::min(p2.y, p3.y));
            const keel::f32 maxY = keel::max(p1.y, keel::max(p2.y, p3.y));
            const keel::i32 x0 = keel::clamp(keel::floor_i32(keel::max(minX, clip.x)), 0, keel::as<keel::i32>(m_width));
            const keel::i32 y0 = keel::clamp(keel::floor_i32(keel::max(minY, clip.y)), 0, keel::as<keel::i32>(m_height));
            const keel::i32 x1 = keel::clamp(keel::ceil_i32(keel::min(maxX, clip.Right())), 0, keel::as<keel::i32>(m_width));
            const keel::i32 y1 = keel::clamp(keel::ceil_i32(keel::min(maxY, clip.Bottom())), 0, keel::as<keel::i32>(m_height));
            const keel::f32 area = (p2.x - p1.x) * (p3.y - p1.y) - (p2.y - p1.y) * (p3.x - p1.x);
            if (keel::abs(area) > 1e-4f) {
                const keel::f32 sgn = (area > 0.0f) ? 1.0f : -1.0f;
                const keel::f32 fillA = keel::as<keel::f32>(fill.a) / 255.0f;
                static constexpr keel::f32 kSub[2] = {0.25f, 0.75f};
                for (keel::i32 y = y0; y < y1; ++y) {
                    for (keel::i32 x = x0; x < x1; ++x) {
                        keel::f32 hits = 0.0f;
                        for (keel::usize sy = 0u; sy < 2u; ++sy) {
                            const keel::f32 py = keel::as<keel::f32>(y) + kSub[sy];
                            for (keel::usize sx = 0u; sx < 2u; ++sx) {
                                const keel::f32 px = keel::as<keel::f32>(x) + kSub[sx];
                                const keel::f32 e1 = ((p2.x - p1.x) * (py - p1.y) - (p2.y - p1.y) * (px - p1.x)) * sgn;
                                const keel::f32 e2 = ((p3.x - p2.x) * (py - p2.y) - (p3.y - p2.y) * (px - p2.x)) * sgn;
                                const keel::f32 e3 = ((p1.x - p3.x) * (py - p3.y) - (p1.y - p3.y) * (px - p3.x)) * sgn;
                                if (e1 >= 0.0f && e2 >= 0.0f && e3 >= 0.0f) hits += 0.25f;
                            }
                        }
                        if (hits > 0.0f) {
                            BlendPixel(x, y, fill, fillA * hits);
                        }
                    }
                }
            }
        }
        if (stroke.a > 0u && strokeWidth > 0.0f) {
            DrawLinePx(p1, p2, stroke, strokeWidth);
            DrawLinePx(p2, p3, stroke, strokeWidth);
            DrawLinePx(p3, p1, stroke, strokeWidth);
        }
    }

    void DrawTriangles(keel::ArrayRef<ColoredVertex2D> vertices) override {
        const keel::usize nTris = vertices.size() / 3u;
        if (nTris == 0u) return;
        const Transform2D xf = CurrentTransform();
        const Rect clip = CurrentClip();
        const keel::f32 maxXBound = clip.Right();
        const keel::f32 maxYBound = clip.Bottom();
        static constexpr keel::f32 kSub[2] = {0.25f, 0.75f};

        for (keel::usize t = 0u; t < nTris; ++t) {
            const ColoredVertex2D v0{xf.Apply(vertices[t * 3u + 0u].pos), vertices[t * 3u + 0u].color};
            const ColoredVertex2D v1{xf.Apply(vertices[t * 3u + 1u].pos), vertices[t * 3u + 1u].color};
            const ColoredVertex2D v2{xf.Apply(vertices[t * 3u + 2u].pos), vertices[t * 3u + 2u].color};
            if (v0.color.a == 0u && v1.color.a == 0u && v2.color.a == 0u) continue;

            const keel::f32 minX = keel::min(v0.pos.x, keel::min(v1.pos.x, v2.pos.x));
            const keel::f32 maxX = keel::max(v0.pos.x, keel::max(v1.pos.x, v2.pos.x));
            const keel::f32 minY = keel::min(v0.pos.y, keel::min(v1.pos.y, v2.pos.y));
            const keel::f32 maxY = keel::max(v0.pos.y, keel::max(v1.pos.y, v2.pos.y));
            const keel::i32 x0 = keel::clamp(keel::floor_i32(keel::max(minX, clip.x)), 0, keel::as<keel::i32>(m_width));
            const keel::i32 y0 = keel::clamp(keel::floor_i32(keel::max(minY, clip.y)), 0, keel::as<keel::i32>(m_height));
            const keel::i32 x1 = keel::clamp(keel::ceil_i32(keel::min(maxX, maxXBound)), 0, keel::as<keel::i32>(m_width));
            const keel::i32 y1 = keel::clamp(keel::ceil_i32(keel::min(maxY, maxYBound)), 0, keel::as<keel::i32>(m_height));
            if (x0 >= x1 || y0 >= y1) continue;

            const keel::f32 area = (v1.pos.x - v0.pos.x) * (v2.pos.y - v0.pos.y) - (v1.pos.y - v0.pos.y) * (v2.pos.x - v0.pos.x);
            if (keel::abs(area) <= 1e-4f) continue;

            // Watertight top-left fill rule for opaque triangles to avoid shared-edge hairline cracks.
            if (v0.color.a == 255u && v1.color.a == 255u && v2.color.a == 255u) {
                ColoredVertex2D a = v0;
                ColoredVertex2D b = v1;
                ColoredVertex2D d = v2;
                keel::f32 posArea = area;
                if (posArea < 0.0f) {
                    keel::swap(b, d);
                    posArea = -posArea;
                }
                const keel::f32 invArea = 1.0f / posArea;
                const keel::f32 dx0 = b.pos.x - a.pos.x;
                const keel::f32 dy0 = b.pos.y - a.pos.y;
                const keel::f32 dx1 = d.pos.x - b.pos.x;
                const keel::f32 dy1 = d.pos.y - b.pos.y;
                const keel::f32 dx2 = a.pos.x - d.pos.x;
                const keel::f32 dy2 = a.pos.y - d.pos.y;
                const bool tl0 = (dy0 == 0.0f && dx0 > 0.0f) || (dy0 < 0.0f);
                const bool tl1 = (dy1 == 0.0f && dx1 > 0.0f) || (dy1 < 0.0f);
                const bool tl2 = (dy2 == 0.0f && dx2 > 0.0f) || (dy2 < 0.0f);

                for (keel::i32 y = y0; y < y1; ++y) {
                    const keel::f32 py = keel::as<keel::f32>(y) + 0.5f;
                    for (keel::i32 x = x0; x < x1; ++x) {
                        const keel::f32 px = keel::as<keel::f32>(x) + 0.5f;
                        const keel::f32 e_ab = dx0 * (py - a.pos.y) - dy0 * (px - a.pos.x);
                        const keel::f32 e_bd = dx1 * (py - b.pos.y) - dy1 * (px - b.pos.x);
                        const keel::f32 e_da = dx2 * (py - d.pos.y) - dy2 * (px - d.pos.x);
                        if (((e_ab > 0.0f) || (e_ab == 0.0f && tl0)) &&
                            ((e_bd > 0.0f) || (e_bd == 0.0f && tl1)) &&
                            ((e_da > 0.0f) || (e_da == 0.0f && tl2))) {
                            const keel::f32 bw0 = keel::clamp(e_bd * invArea, 0.0f, 1.0f);
                            const keel::f32 bw1 = keel::clamp(e_da * invArea, 0.0f, 1.0f);
                            const keel::f32 bw2 = keel::clamp(1.0f - bw0 - bw1, 0.0f, 1.0f);
                            const Color c(
                                keel::as<keel::u8>(keel::clamp<keel::i32>(keel::round_i32(bw0 * a.color.r + bw1 * b.color.r + bw2 * d.color.r), 0, 255)),
                                keel::as<keel::u8>(keel::clamp<keel::i32>(keel::round_i32(bw0 * a.color.g + bw1 * b.color.g + bw2 * d.color.g), 0, 255)),
                                keel::as<keel::u8>(keel::clamp<keel::i32>(keel::round_i32(bw0 * a.color.b + bw1 * b.color.b + bw2 * d.color.b), 0, 255)),
                                255u
                            );
                            BlendPixel(x, y, c, 1.0f);
                        }
                    }
                }
                continue;
            }

            const keel::f32 invArea = 1.0f / area;

            for (keel::i32 y = y0; y < y1; ++y) {
                for (keel::i32 x = x0; x < x1; ++x) {
                    keel::f32 hits = 0.0f;
                    keel::f32 w0Sum = 0.0f, w1Sum = 0.0f, w2Sum = 0.0f;
                    for (keel::usize sy = 0u; sy < 2u; ++sy) {
                        const keel::f32 py = keel::as<keel::f32>(y) + kSub[sy];
                        for (keel::usize sx = 0u; sx < 2u; ++sx) {
                            const keel::f32 px = keel::as<keel::f32>(x) + kSub[sx];
                            const keel::f32 w0 = ((v1.pos.x - px) * (v2.pos.y - py) - (v1.pos.y - py) * (v2.pos.x - px)) * invArea;
                            const keel::f32 w1 = ((v2.pos.x - px) * (v0.pos.y - py) - (v2.pos.y - py) * (v0.pos.x - px)) * invArea;
                            const keel::f32 w2 = 1.0f - w0 - w1;
                            if (w0 >= -1e-4f && w1 >= -1e-4f && w2 >= -1e-4f) {
                                hits += 0.25f;
                                w0Sum += w0;
                                w1Sum += w1;
                                w2Sum += w2;
                            }
                        }
                    }
                    if (hits > 0.0f) {
                        const keel::f32 invH = 0.25f / hits;
                        const keel::f32 bw0 = keel::clamp(w0Sum * invH, 0.0f, 1.0f);
                        const keel::f32 bw1 = keel::clamp(w1Sum * invH, 0.0f, 1.0f);
                        const keel::f32 bw2 = keel::clamp(w2Sum * invH, 0.0f, 1.0f);
                        const Color c(
                            keel::as<keel::u8>(keel::clamp<keel::i32>(keel::round_i32(bw0 * v0.color.r + bw1 * v1.color.r + bw2 * v2.color.r), 0, 255)),
                            keel::as<keel::u8>(keel::clamp<keel::i32>(keel::round_i32(bw0 * v0.color.g + bw1 * v1.color.g + bw2 * v2.color.g), 0, 255)),
                            keel::as<keel::u8>(keel::clamp<keel::i32>(keel::round_i32(bw0 * v0.color.b + bw1 * v1.color.b + bw2 * v2.color.b), 0, 255)),
                            keel::as<keel::u8>(keel::clamp<keel::i32>(keel::round_i32(bw0 * v0.color.a + bw1 * v1.color.a + bw2 * v2.color.a), 0, 255))
                        );
                        BlendPixel(x, y, c, (keel::as<keel::f32>(c.a) / 255.0f) * hits);
                    }
                }
            }
        }
    }

    void DrawScene3D(const Scene3DPassDesc& scene) override {
        if (scene.viewportRect.w <= 0.0f || scene.viewportRect.h <= 0.0f) return;
        if (scene.opaqueVertices.empty() && scene.lines.empty() && scene.translucentTris.empty()) return;

        const Transform2D xf = CurrentTransform();
        const Rect vpRect = xf.Apply(scene.viewportRect);
        const Rect clip = CurrentClip();
        const keel::i32 vx0 = keel::clamp(keel::floor_i32(keel::max(vpRect.x, clip.x)), 0, keel::as<keel::i32>(m_width));
        const keel::i32 vy0 = keel::clamp(keel::floor_i32(keel::max(vpRect.y, clip.y)), 0, keel::as<keel::i32>(m_height));
        const keel::i32 vx1 = keel::clamp(keel::ceil_i32(keel::min(vpRect.Right(), clip.Right())), 0, keel::as<keel::i32>(m_width));
        const keel::i32 vy1 = keel::clamp(keel::ceil_i32(keel::min(vpRect.Bottom(), clip.Bottom())), 0, keel::as<keel::i32>(m_height));
        if (vx0 >= vx1 || vy0 >= vy1) return;

        const keel::i32 pw = vx1 - vx0;
        const keel::i32 ph = vy1 - vy0;
        const keel::i32 ssW = pw * 2;
        const keel::i32 ssH = ph * 2;
        const keel::usize ssCount = keel::as<keel::usize>(ssW) * keel::as<keel::usize>(ssH);

        keel::Array<keel::f32> zbuf;
        zbuf.resize(ssCount, -1.0e9f);
        keel::Array<keel::f32> cbuf;
        cbuf.resize(ssCount * 3u, 255.0f);

        // Initialize 2x2 supersample buffer from existing destination pixels.
        for (keel::i32 y = 0; y < ph; ++y) {
            const keel::u32* srcRow = m_pixels.data() + keel::as<keel::usize>(vy0 + y) * keel::as<keel::usize>(m_width) + keel::as<keel::usize>(vx0);
            for (keel::i32 x = 0; x < pw; ++x) {
                const keel::u32 px = srcRow[x];
                const keel::f32 r = keel::as<keel::f32>(px & 0xFFu);
                const keel::f32 g = keel::as<keel::f32>((px >> 8u) & 0xFFu);
                const keel::f32 b = keel::as<keel::f32>((px >> 16u) & 0xFFu);
                for (keel::i32 sy = 0; sy < 2; ++sy) {
                    const keel::usize rowBase = (keel::as<keel::usize>(y * 2 + sy) * keel::as<keel::usize>(ssW) + keel::as<keel::usize>(x * 2)) * 3u;
                    cbuf[rowBase + 0u] = r; cbuf[rowBase + 1u] = g; cbuf[rowBase + 2u] = b;
                    cbuf[rowBase + 3u] = r; cbuf[rowBase + 4u] = g; cbuf[rowBase + 5u] = b;
                }
            }
        }

        auto rasterTri3D = [&](const Vertex3D& v0, const Vertex3D& v1, const Vertex3D& v2, bool writeDepth, keel::f32 depthBias) noexcept {
            if (v0.color.a == 0u && v1.color.a == 0u && v2.color.a == 0u) return;
            const Vec2 p0 = xf.Apply(v0.pos);
            const Vec2 p1 = xf.Apply(v1.pos);
            const Vec2 p2 = xf.Apply(v2.pos);
            const keel::f32 x0s = (p0.x - keel::as<keel::f32>(vx0)) * 2.0f;
            const keel::f32 y0s = (p0.y - keel::as<keel::f32>(vy0)) * 2.0f;
            const keel::f32 x1s = (p1.x - keel::as<keel::f32>(vx0)) * 2.0f;
            const keel::f32 y1s = (p1.y - keel::as<keel::f32>(vy0)) * 2.0f;
            const keel::f32 x2s = (p2.x - keel::as<keel::f32>(vx0)) * 2.0f;
            const keel::f32 y2s = (p2.y - keel::as<keel::f32>(vy0)) * 2.0f;

            const keel::f32 area = (x1s - x0s) * (y2s - y0s) - (y1s - y0s) * (x2s - x0s);
            if (keel::abs(area) <= 1e-4f) return;
            const keel::f32 invArea = 1.0f / area;

            const keel::i32 minX = keel::clamp(keel::floor_i32(keel::min(x0s, keel::min(x1s, x2s))), 0, ssW);
            const keel::i32 maxX = keel::clamp(keel::ceil_i32(keel::max(x0s, keel::max(x1s, x2s))), 0, ssW);
            const keel::i32 minY = keel::clamp(keel::floor_i32(keel::min(y0s, keel::min(y1s, y2s))), 0, ssH);
            const keel::i32 maxY = keel::clamp(keel::ceil_i32(keel::max(y0s, keel::max(y1s, y2s))), 0, ssH);
            if (minX >= maxX || minY >= maxY) return;

            for (keel::i32 sy = minY; sy < maxY; ++sy) {
                const keel::f32 py = keel::as<keel::f32>(sy) + 0.5f;
                const keel::usize rowIdx = keel::as<keel::usize>(sy) * keel::as<keel::usize>(ssW);
                for (keel::i32 sx = minX; sx < maxX; ++sx) {
                    const keel::f32 px = keel::as<keel::f32>(sx) + 0.5f;
                    const keel::f32 w0 = ((x1s - px) * (y2s - py) - (y1s - py) * (x2s - px)) * invArea;
                    const keel::f32 w1 = ((x2s - px) * (y0s - py) - (y2s - py) * (x0s - px)) * invArea;
                    const keel::f32 w2 = 1.0f - w0 - w1;
                    if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;

                    const keel::f32 d = w0 * v0.depth + w1 * v1.depth + w2 * v2.depth;
                    const keel::usize idx = rowIdx + keel::as<keel::usize>(sx);
                    if (d < zbuf[idx] - depthBias) continue;

                    const keel::f32 a = (w0 * v0.color.a + w1 * v1.color.a + w2 * v2.color.a) * (1.0f / 255.0f);
                    if (a <= 0.002f) continue;
                    const keel::f32 r = w0 * v0.color.r + w1 * v1.color.r + w2 * v2.color.r;
                    const keel::f32 g = w0 * v0.color.g + w1 * v1.color.g + w2 * v2.color.g;
                    const keel::f32 b = w0 * v0.color.b + w1 * v1.color.b + w2 * v2.color.b;
                    const keel::usize ci = idx * 3u;
                    if (writeDepth && a >= 0.99f) {
                        zbuf[idx] = d;
                        cbuf[ci + 0u] = r;
                        cbuf[ci + 1u] = g;
                        cbuf[ci + 2u] = b;
                    } else {
                        const keel::f32 inv = 1.0f - a;
                        if (writeDepth) zbuf[idx] = d;
                        cbuf[ci + 0u] = r * a + cbuf[ci + 0u] * inv;
                        cbuf[ci + 1u] = g * a + cbuf[ci + 1u] * inv;
                        cbuf[ci + 2u] = b * a + cbuf[ci + 2u] * inv;
                    }
                }
            }
        };

        // 1. Opaque depth-tested Gouraud triangles
        const keel::usize nOpaque = scene.opaqueIndices.empty()
            ? (scene.opaqueVertices.size() / 3u)
            : (scene.opaqueIndices.size() / 3u);
        for (keel::usize t = 0u; t < nOpaque; ++t) {
            const keel::u32 i0 = scene.opaqueIndices.empty() ? keel::as<keel::u32>(t * 3u + 0u) : scene.opaqueIndices[t * 3u + 0u];
            const keel::u32 i1 = scene.opaqueIndices.empty() ? keel::as<keel::u32>(t * 3u + 1u) : scene.opaqueIndices[t * 3u + 1u];
            const keel::u32 i2 = scene.opaqueIndices.empty() ? keel::as<keel::u32>(t * 3u + 2u) : scene.opaqueIndices[t * 3u + 2u];
            if (i0 >= scene.opaqueVertices.size() || i1 >= scene.opaqueVertices.size() || i2 >= scene.opaqueVertices.size()) continue;
            rasterTri3D(scene.opaqueVertices[i0], scene.opaqueVertices[i1], scene.opaqueVertices[i2], true, 1e-6f);
        }

        // 2. Depth-tested anti-aliased 3D lines (no depth write)
        for (keel::usize li = 0u; li < scene.lines.size(); ++li) {
            const Line3D& ln = scene.lines[li];
            if (ln.color.a == 0u || ln.width <= 0.0f) continue;
            const Vec2 lp0 = xf.Apply(ln.p0);
            const Vec2 lp1 = xf.Apply(ln.p1);
            const keel::f32 p0x = (lp0.x - keel::as<keel::f32>(vx0)) * 2.0f;
            const keel::f32 p0y = (lp0.y - keel::as<keel::f32>(vy0)) * 2.0f;
            const keel::f32 p1x = (lp1.x - keel::as<keel::f32>(vx0)) * 2.0f;
            const keel::f32 p1y = (lp1.y - keel::as<keel::f32>(vy0)) * 2.0f;
            const keel::f32 halfSw = keel::max(0.5f, ln.width * xf.scale); // in 2x supersample pixels, width dp == 2*width ss px, half == width ss px
            const keel::f32 pad = halfSw + 1.0f;
            const keel::i32 minX = keel::clamp(keel::floor_i32(keel::min(p0x, p1x) - pad), 0, ssW);
            const keel::i32 maxX = keel::clamp(keel::ceil_i32(keel::max(p0x, p1x) + pad), 0, ssW);
            const keel::i32 minY = keel::clamp(keel::floor_i32(keel::min(p0y, p1y) - pad), 0, ssH);
            const keel::i32 maxY = keel::clamp(keel::ceil_i32(keel::max(p0y, p1y) + pad), 0, ssH);
            if (minX >= maxX || minY >= maxY) continue;

            const keel::f32 dx = p1x - p0x;
            const keel::f32 dy = p1y - p0y;
            const keel::f32 lenSq = dx * dx + dy * dy;
            const keel::f32 baseA = keel::as<keel::f32>(ln.color.a) / 255.0f;
            const keel::f32 lr = keel::as<keel::f32>(ln.color.r);
            const keel::f32 lg = keel::as<keel::f32>(ln.color.g);
            const keel::f32 lb = keel::as<keel::f32>(ln.color.b);

            for (keel::i32 sy = minY; sy < maxY; ++sy) {
                const keel::f32 py = keel::as<keel::f32>(sy) + 0.5f;
                const keel::usize rowIdx = keel::as<keel::usize>(sy) * keel::as<keel::usize>(ssW);
                for (keel::i32 sx = minX; sx < maxX; ++sx) {
                    const keel::f32 px = keel::as<keel::f32>(sx) + 0.5f;
                    const keel::f32 t = (lenSq < 1e-6f)
                        ? 0.0f
                        : keel::clamp(((px - p0x) * dx + (py - p0y) * dy) / lenSq, 0.0f, 1.0f);
                    const keel::f32 ex = px - (p0x + dx * t);
                    const keel::f32 ey = py - (p0y + dy * t);
                    const keel::f32 dist = keel::sqrt(ex * ex + ey * ey);
                    const keel::f32 cov = keel::clamp(halfSw + 0.5f - dist, 0.0f, 1.0f);
                    if (cov <= 0.002f) continue;

                    const keel::f32 d = ln.depth0 + (ln.depth1 - ln.depth0) * t;
                    const keel::usize idx = rowIdx + keel::as<keel::usize>(sx);
                    if (d < zbuf[idx] - 6e-4f) continue;

                    const keel::f32 a = baseA * cov;
                    const keel::f32 inv = 1.0f - a;
                    const keel::usize ci = idx * 3u;
                    cbuf[ci + 0u] = lr * a + cbuf[ci + 0u] * inv;
                    cbuf[ci + 1u] = lg * a + cbuf[ci + 1u] * inv;
                    cbuf[ci + 2u] = lb * a + cbuf[ci + 2u] * inv;
                }
            }
        }

        // 3. Pre-sorted translucent triangles (no depth write)
        const keel::usize nTrans = scene.translucentTris.size() / 3u;
        for (keel::usize t = 0u; t < nTrans; ++t) {
            rasterTri3D(scene.translucentTris[t * 3u + 0u], scene.translucentTris[t * 3u + 1u], scene.translucentTris[t * 3u + 2u], false, 1e-5f);
        }

        // 4. Box-filter 2x2 resolve back to m_pixels
        for (keel::i32 y = 0; y < ph; ++y) {
            keel::u32* dstRow = m_pixels.data() + keel::as<keel::usize>(vy0 + y) * keel::as<keel::usize>(m_width) + keel::as<keel::usize>(vx0);
            const keel::usize r0 = keel::as<keel::usize>(y * 2) * keel::as<keel::usize>(ssW);
            const keel::usize r1 = r0 + keel::as<keel::usize>(ssW);
            for (keel::i32 x = 0; x < pw; ++x) {
                const keel::usize x2 = keel::as<keel::usize>(x * 2);
                const keel::usize i00 = (r0 + x2) * 3u;
                const keel::usize i01 = (r0 + x2 + 1u) * 3u;
                const keel::usize i10 = (r1 + x2) * 3u;
                const keel::usize i11 = (r1 + x2 + 1u) * 3u;
                const keel::u32 r = keel::clamp<keel::u32>(keel::as<keel::u32>(keel::round_i32(0.25f * (cbuf[i00 + 0u] + cbuf[i01 + 0u] + cbuf[i10 + 0u] + cbuf[i11 + 0u]))), 0u, 255u);
                const keel::u32 g = keel::clamp<keel::u32>(keel::as<keel::u32>(keel::round_i32(0.25f * (cbuf[i00 + 1u] + cbuf[i01 + 1u] + cbuf[i10 + 1u] + cbuf[i11 + 1u]))), 0u, 255u);
                const keel::u32 b = keel::clamp<keel::u32>(keel::as<keel::u32>(keel::round_i32(0.25f * (cbuf[i00 + 2u] + cbuf[i01 + 2u] + cbuf[i10 + 2u] + cbuf[i11 + 2u]))), 0u, 255u);
                dstRow[x] = 0xFF000000u | (b << 16u) | (g << 8u) | r;
            }
        }
    }

    void DrawPath(const VectorPath& path, const PathPaint& paint) override {
        if (path.Empty()) return;
        const bool doFill = paint.renderFill && paint.fillColor.a > 0u;
        const bool doStroke = paint.renderStroke && paint.strokeColor.a > 0u && paint.strokeWidthPx > 0.0f;
        if (!doFill && !doStroke) return;
        const Transform2D xf = CurrentTransform();

        struct PolyContour {
            keel::Array<Vec2> pts{};
            bool closed = false;
        };
        keel::Array<PolyContour> contours;
        keel::usize ptIdx = 0u;
        for (keel::usize i = 0u; i < path.verbs.size(); ++i) {
            switch (path.verbs[i]) {
                case PathVerb::MoveTo:
                    if (ptIdx < path.points.size()) {
                        PolyContour c;
                        c.pts.push_back(xf.Apply(path.points[ptIdx++]));
                        contours.push_back(keel::move(c));
                    }
                    break;
                case PathVerb::LineTo:
                    if (ptIdx < path.points.size() && !contours.empty()) {
                        contours.back().pts.push_back(xf.Apply(path.points[ptIdx++]));
                    }
                    break;
                case PathVerb::CubicTo:
                    if (ptIdx + 2u < path.points.size() && !contours.empty()) {
                        const Vec2 p0 = contours.back().pts.back();
                        const Vec2 c1 = xf.Apply(path.points[ptIdx]);
                        const Vec2 c2 = xf.Apply(path.points[ptIdx + 1u]);
                        const Vec2 p3 = xf.Apply(path.points[ptIdx + 2u]);
                        ptIdx += 3u;
                        for (keel::usize step = 1u; step <= 8u; ++step) {
                            const keel::f32 t = keel::as<keel::f32>(step) / 8.0f;
                            const keel::f32 u = 1.0f - t;
                            const keel::f32 x = u*u*u*p0.x + 3.0f*u*u*t*c1.x + 3.0f*u*t*t*c2.x + t*t*t*p3.x;
                            const keel::f32 y = u*u*u*p0.y + 3.0f*u*u*t*c1.y + 3.0f*u*t*t*c2.y + t*t*t*p3.y;
                            contours.back().pts.push_back(Vec2(x, y));
                        }
                    }
                    break;
                case PathVerb::Close:
                    if (!contours.empty()) {
                        contours.back().closed = true;
                    }
                    break;
            }
        }

        if (doFill) {
            const Rect clip = CurrentClip();
            keel::f32 minY = clip.Bottom();
            keel::f32 maxY = clip.y;
            for (keel::usize ci = 0u; ci < contours.size(); ++ci) {
                for (keel::usize pi = 0u; pi < contours[ci].pts.size(); ++pi) {
                    const keel::f32 py = contours[ci].pts[pi].y;
                    if (py < minY) minY = py;
                    if (py > maxY) maxY = py;
                }
            }
            const keel::i32 y0 = keel::clamp(keel::floor_i32(keel::max(minY, clip.y)), 0, keel::as<keel::i32>(m_height));
            const keel::i32 y1 = keel::clamp(keel::ceil_i32(keel::min(maxY, clip.Bottom())), 0, keel::as<keel::i32>(m_height));
            const keel::f32 fillA = keel::as<keel::f32>(paint.fillColor.a) / 255.0f;
            keel::Array<keel::f32> xs;
            for (keel::i32 y = y0; y < y1; ++y) {
                const keel::f32 scanY = keel::as<keel::f32>(y) + 0.5f;
                xs.clear();
                for (keel::usize ci = 0u; ci < contours.size(); ++ci) {
                    const auto& pts = contours[ci].pts;
                    const keel::usize n = pts.size();
                    if (n < 2u) continue;
                    for (keel::usize pi = 0u; pi < n; ++pi) {
                        const Vec2 a = pts[pi];
                        const Vec2 b = pts[(pi + 1u) % n];
                        if ((a.y <= scanY && b.y > scanY) || (b.y <= scanY && a.y > scanY)) {
                            const keel::f32 t = (scanY - a.y) / (b.y - a.y);
                            xs.push_back(a.x + t * (b.x - a.x));
                        }
                    }
                }
                if (xs.size() >= 2u) {
                    keel::sort(xs.data(), xs.size());
                    for (keel::usize k = 0u; k + 1u < xs.size(); k += 2u) {
                        const keel::i32 sx0 = keel::clamp(keel::floor_i32(keel::max(xs[k], clip.x)), 0, keel::as<keel::i32>(m_width));
                        const keel::i32 sx1 = keel::clamp(keel::ceil_i32(keel::min(xs[k + 1u], clip.Right())), 0, keel::as<keel::i32>(m_width));
                        for (keel::i32 x = sx0; x < sx1; ++x) {
                            BlendPixel(x, y, paint.fillColor, fillA);
                        }
                    }
                }
            }
        }

        if (doStroke) {
            const keel::f32 strokeW = paint.strokeWidthPx * xf.scale;
            const keel::f32 dashOn = paint.dashOnPx * xf.scale;
            const keel::f32 dashOff = paint.dashOffPx * xf.scale;
            for (keel::usize ci = 0u; ci < contours.size(); ++ci) {
                const auto& pts = contours[ci].pts;
                const keel::usize n = pts.size();
                if (n < 2u) continue;
                const keel::usize segs = contours[ci].closed ? n : (n - 1u);
                if (!paint.dashed || dashOn <= 0.1f || dashOff <= 0.1f) {
                    for (keel::usize pi = 0u; pi < segs; ++pi) {
                        DrawLinePx(pts[pi], pts[(pi + 1u) % n], paint.strokeColor, strokeW);
                    }
                } else {
                    const keel::f32 period = dashOn + dashOff;
                    keel::f32 phase = 0.0f;
                    for (keel::usize pi = 0u; pi < segs; ++pi) {
                        const Vec2 a = pts[pi];
                        const Vec2 b = pts[(pi + 1u) % n];
                        const keel::f32 dx = b.x - a.x;
                        const keel::f32 dy = b.y - a.y;
                        const keel::f32 segLen = keel::sqrt(dx * dx + dy * dy);
                        if (segLen < 1e-4f) continue;
                        keel::f32 d = 0.0f;
                        while (d < segLen) {
                            const keel::f32 mod = keel::fmod(phase, period);
                            const bool inDash = (mod < dashOn);
                            const keel::f32 rem = inDash ? (dashOn - mod) : (period - mod);
                            const keel::f32 step = keel::min(rem, segLen - d);
                            if (inDash && step > 0.05f) {
                                const keel::f32 t0 = d / segLen;
                                const keel::f32 t1 = (d + step) / segLen;
                                DrawLinePx(
                                    Vec2(a.x + dx * t0, a.y + dy * t0),
                                    Vec2(a.x + dx * t1, a.y + dy * t1),
                                    paint.strokeColor, strokeW
                                );
                            }
                            d += step;
                            phase += step;
                        }
                    }
                }
            }
        }
    }

    bool DrawPixels(PixelRef pixels, Rect destRect, keel::f32 /*cornerRadius*/ = 0.0f, keel::u8 opacity = 255) override {
        destRect = CurrentTransform().Apply(destRect);
        if (pixels.Empty() || opacity == 0u || destRect.w <= 0.0f || destRect.h <= 0.0f) return false;
        const Rect clip = CurrentClip();
        const keel::u32 srcW = pixels.Width();
        const keel::u32 srcH = pixels.Height();
        const keel::i32 x0 = keel::clamp(keel::floor_i32(keel::max(destRect.x, clip.x)), 0, keel::as<keel::i32>(m_width));
        const keel::i32 y0 = keel::clamp(keel::floor_i32(keel::max(destRect.y, clip.y)), 0, keel::as<keel::i32>(m_height));
        const keel::i32 x1 = keel::clamp(keel::ceil_i32(keel::min(destRect.Right(), clip.Right())), 0, keel::as<keel::i32>(m_width));
        const keel::i32 y1 = keel::clamp(keel::ceil_i32(keel::min(destRect.Bottom(), clip.Bottom())), 0, keel::as<keel::i32>(m_height));
        const keel::f32 op = keel::as<keel::f32>(opacity) / 255.0f;

        for (keel::i32 y = y0; y < y1; ++y) {
            const keel::f32 v = ((keel::as<keel::f32>(y) + 0.5f) - destRect.y) / destRect.h;
            const keel::u32 sy = keel::clamp<keel::u32>(keel::as<keel::u32>(keel::clamp(v, 0.0f, 0.9999f) * keel::as<keel::f32>(srcH)), 0u, srcH - 1u);
            const auto row = pixels.Row(sy);
            for (keel::i32 x = x0; x < x1; ++x) {
                const keel::f32 u = ((keel::as<keel::f32>(x) + 0.5f) - destRect.x) / destRect.w;
                const keel::u32 sx = keel::clamp<keel::u32>(keel::as<keel::u32>(keel::clamp(u, 0.0f, 0.9999f) * keel::as<keel::f32>(srcW)), 0u, srcW - 1u);
                const keel::u32 px = row[sx];
                const Color c(
                    keel::as<keel::u8>(px & 0xFFu),
                    keel::as<keel::u8>((px >> 8u) & 0xFFu),
                    keel::as<keel::u8>((px >> 16u) & 0xFFu),
                    keel::as<keel::u8>((px >> 24u) & 0xFFu)
                );
                if (c.a > 0u) {
                    BlendPixel(x, y, c, (keel::as<keel::f32>(c.a) / 255.0f) * op);
                }
            }
        }
        return true;
    }

private:
    [[nodiscard]] Transform2D CurrentTransform() const noexcept {
        return m_transformStack.empty() ? Transform2D{} : m_transformStack.back();
    }
    [[nodiscard]] Rect FullClip() const noexcept {
        return Rect(0.0f, 0.0f, keel::as<keel::f32>(m_width), keel::as<keel::f32>(m_height));
    }
    void ResetClip() {
        m_clipStack.clear();
        m_clipStack.push_back(FullClip());
    }
    [[nodiscard]] Rect CurrentClip() const noexcept {
        return m_clipStack.empty() ? FullClip() : m_clipStack.back();
    }

    void BlendPixel(keel::i32 x, keel::i32 y, Color src, keel::f32 alpha) noexcept {
        if (alpha <= 0.001f) return;
        const keel::usize idx = keel::as<keel::usize>(y) * keel::as<keel::usize>(m_width) + keel::as<keel::usize>(x);
        if (alpha >= 0.999f) {
            m_pixels[idx] = 0xFF000000u |
                            (keel::as<keel::u32>(src.b) << 16u) |
                            (keel::as<keel::u32>(src.g) << 8u) |
                            keel::as<keel::u32>(src.r);
            return;
        }
        const keel::u32 dst = m_pixels[idx];
        const keel::f32 inv = 1.0f - alpha;
        const keel::u32 dr = dst & 0xFFu;
        const keel::u32 dg = (dst >> 8u) & 0xFFu;
        const keel::u32 db = (dst >> 16u) & 0xFFu;
        const keel::u32 r = keel::clamp<keel::u32>(keel::as<keel::u32>(keel::round(keel::as<keel::f32>(src.r) * alpha + keel::as<keel::f32>(dr) * inv)), 0u, 255u);
        const keel::u32 g = keel::clamp<keel::u32>(keel::as<keel::u32>(keel::round(keel::as<keel::f32>(src.g) * alpha + keel::as<keel::f32>(dg) * inv)), 0u, 255u);
        const keel::u32 b = keel::clamp<keel::u32>(keel::as<keel::u32>(keel::round(keel::as<keel::f32>(src.b) * alpha + keel::as<keel::f32>(db) * inv)), 0u, 255u);
        m_pixels[idx] = 0xFF000000u | (b << 16u) | (g << 8u) | r;
    }

    void BlendPremulPixel(keel::i32 x, keel::i32 y, keel::u32 srcPremul) noexcept {
        const keel::u32 sa = (srcPremul >> 24u) & 0xFFu;
        if (sa == 0u) return;
        const keel::usize idx = keel::as<keel::usize>(y) * keel::as<keel::usize>(m_width) + keel::as<keel::usize>(x);
        const keel::u32 sr = srcPremul & 0xFFu;
        const keel::u32 sg = (srcPremul >> 8u) & 0xFFu;
        const keel::u32 sb = (srcPremul >> 16u) & 0xFFu;
        if (sa >= 255u) {
            m_pixels[idx] = 0xFF000000u | (sb << 16u) | (sg << 8u) | sr;
            return;
        }
        const keel::u32 dst = m_pixels[idx];
        const keel::u32 inv = 255u - sa;
        const keel::u32 r = keel::min<keel::u32>(255u, sr + (((dst & 0xFFu) * inv + 127u) / 255u));
        const keel::u32 g = keel::min<keel::u32>(255u, sg + ((((dst >> 8u) & 0xFFu) * inv + 127u) / 255u));
        const keel::u32 b = keel::min<keel::u32>(255u, sb + ((((dst >> 16u) & 0xFFu) * inv + 127u) / 255u));
        m_pixels[idx] = 0xFF000000u | (b << 16u) | (g << 8u) | r;
    }

    void DrawFallbackText(keel::StringRef text, Vec2 pos, keel::f32 fontSize, Color color, Rect clip) noexcept {
        const keel::i32 scale = keel::max(1, keel::round_i32(fontSize / 7.5f));
        const keel::f32 baseA = keel::as<keel::f32>(color.a) / 255.0f;
        keel::i32 penX = keel::round_i32(pos.x);
        const keel::i32 penY = keel::round_i32(pos.y);
        for (keel::usize i = 0u; i < text.size(); ++i) {
            keel::u8 rows[7]{};
            LookupFallbackGlyph5x7(text[i], rows);
            for (keel::i32 r = 0; r < 7; ++r) {
                for (keel::i32 c = 0; c < 5; ++c) {
                    if ((rows[r] & (1u << (4 - c))) == 0u) continue;
                    for (keel::i32 sy = 0; sy < scale; ++sy) {
                        for (keel::i32 sx = 0; sx < scale; ++sx) {
                            const keel::i32 px = penX + c * scale + sx;
                            const keel::i32 py = penY + r * scale + sy;
                            if (px >= 0 && py >= 0 && px < keel::as<keel::i32>(m_width) && py < keel::as<keel::i32>(m_height) &&
                                keel::as<keel::f32>(px) >= clip.x && keel::as<keel::f32>(px) < clip.Right() &&
                                keel::as<keel::f32>(py) >= clip.y && keel::as<keel::f32>(py) < clip.Bottom()) {
                                BlendPixel(px, py, color, baseA);
                            }
                        }
                    }
                }
            }
            penX += 6 * scale;
        }
    }

    keel::u32 m_width = 1200u;
    keel::u32 m_height = 800u;
    keel::f32 m_scale = 1.0f;
    keel::Array<Transform2D> m_transformStack{};
    keel::Array<Rect> m_clipStack{};
    keel::Array<keel::u32> m_pixels{};
};

void PaintExportScene(
    ICanvas& canvas,
    keel::u32 widthPx,
    keel::u32 heightPx,
    const FigureSceneView& rawScene,
    keel::ArrayRef<AxesInteractiveState> states,
    keel::i32 focusedAxesId,
    ExportBackgroundMode bgMode
) {
    FigureSceneView effRaw = rawScene;
    if (effRaw.isUiFigure || !effRaw.uiNodes.empty()) {
        const Rect bounds(0.0f, 0.0f, keel::as<keel::f32>(widthPx), keel::as<keel::f32>(heightPx));
        UiFigurePresenter::PaintOffscreen(canvas, bounds, effRaw, true);
        return;
    }
    if (bgMode == ExportBackgroundMode::PaperWhite) {
        effRaw.bgColor = Color(255u, 255u, 255u, 255u);
        effRaw.canvasTheme = FigureCanvasTheme::PaperLight;
    } else {
        effRaw.bgColor = ResolveEffectiveFigureBg(effRaw, effRaw.bgColor.IsDarkSurface());
    }
    keel::Arena arena(512u * 1024u);
    const FigureSceneView scene = SceneFinalizer::FinalizeFigure(effRaw, arena, widthPx, true, states);
    const Rect bounds(0.0f, 0.0f, keel::as<keel::f32>(widthPx), keel::as<keel::f32>(heightPx));
    Rect superRect{};
    keel::Array<ResolvedAxesBox> boxes;
    AxesLayout::ComputeFigureLayout(scene, states, bounds, &canvas, superRect, boxes, focusedAxesId);
    FigurePainter::PaintBaseScene(canvas, bounds, scene, states, boxes.as_ref(), superRect, -1, Color(0u, 122u, 204u, 220u));
}

} // namespace

keel::String FigureExporter::RenderSvg(
    const FigureSceneView& rawScene,
    keel::u32 widthPx,
    keel::u32 heightPx,
    keel::ArrayRef<AxesInteractiveState> states,
    keel::i32 focusedAxesId,
    ExportBackgroundMode bgMode
) {
    const keel::u32 w = keel::max<keel::u32>(32u, widthPx);
    const keel::u32 h = keel::max<keel::u32>(32u, heightPx);
    SvgCanvas svg(w, h);
    svg.Begin(w, h, 1.0f);
    PaintExportScene(svg, w, h, rawScene, states, focusedAxesId, bgMode);
    svg.End();
    return svg.Finish();
}

bool FigureExporter::SaveSvgToFile(
    const FigureSceneView& rawScene,
    keel::StringRef filePath,
    keel::u32 widthPx,
    keel::u32 heightPx,
    keel::ArrayRef<AxesInteractiveState> states,
    keel::i32 focusedAxesId,
    ExportBackgroundMode bgMode
) {
    if (filePath.empty()) return false;
    const keel::String svg = RenderSvg(rawScene, widthPx, heightPx, states, focusedAxesId, bgMode);
    const keel::ByteRef bytes(reinterpret_cast<const keel::u8*>(svg.data()), svg.size());
    return !keel::fs_write_file(filePath, bytes).is_err();
}

bool FigureExporter::RenderPngPixels(
    const FigureSceneView& rawScene,
    keel::u32 widthPx,
    keel::u32 heightPx,
    keel::Array<keel::u32>& outAbgrPixels,
    keel::ArrayRef<AxesInteractiveState> states,
    keel::i32 focusedAxesId,
    ExportBackgroundMode bgMode
) {
    const keel::u32 w = keel::max<keel::u32>(32u, widthPx);
    const keel::u32 h = keel::max<keel::u32>(32u, heightPx);
    outAbgrPixels.resize(keel::as<keel::usize>(w) * keel::as<keel::usize>(h), 0xFFFFFFFFu);

    if (auto vec = CreateOffscreenVectorCanvas()) {
        if (ICpuSurfaceCanvas* cpu = vec->QueryCpuSurface()) {
            cpu->SetTarget(outAbgrPixels.data(), w, h, w);
            vec->Begin(w, h, 1.0f);
            PaintExportScene(*vec, w, h, rawScene, states, focusedAxesId, bgMode);
            vec->End();
            return true;
        }
    }

    SoftwareExportCanvas sw(w, h);
    sw.Begin(w, h, 1.0f);
    PaintExportScene(sw, w, h, rawScene, states, focusedAxesId, bgMode);
    sw.End();
    outAbgrPixels = sw.TakePixels();
    return !outAbgrPixels.empty();
}

bool FigureExporter::SavePngToFile(
    const FigureSceneView& rawScene,
    keel::StringRef filePath,
    keel::u32 widthPx,
    keel::u32 heightPx,
    keel::ArrayRef<AxesInteractiveState> states,
    keel::i32 focusedAxesId,
    ExportBackgroundMode bgMode
) {
    if (filePath.empty()) return false;
    keel::Array<keel::u32> pixels;
    if (!RenderPngPixels(rawScene, widthPx, heightPx, pixels, states, focusedAxesId, bgMode)) {
        return false;
    }
    return SaveAbgrPixelsToPng(pixels.as_ref(), keel::max<keel::u32>(32u, widthPx), keel::max<keel::u32>(32u, heightPx), filePath);
}

bool FigureExporter::SaveAbgrPixelsToPng(
    keel::ArrayRef<keel::u32> abgrPixels,
    keel::u32 widthPx,
    keel::u32 heightPx,
    keel::StringRef filePath
) {
#if defined(GUIKIT_PLOT_HAS_IMAGEFILE) && GUIKIT_PLOT_HAS_IMAGEFILE
    if (filePath.empty() || widthPx == 0u || heightPx == 0u) return false;
    const keel::usize count = keel::as<keel::usize>(widthPx) * keel::as<keel::usize>(heightPx);
    if (abgrPixels.size() < count) return false;

    keel::Array<keel::u8> rgba;
    rgba.resize(count * 4u, 255u);
    for (keel::usize i = 0u; i < count; ++i) {
        const keel::u32 px = abgrPixels[i];
        rgba[i * 4u + 0u] = keel::as<keel::u8>(px & 0xFFu);
        rgba[i * 4u + 1u] = keel::as<keel::u8>((px >> 8u) & 0xFFu);
        rgba[i * 4u + 2u] = keel::as<keel::u8>((px >> 16u) & 0xFFu);
        rgba[i * 4u + 3u] = 255u;
    }

    keel::imagefile::ImageView view;
    view.width = widthPx;
    view.height = heightPx;
    view.channels = 4u;
    view.sample_type = keel::imagefile::SampleType::U8;
    view.pixels = keel::ByteRef(rgba.data(), rgba.size());
    return !keel::imagefile::write_image(filePath, view).is_err();
#else
    keel::unused(abgrPixels, widthPx, heightPx, filePath);
    return false;
#endif
}

} // namespace guikit::plot

// Colour glyphs (colorglyphs.h) for fillText() and the Linux text engine: emoji and other colour fonts, which Blend2D can't
// draw itself. HarfBuzz reads the glyph (COLR v0/v1 layers and gradients, CBDT/sbix PNG bitmaps) and calls back with what to
// paint; this draws that with Blend2D into an image of the glyph, kept for the next time the same glyph is drawn at the
// same size.
//
// Clips: Blend2D clips only to rectangles. A paint fills the innermost clip path with its brush; where clips nest, the
// rest are applied afterwards as masks (rare: Noto Color Emoji has none).
#include "colorglyphs.h"
#include "harfbuzzfont.h"

#include <hb-ot.h>
#include <hb.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace newui {

    namespace detail {

        namespace {

            bool hasTable(const BLFontFace& face, const char* name) {
                BLFontTable table{};
                const BLTag tag = BL_MAKE_TAG(name[0], name[1], name[2], name[3]);
                return face.data().get_table(face.face_index(), &table, tag) == 1 && table.size != 0;
            }

            // a then b: the matrix that maps p to b(a(p)).
            BLMatrix2D then(const BLMatrix2D& a, const BLMatrix2D& b) {
                return BLMatrix2D(a.m00 * b.m00 + a.m01 * b.m10, a.m00 * b.m01 + a.m01 * b.m11,
                                  a.m10 * b.m00 + a.m11 * b.m10, a.m10 * b.m01 + a.m11 * b.m11,
                                  a.m20 * b.m00 + a.m21 * b.m10 + b.m20, a.m20 * b.m01 + a.m21 * b.m11 + b.m21);
            }

            BLPoint map(const BLMatrix2D& m, double x, double y) {
                return BLPoint(x * m.m00 + y * m.m10 + m.m20, x * m.m01 + y * m.m11 + m.m21);
            }

            BLRgba32 rgba(hb_color_t color) {
                return BLRgba32(hb_color_get_red(color), hb_color_get_green(color), hb_color_get_blue(color),
                                hb_color_get_alpha(color));
            }

            BLRgba32 withAlpha(BLRgba32 color, unsigned alpha) {
                return BLRgba32(color.r(), color.g(), color.b(), color.a() * alpha / 255u);
            }

            BLCompOp compOp(hb_paint_composite_mode_t mode) {
                switch (mode) {
                case HB_PAINT_COMPOSITE_MODE_CLEAR: return BL_COMP_OP_CLEAR;
                case HB_PAINT_COMPOSITE_MODE_SRC: return BL_COMP_OP_SRC_COPY;
                case HB_PAINT_COMPOSITE_MODE_DEST: return BL_COMP_OP_DST_COPY;
                case HB_PAINT_COMPOSITE_MODE_DEST_OVER: return BL_COMP_OP_DST_OVER;
                case HB_PAINT_COMPOSITE_MODE_SRC_IN: return BL_COMP_OP_SRC_IN;
                case HB_PAINT_COMPOSITE_MODE_DEST_IN: return BL_COMP_OP_DST_IN;
                case HB_PAINT_COMPOSITE_MODE_SRC_OUT: return BL_COMP_OP_SRC_OUT;
                case HB_PAINT_COMPOSITE_MODE_DEST_OUT: return BL_COMP_OP_DST_OUT;
                case HB_PAINT_COMPOSITE_MODE_SRC_ATOP: return BL_COMP_OP_SRC_ATOP;
                case HB_PAINT_COMPOSITE_MODE_DEST_ATOP: return BL_COMP_OP_DST_ATOP;
                case HB_PAINT_COMPOSITE_MODE_XOR: return BL_COMP_OP_XOR;
                case HB_PAINT_COMPOSITE_MODE_PLUS: return BL_COMP_OP_PLUS;
                case HB_PAINT_COMPOSITE_MODE_SCREEN: return BL_COMP_OP_SCREEN;
                case HB_PAINT_COMPOSITE_MODE_OVERLAY: return BL_COMP_OP_OVERLAY;
                case HB_PAINT_COMPOSITE_MODE_DARKEN: return BL_COMP_OP_DARKEN;
                case HB_PAINT_COMPOSITE_MODE_LIGHTEN: return BL_COMP_OP_LIGHTEN;
                case HB_PAINT_COMPOSITE_MODE_COLOR_DODGE: return BL_COMP_OP_COLOR_DODGE;
                case HB_PAINT_COMPOSITE_MODE_COLOR_BURN: return BL_COMP_OP_COLOR_BURN;
                case HB_PAINT_COMPOSITE_MODE_HARD_LIGHT: return BL_COMP_OP_HARD_LIGHT;
                case HB_PAINT_COMPOSITE_MODE_SOFT_LIGHT: return BL_COMP_OP_SOFT_LIGHT;
                case HB_PAINT_COMPOSITE_MODE_DIFFERENCE: return BL_COMP_OP_DIFFERENCE;
                case HB_PAINT_COMPOSITE_MODE_EXCLUSION: return BL_COMP_OP_EXCLUSION;
                case HB_PAINT_COMPOSITE_MODE_MULTIPLY: return BL_COMP_OP_MULTIPLY;
                default: return BL_COMP_OP_SRC_OVER;   // the HSL modes, which Blend2D doesn't have
                }
            }

            BLExtendMode extendMode(hb_color_line_t* line) {
                switch (hb_color_line_get_extend(line)) {
                case HB_PAINT_EXTEND_REPEAT: return BL_EXTEND_MODE_REPEAT;
                case HB_PAINT_EXTEND_REFLECT: return BL_EXTEND_MODE_REFLECT;
                default: return BL_EXTEND_MODE_PAD;
                }
            }

            // ---- Outlines, for clips ----

            void moveTo(hb_draw_funcs_t*, void* data, hb_draw_state_t*, float x, float y, void*) {
                static_cast<BLPath*>(data)->move_to(x, y);
            }
            void lineTo(hb_draw_funcs_t*, void* data, hb_draw_state_t*, float x, float y, void*) {
                static_cast<BLPath*>(data)->line_to(x, y);
            }
            void quadTo(hb_draw_funcs_t*, void* data, hb_draw_state_t*, float cx, float cy, float x, float y, void*) {
                static_cast<BLPath*>(data)->quad_to(cx, cy, x, y);
            }
            void cubicTo(hb_draw_funcs_t*, void* data, hb_draw_state_t*, float c1x, float c1y, float c2x, float c2y, float x,
                         float y, void*) {
                static_cast<BLPath*>(data)->cubic_to(c1x, c1y, c2x, c2y, x, y);
            }
            void closePath(hb_draw_funcs_t*, void* data, hb_draw_state_t*, void*) { static_cast<BLPath*>(data)->close(); }

            hb_draw_funcs_t* drawFuncs() {
                static hb_draw_funcs_t* const funcs = [] {
                    hb_draw_funcs_t* f = hb_draw_funcs_create();
                    hb_draw_funcs_set_move_to_func(f, moveTo, nullptr, nullptr);
                    hb_draw_funcs_set_line_to_func(f, lineTo, nullptr, nullptr);
                    hb_draw_funcs_set_quadratic_to_func(f, quadTo, nullptr, nullptr);
                    hb_draw_funcs_set_cubic_to_func(f, cubicTo, nullptr, nullptr);
                    hb_draw_funcs_set_close_path_func(f, closePath, nullptr, nullptr);
                    hb_draw_funcs_make_immutable(f);
                    return f;
                }();
                return funcs;
            }

            // A bitmap a lot larger than it is drawn (Noto's are 136 pixels, emoji are drawn at 16 to 40) halved until it
            // is at most twice the size: bilinear sampling alone would skip most of its pixels.
            BLImage shrunk(const BLImage& image, double width) {
                BLImage current = image;
                while (current.width() >= 4 && current.width() > width * 2.0) {
                    BLImage half(current.width() / 2, current.height() / 2, BL_FORMAT_PRGB32);
                    BLContext ctx(half);
                    ctx.set_comp_op(BL_COMP_OP_SRC_COPY);
                    ctx.blit_image(BLRect(0, 0, half.width(), half.height()), current);
                    ctx.end();
                    current = half;
                }
                return current;
            }

            // ---- The painter: HarfBuzz's paint calls drawn into a canvas ----

            struct Painter {
                struct Clip {
                    bool box = false;   // an axis-aligned rectangle: rect; else path
                    BLRect rect;
                    BLPath path;        // canvas pixels
                };
                struct Layer {
                    BLImage image;
                    BLContext ctx;
                };

                int width = 0, height = 0;
                BLRgba32 foreground;
                std::vector<BLMatrix2D> transforms;   // font units to canvas pixels, the current one last
                std::vector<Clip> clips;
                std::vector<std::unique_ptr<Layer>> layers;

                Painter(int w, int h, const BLMatrix2D& base, BLRgba32 fore) : width(w), height(h), foreground(fore) {
                    transforms.push_back(base);
                    pushLayer();
                }

                void pushLayer() {
                    auto layer = std::make_unique<Layer>();
                    layer->image.create(width, height, BL_FORMAT_PRGB32);
                    layer->ctx.begin(layer->image);
                    layer->ctx.clear_all();
                    layers.push_back(std::move(layer));
                }

                const BLMatrix2D& transform() const { return transforms.back(); }
                BLContext& ctx() { return layers.back()->ctx; }

                BLRgba32 stopColor(const hb_color_stop_t& stop) const {
                    return stop.is_foreground ? withAlpha(foreground, hb_color_get_alpha(stop.color)) : rgba(stop.color);
                }

                // Fills the current clip with style (a colour, gradient or pattern), composited by op.
                template <typename Style>
                void fill(const Style& style, BLCompOp op = BL_COMP_OP_SRC_OVER) {
                    BLRect box(0, 0, width, height);
                    std::vector<const BLPath*> paths;
                    for (const Clip& clip : clips) {
                        if (clip.box) {
                            const double x0 = std::max(box.x, clip.rect.x), y0 = std::max(box.y, clip.rect.y);
                            const double x1 = std::min(box.x + box.w, clip.rect.x + clip.rect.w);
                            const double y1 = std::min(box.y + box.h, clip.rect.y + clip.rect.h);
                            box = BLRect(x0, y0, std::max(0.0, x1 - x0), std::max(0.0, y1 - y0));
                        } else {
                            paths.push_back(&clip.path);
                        }
                    }
                    if (box.w <= 0.0 || box.h <= 0.0) {
                        return;
                    }
                    BLContext& target = ctx();
                    if (paths.size() <= 1) {
                        target.save();
                        target.clip_to_rect(box);
                        target.set_comp_op(op);
                        if (paths.empty()) {
                            target.fill_all(style);
                        } else {
                            target.fill_path(*paths.back(), style);
                        }
                        target.restore();
                        return;
                    }
                    // Nested clips: the innermost filled, then masked by each of the others.
                    BLImage part(width, height, BL_FORMAT_PRGB32);
                    BLContext partCtx(part);
                    partCtx.clear_all();
                    partCtx.clip_to_rect(box);
                    partCtx.fill_path(*paths.back(), style);
                    for (std::size_t i = 0; i + 1 < paths.size(); ++i) {
                        BLImage mask(width, height, BL_FORMAT_PRGB32);
                        BLContext maskCtx(mask);
                        maskCtx.clear_all();
                        maskCtx.fill_path(*paths[i], BLRgba32(0xFFFFFFFFu));
                        maskCtx.end();
                        partCtx.set_comp_op(BL_COMP_OP_DST_IN);
                        partCtx.blit_image(BLPoint(0, 0), mask);
                    }
                    partCtx.end();
                    target.save();
                    target.set_comp_op(op);
                    target.blit_image(BLPoint(0, 0), part);
                    target.restore();
                }

                // A gradient's stops, as Blend2D wants them (offsets 0 to 1): from and to are where 0 and 1 then fall
                // along the gradient (as fractions of the font's).
                bool stops(hb_color_line_t* line, BLGradient& gradient, double& from, double& to) const {
                    const unsigned count = hb_color_line_get_color_stops(line, 0, nullptr, nullptr);
                    if (count == 0) {
                        return false;
                    }
                    std::vector<hb_color_stop_t> all(count);
                    unsigned got = count;
                    hb_color_line_get_color_stops(line, 0, &got, all.data());
                    all.resize(got);
                    std::stable_sort(all.begin(), all.end(),
                                     [](const hb_color_stop_t& a, const hb_color_stop_t& b) { return a.offset < b.offset; });
                    from = all.front().offset;
                    to = all.back().offset;
                    if (to - from < 1e-6) {
                        to = from + 1.0;
                    }
                    for (const hb_color_stop_t& stop : all) {
                        gradient.add_stop((stop.offset - from) / (to - from), stopColor(stop));
                    }
                    return true;
                }
            };

            Painter& painter(void* data) { return *static_cast<Painter*>(data); }

            void pushTransform(hb_paint_funcs_t*, void* data, float xx, float yx, float xy, float yy, float dx, float dy, void*) {
                Painter& p = painter(data);
                p.transforms.push_back(then(BLMatrix2D(xx, yx, xy, yy, dx, dy), p.transform()));
            }

            void popTransform(hb_paint_funcs_t*, void* data, void*) {
                Painter& p = painter(data);
                if (p.transforms.size() > 1) {
                    p.transforms.pop_back();
                }
            }

            void pushClipGlyph(hb_paint_funcs_t*, void* data, hb_codepoint_t glyph, hb_font_t* font, void*) {
                Painter& p = painter(data);
                Painter::Clip clip;
                hb_font_draw_glyph(font, glyph, drawFuncs(), &clip.path);
                clip.path.transform(p.transform());
                p.clips.push_back(std::move(clip));
            }

            void pushClipRectangle(hb_paint_funcs_t*, void* data, float xmin, float ymin, float xmax, float ymax, void*) {
                Painter& p = painter(data);
                const BLMatrix2D& m = p.transform();
                Painter::Clip clip;
                if (std::abs(m.m01) < 1e-9 && std::abs(m.m10) < 1e-9) {
                    const BLPoint a = map(m, xmin, ymin), b = map(m, xmax, ymax);
                    clip.box = true;
                    clip.rect = BLRect(std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y));
                } else {
                    const BLPoint corners[4] = { map(m, xmin, ymin), map(m, xmax, ymin), map(m, xmax, ymax), map(m, xmin, ymax) };
                    clip.path.add_polygon(corners, 4);
                }
                p.clips.push_back(std::move(clip));
            }

            void popClip(hb_paint_funcs_t*, void* data, void*) {
                Painter& p = painter(data);
                if (!p.clips.empty()) {
                    p.clips.pop_back();
                }
            }

            void paintColor(hb_paint_funcs_t*, void* data, hb_bool_t isForeground, hb_color_t color, void*) {
                Painter& p = painter(data);
                p.fill(isForeground ? withAlpha(p.foreground, hb_color_get_alpha(color)) : rgba(color));
            }

            hb_bool_t paintImage(hb_paint_funcs_t*, void* data, hb_blob_t* blob, unsigned width, unsigned height, hb_tag_t format,
                                 float slant, hb_glyph_extents_t* extents, void*) {
                Painter& p = painter(data);
                if (format != HB_PAINT_IMAGE_FORMAT_PNG || extents == nullptr || width == 0 || height == 0) {
                    return false;   // SVG glyphs: not drawn (the font's COLR, if it has one, is used before them)
                }
                unsigned length = 0;
                const char* bytes = hb_blob_get_data(blob, &length);
                BLImage image;
                if (image.read_from_data(bytes, length) != BL_SUCCESS || image.width() == 0 || image.height() == 0) {
                    return false;
                }
                // The image fills the glyph's extents (font units, y up: y_bearing is its top, height is negative).
                const BLMatrix2D& m = p.transform();
                const BLPoint topLeft = map(m, extents->x_bearing, extents->y_bearing);
                const BLPoint topRight = map(m, extents->x_bearing + extents->width, extents->y_bearing);
                const double drawnWidth = std::hypot(topRight.x - topLeft.x, topRight.y - topLeft.y);
                image = shrunk(image, drawnWidth);
                const double sx = double(extents->width) / image.width(), sy = double(extents->height) / image.height();
                (void)slant;   // a synthetic slant HarfBuzz was asked for: none is
                const BLMatrix2D place = then(BLMatrix2D(sx, 0.0, 0.0, sy, extents->x_bearing, extents->y_bearing), m);
                BLPattern pattern(image);
                pattern.set_transform(place);
                // Only over the image: drawn as a clip of its own.
                const BLPoint corners[4] = { map(place, 0, 0), map(place, image.width(), 0),
                                             map(place, image.width(), image.height()), map(place, 0, image.height()) };
                Painter::Clip clip;
                clip.path.add_polygon(corners, 4);
                p.clips.push_back(std::move(clip));
                p.fill(pattern);
                p.clips.pop_back();
                return true;
            }

            void linearGradient(hb_paint_funcs_t*, void* data, hb_color_line_t* line, float x0, float y0, float x1, float y1,
                                float x2, float y2, void*) {
                Painter& p = painter(data);
                // The gradient runs from p0 to p1 with its colour lines parallel to p0-p2: p1 moved onto the normal to it.
                const double qx = x2 - x0, qy = y2 - y0, rx = x1 - x0, ry = y1 - y0;
                const double square = qx * qx + qy * qy;
                double ex = x1, ey = y1;
                if (square > 1e-9) {
                    const double k = (qx * rx + qy * ry) / square;
                    ex = x1 - k * qx;
                    ey = y1 - k * qy;
                }
                BLGradient gradient;
                double from = 0.0, to = 1.0;
                if (!p.stops(line, gradient, from, to)) {
                    return;
                }
                const double ax = x0 + from * (ex - x0), ay = y0 + from * (ey - y0);
                const double bx = x0 + to * (ex - x0), by = y0 + to * (ey - y0);
                gradient.set_values(BLLinearGradientValues(ax, ay, bx, by));
                gradient.set_extend_mode(extendMode(line));
                gradient.set_transform(p.transform());
                p.fill(gradient);
            }

            void radialGradient(hb_paint_funcs_t*, void* data, hb_color_line_t* line, float x0, float y0, float r0, float x1,
                                float y1, float r1, void*) {
                Painter& p = painter(data);
                BLGradient gradient;
                double from = 0.0, to = 1.0;
                if (!p.stops(line, gradient, from, to)) {
                    return;
                }
                const auto at = [&](double t, double a, double b) { return a + t * (b - a); };
                // Blend2D's focal circle is where the stops start (COLR's first circle), its centre circle where they end.
                const BLRadialGradientValues values(at(to, x0, x1), at(to, y0, y1), at(from, x0, x1), at(from, y0, y1),
                                                    std::max(0.0, at(to, r0, r1)), std::max(0.0, at(from, r0, r1)));
                gradient.set_type(BL_GRADIENT_TYPE_RADIAL);
                gradient.set_values(values);
                gradient.set_extend_mode(extendMode(line));
                gradient.set_transform(p.transform());
                p.fill(gradient);
            }

            void sweepGradient(hb_paint_funcs_t*, void* data, hb_color_line_t* line, float cx, float cy, float startAngle,
                               float endAngle, void*) {
                Painter& p = painter(data);
                const unsigned count = hb_color_line_get_color_stops(line, 0, nullptr, nullptr);
                if (count == 0) {
                    return;
                }
                std::vector<hb_color_stop_t> all(count);
                unsigned got = count;
                hb_color_line_get_color_stops(line, 0, &got, all.data());
                all.resize(got);
                std::stable_sort(all.begin(), all.end(),
                                 [](const hb_color_stop_t& a, const hb_color_stop_t& b) { return a.offset < b.offset; });
                // Blend2D's conic gradient goes once round, from angle 0: the colour line laid out over [start, end] of it,
                // padded (repeat and reflect too: sweeps in emoji fonts don't use them).
                constexpr double turn = 6.283185307179586;
                const auto fraction = [&](double offset) {
                    const double angle = startAngle + offset * (endAngle - startAngle);
                    return std::clamp(angle / turn, 0.0, 1.0);
                };
                BLGradient gradient;
                const bool backwards = endAngle < startAngle;
                std::vector<std::pair<double, BLRgba32>> stops;
                for (const hb_color_stop_t& stop : all) {
                    stops.emplace_back(fraction(stop.offset), p.stopColor(stop));
                }
                if (backwards) {
                    std::reverse(stops.begin(), stops.end());
                }
                gradient.add_stop(0.0, stops.front().second);
                for (const auto& [offset, color] : stops) {
                    gradient.add_stop(offset, color);
                }
                gradient.add_stop(1.0, stops.back().second);
                gradient.set_type(BL_GRADIENT_TYPE_CONIC);
                gradient.set_values(BLConicGradientValues(cx, cy, 0.0, 1.0));
                gradient.set_transform(p.transform());
                p.fill(gradient);
            }

            void pushGroup(hb_paint_funcs_t*, void* data, void*) { painter(data).pushLayer(); }

            void popGroup(hb_paint_funcs_t*, void* data, hb_paint_composite_mode_t mode, void*) {
                Painter& p = painter(data);
                if (p.layers.size() < 2) {
                    return;
                }
                std::unique_ptr<Painter::Layer> group = std::move(p.layers.back());
                p.layers.pop_back();
                group->ctx.end();
                // Composited within the clips around it, over the whole of them (so the unbounded modes clear too).
                BLPattern pattern(group->image);
                p.fill(pattern, compOp(mode));
            }

            hb_paint_funcs_t* paintFuncs() {
                static hb_paint_funcs_t* const funcs = [] {
                    hb_paint_funcs_t* f = hb_paint_funcs_create();
                    hb_paint_funcs_set_push_transform_func(f, pushTransform, nullptr, nullptr);
                    hb_paint_funcs_set_pop_transform_func(f, popTransform, nullptr, nullptr);
                    hb_paint_funcs_set_push_clip_glyph_func(f, pushClipGlyph, nullptr, nullptr);
                    hb_paint_funcs_set_push_clip_rectangle_func(f, pushClipRectangle, nullptr, nullptr);
                    hb_paint_funcs_set_pop_clip_func(f, popClip, nullptr, nullptr);
                    hb_paint_funcs_set_color_func(f, paintColor, nullptr, nullptr);
                    hb_paint_funcs_set_image_func(f, paintImage, nullptr, nullptr);
                    hb_paint_funcs_set_linear_gradient_func(f, linearGradient, nullptr, nullptr);
                    hb_paint_funcs_set_radial_gradient_func(f, radialGradient, nullptr, nullptr);
                    hb_paint_funcs_set_sweep_gradient_func(f, sweepGradient, nullptr, nullptr);
                    hb_paint_funcs_set_push_group_func(f, pushGroup, nullptr, nullptr);
                    hb_paint_funcs_set_pop_group_func(f, popGroup, nullptr, nullptr);
                    hb_paint_funcs_make_immutable(f);
                    return f;
                }();
                return funcs;
            }

            // ---- Cache ----

            struct Rendered {
                BLImage image;    // empty: nothing to draw (a space)
                int left = 0;     // where the image's top left is, in device pixels from the pen on the baseline
                int top = 0;
            };

            using RenderedKey = std::tuple<std::uint64_t, std::uint32_t, int, std::uint32_t>;   // face, glyph, 1/64 px, colour

            const Rendered& rendered(const BLFont& font, std::uint32_t glyph, double pixels, BLRgba32 foreground) {
                thread_local std::map<RenderedKey, Rendered> cache;
                const RenderedKey key{ font.face().unique_id(), glyph, int(std::lround(pixels * 64.0)), foreground.value };
                if (const auto found = cache.find(key); found != cache.end()) {
                    return found->second;
                }
                if (cache.size() > 2048) {
                    cache.clear();
                }
                Rendered& out = cache[key];
                hb_font_t* hb = harfBuzzFont(font.face());
                const double units = double(std::max(1u, hb_face_get_upem(hb_font_get_face(hb))));
                const double scale = pixels / units;
                hb_glyph_extents_t extents{};
                if (!hb_font_get_glyph_extents(hb, glyph, &extents) || extents.width == 0 || extents.height == 0) {
                    return out;
                }
                const int left = int(std::floor(extents.x_bearing * scale)) - 1;
                const int top = int(std::floor(-extents.y_bearing * scale)) - 1;
                const int right = int(std::ceil((extents.x_bearing + extents.width) * scale)) + 1;
                const int bottom = int(std::ceil(-(extents.y_bearing + extents.height) * scale)) + 1;
                const int width = right - left, height = bottom - top;
                if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
                    return out;
                }
                Painter p(width, height, BLMatrix2D(scale, 0.0, 0.0, -scale, -left, -top), foreground);
                hb_font_paint_glyph(hb, glyph, paintFuncs(), &p, 0,
                                    HB_COLOR(foreground.b(), foreground.g(), foreground.r(), foreground.a()));
                while (p.layers.size() > 1) {   // a group left open: composited as it is
                    popGroup(nullptr, &p, HB_PAINT_COMPOSITE_MODE_SRC_OVER, nullptr);
                }
                p.layers.back()->ctx.end();
                out.image = p.layers.back()->image;
                out.left = left;
                out.top = top;
                return out;
            }

        }

        bool isColorFont(const BLFont& font) {
            thread_local std::unordered_map<std::uint64_t, bool> known;
            const auto [entry, added] = known.try_emplace(font.face().unique_id(), false);
            if (added) {
                const BLFontFace& face = font.face();
                entry->second = hasTable(face, "COLR") || hasTable(face, "CBDT") || hasTable(face, "sbix");
            }
            return entry->second;
        }

        void drawColorGlyphs(BLContext& ctx, const BLFont& font, const std::uint32_t* glyphs, const BLPoint* placements,
                             std::size_t count, BLPoint origin, BLRgba32 foreground) {
            // Rendered at the size the glyphs come out on the device, then drawn back at 1/scale: pixel for pixel.
            const BLMatrix2D m = ctx.final_transform();
            const double scale = std::max(1e-3, std::sqrt(std::abs(m.m00 * m.m11 - m.m01 * m.m10)));
            const double pixels = font.size() * scale;
            const bool upright = std::abs(m.m01) < 1e-9 && std::abs(m.m10) < 1e-9;
            for (std::size_t i = 0; i < count; ++i) {
                const Rendered& glyph = rendered(font, glyphs[i], pixels, foreground);
                if (glyph.image.is_empty()) {
                    continue;
                }
                double x = origin.x + placements[i].x, y = origin.y + placements[i].y;
                if (upright) {   // onto whole device pixels, where the image's pixels land on the device's
                    x = (std::round((x * m.m00 + m.m20)) - m.m20) / m.m00;
                    y = (std::round((y * m.m11 + m.m21)) - m.m21) / m.m11;
                }
                ctx.blit_image(BLRect(x + glyph.left / scale, y + glyph.top / scale, glyph.image.width() / scale,
                                      glyph.image.height() / scale),
                               glyph.image);
            }
        }

        void fillColorGlyphs(BLContext& ctx, const BLPoint& origin, const BLFont& font, const BLGlyphRun& run) {
            std::vector<std::uint32_t> glyphs;
            std::vector<BLPoint> at;
            const BLFontMatrix& matrix = font.matrix();   // font units to user units, y down
            BLPoint pen(0.0, 0.0);
            BLGlyphRunIterator it(run);
            while (!it.at_end()) {
                const BLGlyphPlacement& placement = it.placement<BLGlyphPlacement>();
                glyphs.push_back(it.glyph_id());
                at.emplace_back(pen.x + placement.placement.x * matrix.m00, pen.y + placement.placement.y * matrix.m11);
                pen.x += placement.advance.x * matrix.m00;
                pen.y += placement.advance.y * matrix.m11;
                it.advance();
            }
            BLRgba32 color(0xFF000000);
            BLVar fill;
            if (ctx.get_fill_style(fill) == BL_SUCCESS) {
                fill.to_rgba32(&color);
            }
            const double alpha = ctx.global_alpha();
            ctx.set_global_alpha(alpha * double(color.a()) / 255.0);
            drawColorGlyphs(ctx, font, glyphs.data(), at.data(), glyphs.size(), origin, BLRgba32(color.r(), color.g(), color.b()));
            ctx.set_global_alpha(alpha);
        }

        bool wantsEmoji(const std::u16string& text, std::size_t from, std::size_t to) {
            char32_t base = 0;
            for (std::size_t at = from; at < to;) {
                char32_t c = text[at];
                std::size_t length = 1;
                if (c >= 0xD800 && c <= 0xDBFF && at + 1 < to && text[at + 1] >= 0xDC00 && text[at + 1] <= 0xDFFF) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (char32_t(text[at + 1]) - 0xDC00);
                    length = 2;
                }
                at += length;
                if (c == 0xFE0E) {
                    return false;   // text presentation asked for
                }
                if (c == 0xFE0F || c == 0x20E3 || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0020 && c <= 0xE007F) ||
                    (c >= 0x1F1E6 && c <= 0x1F1FF)) {
                    return true;    // emoji presentation, keycap, skin tone, flag tag, regional indicator
                }
                if (base == 0) {
                    base = c;
                }
            }
            // Characters shown as emoji unless asked otherwise (Unicode's Emoji_Presentation, near enough).
            static constexpr std::pair<char32_t, char32_t> presented[] = {
                { 0x231A, 0x231B }, { 0x23E9, 0x23EC }, { 0x23F0, 0x23F0 }, { 0x23F3, 0x23F3 }, { 0x25FD, 0x25FE },
                { 0x2614, 0x2615 }, { 0x2648, 0x2653 }, { 0x267F, 0x267F }, { 0x2693, 0x2693 }, { 0x26A1, 0x26A1 },
                { 0x26AA, 0x26AB }, { 0x26BD, 0x26BE }, { 0x26C4, 0x26C5 }, { 0x26CE, 0x26CE }, { 0x26D4, 0x26D4 },
                { 0x26EA, 0x26EA }, { 0x26F2, 0x26F3 }, { 0x26F5, 0x26F5 }, { 0x26FA, 0x26FA }, { 0x26FD, 0x26FD },
                { 0x2705, 0x2705 }, { 0x270A, 0x270B }, { 0x2728, 0x2728 }, { 0x274C, 0x274C }, { 0x274E, 0x274E },
                { 0x2753, 0x2755 }, { 0x2757, 0x2757 }, { 0x2795, 0x2797 }, { 0x27B0, 0x27B0 }, { 0x27BF, 0x27BF },
                { 0x2B1B, 0x2B1C }, { 0x2B50, 0x2B50 }, { 0x2B55, 0x2B55 }, { 0x1F004, 0x1F004 }, { 0x1F0CF, 0x1F0CF },
                { 0x1F18E, 0x1F18E }, { 0x1F191, 0x1F19A }, { 0x1F201, 0x1F201 }, { 0x1F21A, 0x1F21A }, { 0x1F22F, 0x1F22F },
                { 0x1F232, 0x1F236 }, { 0x1F238, 0x1F23A }, { 0x1F250, 0x1F251 }, { 0x1F300, 0x1F320 }, { 0x1F32D, 0x1F335 },
                { 0x1F337, 0x1F37C }, { 0x1F37E, 0x1F393 }, { 0x1F3A0, 0x1F3CA }, { 0x1F3CF, 0x1F3D3 }, { 0x1F3E0, 0x1F3F0 },
                { 0x1F3F4, 0x1F3F4 }, { 0x1F3F8, 0x1F43E }, { 0x1F440, 0x1F440 }, { 0x1F442, 0x1F4FC }, { 0x1F4FF, 0x1F53D },
                { 0x1F54B, 0x1F54E }, { 0x1F550, 0x1F567 }, { 0x1F57A, 0x1F57A }, { 0x1F595, 0x1F596 }, { 0x1F5A4, 0x1F5A4 },
                { 0x1F5FB, 0x1F64F }, { 0x1F680, 0x1F6C5 }, { 0x1F6CC, 0x1F6CC }, { 0x1F6D0, 0x1F6D2 }, { 0x1F6D5, 0x1F6D7 },
                { 0x1F6DC, 0x1F6DF }, { 0x1F6EB, 0x1F6EC }, { 0x1F6F4, 0x1F6FC }, { 0x1F7E0, 0x1F7EB }, { 0x1F7F0, 0x1F7F0 },
                { 0x1F90C, 0x1F93A }, { 0x1F93C, 0x1F945 }, { 0x1F947, 0x1F9FF }, { 0x1FA70, 0x1FAFF },
            };
            return std::any_of(std::begin(presented), std::end(presented),
                               [base](const auto& range) { return base >= range.first && base <= range.second; });
        }

    }

}

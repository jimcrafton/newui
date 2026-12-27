#include "newui/textstyle.h"

#include <algorithm>
#include <unordered_map>

namespace newui {

    namespace {
        float blendChannel(float backdrop, float source, CompositeMode mode) {
            switch (mode) {
                case CompositeMode::Multiply: return backdrop * source;
                case CompositeMode::Screen: return backdrop + source - backdrop * source;
                case CompositeMode::Darken: return std::min(backdrop, source);
                case CompositeMode::Lighten: return std::max(backdrop, source);
                default: return source;
            }
        }
    }

    Color composite(const Color& source, const Color& backdrop, CompositeMode mode) {
        const float as = source.a;
        const float ab = backdrop.a;
        if (mode == CompositeMode::Src) {
            return source;
        }
        if (mode == CompositeMode::Plus) {
            const float alpha = std::min(1.0f, as + ab);
            if (alpha <= 0.0f) {
                return Color(0.0f, 0.0f, 0.0f, 0.0f);
            }
            auto plus = [&](float s, float b) { return std::min(1.0f, as * s + ab * b) / alpha; };
            return Color(plus(source.r, backdrop.r), plus(source.g, backdrop.g), plus(source.b, backdrop.b), alpha);
        }
        // the W3C compositing formula: the source over the backdrop, the two colors mixed by the blend function where they overlap
        const float alpha = as + ab * (1.0f - as);
        if (alpha <= 0.0f) {
            return Color(0.0f, 0.0f, 0.0f, 0.0f);
        }
        auto channel = [&](float s, float b) {
            const float mixed = blendChannel(b, s, mode);
            return ((1.0f - as) * ab * b + (1.0f - ab) * as * s + as * ab * mixed) / alpha;
        };
        return Color(channel(source.r, backdrop.r), channel(source.g, backdrop.g), channel(source.b, backdrop.b), alpha);
    }

    TextStyle* TextStyleSheet::addStyle(TextStyle* style) {
        if (style == nullptr) {
            return nullptr;
        }
        if (std::find(styles_.begin(), styles_.end(), style) == styles_.end()) {
            addComponent(style);
            if (style->owner() != this) {
                return nullptr;
            }
            styles_.push_back(style);
        }
        return style;
    }

    void TextStyleSheet::removeStyle(TextStyle* style) {
        auto it = std::find(styles_.begin(), styles_.end(), style);
        if (it != styles_.end()) {
            styles_.erase(it);
            removeComponent(style);
        }
    }

    void TextStyleSheet::notification(Component& component, Operation operation) {
        if (operation == Operation::Removing) {
            styles_.erase(std::remove(styles_.begin(), styles_.end(), &component), styles_.end());
        }
        Component::notification(component, operation);
    }

    TextStyle* TextStyleSheet::style(const std::string& name) const {
        for (TextStyle* style : styles_) {
            if (style->name() == name) {
                return style;
            }
        }
        return nullptr;
    }

    namespace text {

        namespace {
            using OverlayRange = TextOverlayRun;

            // Colors for the pieces of [overlay.start, +length): each piece has the color the last-drawn run covering it gives (the
            // base color where none does), with the overlay composited over it. `order` is run indexes sorted by start and
            // `maxEnd[k]` the furthest end among the first k + 1 of them, so only the runs near the overlay are looked at.
            void appendOverlay(std::vector<TextColorRun>& runs, std::size_t plainRuns, const std::vector<std::size_t>& order,
                               const std::vector<std::size_t>& maxEnd, const OverlayRange& overlay, const Color& baseColor) {
                const std::size_t start = overlay.start;
                const std::size_t end = overlay.start + overlay.length;
                std::vector<std::size_t> covering;   // plain runs overlapping the overlay
                const std::size_t high = static_cast<std::size_t>(std::partition_point(order.begin(), order.end(), [&](std::size_t i) {
                    return runs[i].start < end;
                }) - order.begin());
                for (std::size_t k = high; k-- > 0 && maxEnd[k] > start;) {
                    if (order[k] < plainRuns && runs[order[k]].start + runs[order[k]].length > start) {
                        covering.push_back(order[k]);
                    }
                }
                std::vector<std::size_t> edges = { start, end };
                for (std::size_t index : covering) {
                    edges.push_back(std::clamp(runs[index].start, start, end));
                    edges.push_back(std::clamp(runs[index].start + runs[index].length, start, end));
                }
                std::sort(edges.begin(), edges.end());
                edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
                for (std::size_t e = 0; e + 1 < edges.size(); ++e) {
                    const std::size_t from = edges[e];
                    const std::size_t to = edges[e + 1];
                    Color backdrop = baseColor;
                    bool found = false;
                    std::size_t last = 0;
                    for (std::size_t index : covering) {
                        const TextColorRun& run = runs[index];
                        if (run.start <= from && run.start + run.length >= to && (!found || index > last)) {
                            last = index;
                            found = true;
                        }
                    }
                    if (found) {
                        backdrop = runs[last].color;
                    }
                    if (backdrop.isNull()) {
                        continue;
                    }
                    runs.push_back(TextColorRun{ from, to - from,
                                                 composite(overlay.color, backdrop, overlay.mode) });
                }
            }
        }

        bool fontRunOf(const TextStyle& style, std::size_t start, std::size_t length, TextFontRun& run) {
            if (!style.isBold() && !style.isItalic() && !style.isUnderline() && !style.isStrikethrough()
                && style.fontName().empty() && style.fontSize() <= 0.0f) {
                return false;
            }
            run.start = start;
            run.length = length;
            run.bold = style.isBold();
            run.italic = style.isItalic();
            run.underline = style.isUnderline();
            run.strikethrough = style.isStrikethrough();
            run.fontName = style.fontName();
            run.fontSize = style.fontSize();
            return true;
        }

        ExpandedStyleLayer expandStyleLayer(const TextStyleSheet& sheet, const std::vector<TextStyleRange>& ranges, bool listColors) {
            ExpandedStyleLayer out;
            if (listColors) {
                out.colorRuns.reserve(ranges.size());
            }
            // A document has thousands of ranges but a handful of style names - look each up once.
            std::unordered_map<std::string, const TextStyle*> resolved;
            for (const TextStyleRange& range : ranges) {
                auto found = resolved.find(range.style);
                if (found == resolved.end()) {
                    found = resolved.emplace(range.style, sheet.style(range.style)).first;
                }
                const TextStyle* style = found->second;
                if (style == nullptr || range.length == 0) {
                    continue;
                }
                out.colored = out.colored || !style->color().isNull() || !style->overlayColor().isNull();
                if (listColors && !style->color().isNull()) {
                    out.colorRuns.push_back(TextColorRun{ range.start, range.length, style->color() });
                }
                if (listColors && !style->overlayColor().isNull()) {
                    out.overlays.push_back(TextOverlayRun{ range.start, range.length, style->overlayColor(), style->overlayComposite() });
                }
                TextFontRun run;
                if (fontRunOf(*style, range.start, range.length, run)) {
                    out.fontRuns.push_back(std::move(run));
                }
                if (!style->backgroundColor().isNull()) {
                    TextDecoration background;
                    background.start = range.start;
                    background.length = range.length;
                    background.kind = TextDecorationKind::Background;
                    background.color = style->backgroundColor();
                    out.decorations.push_back(background);
                }
                if (style->decoration() != TextDecorationKind::None) {
                    TextDecoration decoration;
                    decoration.start = range.start;
                    decoration.length = range.length;
                    decoration.kind = style->decoration();
                    decoration.color = style->decorationColor();
                    out.decorations.push_back(decoration);
                }
                const bool annotated = style->showsAnnotation() && !range.annotation.empty();
                if (annotated || !style->lineBackgroundColor().isNull()) {
                    LineAnnotation annotation;
                    annotation.offset = range.start;
                    annotation.text = annotated ? range.annotation : std::string();
                    annotation.color = !style->decorationColor().isNull() ? style->decorationColor() : style->color();
                    annotation.lineBackground = style->lineBackgroundColor();
                    out.annotations.push_back(std::move(annotation));
                }
            }
            return out;
        }

        void composeOverlays(std::vector<TextColorRun>& runs, const std::vector<TextOverlayRun>& overlays, const Color& baseColor) {
            if (overlays.empty()) {
                return;
            }
            const std::size_t plainRuns = runs.size();
            std::vector<std::size_t> order(plainRuns);
            for (std::size_t i = 0; i < plainRuns; ++i) {
                order[i] = i;
            }
            // Usually sorted already (a lexer's runs): skip the sort then.
            const bool sorted = std::is_sorted(runs.begin(), runs.end(), [](const TextColorRun& a, const TextColorRun& b) {
                return a.start < b.start;
            });
            if (!sorted) {
                std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
                    return runs[a].start < runs[b].start;
                });
            }
            std::vector<std::size_t> maxEnd(plainRuns);
            std::size_t reach = 0;
            for (std::size_t k = 0; k < plainRuns; ++k) {
                reach = std::max(reach, runs[order[k]].start + runs[order[k]].length);
                maxEnd[k] = reach;
            }
            for (const TextOverlayRun& overlay : overlays) {
                appendOverlay(runs, plainRuns, order, maxEnd, overlay, baseColor);
            }
        }

        ExpandedTextStyles expandTextStyles(const TextStyleSheet& sheet, const std::vector<TextStyleRange>& ranges, const Color& baseColor) {
            ExpandedStyleLayer layer = expandStyleLayer(sheet, ranges);
            ExpandedTextStyles out;
            out.colorRuns = std::move(layer.colorRuns);
            out.fontRuns = std::move(layer.fontRuns);
            out.decorations = std::move(layer.decorations);
            out.annotations = std::move(layer.annotations);
            // Overlays last, so they are drawn over everything else.
            composeOverlays(out.colorRuns, layer.overlays, baseColor);
            return out;
        }
    }
}

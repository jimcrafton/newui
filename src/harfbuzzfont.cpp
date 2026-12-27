#include "harfbuzzfont.h"

#include <hb.h>
#include <hb-ot.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace newui {

    namespace detail {

        namespace {

            // The same font file Blend2D loaded, table by table. In font units; sizes are applied to what comes out.
            struct ShapingFont {
                BLFontFace face;   // keeps the data the tables point into
                hb_font_t* font = nullptr;
                std::vector<FontAxisValue> axes;   // what the font is set to

                static hb_blob_t* table(hb_face_t*, hb_tag_t tag, void* data) {
                    const auto* face = static_cast<const BLFontFace*>(data);
                    BLFontTable found{};
                    if (face->data().get_table(face->face_index(), &found, tag) != 1 || found.size == 0) {
                        return hb_blob_get_empty();
                    }
                    return hb_blob_create(reinterpret_cast<const char*>(found.data), unsigned(found.size),
                                          HB_MEMORY_MODE_READONLY, nullptr, nullptr);
                }

                explicit ShapingFont(const BLFontFace& from) : face(from) {
                    hb_face_t* hbFace = hb_face_create_for_tables(&table, &face, nullptr);
                    font = hb_font_create(hbFace);   // scale: font units
                    hb_face_destroy(hbFace);
                }
                void setAxes(const std::vector<FontAxisValue>& values) {
                    if (values == axes) {
                        return;
                    }
                    std::vector<hb_variation_t> variations;
                    for (const FontAxisValue& value : values) {
                        variations.push_back({ hb_tag_from_string(value.tag.c_str(), int(value.tag.size())), float(value.value) });
                    }
                    hb_font_set_variations(font, variations.data(), unsigned(variations.size()));
                    axes = values;
                }

                ~ShapingFont() { hb_font_destroy(font); }
                ShapingFont(const ShapingFont&) = delete;
                ShapingFont& operator=(const ShapingFont&) = delete;
            };

        }

        hb_font_t* harfBuzzFont(const BLFontFace& face, const std::vector<FontAxisValue>& axes) {
            thread_local std::unordered_map<std::uint64_t, std::unique_ptr<ShapingFont>> fonts;
            std::unique_ptr<ShapingFont>& entry = fonts[face.unique_id()];
            if (entry == nullptr) {
                entry = std::make_unique<ShapingFont>(face);
            }
            entry->setAxes(axes);
            return entry->font;
        }

        float harfBuzzUnitsPerEm(hb_font_t* font) {
            return float(std::max(1u, hb_face_get_upem(hb_font_get_face(font))));
        }

    }

}

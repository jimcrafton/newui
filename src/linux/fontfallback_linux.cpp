// The Linux half of the font fallback (fontfallback_platform.h): the font the text engine would take (fontconfig's order).
#include "../fontfallback_platform.h"
#include "textshaping_linux.h"

namespace newui {
namespace detail {

    FallbackFace systemFallbackFace(const std::string&, char32_t missing, const BLFont& base, const FaceLook& look) {
        FallbackFace result;
        const FallbackFont found = fallbackFont(missing, base.face().family_name().data(), base.size(), look.weight >= 600, look.italic);
        if (found.font != nullptr) {
            result.face = found.font->face();
        }
        return result;
    }

}  // namespace detail
}  // namespace newui

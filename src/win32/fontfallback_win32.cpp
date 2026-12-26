// The Windows half of the font fallback (fontfallback_platform.h): DirectWrite's system fallback says which installed font draws a
// character, and Blend2D loads that font's file.
#include "../fontfallback_platform.h"
#include "../fontmanager_platform.h"
#include "newui/text.h"
#include "newui/utils.h"

#include <dwrite.h>
#include <dwrite_3.h>

#include <comdef.h>
#include <comip.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace newui {
namespace detail {

    namespace {

        _COM_SMARTPTR_TYPEDEF(IDWriteFactory2, __uuidof(IDWriteFactory2));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontFallback, __uuidof(IDWriteFontFallback));
        _COM_SMARTPTR_TYPEDEF(IDWriteFont, __uuidof(IDWriteFont));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontFace, __uuidof(IDWriteFontFace));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontFile, __uuidof(IDWriteFontFile));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontFileLoader, __uuidof(IDWriteFontFileLoader));
        _COM_SMARTPTR_TYPEDEF(IDWriteLocalFontFileLoader, __uuidof(IDWriteLocalFontFileLoader));

        // The text MapCharacters() asks about, in the user's language: it decides between the Chinese, Japanese and Korean forms of a
        // character. Lives on the stack of the one call that uses it.
        class ClusterSource : public IDWriteTextAnalysisSource {
        public:
            explicit ClusterSource(std::wstring text) : text_(std::move(text)) {
                if (::GetUserDefaultLocaleName(locale_, LOCALE_NAME_MAX_LENGTH) == 0) {
                    locale_[0] = L'\0';
                }
            }

            UINT32 size() const { return UINT32(text_.size()); }

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
                if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteTextAnalysisSource)) {
                    *out = this;
                    return S_OK;
                }
                *out = nullptr;
                return E_NOINTERFACE;
            }
            ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
            ULONG STDMETHODCALLTYPE Release() override { return 1; }

            HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 position, const WCHAR** text, UINT32* length) override {
                const bool in = position < size();
                *text = in ? text_.c_str() + position : nullptr;
                *length = in ? size() - position : 0;
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 position, const WCHAR** text, UINT32* length) override {
                const bool in = position > 0 && position <= size();
                *text = in ? text_.c_str() : nullptr;
                *length = in ? position : 0;
                return S_OK;
            }
            DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override { return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT; }
            HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 position, UINT32* length, const WCHAR** locale) override {
                *length = position < size() ? size() - position : 0;
                *locale = locale_;
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 position, UINT32* length, IDWriteNumberSubstitution** substitution) override {
                *length = position < size() ? size() - position : 0;
                *substitution = nullptr;
                return S_OK;
            }

        private:
            std::wstring text_;
            WCHAR locale_[LOCALE_NAME_MAX_LENGTH] = {};
        };

        IDWriteFontFallback* systemFallback() {
            static const IDWriteFontFallbackPtr fallback = [] {
                IDWriteFactory2Ptr factory;
                IDWriteFontFallbackPtr found;
                if (SUCCEEDED(text::DirectWriteResources::dwriteFactory().QueryInterface(__uuidof(IDWriteFactory2), reinterpret_cast<void**>(&factory)))) {
                    factory->GetSystemFontFallback(&found);
                }
                return found;
            }();
            return fallback.GetInterfacePtr();
        }

        // The file an installed font is in; empty for one that is not in a local file.
        std::string fileOf(IDWriteFontFace& face) {
            UINT32 count = 1;
            IDWriteFontFilePtr file;
            const void* key = nullptr;
            UINT32 keySize = 0;
            IDWriteFontFileLoaderPtr loader;
            IDWriteLocalFontFileLoaderPtr local;
            UINT32 length = 0;
            if (FAILED(face.GetFiles(&count, &file)) || file == nullptr || FAILED(file->GetReferenceKey(&key, &keySize)) ||
                FAILED(file->GetLoader(&loader)) ||
                FAILED(loader->QueryInterface(__uuidof(IDWriteLocalFontFileLoader), reinterpret_cast<void**>(&local))) ||
                FAILED(local->GetFilePathLengthFromKey(key, keySize, &length))) {
                return std::string();
            }
            std::vector<WCHAR> path(length + 1);
            return SUCCEEDED(local->GetFilePathFromKey(key, keySize, path.data(), length + 1)) ? wideToUtf8(path.data()) : std::string();
        }

    }

    FallbackFace systemFallbackFace(const std::string& text, char32_t, const BLFont& base, const FaceLook& look) {
        FallbackFace result;
        IDWriteFontFallback* fallback = systemFallback();
        ClusterSource source(utf8ToWide(text));
        if (fallback == nullptr || source.size() == 0) {
            return result;
        }
        const std::wstring family = utf8ToWide(base.face().family_name().data());
        UINT32 mapped = 0;
        FLOAT scale = 1.0f;
        IDWriteFontPtr font;
        IDWriteFontFacePtr face;
        if (FAILED(fallback->MapCharacters(&source, 0, source.size(), nullptr, family.c_str(), DWRITE_FONT_WEIGHT(look.weight),
                look.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, &mapped, &font, &scale)) ||
            font == nullptr || FAILED(font->CreateFontFace(&face))) {
            return result;
        }
        const std::string path = fileOf(*face);
        if (path.empty()) {
            return result;
        }
        static std::map<std::pair<std::string, unsigned>, BLFontFace> loaded;
        const auto [entry, added] = loaded.try_emplace(std::make_pair(path, unsigned(face->GetIndex())));
        if (added) {
            loadFontFile(entry->second, path, unsigned(face->GetIndex()));
        }
        result.face = entry->second;
        result.scale = scale;
        return result;
    }

    bool fillColorGlyphs(BLContext&, const BLPoint&, const BLFont&, const BLGlyphRun&) { return false; }

}  // namespace detail
}  // namespace newui

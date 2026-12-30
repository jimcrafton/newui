#include "newui/text.h"
#include "newui/fontmanager.h"

#include "newui/uicolormanager.h"
#include "../text_platform.h"
#include "../fontruns.h"
#include "newui/utils.h"

#include <d2d1.h>
#include <dwrite.h>
#include <dwrite_3.h>
#include <wincodec.h>

#include <comdef.h>
#include <comip.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace newui::text {

    namespace {
        // A letter of an alphabet where a font may draw several as one glyph (fi), and each is still a character.
        bool isPlainLetter(char16_t ch) {
            return ch < 0x300 || (ch >= 0x370 && ch < 0x530 && (ch < 0x483 || ch > 0x489)) || (ch >= 0x1E00 && ch < 0x2000);
        }

        // Not inside a grapheme cluster: DirectWrite makes two clusters of a flag.
        bool isCaretStop(const TextStorage& storage, std::size_t offset) {
            return storage.nextCaretStop(storage.previousCaretStop(offset)) == offset;
        }

        // MSVC's own COM smart pointer (_com_ptr_t, <comip.h>) rather
        // than hand-written Release() calls - AddRef/Release are handled
        // entirely by these typedefs' own copy/assignment/destructor.
        // <comdef.h> (needed for _COM_SMARTPTR_TYPEDEF's _com_error
        // support) declares a *global* `Font` that collides with
        // newui::Font - see text.h's own top-of-file comment on why that
        // means these typedefs, and every other D2D/DWrite/WIC/COM type,
        // stay confined to this .cpp (via DirectWriteResources::Impl/
        // TextRenderer::Impl below) and are never named in the header.
        _COM_SMARTPTR_TYPEDEF(ID2D1Factory, __uuidof(ID2D1Factory));
        _COM_SMARTPTR_TYPEDEF(ID2D1RenderTarget, __uuidof(ID2D1RenderTarget));
        _COM_SMARTPTR_TYPEDEF(ID2D1SolidColorBrush, __uuidof(ID2D1SolidColorBrush));
        _COM_SMARTPTR_TYPEDEF(IDWriteFactory, __uuidof(IDWriteFactory));
        _COM_SMARTPTR_TYPEDEF(IDWriteFactory5, __uuidof(IDWriteFactory5));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontCollection, __uuidof(IDWriteFontCollection));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontCollection1, __uuidof(IDWriteFontCollection1));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontSet, __uuidof(IDWriteFontSet));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontSetBuilder1, __uuidof(IDWriteFontSetBuilder1));
        _COM_SMARTPTR_TYPEDEF(IDWriteFontFile, __uuidof(IDWriteFontFile));
        _COM_SMARTPTR_TYPEDEF(IDWriteTextFormat, __uuidof(IDWriteTextFormat));
        _COM_SMARTPTR_TYPEDEF(IDWriteTextLayout, __uuidof(IDWriteTextLayout));
        _COM_SMARTPTR_TYPEDEF(IWICImagingFactory, __uuidof(IWICImagingFactory));
        _COM_SMARTPTR_TYPEDEF(IWICBitmap, __uuidof(IWICBitmap));
        _COM_SMARTPTR_TYPEDEF(IWICBitmapLock, __uuidof(IWICBitmapLock));

        // Shared by TextRenderer::Impl and TextLayoutEngine::Impl - both
        // need "given a Font, get/cache a matching IDWriteTextFormat",
        // resolved lazily and re-resolved only when the font actually
        // changes, the same shape Font::blFont() itself already uses for
        // BLFont. Factored out here rather than each hand-rolling its
        // own copy of the same ~20 lines.
        class TextFormatCache {
        public:
            // Returns the cached format for font, (re)creating it first
            // if font's own name/size/bold/italic differ from what's
            // cached (or nothing is cached yet) - nullptr if creation
            // fails. The returned pointer's identity itself signals
            // whether a rebuild actually happened: it's the same pointer
            // as the previous resolve() call unless font's inputs
            // changed just now.
            IDWriteTextFormat* resolve(const Font& font) {
                if (format_ != nullptr && lastName_ == font.name() && lastSize_ == font.size()
                    && lastBold_ == font.bold() && lastItalic_ == font.italic()
                    && lastFontVersion_ == FontManager::registeredFontVersion()) {
                    return format_.GetInterfacePtr();
                }

                format_ = nullptr;

                DWRITE_FONT_WEIGHT weight = font.bold() ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
                DWRITE_FONT_STYLE style = font.italic() ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
                std::wstring fontName = utf8ToWide(font.name());
                if (fontName.empty()) {
                    fontName = L"Segoe UI";
                }

                HRESULT hr = DirectWriteResources::dwriteFactory().CreateTextFormat(
                    fontName.c_str(), DirectWriteResources::fontCollection(), weight, style, DWRITE_FONT_STRETCH_NORMAL,
                    font.size(), L"en-us", &format_);
                if (FAILED(hr)) {
                    return nullptr;
                }

                lastName_ = font.name();
                lastSize_ = font.size();
                lastBold_ = font.bold();
                lastItalic_ = font.italic();
                lastFontVersion_ = FontManager::registeredFontVersion();
                return format_.GetInterfacePtr();
            }

        private:
            IDWriteTextFormatPtr format_;
            std::string lastName_;
            float lastSize_ = 0.0f;
            bool lastBold_ = false;
            bool lastItalic_ = false;
            unsigned lastFontVersion_ = 0;
        };

    }  // namespace

    std::uint32_t Caret::systemCaretWidth() {
        UINT width = 1;
        ::SystemParametersInfoW(SPI_GETCARETWIDTH, 0, &width, 0);
        return width;
    }

    namespace detail {
        unsigned caretBlinkMilliseconds() {
            UINT blinkMs = ::GetCaretBlinkTime();
            if (blinkMs == 0 || blinkMs == INFINITE) {
                return 0;
            }
            return blinkMs;
        }
    }

    struct DirectWriteResources::Impl {
        ID2D1FactoryPtr d2dFactory;
        IDWriteFactoryPtr dwriteFactory;
        IWICImagingFactoryPtr wicFactory;
        IDWriteFontCollectionPtr fontCollection;   // system + registered fonts; null while none is registered
        unsigned fontCollectionVersion = 0;        // FontManager::registeredFontVersion() it was built for
    };

    DirectWriteResources::DirectWriteResources() : impl_(std::make_unique<Impl>()) {
        ::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &impl_->d2dFactory);
        ::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(&impl_->dwriteFactory));

        // IWICImagingFactory only ever comes from CoCreateInstance, which
        // needs COM initialized on this thread - the real app already
        // gets this for free (RunLoop::run() calls OleInitialize()), but
        // e.g. a unit test driving TextRenderer directly without ever
        // running a RunLoop doesn't. CoInitializeEx tolerates being
        // called more than once per thread (refcounted) as long as the
        // apartment model agrees each time - S_FALSE ("already
        // initialized") is expected and fine here, not just S_OK.
        // Deliberately never balanced with CoUninitialize - same
        // "process-lifetime singleton, no clean per-thread teardown
        // hook exists" reasoning already accepted for not releasing
        // d2dFactory/dwriteFactory any earlier than process exit either.
        HRESULT comHr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(comHr) || comHr == S_FALSE) {
            HRESULT wicHr = ::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                __uuidof(IWICImagingFactory), reinterpret_cast<void**>(&impl_->wicFactory));
            (void)wicHr;
        }
    }

    // Defined here (not = default in text.h) - Impl is only a complete
    // type in this .cpp, and std::unique_ptr<Impl>'s destructor needs
    // that to delete it.
    DirectWriteResources::~DirectWriteResources() = default;

    DirectWriteResources& DirectWriteResources::instance() {
        static DirectWriteResources instance;
        return instance;
    }

    ID2D1Factory& DirectWriteResources::d2dFactory() {
        ID2D1Factory* factory = instance().impl_->d2dFactory.GetInterfacePtr();
        if (factory == nullptr) {
            // D2D1CreateFactory() failing at all is not a mundane,
            // recoverable condition the way a single CreateTextFormat()/
            // CreateBitmap() call failing is (those are checked and
            // degrade to a no-op render() - see TextRenderer) - it means
            // this process's whole Direct2D stack is unavailable, which
            // shouldn't happen on any supported Windows version. Throwing
            // matches Button::paint()'s own precedent for a comparably
            // "should never happen" condition (its own BLFont-resolution
            // check, controls.cpp) rather than letting every caller of
            // this accessor null-dereference instead.
            throw std::runtime_error("newui::text::DirectWriteResources::d2dFactory: D2D1CreateFactory failed");
        }
        return *factory;
    }

    IDWriteFactory& DirectWriteResources::dwriteFactory() {
        IDWriteFactory* factory = instance().impl_->dwriteFactory.GetInterfacePtr();
        if (factory == nullptr) {
            throw std::runtime_error("newui::text::DirectWriteResources::dwriteFactory: DWriteCreateFactory failed");
        }
        return *factory;
    }

    IDWriteFontCollection* DirectWriteResources::fontCollection() {
        Impl& impl = *instance().impl_;
        const unsigned version = FontManager::registeredFontVersion();
        if (impl.fontCollectionVersion == version) {
            return impl.fontCollection.GetInterfacePtr();
        }
        impl.fontCollectionVersion = version;
        impl.fontCollection = nullptr;
        if (FontManager::registeredFontFiles().empty() || impl.dwriteFactory == nullptr) {
            return nullptr;
        }

        IDWriteFactory5Ptr factory5;
        if (FAILED(impl.dwriteFactory->QueryInterface(__uuidof(IDWriteFactory5), reinterpret_cast<void**>(&factory5)))) {
            return nullptr;
        }
        IDWriteFontSetBuilder1Ptr builder;
        if (FAILED(factory5->CreateFontSetBuilder(&builder))) {
            return nullptr;
        }
        // what is installed, then each registered file (one that will not load is left out)
        IDWriteFontSetPtr system;
        if (SUCCEEDED(factory5->GetSystemFontSet(&system))) {
            builder->AddFontSet(system);
        }
        for (const std::string& path : FontManager::registeredFontFiles()) {
            IDWriteFontFilePtr file;
            if (SUCCEEDED(factory5->CreateFontFileReference(utf8ToWide(path).c_str(), nullptr, &file))) {
                builder->AddFontFile(file);
            }
        }
        IDWriteFontSetPtr set;
        IDWriteFontCollection1Ptr collection;
        if (FAILED(builder->CreateFontSet(&set)) || FAILED(factory5->CreateFontCollectionFromFontSet(set, &collection))) {
            return nullptr;
        }
        impl.fontCollection = collection;
        return impl.fontCollection.GetInterfacePtr();
    }

    IWICImagingFactory& DirectWriteResources::wicFactory() {
        IWICImagingFactory* factory = instance().impl_->wicFactory.GetInterfacePtr();
        if (factory == nullptr) {
            throw std::runtime_error("newui::text::DirectWriteResources::wicFactory: "
                "CoInitializeEx/CoCreateInstance(CLSID_WICImagingFactory) failed");
        }
        return *factory;
    }

    struct TextRenderer::Impl {
        ID2D1RenderTargetPtr renderTarget;
        IWICBitmapPtr wicBitmap;
        ID2D1RenderTargetPtr opaqueRenderTarget;   // see ensureOpaqueRenderTarget()
        IWICBitmapPtr opaqueBitmap;
        TextFormatCache textFormat;
    };

    TextRenderer::TextRenderer() : impl_(std::make_unique<Impl>()) {}

    // impl_'s own _com_ptr_t members, and pixelBuffer_ (a plain
    // std::vector), all release themselves - nothing left to do here.
    TextRenderer::~TextRenderer() = default;

    bool TextRenderer::ensureRenderTarget(int width, int height) {
        if (impl_->renderTarget != nullptr && width == bufferWidth_ && height == bufferHeight_) {
            return true;
        }

        // A WIC bitmap render target is permanently bound to the bitmap
        // it was created with (unlike the DC-render-target/BindDC()
        // approach this replaced - see this class's own doc comment), so
        // a size change means rebuilding the bitmap/render target
        // together, not just re-binding.
        //
        // CreateBitmap(), not CreateBitmapFromMemory() - an earlier
        // version passed our own buffer to CreateBitmapFromMemory()
        // expecting D2D to draw straight into it, but that call *copies*
        // the seed buffer into the WIC bitmap's own internal storage
        // (confirmed live: every HRESULT in this whole call chain came
        // back S_OK, yet the buffer we kept reading from afterward
        // stayed all-zero) - it is not a live-shared backing store. The
        // real "read pixels back out" mechanism WIC offers is
        // IWICBitmap::Lock(), used in render() below after EndDraw() -
        // so there's no seed buffer to allocate here at all.
        IWICBitmapPtr wicBitmap;
        HRESULT hr = DirectWriteResources::wicFactory().CreateBitmap(
            static_cast<UINT>(width), static_cast<UINT>(height), GUID_WICPixelFormat32bppPBGRA,
            WICBitmapCacheOnDemand, &wicBitmap);
        if (FAILED(hr)) {
            return false;
        }

        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

        ID2D1RenderTargetPtr renderTarget;
        hr = DirectWriteResources::d2dFactory().CreateWicBitmapRenderTarget(
            wicBitmap.GetInterfacePtr(), props, &renderTarget);
        if (FAILED(hr)) {
            return false;
        }

        impl_->wicBitmap = wicBitmap;
        impl_->renderTarget = renderTarget;
        bufferWidth_ = width;
        bufferHeight_ = height;
        return true;
    }

    void TextRenderer::render(BLContext& ctx, int width, int height, const std::u16string& text,
            const Font& font, const Color& textColor, float scrollOffsetY, bool wordWrap,
            const std::vector<TextColorRun>& colorRuns) {
        if (width <= 0 || height <= 0) {
            return;
        }
        IDWriteTextFormat* format = impl_->textFormat.resolve(font);
        if (format == nullptr) {
            return;
        }
        IDWriteTextLayoutPtr textLayout;
        if (FAILED(DirectWriteResources::dwriteFactory().CreateTextLayout(
                toWide(text), static_cast<UINT32>(text.size()), format,
                static_cast<float>(width), static_cast<float>(height), &textLayout))) {
            return;
        }
        textLayout->SetWordWrapping(wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        drawLayouts(ctx, width, height,
            { LayoutPiece{ textLayout.GetInterfacePtr(), 0.0f, text.size(), { LayoutSegment{ 0, 0, text.size() } }, {} } },
            textColor, scrollOffsetY, colorRuns, textColor);
    }

    void TextRenderer::drawLayouts(BLContext& ctx, int width, int height, const std::vector<LayoutPiece>& pieces,
            const Color& textColor, float scrollOffsetY, const std::vector<TextColorRun>& colorRuns, const Color& foldColor) {
        if (width <= 0 || height <= 0 || pieces.empty()) {
            return;
        }

        // Opaque when the pixels already under the text can be read back from ctx's target (a
        // whole-pixel translation, the area inside the target): the text is then drawn onto a
        // copy of them with ClearType, as Windows draws text. Otherwise onto a transparent bitmap,
        // where Direct2D can only antialias in grayscale - which, blended over the background,
        // looks heavier and softer.
        BLImage* target = ctx.target_image();
        const BLMatrix2D& transform = ctx.final_transform();
        const double originX = transform.m20;
        const double originY = transform.m21;
        bool opaque = target != nullptr && !target->is_empty()
            && transform.type() <= BL_TRANSFORM_TYPE_TRANSLATE
            && originX == std::floor(originX) && originY == std::floor(originY)
            && originX >= 0.0 && originY >= 0.0
            && originX + width <= target->width() && originY + height <= target->height()
            && (target->format() == BL_FORMAT_PRGB32 || target->format() == BL_FORMAT_XRGB32);
        // ...and only over a backdrop that's fully painted - over anything see-through, the opaque
        // bitmap would put black where there was nothing.
        BLImageData source{};
        const std::uint8_t* from = nullptr;
        if (opaque) {
            ctx.flush(BL_CONTEXT_FLUSH_SYNC);
            opaque = target->get_data(&source) == BL_SUCCESS;
            from = opaque ? static_cast<const std::uint8_t*>(source.pixel_data)
                + static_cast<std::intptr_t>(originY) * source.stride + static_cast<std::intptr_t>(originX) * 4 : nullptr;
            for (int y = 0; opaque && source.format == BL_FORMAT_PRGB32 && y < height; ++y) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(from + static_cast<std::intptr_t>(y) * source.stride);
                for (int x = 0; x < width; ++x) {
                    if ((row[x] >> 24) != 0xFF) {
                        opaque = false;
                        break;
                    }
                }
            }
        }
        if (!(opaque ? ensureOpaqueRenderTarget(width, height) : ensureRenderTarget(width, height))) {
            return;
        }
        ID2D1RenderTarget* renderTarget = opaque ? impl_->opaqueRenderTarget.GetInterfacePtr() : impl_->renderTarget.GetInterfacePtr();
        IWICBitmap* bitmap = opaque ? impl_->opaqueBitmap.GetInterfacePtr() : impl_->wicBitmap.GetInterfacePtr();

        if (opaque) {
            // What's been painted so far (background, selection, highlights) becomes the backdrop.
            WICRect lockRect{ 0, 0, width, height };
            IWICBitmapLockPtr lock;
            UINT stride = 0;
            UINT size = 0;
            WICInProcPointer pixels = nullptr;
            if (FAILED(bitmap->Lock(&lockRect, WICBitmapLockWrite, &lock))
                    || FAILED(lock->GetStride(&stride)) || FAILED(lock->GetDataPointer(&size, &pixels)) || pixels == nullptr) {
                return;
            }
            for (int y = 0; y < height; ++y) {
                std::memcpy(pixels + static_cast<std::size_t>(y) * stride, from + static_cast<std::intptr_t>(y) * source.stride,
                    static_cast<std::size_t>(width) * 4);
            }
        }

        renderTarget->BeginDraw();
        if (!opaque) {
            // Fully transparent clear - only the glyphs DrawTextLayout()
            // below should end up opaque; blit_image() below composites the
            // rest of this bitmap's (untouched, still-zero) alpha as
            // "nothing here" over whatever the caller already painted.
            renderTarget->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        }

        ID2D1SolidColorBrushPtr brush;
        HRESULT brushHr = renderTarget->CreateSolidColorBrush(
            D2D1::ColorF(textColor.r, textColor.g, textColor.b, textColor.a), &brush);

        // Each run's brush is its drawing effect - DrawTextLayout() draws a range whose effect is an
        // ID2D1Brush with that brush, so no custom IDWriteTextRenderer is needed. One brush per
        // distinct color (a document has thousands of runs but a handful of colors). A layout that
        // outlives this call (TextLayoutEngine's) may still carry an earlier paint's effects - each
        // piece is cleared first, and again once drawn.
        std::map<std::uint32_t, ID2D1SolidColorBrushPtr> runBrushes;
        ID2D1SolidColorBrushPtr foldBrush;
        renderTarget->CreateSolidColorBrush(D2D1::ColorF(foldColor.r, foldColor.g, foldColor.b, foldColor.a), &foldBrush);

        // One pass for the runs that reach the drawn text, in list order (a later run wins an overlap).
        std::size_t spanStart = SIZE_MAX;
        std::size_t spanEnd = 0;
        for (const LayoutPiece& piece : pieces) {
            for (const LayoutSegment& segment : piece.segments) {
                spanStart = std::min(spanStart, segment.textStart);
                spanEnd = std::max(spanEnd, segment.textStart + segment.length);
            }
        }
        std::vector<const TextColorRun*> visibleRuns;
        for (const TextColorRun& run : colorRuns) {
            if (run.length != 0 && run.start < spanEnd && run.start + run.length > spanStart) {
                visibleRuns.push_back(&run);
            }
        }

        for (const LayoutPiece& piece : pieces) {
            piece.layout->SetDrawingEffect(nullptr, DWRITE_TEXT_RANGE{ 0, static_cast<UINT32>(piece.layoutLength) });
            for (const LayoutSegment& segment : piece.segments) {
                const std::size_t segmentEnd = segment.textStart + segment.length;
                for (const TextColorRun* visibleRun : visibleRuns) {
                    const TextColorRun& run = *visibleRun;
                    const std::size_t runEnd = run.start + run.length;
                    const std::size_t from = run.start > segment.textStart ? run.start : segment.textStart;
                    const std::size_t to = runEnd < segmentEnd ? runEnd : segmentEnd;
                    if (run.length == 0 || to <= from) {
                        continue;
                    }
                    const std::uint32_t key = run.color.toBLRgba32().value;
                    ID2D1SolidColorBrushPtr& runBrush = runBrushes[key];
                    if (!runBrush && FAILED(renderTarget->CreateSolidColorBrush(
                            D2D1::ColorF(run.color.r, run.color.g, run.color.b, run.color.a), &runBrush))) {
                        continue;
                    }
                    piece.layout->SetDrawingEffect(runBrush.GetInterfacePtr(), DWRITE_TEXT_RANGE{
                        static_cast<UINT32>(segment.layoutStart + (from - segment.textStart)), static_cast<UINT32>(to - from) });
                }
            }
            if (foldBrush) {
                for (const LayoutSegment& placeholder : piece.placeholders) {
                    piece.layout->SetDrawingEffect(foldBrush.GetInterfacePtr(), DWRITE_TEXT_RANGE{
                        static_cast<UINT32>(placeholder.layoutStart), static_cast<UINT32>(placeholder.length) });
                }
            }
            for (const auto& [inlay, color] : piece.inlays) {
                if (color.isNull()) {
                    continue;   // the layout's own brush: textColor
                }
                ID2D1SolidColorBrushPtr& inlayBrush = runBrushes[color.toBLRgba32().value];
                if (!inlayBrush && FAILED(renderTarget->CreateSolidColorBrush(
                        D2D1::ColorF(color.r, color.g, color.b, color.a), &inlayBrush))) {
                    continue;
                }
                piece.layout->SetDrawingEffect(inlayBrush.GetInterfacePtr(), DWRITE_TEXT_RANGE{
                    static_cast<UINT32>(inlay.layoutStart), static_cast<UINT32>(inlay.length) });
            }
            if (SUCCEEDED(brushHr)) {
                // scrollOffsetY shifts everything up before rasterizing - see
                // render()'s own doc comment (text.h).
                renderTarget->DrawTextLayout(
                    D2D1::Point2F(0.0f, piece.top - scrollOffsetY), piece.layout, brush.GetInterfacePtr(),
                    D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            }
        }

        // EndDraw() has to be called to close out BeginDraw() regardless
        // of whether the brush above succeeded - abandoning a draw
        // session without it leaves the render target in an inconsistent
        // state for the next render() call.
        HRESULT endHr = renderTarget->EndDraw();
        // The brushes belong to this render target - don't leave them attached to layouts that
        // outlive this call.
        for (const LayoutPiece& piece : pieces) {
            piece.layout->SetDrawingEffect(nullptr, DWRITE_TEXT_RANGE{ 0, static_cast<UINT32>(piece.layoutLength) });
        }
        if (endHr == D2DERR_RECREATE_TARGET) {
            // Device loss (rare for a software render target, but a real
            // integration still has to handle it) - drop the render
            // targets/bitmaps so the next render() rebuilds them fresh
            // instead of drawing through a now-invalid target.
            impl_->renderTarget = nullptr;
            impl_->wicBitmap = nullptr;
            impl_->opaqueRenderTarget = nullptr;
            impl_->opaqueBitmap = nullptr;
            bufferWidth_ = 0;
            bufferHeight_ = 0;
            return;
        }
        if (FAILED(brushHr) || FAILED(endHr)) {
            return;
        }

        // Read the drawn pixels back out via IWICBitmap::Lock() - see
        // ensureRenderTarget()'s own comment on why this, not a caller-
        // supplied buffer, is WIC's real "get pixels out" mechanism.
        WICRect lockRect{0, 0, width, height};
        IWICBitmapLockPtr lock;
        HRESULT lockHr = bitmap->Lock(&lockRect, WICBitmapLockRead, &lock);
        if (FAILED(lockHr)) {
            return;
        }

        UINT stride = 0;
        HRESULT strideHr = lock->GetStride(&stride);
        UINT lockedBufferSize = 0;
        WICInProcPointer lockedData = nullptr;
        HRESULT dataHr = lock->GetDataPointer(&lockedBufferSize, &lockedData);
        if (FAILED(strideHr) || FAILED(dataHr) || lockedData == nullptr) {
            return;
        }

        // No copy: wraps the locked bitmap memory directly for the
        // duration of this call - lock stays alive (keeping the bitmap
        // locked) until it goes out of scope below. The transparent
        // bitmap is 32bpp top-down premultiplied BGRA - exactly
        // BL_FORMAT_PRGB32; the opaque one's alpha byte is undefined, so
        // it's XRGB32 (every pixel opaque, replacing what was there).
        BLImage textImage;
        textImage.create_from_data(width, height, opaque ? BL_FORMAT_XRGB32 : BL_FORMAT_PRGB32,
            lockedData, static_cast<intptr_t>(stride));

        ctx.save();
        ctx.blit_image(BLPoint(0, 0), textImage);
        ctx.restore();
        // lock unlocks the bitmap automatically at scope exit.
    }

    bool TextRenderer::ensureOpaqueRenderTarget(int width, int height) {
        if (impl_->opaqueRenderTarget != nullptr && width == opaqueWidth_ && height == opaqueHeight_) {
            return true;
        }
        // 32bpp BGR with the alpha ignored: an opaque target, the only kind Direct2D draws
        // ClearType text on.
        IWICBitmapPtr bitmap;
        if (FAILED(DirectWriteResources::wicFactory().CreateBitmap(static_cast<UINT>(width), static_cast<UINT>(height),
                GUID_WICPixelFormat32bppBGR, WICBitmapCacheOnDemand, &bitmap))) {
            return false;
        }
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        ID2D1RenderTargetPtr renderTarget;
        if (FAILED(DirectWriteResources::d2dFactory().CreateWicBitmapRenderTarget(bitmap.GetInterfacePtr(), props, &renderTarget))) {
            return false;
        }
        // ClearType only if the user has it on (Control Panel's ClearType Tuner), grayscale if not.
        UINT smoothing = 0;
        ::SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &smoothing, 0);
        renderTarget->SetTextAntialiasMode(smoothing == FE_FONTSMOOTHINGCLEARTYPE
            ? D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE : D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        impl_->opaqueBitmap = bitmap;
        impl_->opaqueRenderTarget = renderTarget;
        opaqueWidth_ = width;
        opaqueHeight_ = height;
        return true;
    }

    // One DirectWrite layout per visual line. A visual line is a line of the text (split at "\n", "\r\n" or a lone '\r';
    // a "\r\n" pair is one break) - or, where a collapsed TextFold hides text, the lines it joins:
    // the text before the fold, its placeholder, then the text after it. Segments map the
    // layout's characters back to the text. An edit re-lays out only the lines it touched, and
    // drawing touches only the visible ones. A layout takes about 2 KB: a line keeps its measurements, and its layout is
    // made again when it is drawn or hit-tested (layoutOf()).
    struct TextLayoutEngine::Impl {
        // A fold's stand-in, or an inlay (inlay: foldStart == foldEnd, its offset).
        struct Placeholder {
            std::size_t layoutStart = 0;
            std::size_t length = 0;
            std::size_t foldStart = 0;
            std::size_t foldEnd = 0;
            bool inlay = false;
            Color color;        // an inlay's text color
            Color background;   // an inlay's background
        };

        struct Line {
            std::size_t start = 0;       // the text offset the line starts at
            std::size_t length = 0;      // its span of the text (hidden text included), not counting the line break
            std::size_t terminator = 0;  // the break's length: 0 (the last line), 1 or 2
            bool terminatorIsCr = false; // a lone '\r' (else '\n' - or "\r\n", terminator 2)
            std::size_t textLine = 0;    // the line of the text it starts on
            std::size_t textLines = 1;   // how many lines of the text it shows (a collapsed fold joins several)
            float baseline = 0.0f;       // its first row's, from top
            float width = 0.0f;          // its widest row, trailing whitespace included
            float top = 0.0f;
            float height = 0.0f;
            std::u16string text;           // what's laid out: the visible text with placeholders
            std::vector<LayoutSegment> segments;
            std::vector<Placeholder> placeholders;
            std::vector<TextFontRun> fontRuns;   // in layout positions
            std::size_t layoutId = 0;      // another one each time it is laid out (Impl::nextLayoutId)

            std::size_t end() const { return start + length; }

            // A text offset's layout position; hidden text maps to the start of its placeholder.
            std::size_t toLayout(std::size_t offset) const {
                for (const LayoutSegment& segment : segments) {
                    if (offset >= segment.textStart && offset <= segment.textStart + segment.length) {
                        return segment.layoutStart + (offset - segment.textStart);
                    }
                }
                for (const Placeholder& placeholder : placeholders) {
                    if (offset > placeholder.foldStart && offset < placeholder.foldEnd) {
                        return placeholder.layoutStart;
                    }
                }
                return text.size();
            }

            // A layout position's text offset; inside a placeholder, the nearer edge of its fold.
            std::size_t toText(std::size_t layoutOffset) const {
                for (const Placeholder& placeholder : placeholders) {
                    if (layoutOffset > placeholder.layoutStart && layoutOffset < placeholder.layoutStart + placeholder.length) {
                        return (layoutOffset - placeholder.layoutStart) * 2 <= placeholder.length
                            ? placeholder.foldStart : placeholder.foldEnd;
                    }
                }
                for (const LayoutSegment& segment : segments) {
                    if (layoutOffset >= segment.layoutStart && layoutOffset <= segment.layoutStart + segment.length) {
                        return segment.textStart + (layoutOffset - segment.layoutStart);
                    }
                }
                return end();
            }
        };

        detail::LineList<Line> lines;
        TextFormatCache textFormat;
        IDWriteTextFormat* lastFormat = nullptr;
        std::size_t lastBuilt = 0;
        std::size_t fullLayouts = 0;
        std::size_t nextLayoutId = 1;
        float digitWidth = 0.0f;   // lastFormat's - tab stops are counted in it

        // What every line is laid out with.
        struct Shape {
            IDWriteTextFormatPtr format;
            float maxWidth = 0.0f;
            float maxHeight = 0.0f;
            bool wordWrap = true;
            float tabStop = 0.0f;
        };
        Shape shape;

        // What a line measures without a layout. In a font whose characters are all as wide as each other, printable ASCII
        // and tabs in one row are as wide as their columns: DirectWrite takes 2 to 3 us for a line, a large file has
        // millions. advance 0: not such a font.
        struct FixedPitch {
            float advance = 0.0f;
            float height = 0.0f;
            float baseline = 0.0f;
            bool styles = false;   // bold and italic measure the same
        };
        FixedPitch fixedPitch;   // lastFormat's

        static FixedPitch findFixedPitch(IDWriteTextFormat* format) {
            std::wstring all;
            for (wchar_t ch = L' '; ch <= L'~'; ++ch) {
                all += ch;
            }
            const DWRITE_TEXT_RANGE whole{ 0, static_cast<UINT32>(all.size()) };
            FixedPitch found;
            for (int style = 0; style < 4; ++style) {   // 1: bold, 2: italic, 3: both
                IDWriteTextLayoutPtr layout;
                if (FAILED(DirectWriteResources::dwriteFactory().CreateTextLayout(all.c_str(), whole.length, format, 100000.0f, 1000.0f, &layout))) {
                    return found;
                }
                layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                if ((style & 1) != 0) {
                    layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, whole);
                }
                if ((style & 2) != 0) {
                    layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, whole);
                }
                DWRITE_TEXT_METRICS metrics{};
                DWRITE_LINE_METRICS row{};
                UINT32 count = 0;
                if (FAILED(layout->GetMetrics(&metrics)) || FAILED(layout->GetLineMetrics(&row, 1, &count)) || count != 1
                        || metrics.height <= 0.0f || row.baseline <= 0.0f) {
                    return found;
                }
                layout->GetClusterMetrics(nullptr, 0, &count);   // fails: it only tells how many
                std::vector<DWRITE_CLUSTER_METRICS> clusters(count);
                if (FAILED(layout->GetClusterMetrics(clusters.data(), count, &count))) {
                    return found;
                }
                const float advance = metrics.widthIncludingTrailingWhitespace / static_cast<float>(all.size());
                for (const DWRITE_CLUSTER_METRICS& cluster : clusters) {
                    if (std::fabs(cluster.width - advance * static_cast<float>(cluster.length)) > 0.001f) {
                        return found;
                    }
                }
                if (style == 0) {
                    found = { advance, metrics.height, row.baseline, false };
                } else if (std::fabs(advance - found.advance) > 0.001f || metrics.height != found.height || row.baseline != found.baseline) {
                    return found;
                }
            }
            found.styles = true;
            return found;
        }

        // False: the line needs a layout.
        bool measureFixedPitch(Line& line, std::size_t tabWidth) const {
            if (fixedPitch.advance <= 0.0f || line.text.empty()) {
                return false;
            }
            for (const TextFontRun& run : line.fontRuns) {
                if (!run.fontName.empty() || run.fontSize > 0.0f || ((run.bold || run.italic) && !fixedPitch.styles)) {
                    return false;
                }
            }
            std::size_t column = 0;
            for (const char16_t ch : line.text) {
                if (ch >= u' ' && ch <= u'~') {
                    ++column;
                } else if (ch == u'\t' && tabWidth > 0) {
                    column += tabWidth - column % tabWidth;
                } else {
                    return false;
                }
            }
            const float width = static_cast<float>(column) * fixedPitch.advance;
            if (shape.wordWrap && width > shape.maxWidth - 1.0f) {
                return false;   // perhaps several rows
            }
            line.width = width;
            line.height = fixedPitch.height;
            line.baseline = fixedPitch.baseline;
            return true;
        }

        // The layouts made lately, by layoutId.
        struct Made {
            IDWriteTextLayoutPtr layout;
            std::vector<std::size_t> clusterStarts;   // layout positions, worked out when first asked for
        };
        static constexpr std::size_t kMaxMade = 512;   // several screens of lines
        mutable std::unordered_map<std::size_t, Made> made;

        // Null if DirectWrite fails.
        IDWriteTextLayoutPtr makeLayout(const Line& line) const {
            IDWriteTextLayoutPtr layout;
            if (FAILED(DirectWriteResources::dwriteFactory().CreateTextLayout(toWide(line.text), static_cast<UINT32>(line.text.size()),
                    shape.format.GetInterfacePtr(), shape.maxWidth, shape.maxHeight, &layout))) {
                return nullptr;
            }
            layout->SetWordWrapping(shape.wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
            if (shape.tabStop > 0.0f) {
                layout->SetIncrementalTabStop(shape.tabStop);
            }
            for (const TextFontRun& run : line.fontRuns) {
                const DWRITE_TEXT_RANGE range{ static_cast<UINT32>(run.start), static_cast<UINT32>(run.length) };
                if (run.bold) {
                    layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, range);
                }
                if (run.italic) {
                    layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range);
                }
                if (run.underline) {
                    layout->SetUnderline(TRUE, range);
                }
                if (run.strikethrough) {
                    layout->SetStrikethrough(TRUE, range);
                }
                if (!run.fontName.empty()) {
                    layout->SetFontFamilyName(utf8ToWide(run.fontName).c_str(), range);
                }
                if (run.fontSize > 0.0f) {
                    layout->SetFontSize(run.fontSize, range);
                }
            }
            return layout;
        }

        // The line's, or null. Good until the next call; its layout, for as long as a copy of the pointer is kept.
        Made* madeFor(const Line& line) const {
            const auto found = made.find(line.layoutId);
            if (found != made.end()) {
                return &found->second;
            }
            IDWriteTextLayoutPtr layout = makeLayout(line);
            if (layout == nullptr) {
                return nullptr;
            }
            return &keep(line.layoutId, layout);
        }

        Made& keep(std::size_t layoutId, const IDWriteTextLayoutPtr& layout) const {
            if (made.size() >= kMaxMade) {
                made.clear();
            }
            Made& added = made[layoutId];
            added.layout = layout;
            return added;
        }

        IDWriteTextLayoutPtr layoutOf(const Line& line) const {
            const Made* of = madeFor(line);
            return of != nullptr ? of->layout : nullptr;
        }

        // Where the line's clusters start; good until the next madeFor().
        const std::vector<std::size_t>& clusters(const Line& line) const {
            static const std::vector<std::size_t> kNone;
            Made* of = line.text.empty() ? nullptr : madeFor(line);
            if (of == nullptr) {
                return kNone;
            }
            std::vector<std::size_t>& starts = of->clusterStarts;
            if (!starts.empty()) {
                return starts;
            }
            UINT32 count = 0;
            of->layout->GetClusterMetrics(nullptr, 0, &count);
            std::vector<DWRITE_CLUSTER_METRICS> metrics(count);
            if (count == 0 || FAILED(of->layout->GetClusterMetrics(metrics.data(), count, &count))) {
                return starts;
            }
            const std::u16string& text = line.text;
            std::size_t at = 0;
            for (UINT32 i = 0; i < count; ++i) {
                const std::size_t clusterEnd = at + metrics[i].length;
                starts.push_back(at);
                for (++at; at < clusterEnd && at < text.size(); ++at) {
                    if (isPlainLetter(text[at - 1]) && isPlainLetter(text[at])) {
                        starts.push_back(at);
                    }
                }
                at = clusterEnd;
            }
            return starts;
        }

        void appendRangeRects(const Line& line, std::size_t layoutStart, std::size_t length, std::vector<Rect>& out) const {
            const IDWriteTextLayoutPtr layout = layoutOf(line);
            if (layout == nullptr) {
                return;
            }
            UINT32 count = 0;
            layout->HitTestTextRange(static_cast<UINT32>(layoutStart), static_cast<UINT32>(length),
                0.0f, line.top, nullptr, 0, &count);
            if (count == 0) {
                return;
            }
            std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
            if (SUCCEEDED(layout->HitTestTextRange(static_cast<UINT32>(layoutStart), static_cast<UINT32>(length),
                    0.0f, line.top, metrics.data(), count, &count))) {
                for (UINT32 m = 0; m < count; ++m) {
                    out.emplace_back(metrics[m].left, metrics[m].top, metrics[m].width, metrics[m].height);
                }
            }
        }
    };

    TextLayoutEngine::TextLayoutEngine() : impl_(std::make_unique<Impl>()) {}

    TextLayoutEngine::~TextLayoutEngine() = default;

    // Defined after TextLayoutEngine::Impl, which it reaches into (TextRenderer is a friend).
    void TextRenderer::render(BLContext& ctx, int width, int height, const TextLayoutEngine& layout,
            const Color& textColor, float scrollOffsetY, const std::vector<TextColorRun>& colorRuns, const Color& foldColor) {
        const auto& lines = layout.impl_->lines;
        if (lines.empty()) {
            return;
        }
        std::vector<LayoutPiece> pieces;
        std::vector<IDWriteTextLayoutPtr> drawn;   // keeps the pieces' layouts
        for (std::size_t i = layout.impl_->lines.forY(scrollOffsetY);
                i < lines.size() && lines[i].top < scrollOffsetY + static_cast<float>(height); ++i) {
            drawn.push_back(layout.impl_->layoutOf(lines[i]));
            if (drawn.back() == nullptr) {
                continue;
            }
            LayoutPiece piece{ drawn.back().GetInterfacePtr(), lines[i].top, lines[i].text.size(), lines[i].segments, {} };
            for (const TextLayoutEngine::Impl::Placeholder& placeholder : lines[i].placeholders) {
                const LayoutSegment segment{ placeholder.foldStart, placeholder.layoutStart, placeholder.length };
                if (placeholder.inlay) {
                    piece.inlays.emplace_back(segment, placeholder.color);
                } else {
                    piece.placeholders.push_back(segment);
                }
            }
            pieces.push_back(std::move(piece));
        }
        drawLayouts(ctx, width, height, pieces, textColor, scrollOffsetY, colorRuns, foldColor);
    }

    bool TextLayoutEngine::update(const TextStorage& storage, const EditedRuns<TextFontRun>& fontRuns, const Font& font, float maxWidth,
            float maxHeight, bool wordWrap, const std::vector<TextFold>& folds, std::size_t tabWidth,
            const std::vector<TextInlay>& inlays) {
        IDWriteTextFormat* format = impl_->textFormat.resolve(font);
        if (format == nullptr) {
            return false;
        }

        const PieceTree snapshot = storage.snapshot();
        const std::size_t textSize = snapshot.length();

        // Only collapsed folds matter here, outermost first where they start together.
        std::vector<TextFold> collapsed;
        for (const TextFold& fold : folds) {
            if (fold.collapsed && fold.length > 0 && fold.start < textSize) {
                collapsed.push_back(fold);
            }
        }
        std::sort(collapsed.begin(), collapsed.end(), [](const TextFold& a, const TextFold& b) {
            return a.start != b.start ? a.start < b.start : a.length > b.length;
        });
        std::vector<TextInlay> sortedInlays;
        for (const TextInlay& inlay : inlays) {
            if (!inlay.text.empty() && inlay.offset <= textSize) {
                sortedInlays.push_back(inlay);
            }
        }
        std::stable_sort(sortedInlays.begin(), sortedInlays.end(),
            [](const TextInlay& a, const TextInlay& b) { return a.offset < b.offset; });

        // Without wrapping the layouts do not depend on the area's size (alignment is applied when drawing), so a
        // resize - say, dragging a splitter - must not throw every line's DirectWrite layout away.
        const bool sizeMatters = wordWrap;
        const bool sameShape = format == impl_->lastFormat
            && (!sizeMatters || (lastMaxWidth_ == maxWidth && lastMaxHeight_ == maxHeight))
            && lastWordWrap_ == wordWrap
            && lastTabWidth_ == tabWidth;
        const bool canKeepLines = sameShape && !impl_->lines.empty();
        const bool sameText = canKeepLines && snapshot.equals(lastText_);
        const bool sameStandIns = lastFolds_ == collapsed && lastInlays_ == sortedInlays;
        if (sameText && sameStandIns && fontRuns.sameAs(lastFontRuns_)) {
            impl_->lastBuilt = 0;   // nothing was laid out this time
            return true;
        }

        if (format != impl_->lastFormat || impl_->digitWidth <= 0.0f) {
            impl_->digitWidth = 0.0f;
            IDWriteTextLayoutPtr digits;
            if (SUCCEEDED(DirectWriteResources::dwriteFactory().CreateTextLayout(L"0000", 4, format, 10000.0f, 1000.0f, &digits))) {
                DWRITE_TEXT_METRICS metrics{};
                if (SUCCEEDED(digits->GetMetrics(&metrics))) {
                    impl_->digitWidth = metrics.widthIncludingTrailingWhitespace / 4.0f;
                }
            }
            impl_->fixedPitch = Impl::findFixedPitch(format);
        }
        impl_->shape = { format, maxWidth, maxHeight, wordWrap, tabWidth > 0 ? static_cast<float>(tabWidth) * impl_->digitWidth : 0.0f };

        impl_->lastBuilt = 0;
        // Measures a line, from its text and font runs.
        bool failed = false;
        float emptyLineHeight = 0.0f;   // an empty layout can report 0 - use one space's line height
        Impl::Line emptyLine;           // measured: they all are the same
        auto layOut = [&](Impl::Line& line) {
            const bool noText = line.text.empty() && line.fontRuns.empty();
            if (noText && emptyLine.layoutId != 0) {
                line.height = emptyLine.height;
                line.width = emptyLine.width;
                line.baseline = emptyLine.baseline;
            }
            if ((noText && emptyLine.layoutId != 0) || impl_->measureFixedPitch(line, tabWidth)) {
                line.layoutId = impl_->nextLayoutId++;
                ++impl_->lastBuilt;
                return;
            }
            const IDWriteTextLayoutPtr layout = impl_->makeLayout(line);
            if (layout == nullptr) {
                failed = true;
                return;
            }
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            line.height = metrics.height;
            line.width = metrics.widthIncludingTrailingWhitespace;
            if (line.height <= 0.0f) {
                if (emptyLineHeight <= 0.0f) {
                    IDWriteTextLayoutPtr space;
                    if (SUCCEEDED(DirectWriteResources::dwriteFactory().CreateTextLayout(
                            L" ", 1, format, maxWidth, maxHeight, &space))) {
                        DWRITE_TEXT_METRICS spaceMetrics{};
                        space->GetMetrics(&spaceMetrics);
                        emptyLineHeight = spaceMetrics.height;
                    }
                }
                line.height = emptyLineHeight;
            }
            DWRITE_LINE_METRICS firstRow{};
            UINT32 rowCount = 0;
            layout->GetLineMetrics(&firstRow, 1, &rowCount);
            line.baseline = rowCount > 0 && firstRow.baseline > 0.0f ? firstRow.baseline : line.height * 0.8f;
            line.layoutId = impl_->nextLayoutId++;
            if (!line.fontRuns.empty()) {
                // DirectWrite drops a font no layout uses, and loading an italic one again takes longer than the line.
                impl_->keep(line.layoutId, layout);
            }
            if (noText) {
                emptyLine = line;
            }
            ++impl_->lastBuilt;
        };

        // Builds lines (no DirectWrite yet) from text offset from, a line's start,
        // until one would start at stopAt or past it, or the text ends. Returns where it stopped.
        auto build = [&](std::size_t from, std::size_t stopAt, std::vector<Impl::Line>& out) {
            std::size_t nextFold = static_cast<std::size_t>(std::lower_bound(collapsed.begin(), collapsed.end(), from,
                [](const TextFold& fold, std::size_t offset) { return fold.start < offset; }) - collapsed.begin());
            std::size_t nextInlay = static_cast<std::size_t>(std::lower_bound(sortedInlays.begin(), sortedInlays.end(), from,
                [](const TextInlay& inlay, std::size_t offset) { return inlay.offset < offset; }) - sortedInlays.begin());
            const std::vector<TextFontRun> runs = fontRuns.touching(from, stopAt);
            const detail::FontRunList sortedRuns = detail::sortedFontRuns(runs);
            detail::FontRunSweep runSweep(sortedRuns);
            std::size_t pos = from;
            bool done = false;
            while (!done && pos < stopAt) {
                Impl::Line line;
                line.start = pos;
                while (true) {
                    std::size_t breakLength = 0;
                    const std::size_t lineBreak = storage.findLineBreak(pos, &breakLength);
                    const std::size_t end = lineBreak == TextStorage::npos ? textSize : lineBreak;
                    while (nextFold < collapsed.size() && collapsed[nextFold].start < pos) {
                        ++nextFold;   // inside text an earlier fold already hides
                    }
                    while (nextInlay < sortedInlays.size() && sortedInlays[nextInlay].offset < pos) {
                        ++nextInlay;   // likewise
                    }
                    const bool foldNext = nextFold < collapsed.size() && collapsed[nextFold].start <= end;
                    if (nextInlay < sortedInlays.size() && sortedInlays[nextInlay].offset <= end
                            && (!foldNext || sortedInlays[nextInlay].offset <= collapsed[nextFold].start)) {
                        const TextInlay& inlay = sortedInlays[nextInlay++];
                        line.segments.push_back({ pos, line.text.size(), inlay.offset - pos });
                        storage.appendTo(TextRange(pos, inlay.offset - pos), line.text);
                        Impl::Placeholder stand{ line.text.size(), inlay.text.size(), inlay.offset, inlay.offset };
                        stand.inlay = true;
                        stand.color = inlay.color;
                        stand.background = inlay.background;
                        line.placeholders.push_back(stand);
                        line.text += inlay.text;
                        pos = inlay.offset;
                        continue;
                    }
                    if (foldNext) {
                        const TextFold& fold = collapsed[nextFold++];
                        const std::size_t foldEnd = fold.start + fold.length < textSize ? fold.start + fold.length : textSize;
                        line.segments.push_back({ pos, line.text.size(), fold.start - pos });
                        storage.appendTo(TextRange(pos, fold.start - pos), line.text);
                        line.placeholders.push_back({ line.text.size(), fold.placeholder.size(), fold.start, foldEnd });
                        line.text += fold.placeholder;
                        line.textLines += storage.countLineBreaks(TextRange(fold.start, foldEnd - fold.start));
                        pos = foldEnd;
                        continue;
                    }
                    line.segments.push_back({ pos, line.text.size(), end - pos });
                    storage.appendTo(TextRange(pos, end - pos), line.text);
                    line.length = end - line.start;
                    line.terminator = lineBreak == TextStorage::npos ? 0 : breakLength;
                    line.terminatorIsCr = lineBreak != TextStorage::npos && storage.at(lineBreak) == u'\r';
                    done = lineBreak == TextStorage::npos;
                    pos = done ? std::u16string::npos : lineBreak + breakLength;
                    break;
                }

                runSweep.lineRuns(line.segments, line.fontRuns);
                out.push_back(std::move(line));
            }
            return pos;
        };

        // An edit: only the lines it touched. Then the lines whose font runs are different now (after an edit: any but the
        // rebuilt ones, which have theirs).
        detail::LineList<Impl::Line>& lines = impl_->lines;
        detail::EditSpan edit{ textSize, textSize, textSize };
        bool keptLines = sameText && sameStandIns;
        if (canKeepLines && !sameText) {
            const auto buildAndLayOut = [&](std::size_t from, std::size_t stopAt, std::vector<Impl::Line>& out) {
                const std::size_t reached = build(from, stopAt, out);
                std::for_each(out.begin(), out.end(), layOut);
                return reached;
            };
            keptLines = detail::replaceEditedLines(lines, lastText_, { lastFolds_, lastInlays_ },
                snapshot, { collapsed, sortedInlays }, buildAndLayOut, edit);
        }
        if (keptLines) {
            keptLines = detail::updateFontRuns(lines, lastFontRuns_, fontRuns, edit, layOut);
        }

        if (!keptLines) {
            ++impl_->fullLayouts;
            std::vector<Impl::Line> fresh;
            // Line's move is not noexcept (_com_ptr_t has none), so growing the vector would deep-copy every line.
            fresh.reserve(storage.countLineBreaks(TextRange(0, textSize)) + 1);
            build(0, std::u16string::npos, fresh);

            // Keep the layouts of unchanged lines (same laid-out text and styling), matched from
            // the front and the back.
            const detail::LineList<Impl::Line>& old = lines;
            auto unchanged = [](const Impl::Line& a, const Impl::Line& b) { return a.text == b.text && a.fontRuns == b.fontRuns; };
            auto reuse = [](Impl::Line& into, const Impl::Line& from) {
                into.layoutId = from.layoutId;
                into.width = from.width;
                into.height = from.height;
                into.baseline = from.baseline;
            };
            if (sameShape) {
                std::size_t prefix = 0;
                while (prefix < old.size() && prefix < fresh.size() && unchanged(old[prefix], fresh[prefix])) {
                    reuse(fresh[prefix], old[prefix]);
                    ++prefix;
                }
                std::size_t suffix = 0;
                while (suffix < old.size() - prefix && suffix < fresh.size() - prefix
                        && unchanged(old[old.size() - 1 - suffix], fresh[fresh.size() - 1 - suffix])) {
                    reuse(fresh[fresh.size() - 1 - suffix], old[old.size() - 1 - suffix]);
                    ++suffix;
                }
            }
            for (Impl::Line& line : fresh) {
                if (line.layoutId == 0) {
                    layOut(line);
                }
            }
            lines.assign(std::move(fresh));
        }
        if (failed) {
            lines.clear();
            impl_->made.clear();
            lastText_.clear();
            return false;
        }
        lines.update();

        impl_->lastFormat = format;   // shape keeps it
        lastText_ = snapshot;
        lastMaxWidth_ = maxWidth;
        lastMaxHeight_ = maxHeight;
        lastWordWrap_ = wordWrap;
        lastFontRuns_ = fontRuns;
        lastFolds_ = std::move(collapsed);
        lastInlays_ = std::move(sortedInlays);
        lastTabWidth_ = tabWidth;
        return true;
    }

    std::vector<Rect> TextLayoutEngine::hitTestRange(const TextRange& range) const {
        std::vector<Rect> result;
        const auto& lines = impl_->lines;
        if (lines.empty() || range.length() == 0) {
            return result;
        }
        for (std::size_t i = impl_->lines.forOffset(range.start()); i < lines.size() && lines[i].start < range.end(); ++i) {
            const Impl::Line& line = lines[i];
            for (const LayoutSegment& segment : line.segments) {
                const std::size_t segmentEnd = segment.textStart + segment.length;
                const std::size_t from = range.start() > segment.textStart ? range.start() : segment.textStart;
                const std::size_t to = range.end() < segmentEnd ? range.end() : segmentEnd;
                if (to > from) {
                    impl_->appendRangeRects(line, segment.layoutStart + (from - segment.textStart), to - from, result);
                }
            }
            // A range reaching into hidden text covers its placeholder.
            for (const Impl::Placeholder& placeholder : line.placeholders) {
                if (!placeholder.inlay && range.start() < placeholder.foldEnd && range.end() > placeholder.foldStart && placeholder.length > 0) {
                    impl_->appendRangeRects(line, placeholder.layoutStart, placeholder.length, result);
                }
            }
            // The line break itself, when the range runs through it - a sliver at the line's end,
            // as a single whole-document layout would show it.
            if (line.terminator > 0 && range.start() <= line.end() && range.end() > line.end()) {
                FLOAT x = 0.0f;
                FLOAT y = 0.0f;
                DWRITE_HIT_TEST_METRICS metrics{};
                const IDWriteTextLayoutPtr layout = impl_->layoutOf(line);
                if (layout != nullptr && SUCCEEDED(layout->HitTestTextPosition(static_cast<UINT32>(line.text.size()), FALSE, &x, &y, &metrics))) {
                    result.emplace_back(x, line.top + y, metrics.height * 0.3f, metrics.height);
                }
            }
        }
        return result;
    }

    void TextLayoutEngine::hitTestPosition(const TextPosition& position, Point& outTopLeft, float& outHeight) const {
        outTopLeft = Point();
        outHeight = 0.0f;
        if (impl_->lines.empty() || !position.isValid()) {
            return;
        }
        const Impl::Line& line = impl_->lines[impl_->lines.forOffset(position.offset())];
        FLOAT pointX = 0.0f;
        FLOAT pointY = 0.0f;
        DWRITE_HIT_TEST_METRICS metrics{};
        const IDWriteTextLayoutPtr layout = impl_->layoutOf(line);
        if (layout == nullptr || FAILED(layout->HitTestTextPosition(static_cast<UINT32>(line.toLayout(position.offset())),
                FALSE, &pointX, &pointY, &metrics))) {
            return;
        }
        outTopLeft = Point(pointX, line.top + pointY);
        outHeight = metrics.height;
    }

    TextPosition TextLayoutEngine::hitTestPoint(const Point& localPoint) const {
        if (impl_->lines.empty()) {
            return TextPosition();
        }
        const Impl::Line& line = impl_->lines[impl_->lines.forY(localPoint.y)];
        BOOL isTrailingHit = FALSE;
        BOOL isInside = FALSE;
        DWRITE_HIT_TEST_METRICS metrics{};
        const IDWriteTextLayoutPtr layout = impl_->layoutOf(line);
        if (layout == nullptr || FAILED(layout->HitTestPoint(localPoint.x, localPoint.y - line.top, &isTrailingHit, &isInside, &metrics))) {
            return TextPosition();
        }
        std::size_t layoutOffset = metrics.textPosition;
        if (isTrailingHit) {
            layoutOffset += metrics.length;
        }
        return TextPosition(line.toText(layoutOffset < line.text.size() ? layoutOffset : line.text.size()));
    }

    TextRange TextLayoutEngine::lineRange(const TextPosition& position) const {
        if (impl_->lines.empty() || !position.isValid()) {
            return TextRange();
        }
        const Impl::Line& line = impl_->lines[impl_->lines.forOffset(position.offset())];
        const std::size_t local = line.toLayout(position.offset());

        // The wrapped row within the line - what Home/End move across.
        const IDWriteTextLayoutPtr layout = impl_->layoutOf(line);
        if (layout == nullptr) {
            return TextRange(line.start, line.length);
        }
        UINT32 rowCount = 0;
        layout->GetLineMetrics(nullptr, 0, &rowCount);
        std::vector<DWRITE_LINE_METRICS> rows(rowCount);
        if (rowCount == 0 || FAILED(layout->GetLineMetrics(rows.data(), rowCount, &rowCount))) {
            return TextRange(line.start, line.length);
        }
        std::size_t rowStart = 0;
        for (UINT32 r = 0; r < rowCount; ++r) {
            const std::size_t rowEnd = rowStart + rows[r].length;
            if (local < rowEnd || r + 1 == rowCount) {
                const std::size_t from = line.toText(rowStart);
                const std::size_t to = line.toText(rowEnd - rows[r].newlineLength);
                return TextRange(from, to > from ? to - from : 0);
            }
            rowStart = rowEnd;
        }
        return TextRange(line.start, line.length);
    }

    std::size_t TextLayoutEngine::nextCluster(const TextStorage& storage, std::size_t offset) const {
        const std::size_t length = storage.length();
        if (offset >= length) {
            return length;
        }
        if (impl_->lines.empty() || lastText_.length() != length) {
            return storage.nextCaretStop(offset);
        }
        const Impl::Line& line = impl_->lines[impl_->lines.forOffset(offset)];
        if (offset >= line.end()) {
            const std::size_t lineBreakEnd = line.end() + line.terminator;
            return lineBreakEnd > offset ? lineBreakEnd : storage.nextCaretStop(offset);
        }
        for (const LayoutSegment& segment : line.segments) {
            if (offset < segment.textStart || offset >= segment.textStart + segment.length) {
                continue;
            }
            const std::vector<std::size_t>& starts = impl_->clusters(line);
            if (starts.empty()) {
                break;
            }
            const std::size_t segmentEnd = segment.layoutStart + segment.length;
            auto next = std::upper_bound(starts.begin(), starts.end(), segment.layoutStart + (offset - segment.textStart));
            while (next != starts.end() && *next < segmentEnd && !isCaretStop(storage, segment.textStart + (*next - segment.layoutStart))) {
                ++next;
            }
            const std::size_t to = next == starts.end() || *next > segmentEnd ? segmentEnd : *next;
            return segment.textStart + (to - segment.layoutStart);
        }
        return storage.nextCaretStop(offset);
    }

    std::size_t TextLayoutEngine::previousCluster(const TextStorage& storage, std::size_t offset) const {
        const std::size_t length = storage.length();
        offset = offset < length ? offset : length;
        if (offset == 0) {
            return 0;
        }
        if (impl_->lines.empty() || lastText_.length() != length) {
            return storage.previousCaretStop(offset);
        }
        const std::size_t index = impl_->lines.forOffset(offset);
        const Impl::Line& line = impl_->lines[index];
        if (offset == line.start && index > 0) {
            return impl_->lines[index - 1].end();
        }
        if (offset > line.end()) {
            return line.end();
        }
        for (const LayoutSegment& segment : line.segments) {
            if (offset <= segment.textStart || offset > segment.textStart + segment.length) {
                continue;
            }
            const std::vector<std::size_t>& starts = impl_->clusters(line);
            auto at = std::lower_bound(starts.begin(), starts.end(), segment.layoutStart + (offset - segment.textStart));
            if (at == starts.begin()) {
                break;
            }
            while (at - 1 != starts.begin() && *(at - 1) > segment.layoutStart
                    && !isCaretStop(storage, segment.textStart + (*(at - 1) - segment.layoutStart))) {
                --at;
            }
            const std::size_t from = *(at - 1) < segment.layoutStart ? segment.layoutStart : *(at - 1);
            return segment.textStart + (from - segment.layoutStart);
        }
        return storage.previousCaretStop(offset);
    }

    float TextLayoutEngine::contentHeight() const {
        return impl_->lines.height();
    }

    float TextLayoutEngine::contentWidth() const {
        return impl_->lines.width();
    }

    std::vector<Rect> TextLayoutEngine::placeholderRects(float top, float bottom) const {
        std::vector<Rect> result;
        const auto& lines = impl_->lines;
        if (lines.empty()) {
            return result;
        }
        for (std::size_t i = impl_->lines.forY(top); i < lines.size() && lines[i].top < bottom; ++i) {
            for (const Impl::Placeholder& placeholder : lines[i].placeholders) {
                if (placeholder.length > 0 && !placeholder.inlay) {
                    impl_->appendRangeRects(lines[i], placeholder.layoutStart, placeholder.length, result);
                }
            }
        }
        return result;
    }

    std::vector<InlayRect> TextLayoutEngine::inlayRects(float top, float bottom) const {
        std::vector<InlayRect> result;
        const auto& lines = impl_->lines;
        if (lines.empty()) {
            return result;
        }
        std::vector<Rect> rects;
        for (std::size_t i = impl_->lines.forY(top); i < lines.size() && lines[i].top < bottom; ++i) {
            for (const Impl::Placeholder& placeholder : lines[i].placeholders) {
                if (!placeholder.inlay) {
                    continue;
                }
                rects.clear();
                impl_->appendRangeRects(lines[i], placeholder.layoutStart, placeholder.length, rects);
                for (const Rect& rect : rects) {
                    result.push_back(InlayRect{ rect, placeholder.color, placeholder.background });
                }
            }
        }
        return result;
    }

    bool TextLayoutEngine::foldAtPoint(const Point& localPoint, std::size_t& outFoldStart) const {
        if (impl_->lines.empty()) {
            return false;
        }
        const Impl::Line& line = impl_->lines[impl_->lines.forY(localPoint.y)];
        if (line.placeholders.empty() || localPoint.y < line.top || localPoint.y >= line.top + line.height) {
            return false;
        }
        BOOL isTrailingHit = FALSE;
        BOOL isInside = FALSE;
        DWRITE_HIT_TEST_METRICS metrics{};
        const IDWriteTextLayoutPtr layout = impl_->layoutOf(line);
        if (layout == nullptr || FAILED(layout->HitTestPoint(localPoint.x, localPoint.y - line.top, &isTrailingHit, &isInside, &metrics))
                || !isInside) {
            return false;
        }
        for (const Impl::Placeholder& placeholder : line.placeholders) {
            if (metrics.textPosition >= placeholder.layoutStart && metrics.textPosition < placeholder.layoutStart + placeholder.length) {
                if (placeholder.inlay) {
                    return false;   // not a fold
                }
                outFoldStart = placeholder.foldStart;
                return true;
            }
        }
        return false;
    }

    std::size_t TextLayoutEngine::lineCount() const { return impl_->lines.size(); }
    std::size_t TextLayoutEngine::lineStart(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].start : 0; }
    std::size_t TextLayoutEngine::lineLength(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].length : 0; }
    float TextLayoutEngine::lineTop(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].top : 0.0f; }
    float TextLayoutEngine::lineHeight(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].height : 0.0f; }
    std::size_t TextLayoutEngine::lineAt(std::size_t offset) const { return impl_->lines.empty() ? 0 : impl_->lines.forOffset(offset); }
    std::size_t TextLayoutEngine::lineAtY(float y) const { return impl_->lines.empty() ? 0 : impl_->lines.forY(y); }
    std::size_t TextLayoutEngine::lineNumber(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].textLine : 0; }
    float TextLayoutEngine::lineBaseline(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].baseline : 0.0f; }
    std::size_t TextLayoutEngine::layoutsBuiltLastUpdate() const { return impl_->lastBuilt; }
    std::size_t TextLayoutEngine::fullLayouts() const { return impl_->fullLayouts; }

    TextLayoutEngine::LineContent TextLayoutEngine::lineContent(std::size_t line) const {
        if (line >= impl_->lines.size()) {
            return LineContent();
        }
        const Impl::Line& from = impl_->lines[line];
        return LineContent{ from.text, from.segments, from.fontRuns, from.layoutId };
    }

    std::vector<WhitespaceMark> TextLayoutEngine::whitespaceMarks(float top, float bottom) const {
        std::vector<WhitespaceMark> marks;
        const auto& lines = impl_->lines;
        if (lines.empty()) {
            return marks;
        }
        auto mark = [&marks, this](const Impl::Line& line, std::size_t layoutOffset, WhitespaceKind kind, bool zeroWidth) {
            FLOAT x = 0.0f;
            FLOAT y = 0.0f;
            DWRITE_HIT_TEST_METRICS metrics{};
            const IDWriteTextLayoutPtr layout = impl_->layoutOf(line);
            if (layout != nullptr && SUCCEEDED(layout->HitTestTextPosition(static_cast<UINT32>(layoutOffset), FALSE, &x, &y, &metrics))) {
                marks.push_back({ kind, Rect(x, line.top + y, zeroWidth ? 0.0f : metrics.width, metrics.height) });
            }
        };
        for (std::size_t i = impl_->lines.forY(top); i < lines.size() && lines[i].top < bottom; ++i) {
            const Impl::Line& line = lines[i];
            for (const LayoutSegment& segment : line.segments) {   // placeholders aren't text
                for (std::size_t k = 0; k < segment.length; ++k) {
                    const std::size_t at = segment.layoutStart + k;
                    const char16_t ch = line.text[at];
                    if (ch == u' ') {
                        mark(line, at, WhitespaceKind::Space, false);
                    } else if (ch == u'\t') {
                        mark(line, at, WhitespaceKind::Tab, false);
                    }
                }
            }
            if (line.terminator > 0) {
                mark(line, line.text.size(),
                    line.terminator == 2 ? WhitespaceKind::CarriageReturnLineFeed
                        : line.terminatorIsCr ? WhitespaceKind::CarriageReturn : WhitespaceKind::LineFeed, true);
            }
        }
        return marks;
    }

}

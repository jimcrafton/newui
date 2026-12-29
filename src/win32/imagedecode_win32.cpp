// The Windows half of decodeImage: WIC reads the file and converts its colour profile to sRGB.
#include "../imagedecode_platform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")

namespace newui::detail {

    namespace {

        using Microsoft::WRL::ComPtr;

        // COM for the length of one decode, on whatever thread it runs.
        class ComScope {
        public:
            ComScope() : entered_(SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
            ~ComScope() {
                if (entered_) {
                    ::CoUninitialize();
                }
            }
            ComScope(const ComScope&) = delete;
            ComScope& operator=(const ComScope&) = delete;

        private:
            bool entered_;
        };

        int orientationOf(IWICBitmapFrameDecode* frame) {
            ComPtr<IWICMetadataQueryReader> facts;
            if (FAILED(frame->GetMetadataQueryReader(&facts))) {
                return 1;
            }
            int orientation = 1;
            PROPVARIANT value;
            ::PropVariantInit(&value);
            if (SUCCEEDED(facts->GetMetadataByName(L"System.Photo.Orientation", &value)) && value.vt == VT_UI2) {
                orientation = int(value.uiVal);
            }
            ::PropVariantClear(&value);
            return orientation;
        }

        bool saysSrgb(IWICColorContext* context) {
            WICColorContextType type = WICColorContextUninitialized;
            if (FAILED(context->GetType(&type))) {
                return true;
            }
            if (type == WICColorContextExifColorSpace) {
                UINT space = 0;
                return FAILED(context->GetExifColorSpace(&space)) || space != 2;   // 2: Adobe RGB
            }
            if (type != WICColorContextProfile) {
                return true;
            }
            UINT size = 0;
            if (FAILED(context->GetProfileBytes(0, nullptr, &size)) || size == 0) {
                return true;
            }
            std::vector<BYTE> profile(size);
            if (FAILED(context->GetProfileBytes(size, profile.data(), &size))) {
                return true;
            }
            const std::string narrow = "sRGB IEC61966";
            std::string wide;   // version 4 profiles have their name in big-endian UTF-16
            for (const char c : narrow) {
                wide += '\0';
                wide += c;
            }
            return std::search(profile.begin(), profile.end(), narrow.begin(), narrow.end()) != profile.end() ||
                   std::search(profile.begin(), profile.end(), wide.begin(), wide.end()) != profile.end();
        }

        // The frame's own colour profile; null when it has none or its colours are sRGB already.
        ComPtr<IWICColorContext> profileOf(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame) {
            UINT count = 0;
            if (FAILED(frame->GetColorContexts(0, nullptr, &count)) || count == 0) {
                return nullptr;
            }
            std::vector<ComPtr<IWICColorContext>> contexts(count);
            std::vector<IWICColorContext*> plain;
            for (ComPtr<IWICColorContext>& context : contexts) {
                if (FAILED(factory->CreateColorContext(&context))) {
                    return nullptr;
                }
                plain.push_back(context.Get());
            }
            if (FAILED(frame->GetColorContexts(count, plain.data(), &count))) {
                return nullptr;
            }
            // A JPEG has both its EXIF colour space and its profile; the profile counts.
            for (UINT i = 0; i < count; ++i) {
                WICColorContextType type = WICColorContextUninitialized;
                if (SUCCEEDED(contexts[i]->GetType(&type)) && type == WICColorContextProfile) {
                    return saysSrgb(contexts[i].Get()) ? nullptr : contexts[i];
                }
            }
            return count == 0 || saysSrgb(contexts[0].Get()) ? nullptr : contexts[0];
        }

        ComPtr<IWICBitmapSource> converted(IWICImagingFactory* factory, IWICBitmapSource* source, REFWICPixelFormatGUID format) {
            ComPtr<IWICFormatConverter> converter;
            if (FAILED(factory->CreateFormatConverter(&converter)) ||
                FAILED(converter->Initialize(source, format, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                return nullptr;
            }
            return converter;
        }

        ComPtr<IWICBitmapSource> inSrgb(IWICImagingFactory* factory, IWICBitmapSource* source, IWICColorContext* profile) {
            ComPtr<IWICColorContext> srgb;
            ComPtr<IWICColorTransform> transform;
            if (FAILED(factory->CreateColorContext(&srgb)) || FAILED(srgb->InitializeFromExifColorSpace(1)) ||
                FAILED(factory->CreateColorTransformer(&transform)) ||
                FAILED(transform->Initialize(source, profile, srgb.Get(), GUID_WICPixelFormat32bppBGRA))) {
                return nullptr;
            }
            return transform;
        }

        bool isColourless(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame) {
            WICPixelFormatGUID format;
            ComPtr<IWICComponentInfo> info;
            ComPtr<IWICPixelFormatInfo> pixels;
            UINT channels = 0;
            return SUCCEEDED(frame->GetPixelFormat(&format)) && SUCCEEDED(factory->CreateComponentInfo(format, &info)) && SUCCEEDED(info.As(&pixels)) &&
                   SUCCEEDED(pixels->GetChannelCount(&channels)) && channels == 1;
        }

        bool isCmyk(IWICBitmapFrameDecode* frame) {
            WICPixelFormatGUID format;
            return SUCCEEDED(frame->GetPixelFormat(&format)) &&
                   (format == GUID_WICPixelFormat32bppCMYK || format == GUID_WICPixelFormat64bppCMYK || format == GUID_WICPixelFormat40bppCMYKAlpha ||
                    format == GUID_WICPixelFormat80bppCMYKAlpha);
        }

        bool read(IWICImagingFactory* factory, IWICBitmapSource* source, UINT width, UINT height, BLImage& out) {
            const ComPtr<IWICBitmapSource> pixels = converted(factory, source, GUID_WICPixelFormat32bppPBGRA);
            BLImageData to;
            return pixels != nullptr && out.create(int(width), int(height), BL_FORMAT_PRGB32) == BL_SUCCESS && out.make_mutable(&to) == BL_SUCCESS &&
                   to.stride > 0 && std::uint64_t(to.stride) * height <= 0xFFFFFFFFull &&
                   SUCCEEDED(pixels->CopyPixels(nullptr, UINT(to.stride), UINT(to.stride) * height, static_cast<BYTE*>(to.pixel_data)));
        }

        // The first frame of a file's bytes, with what it needs to stay alive.
        struct Opened {
            ComPtr<IWICImagingFactory> factory;
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapDecoder> decoder;
            ComPtr<IWICBitmapFrameDecode> frame;
            UINT width = 0;
            UINT height = 0;

            bool open(const void* data, std::size_t size) {
                return size <= 0xFFFFFFFFull && SUCCEEDED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
                       SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromMemory(static_cast<BYTE*>(const_cast<void*>(data)), DWORD(size))) &&
                       SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
                       SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&width, &height)) && width > 0 && height > 0 &&
                       width <= BL_RUNTIME_MAX_IMAGE_SIZE && height <= BL_RUNTIME_MAX_IMAGE_SIZE;
            }
        };

    }

    bool decodeImageNative(const void* data, std::size_t size, BLImage& out, int& orientation) {
        const ComScope com;
        Opened file;
        if (!file.open(data, size)) {
            return false;
        }
        IWICImagingFactory* const factory = file.factory.Get();
        IWICBitmapFrameDecode* const frame = file.frame.Get();
        orientation = orientationOf(frame);
        if (const ComPtr<IWICColorContext> profile = profileOf(factory, frame)) {
            // A profile fits the channels it was made for, so only colour pictures are made BGRA first.
            const bool asStored = isCmyk(frame) || isColourless(factory, frame);
            const ComPtr<IWICBitmapSource> own = asStored ? ComPtr<IWICBitmapSource>(frame) : converted(factory, frame, GUID_WICPixelFormat32bppBGRA);
            const ComPtr<IWICBitmapSource> srgb = own != nullptr ? inSrgb(factory, own.Get(), profile.Get()) : nullptr;
            if (srgb != nullptr && read(factory, srgb.Get(), file.width, file.height, out)) {
                return true;
            }
        }
        return read(factory, frame, file.width, file.height, out);
    }

    bool decodeInksNative(const void* data, std::size_t size, std::vector<std::uint8_t>& inks, int& width, int& height) {
        const ComScope com;
        Opened file;
        WICPixelFormatGUID format;
        if (!file.open(data, size) || FAILED(file.frame->GetPixelFormat(&format)) || format != GUID_WICPixelFormat32bppCMYK ||
            std::uint64_t(file.width) * file.height * 4 > 0xFFFFFFFFull) {
            return false;
        }
        inks.resize(std::size_t(file.width) * file.height * 4);
        width = int(file.width);
        height = int(file.height);
        return SUCCEEDED(file.frame->CopyPixels(nullptr, file.width * 4, UINT(inks.size()), inks.data()));
    }

}

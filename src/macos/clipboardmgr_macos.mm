// The macOS ClipboardManager, on NSPasteboard, with the same contract as the Windows one: a new set replaces the previous
// content, "text/plain" is null-terminated UTF-16 bytes at the API (a plain string on the pasteboard, so other apps can paste
// it), and delayed renderers run only when somebody asks for their format.
//
// Known mime types map to the system's own pasteboard types; any other mime type becomes "org.newui.mime.<hex of it>", which is
// a valid type identifier and can be turned back into the name. Setting NEWUI_PASTEBOARD uses a private pasteboard of that name
// instead of the user's clipboard (for tests).
#import <AppKit/AppKit.h>

#include "newui/clipboardmgr.h"
#include "newui/rootview.h"
#include "newui/utils.h"
#include "newui/view.h"

#include <cstdlib>
#include <mutex>

@interface NUIPasteboardOwner : NSObject
@end

namespace newui {

    namespace {

        NSString* const kCustomPrefix = @"org.newui.mime.";
        NSString* const kDropEffectType = @"org.newui.drop-effect";
        const wchar_t* const kFileListMime = L"application/x-file-list";

        NSPasteboard* gPrivatePasteboard = nil;

        NSPasteboard* pasteboard() {
            static NSPasteboard* board = [] {
                const std::string name = environmentVariable("NEWUI_PASTEBOARD");
                if (name.empty()) {
                    return NSPasteboard.generalPasteboard;
                }
                gPrivatePasteboard = [NSPasteboard pasteboardWithName:[NSString stringWithUTF8String:name.c_str()]];
                std::atexit([] { [gPrivatePasteboard releaseGlobally]; });
                return gPrivatePasteboard;
            }();
            return board;
        }

        NUIPasteboardOwner* owner() {
            static NUIPasteboardOwner* instance = [NUIPasteboardOwner new];
            return instance;
        }

        std::mutex& registryMutex() {
            static std::mutex mutex;
            return mutex;
        }

        NSString* toNSString(const std::wstring& s) {
            NSString* result = [[NSString alloc] initWithBytes:s.data()
                                                        length:s.size() * sizeof(wchar_t)
                                                      encoding:NSUTF32LittleEndianStringEncoding];
            return result ?: @"";
        }

        std::wstring toWString(NSString* s) {
            NSData* data = [s dataUsingEncoding:NSUTF32LittleEndianStringEncoding];
            return std::wstring(static_cast<const wchar_t*>(data.bytes), data.length / sizeof(wchar_t));
        }

        struct SystemType { const wchar_t* mime; NSString* type; };

        const std::vector<SystemType>& systemTypes() {
            static const std::vector<SystemType> types = {
                { L"text/plain", NSPasteboardTypeString },
                { L"text/html", NSPasteboardTypeHTML },
                { L"text/rtf", NSPasteboardTypeRTF },
                { L"image/png", NSPasteboardTypePNG },
                { L"image/jpeg", @"public.jpeg" },
                { L"image/bmp", @"com.microsoft.bmp" },
                { L"application/json", @"public.json" },
            };
            return types;
        }

        NSString* typeForMime(const std::wstring& mime) {
            for (const SystemType& entry : systemTypes()) {
                if (mime == entry.mime) {
                    return entry.type;
                }
            }
            NSMutableString* type = [kCustomPrefix mutableCopy];
            const char* utf8 = toNSString(mime).UTF8String;
            for (const char* c = utf8; *c != '\0'; ++c) {
                [type appendFormat:@"%02x", static_cast<unsigned char>(*c)];
            }
            return type;
        }

        // Empty for a type this library has no mime name for.
        std::wstring mimeForType(NSString* type) {
            for (const SystemType& entry : systemTypes()) {
                if ([type isEqualToString:entry.type]) {
                    return entry.mime;
                }
            }
            if (![type hasPrefix:kCustomPrefix]) {
                return std::wstring();
            }
            NSString* hex = [type substringFromIndex:kCustomPrefix.length];
            std::string utf8;
            for (NSUInteger i = 0; i + 1 < hex.length; i += 2) {
                const unsigned value = static_cast<unsigned>(std::strtoul([hex substringWithRange:NSMakeRange(i, 2)].UTF8String, nullptr, 16));
                utf8.push_back(static_cast<char>(value));
            }
            NSString* name = [NSString stringWithUTF8String:utf8.c_str()];
            return name ? toWString(name) : std::wstring();
        }

        // Writes one mime value to an already declared type.
        bool put(const std::wstring& mime, const std::vector<std::uint8_t>& data) {
            NSString* type = typeForMime(mime);
            if (mime == L"text/plain") {
                NSUInteger length = data.size() / sizeof(char16_t);
                const auto* chars = reinterpret_cast<const unichar*>(data.data());
                while (length > 0 && chars[length - 1] == 0) { --length; }   // the terminator
                NSString* text = length == 0 ? @"" : [NSString stringWithCharacters:chars length:length];
                return [pasteboard() setString:text forType:type];
            }
            return [pasteboard() setData:[NSData dataWithBytes:data.data() length:data.size()] forType:type];
        }

        NSArray<NSURL*>* fileURLs() {
            return [pasteboard() readObjectsForClasses:@[ NSURL.class ]
                                               options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }];
        }

        bool hasRealWindow(View* view) {
            return view != nullptr && view->rootView() != nullptr && view->rootView()->windowHandle() != nullptr;
        }

    }

    ClipboardManager::ClipboardManager() {
        registerStandardMappings();
    }

    ClipboardManager& ClipboardManager::instance() {
        static ClipboardManager manager;
        return manager;
    }

    void ClipboardManager::registerStandardMappings() {
        ClipboardFormat next = 0xC000;   // like Windows' registered-format range
        for (const SystemType& entry : systemTypes()) {
            mimeToFormat_[entry.mime] = next;
            formatToMime_[next] = entry.mime;
            ++next;
        }
        mimeToFormat_[kFileListMime] = next;
        formatToMime_[next] = kFileListMime;
    }

    ClipboardFormat ClipboardManager::registerCustomFormat(const std::wstring& formatName) {
        return getOrRegisterFormat(formatName);
    }

    ClipboardFormat ClipboardManager::getOrRegisterFormat(const std::wstring& mimeType) {
        if (mimeType.empty()) {
            return 0;
        }
        ClipboardManager& m = instance();
        std::lock_guard<std::mutex> lock(registryMutex());
        auto it = m.mimeToFormat_.find(mimeType);
        if (it != m.mimeToFormat_.end()) {
            return it->second;
        }
        // Ids are never removed, so the next free one follows the count.
        const ClipboardFormat id = 0xC000 + static_cast<ClipboardFormat>(m.mimeToFormat_.size());
        m.mimeToFormat_[mimeType] = id;
        m.formatToMime_[id] = mimeType;
        return id;
    }

    std::wstring ClipboardManager::formatName(ClipboardFormat formatId) {
        ClipboardManager& m = instance();
        std::lock_guard<std::mutex> lock(registryMutex());
        auto it = m.formatToMime_.find(formatId);
        return it == m.formatToMime_.end() ? std::wstring() : it->second;
    }

    // No primary selection on this platform (clipboardmgr.h).
    bool ClipboardManager::hasPrimarySelection() { return false; }
    void ClipboardManager::setPrimaryText(const std::u16string&, View*) {}
    bool ClipboardManager::getPrimaryText(std::u16string&) { return false; }

    std::vector<std::uint8_t> ClipboardManager::textMimeData(const std::u16string& text) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(text.c_str());
        return std::vector<std::uint8_t>(bytes, bytes + (text.size() + 1) * sizeof(char16_t));
    }

    bool ClipboardManager::setText(const std::u16string& text, View* view) {
        return setMimeData(L"text/plain", textMimeData(text), view);
    }

    bool ClipboardManager::getText(std::u16string& outText) {
        @autoreleasepool {
            NSString* text = [pasteboard() stringForType:NSPasteboardTypeString];
            if (text == nil) {
                return false;
            }
            std::u16string result(text.length, u'\0');
            [text getCharacters:reinterpret_cast<unichar*>(result.data()) range:NSMakeRange(0, text.length)];
            outText = std::move(result);
            return true;
        }
    }

    bool ClipboardManager::setMimeData(const std::wstring& mimeType, const std::vector<std::uint8_t>& data, View* view) {
        return setMimeDataSet({ { mimeType, data } }, view);
    }

    bool ClipboardManager::setMimeDataSet(const std::vector<MimeData>& items, View*) {
        if (items.empty()) {
            return false;
        }
        @autoreleasepool {
            NSMutableArray<NSString*>* types = [NSMutableArray array];
            for (const MimeData& item : items) {
                if (getOrRegisterFormat(item.first) == 0) {
                    return false;
                }
                [types addObject:typeForMime(item.first)];
            }
            [pasteboard() declareTypes:types owner:nil];   // replaces the previous content
            for (const MimeData& item : items) {
                if (!put(item.first, item.second)) {
                    return false;
                }
            }
            return true;
        }
    }

    bool ClipboardManager::getMimeData(const std::wstring& mimeType, std::vector<std::uint8_t>& outData) {
        if (getOrRegisterFormat(mimeType) == 0) {
            return false;
        }
        if (mimeType == L"text/plain") {
            std::u16string text;
            if (!getText(text)) {
                return false;
            }
            outData = textMimeData(text);
            return true;
        }
        @autoreleasepool {
            NSData* data = [pasteboard() dataForType:typeForMime(mimeType)];
            if (data == nil) {
                return false;
            }
            const auto* bytes = static_cast<const std::uint8_t*>(data.bytes);
            outData.assign(bytes, bytes + data.length);
            return true;
        }
    }

    std::vector<std::wstring> ClipboardManager::getAvailableMimeTypes() {
        @autoreleasepool {
            std::vector<std::wstring> result;
            for (NSString* type in pasteboard().types) {
                std::wstring mime = mimeForType(type);
                if (!mime.empty()) {
                    result.push_back(std::move(mime));
                }
            }
            if (fileURLs().count > 0) {
                result.push_back(kFileListMime);
            }
            return result;
        }
    }

    bool ClipboardManager::setCustomData(ClipboardFormat format, const std::vector<std::uint8_t>& data, View* view) {
        const std::wstring name = formatName(format);
        return !name.empty() && setMimeData(name, data, view);
    }

    bool ClipboardManager::getCustomData(ClipboardFormat format, std::vector<std::uint8_t>& outData) {
        const std::wstring name = formatName(format);
        return !name.empty() && getMimeData(name, outData);
    }

    bool ClipboardManager::setDelayedRenderer(ClipboardFormat format, DelayedRenderer renderer, View* view) {
        const std::wstring name = formatName(format);
        if (!renderer || name.empty() || !hasRealWindow(view)) {
            return false;
        }
        ClipboardManager& m = instance();
        {
            std::lock_guard<std::mutex> lock(registryMutex());
            m.delayedRenderers_[format] = std::move(renderer);
        }
        @autoreleasepool {
            [pasteboard() declareTypes:@[ typeForMime(name) ] owner:owner()];
        }
        return true;
    }

    void ClipboardManager::clearDelayedRenderer(ClipboardFormat format) {
        ClipboardManager& m = instance();
        std::lock_guard<std::mutex> lock(registryMutex());
        m.delayedRenderers_.erase(format);
    }

    void ClipboardManager::handleRenderFormat(ClipboardFormat format) {
        ClipboardManager& m = instance();
        DelayedRenderer renderer;
        {
            std::lock_guard<std::mutex> lock(registryMutex());
            auto it = m.delayedRenderers_.find(format);
            if (it == m.delayedRenderers_.end()) {
                return;
            }
            renderer = it->second;
        }
        put(formatName(format), renderer());   // outside the lock: it may call back into the clipboard
    }

    void ClipboardManager::handleRenderAllFormats(NativeWindowHandle) {
        std::vector<ClipboardFormat> formats;
        {
            std::lock_guard<std::mutex> lock(registryMutex());
            for (const auto& entry : instance().delayedRenderers_) {
                formats.push_back(entry.first);
            }
        }
        for (ClipboardFormat format : formats) {
            handleRenderFormat(format);
        }
    }

    bool ClipboardManager::setFileList(const std::vector<std::wstring>& paths, DropEffect effect, View*) {
        if (paths.empty()) {
            return false;
        }
        @autoreleasepool {
            NSMutableArray<NSURL*>* urls = [NSMutableArray array];
            for (const std::wstring& path : paths) {
                [urls addObject:[NSURL fileURLWithPath:toNSString(path)]];
            }
            [pasteboard() clearContents];
            if (![pasteboard() writeObjects:urls]) {
                return false;
            }
            // Finder has no "cut" on the pasteboard, so only apps using this library see Move/Link.
            const std::uint8_t value = static_cast<std::uint8_t>(effect);
            [pasteboard() addTypes:@[ kDropEffectType ] owner:nil];
            return [pasteboard() setData:[NSData dataWithBytes:&value length:1] forType:kDropEffectType];
        }
    }

    bool ClipboardManager::getFileList(std::vector<std::wstring>& outPaths) {
        @autoreleasepool {
            NSArray<NSURL*>* urls = fileURLs();
            if (urls.count == 0) {
                return false;
            }
            std::vector<std::wstring> paths;
            for (NSURL* url in urls) {
                paths.push_back(toWString(url.path));
            }
            outPaths = std::move(paths);
            return true;
        }
    }

    ClipboardManager::DropEffect ClipboardManager::getPreferredDropEffect() {
        @autoreleasepool {
            NSData* data = [pasteboard() dataForType:kDropEffectType];
            if (data.length != 1) {
                return DropEffect::Copy;
            }
            return static_cast<DropEffect>(*static_cast<const std::uint8_t*>(data.bytes));
        }
    }

    bool ClipboardManager::setImage(const BLImage& image, View* view) {
        if (image.is_empty()) {
            return false;
        }
        BLImageCodec codec;
        BLArray<std::uint8_t> png;
        if (codec.find_by_name("PNG") != BL_SUCCESS || image.write_to_data(png, codec) != BL_SUCCESS) {
            return false;
        }
        return setMimeData(L"image/png", std::vector<std::uint8_t>(png.data(), png.data() + png.size()), view);
    }

    bool ClipboardManager::getImage(BLImage& outImage) {
        @autoreleasepool {
            NSData* png = [pasteboard() dataForType:NSPasteboardTypePNG];
            if (png == nil) {
                NSData* tiff = [pasteboard() dataForType:NSPasteboardTypeTIFF];   // what many apps offer
                NSBitmapImageRep* rep = tiff ? [NSBitmapImageRep imageRepWithData:tiff] : nil;
                png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
            }
            BLImage decoded;
            if (png == nil || decoded.read_from_data(png.bytes, png.length) != BL_SUCCESS) {
                return false;
            }
            outImage = decoded;
            return true;
        }
    }

}

@implementation NUIPasteboardOwner
// Somebody (this app or another) wants a promised format now.
- (void)pasteboard:(NSPasteboard*)sender provideDataForType:(NSPasteboardType)type {
    const std::wstring mime = newui::mimeForType(type);
    if (!mime.empty()) {
        newui::ClipboardManager::handleRenderFormat(newui::ClipboardManager::getOrRegisterFormat(mime));
    }
}
@end

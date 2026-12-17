#pragma once

#include <newui/newui.h>
#include <newui/platform.h>

#include <blend2d/blend2d.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace newui {

// Platform clipboard format id (a registered CF_* value on Windows).
using ClipboardFormat = std::uint32_t;

class View;



// Public clipboard API - a static-method utility class (same call shape
// as UIColorManager) built on the RAII wrappers in newui::detail above.
// Failures (clipboard busy, format unavailable, allocation failure) are
// reported via the bool return, not an exception - a caller asking "did
// this work" shouldn't have to wrap every call in a try/catch to find
// out, unlike the detail:: wrappers' own invariant checks.
//
// Holds one piece of real process-wide state - the delayed-render
// registry - since clipboard ownership itself is a single, process-wide
// concept (only one window is ever the real delayed-render owner at a
// time), not something that belongs distributed across every RootView
// instance. Kept as a private Meyer's singleton (instance(), same
// pattern as UIColorManager's own) rather than a bare function-local
// static hidden inside one method - a real instance is the natural
// single home for whatever internal state this class needs, and stays
// easy to extend if more gets added later, instead of accumulating more
// independent statics scattered through clipboardmgr.cpp. Unlike
// UIColorManager, instance() itself stays private - nothing outside this
// class has ever needed a reference to it, only the static methods below.
class ClipboardManager {
public:
    // Claims clipboard ownership (EmptyClipboard()) and sets its content
    // to text as CF_UNICODETEXT. owner's rootView()'s HWND (see
    // View::rootView()/RootView::windowHandle()) is passed to
    // OpenClipboard() - nullptr (the default, or a View not currently
    // attached to a RootView) opens the clipboard unassociated with any
    // window. Returns false if the clipboard couldn't be opened or the
    // allocation failed.
    static bool setText(const std::u16string& text, View* owner = nullptr);

    // Reads CF_UNICODETEXT into outText, leaving it unmodified and
    // returning false if the clipboard couldn't be opened or holds no
    // text.
    static bool getText(std::u16string& outText);

    // Thin wrapper over RegisterClipboardFormatW() - registers formatName
    // (an arbitrary string, e.g. a MIME type) and returns its ClipboardFormat atom,
    // or 0 on failure.
    static ClipboardFormat registerCustomFormat(const std::wstring& formatName);

    // Claims clipboard ownership and writes data under format (typically
    // one registerCustomFormat() returned) - same owner/EmptyClipboard()
    // semantics as setText(). Returns false if the clipboard couldn't be
    // opened or the allocation failed.
    static bool setCustomData(ClipboardFormat format, const std::vector<std::uint8_t>& data, View* owner = nullptr);

    // Reads the raw bytes currently on the clipboard under format into
    // outData, leaving it unmodified and returning false if the
    // clipboard couldn't be opened or holds nothing under that format.
    static bool getCustomData(ClipboardFormat format, std::vector<std::uint8_t>& outData);

    // Supplied to setDelayedRenderer() to produce format's real data only
    // once some other application actually asks for it, instead of
    // paying to serialize it up front on every copy.
    using DelayedRenderer = std::function<std::vector<std::uint8_t>()>;

    // Registers renderer to answer format's data lazily, then claims
    // clipboard ownership and calls SetClipboardData(format, nullptr) -
    // the documented Win32 signal that this window will render format on
    // request. owner must be attached to a RootView (delayed rendering
    // needs a real window to receive WM_RENDERFORMAT/WM_RENDERALLFORMATS) -
    // returns false, and registers nothing, if it isn't, or if the
    // clipboard couldn't be opened. Replaces any previously registered
    // renderer for the same format. App code registers via this call and
    // never touches handleRenderFormat()/handleRenderAllFormats() below
    // directly - RootView::handleMessage() forwards the two Win32
    // messages there on this window's behalf.
    static bool setDelayedRenderer(ClipboardFormat format, DelayedRenderer renderer, View* owner);

    // Removes format's registered DelayedRenderer, if any - e.g. once its
    // owning window is destroyed and the promised data can never
    // actually be rendered. A no-op if none is registered. Doesn't touch
    // the clipboard itself, only this registry - without this, a
    // renderer registered by code that's since gone away (e.g.
    // capturing state by reference) would sit here indefinitely, ready
    // to be invoked by a later, unrelated handleRenderAllFormats() call.
    static void clearDelayedRenderer(ClipboardFormat format);

    // RootView::handleMessage()'s WM_RENDERFORMAT case calls this with
    // wParam - renders format via its registered DelayedRenderer (a
    // no-op if none is registered) and hands the bytes straight to
    // SetClipboardData(), without opening the clipboard first - matching
    // WM_RENDERFORMAT's own documented contract.
    static void handleRenderFormat(ClipboardFormat format);

    // RootView::handleMessage()'s WM_RENDERALLFORMATS case calls this
    // with its own windowHandle() - opens the clipboard, renders every
    // still-registered DelayedRenderer, and closes it, so every promised
    // format is actually available once owner is destroyed (Win32's own
    // documented contract for this message). A no-op if nothing is
    // registered.
    static void handleRenderAllFormats(NativeWindowHandle owner);

    // --- Phase 4: MIME type mapping layer ---
    // A MIME-string-shaped view of the clipboard ("text/html",
    // "image/png", ...) built on registerCustomFormat()/setCustomData()/
    // getCustomData() above, not a separate mechanism - see
    // clipboard-plan.md's own Phase 4 for the full design and the
    // standard MIME <-> Win32 format table getOrRegisterFormat() is
    // pre-seeded with.

    // Resolves mimeType to its registered Win32 format - a pre-seeded
    // standard one for a well-known MIME type (e.g. "text/plain" ->
    // CF_UNICODETEXT, "text/html" -> the real "HTML Format" atom, not a
    // second "text/html"-named registration) or a freshly
    // RegisterClipboardFormatW()'d one otherwise. Cached both directions
    // after the first call for a given mimeType.
    static ClipboardFormat getOrRegisterFormat(const std::wstring& mimeType);

    // Reverse of getOrRegisterFormat() - the MIME string formatId was
    // registered/resolved under. Falls back to GetClipboardFormatNameW()
    // for a format this process never registered itself (e.g. another
    // application's own custom format already resident on the
    // clipboard), caching that result too. Returns "" if formatId has no
    // string name at all (a plain predefined numeric format, e.g.
    // CF_BITMAP).
    static std::wstring formatName(ClipboardFormat formatId);

    // Every MIME type currently resolvable on the clipboard -
    // EnumClipboardFormats() resolved through formatName(), skipping any
    // format that comes back with no string name. Empty (not an
    // exception) if the clipboard couldn't be opened.
    static std::vector<std::wstring> getAvailableMimeTypes();

    // Writes data under mimeType's resolved format - same owner/
    // EmptyClipboard() semantics as setCustomData(). "text/html" is
    // transparently CF_HTML-wrapped first (wrapCfHtml()); every other
    // mimeType is written as-is, including "text/plain" - unlike
    // setText(), data here is a raw byte blob, so a caller writing
    // "text/plain" through this instead of setText() directly is
    // responsible for it already being well-formed null-terminated
    // UTF-16 (CF_UNICODETEXT's own layout).
    static bool setMimeData(const std::wstring& mimeType, const std::vector<std::uint8_t>& data, View* owner = nullptr);

    // Reads mimeType's resolved format back - "text/html" is
    // transparently unwrapped from CF_HTML first (unwrapCfHtml()).
    static bool getMimeData(const std::wstring& mimeType, std::vector<std::uint8_t>& outData);
    // The same content in several formats at once, so each reader takes the one it understands
    // (an app's own format, plus "text/plain" for everyone else): claims clipboard ownership once
    // and writes every (mimeType, data) pair under that single EmptyClipboard() - calling
    // setMimeData() repeatedly would leave only the last one. Each pair follows setMimeData()'s
    // rules (see textMimeData() for "text/plain"). Returns false if the clipboard couldn't be
    // opened or any write failed.
    using MimeData = std::pair<std::wstring, std::vector<std::uint8_t>>;
    static bool setMimeDataSet(const std::vector<MimeData>& items, View* owner = nullptr);
    // text as CF_UNICODETEXT's bytes (null-terminated UTF-16) - the data "text/plain" needs in
    // setMimeData()/setMimeDataSet().
    static std::vector<std::uint8_t> textMimeData(const std::u16string& text);

    // The primary selection of X11 and Wayland: the text selected last, in any program, pasted with a middle
    // click; separate from the clipboard. The text controls set it from their selection where there is one.
    // Whether this platform has one: Linux (Wayland) does; Windows, macOS and iOS don't, and there
    // setPrimaryText() does nothing and getPrimaryText() returns false.
    static bool hasPrimarySelection();
    // Makes text the primary selection (claiming it from other programs on the first call after they took it).
    static void setPrimaryText(const std::u16string& text, View* owner = nullptr);
    // Reads the primary selection's text into outText, leaving it unmodified and returning false if there is none.
    static bool getPrimaryText(std::u16string& outText);

    // application/x-file-list <-> CF_HDROP (a real DROPFILES structure,
    // not a byte blob) - kept separate from setMimeData()/getMimeData()
    // rather than force that shape through a vector<uint8_t> signature.
    enum class DropEffect { None, Copy, Move, Link };

    // Claims clipboard ownership and writes paths as CF_HDROP, plus
    // Explorer's own "Preferred DropEffect" flag (a 4-byte DROPEFFECT_*
    // DWORD riding alongside CF_HDROP that tells Explorer whether to
    // still move the files after paste) under the same EmptyClipboard().
    // Returns false (writes nothing) if paths is empty.
    static bool setFileList(const std::vector<std::wstring>& paths, DropEffect effect = DropEffect::Copy, View* owner = nullptr);

    // Reads CF_HDROP's paths into outPaths via DragQueryFileW(). Returns
    // false, leaving outPaths unmodified, if the clipboard couldn't be
    // opened or holds no CF_HDROP.
    static bool getFileList(std::vector<std::wstring>& outPaths);

    // Whether CF_HDROP's paths (if present) were Cut (Move) or Copied -
    // Copy if "Preferred DropEffect" isn't present at all (Explorer's
    // own default when nothing else says otherwise). Read-only by
    // design: only ever *write* this deliberately via setFileList()'s
    // own effect parameter, never as a side effect of unrelated code -
    // Explorer relies on it to know whether to still move the files
    // after paste.
    static DropEffect getPreferredDropEffect();

    // image/bmp <-> CF_DIB - built on Blend2D's own BMP codec (already a
    // project dependency) rather than GDI+: CF_DIB's raw payload is
    // exactly a BMP file's body (BITMAPINFOHEADER + pixel data) with the
    // 14-byte BITMAPFILEHEADER stripped off, so encoding/decoding a real
    // BMP via BLImage and stripping/synthesizing that header around it
    // does the actual transcoding work. setImage() claims clipboard
    // ownership like setCustomData(); getImage() reads back like
    // getCustomData(). Returns false on any encode/decode failure
    // (including image being empty).
    static bool setImage(const BLImage& image, View* owner = nullptr);
    static bool getImage(BLImage& outImage);

    ClipboardManager(const ClipboardManager&) = delete;
    ClipboardManager& operator=(const ClipboardManager&) = delete;

private:
    ClipboardManager();

    void registerStandardMappings();

    // Meyer's singleton - guaranteed initialized before first use
    // regardless of static-initialization order across translation
    // units. Private: everything outside this class goes through the
    // static methods above instead.
    static ClipboardManager& instance();

    // Backs setDelayedRenderer()/handleRenderFormat()/
    // handleRenderAllFormats() - see their own doc comments above.
    std::unordered_map<ClipboardFormat, DelayedRenderer> delayedRenderers_;

    // Backs getOrRegisterFormat()/formatName() - pre-seeded by
    // registerStandardMappings() at construction, grown lazily
    // afterward.
    std::unordered_map<std::wstring, ClipboardFormat> mimeToFormat_;
    std::unordered_map<ClipboardFormat, std::wstring> formatToMime_;
};

}

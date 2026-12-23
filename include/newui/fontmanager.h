#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <blend2d/blend2d.h>

#include <newui/delegate.h>

namespace newui {

    // Defined in font.h; only used here as a return type, so a forward
    // declaration is enough and avoids a font.h <-> fontmanager.h include
    // cycle (font.h includes this header to reach FontManager::instance()).
    class Font;

    // How big a control and its text are (AppKit's NSControl.ControlSize): Regular for dialogs, Small and Mini for dense tool panels.
    // Set on any View; Inherit (the default) takes the nearest ancestor's, and a tree with none set is Regular. See
    // View::effectiveControlSize() and FontManager::uiFont().
    enum class ControlSize { Inherit, Regular, Small, Mini };

    // One system font: its display name (as registered) and the file it
    // loads from. See FontManager::listFonts().
    struct SystemFontInfo {
        std::string name;
        std::string filePath;
        bool bundled = false;   // registered with addFontFile()/addFontDirectory(), not installed in Windows
        unsigned faceIndex = 0; // which face of a collection file (.ttc); 0 for a single-face file
    };

    // Which of Windows' standard UI fonts to fetch via
    // FontManager::getSystemFont() - see NONCLIENTMETRICS on MSDN, which
    // is where each of these comes from.
    enum class SystemUIFont {
        Caption,       // NONCLIENTMETRICS::lfCaptionFont - window title bars
        SmallCaption,  // lfSmCaptionFont - tool window title bars
        Menu,          // lfMenuFont - menu text
        Status,        // lfStatusFont - status bar text
        Message        // lfMessageFont - dialog/message box text; the closest
                        // thing Windows has to a general-purpose default UI font
    };

    // Enumerates and loads the system's installed TrueType/OpenType fonts,
    // and caches BLFont instances by name+size on behalf of Font. The
    // enumeration side (listFonts()/createFont()) is static - there's
    // exactly one "the system's fonts" per process, discovered lazily on
    // first use and cached afterward. The caching side (getFont()) lives on
    // the singleton returned by instance(), since it owns the BLFont
    // instances it hands out.
    class FontManager {
    public:
        // The fonts blend2d could actually load as
        // a BLFontFace. Blend2D itself only supports TrueType/OpenType
        // (see BLFontFaceType - it has no other font face type), so a
        // successful load is proof enough that a font qualifies; anything
        // else registered on the system (Type 1, bitmap fonts, ...) fails
        // to load and is silently excluded. Computed once, on first call.
        static const std::vector<SystemFontInfo>& listFonts();

        // Loads nameOrPath as a BLFont at the given size. nameOrPath is
        // first matched case-insensitively against listFonts()'s names;
        // if that doesn't match anything, it's tried directly as a file
        // path instead. Returns false, leaving outFont untouched, if
        // neither resolves to a loadable TrueType/OpenType font.
        static bool createFont(const std::string& nameOrPath, float size, BLFont& outFont);

        // Reads which=Message (etc.) out of the current
        // SPI_GETNONCLIENTMETRICS snapshot and returns it as a Font: name
        // from LOGFONT::lfFaceName, size from the (unsigned) pixel height in
        // LOGFONT::lfHeight, and bold/italic/strikeThrough/underlined from
        // the matching LOGFONT flags. Reflects the system's current UI font
        // settings at call time - unlike listFonts()/createFont(), this
        // isn't cached, since NONCLIENTMETRICS can change at runtime (e.g.
        // a WM_SETTINGCHANGE for a theme/DPI change). Returns a
        // default-constructed Font if SystemParametersInfo() fails.
        static Font getSystemFont(SystemUIFont which = SystemUIFont::Message);

        // Whether a font family is installed in Windows itself, as opposed to only registered here (see
        // addFontFile()).
        static bool isInstalled(const std::string& name);

        // Whether a font family can be drawn at all: installed, or registered here.
        static bool isAvailable(const std::string& name);

        // Registers a font file the application ships, so createFont(), getFont() and listFonts() find it by its
        // names: its full name ("Cascadia Mono Italic"), its family plus style ("Cascadia Mono" + "Italic"), and
        // for a regular face the family alone ("Cascadia Mono"). Font::blFont() folds bold/italic into the name
        // the same way, so a family's whole set of faces resolves. A registered font wins over an installed one
        // of the same name. Returns false if blend2d cannot load the file (TrueType/OpenType only; the file is
        // memory-mapped, so a large font costs little to register).
        //
        // Text drawn by blend2d (BLFont) finds these through createFont()/getFont(); text shaped by DirectWrite
        // (every text control) finds them through DirectWriteResources::fontCollection(), which adds them to the
        // system's fonts. Register before the first lookup of a name: a font already handed out by getFont() is
        // cached and does not change. Call from the UI thread.
        static bool addFontFile(const std::string& path);

        // The files addFontFile() registered, in order, and a number that changes with each one - what a cache of
        // anything built from them (DirectWrite's font collection) compares to know it is stale.
        static const std::vector<std::string>& registeredFontFiles();
        static unsigned registeredFontVersion();


        // addFontFile() for every .ttf / .otf under directory, subfolders too. Returns how many it registered.
        static std::size_t addFontDirectory(const std::string& directory);

        // A monospaced font for source code: the first available of Cascadia Mono (Visual
        // Studio's default), Consolas, Lucida Console, Menlo, Monaco, the common Linux ones
        // (DejaVu Sans Mono, Liberation Mono, Noto Sans Mono, Ubuntu Mono) and Courier New.
        static Font monospaceFont(float size = 14.0f);

        // The application's text size setting, a factor on the system's message font (1 by default, clamped to 0.5..3).
        // Changing it fires onUiFontChanged, which every RootView answers by re-measuring and repainting its views.
        static float uiScale();
        static void setUiScale(float scale);

        // The pixel size of UI text at a control size: the system message font times uiScale() for Regular, 11/12 of it
        // for Small and 10/12 for Mini (12 / 11 / 10 px at 100%), rounded to whole pixels and never below kMinimumUiTextSize.
        // Inherit counts as Regular.
        static float uiFontSize(ControlSize size);
        static constexpr float kMinimumUiTextSize = 9.0f;

        // The system message font at uiFontSize(size): what a control draws with when its style sets no font of its own.
        static Font uiFont(ControlSize size = ControlSize::Regular, bool bold = false);
        // uiFont(size).controlHeight(size), kept until the UI font or uiScale() changes: what a list or tree row is high when its
        // controller sets no height (asked once per row, so it is not measured each time). Inherit counts as Regular.
        static float uiControlHeight(ControlSize size);

        // An automatic font (Font::isAutomatic()) made real at a control size: the UI font, its size the automatic font's size read
        // against kUiReferenceSize (Regular at 100%), so an automatic 14 is 14/12 of the size's text - how a heading scales with
        // the control size and uiScale(). Keeps bold, italic, underline and strike-through.
        static constexpr float kUiReferenceSize = 12.0f;
        static Font resolveAutomatic(const Font& automatic, ControlSize size);

        // Reads the system message font again (Frame calls it on WM_SETTINGCHANGE) and fires onUiFontChanged if it changed.
        static void refreshSystemUiFont();

        // The process-wide FontManager singleton.
        static FontManager& instance();

        FontManager(const FontManager&) = delete;
        FontManager& operator=(const FontManager&) = delete;

        // Returns the BLFont for (name, size), keyed by "name+size" in an
        // internal cache: a repeat request for the same name+size returns
        // the same cached instance instead of loading again. The returned
        // pointer is owned by this FontManager and stays valid for the
        // rest of the process's lifetime; used by Font::blFont(). Returns
        // nullptr, without caching anything, if name can't be resolved to
        // a loadable font (see createFont()).
        BLFont* getFont(const std::string& name, float size);

        typedef Delegate<FontManager> UiFontChangedDelegate;
        // Fired by setUiScale(), and by notifyUiFontChanged() when the system's UI font itself changed.
        UiFontChangedDelegate onUiFontChanged;
        void notifyUiFontChanged() { onUiFontChanged(*this); }

    private:
        FontManager() = default;

        std::unordered_map<std::string, std::unique_ptr<BLFont>> fontCache_;
    };

}

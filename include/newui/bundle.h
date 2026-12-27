#pragma once

#include <newui/newui.h>
#include <newui/svgimage.h>

#include <blend2d/blend2d.h>

#include <string>
#include <unordered_map>

namespace newui {

    class Frame;
    class Dialog;
    class RootView;
    class View;

    namespace reflection {
        class ObjectReader;
    }

    // Resolves app resources (fonts, images, saved UI trees, ...) for the running application.
    //
    // Inside an Apple .app bundle it follows the platform's layout: resources are in Contents/Resources (the
    // bundle's root on iOS), localized copies in its <language>.lproj folders are found too, and the name,
    // version and company come from Info.plist (CFBundleDisplayName or CFBundleName,
    // CFBundleShortVersionString, and the optional NewuiCompanyName). The bundle is read-only: the write*()
    // functions that target resourcesDir() return false, since changing it would break the code signature.
    //
    // Everywhere else (Windows, and unbundled programs such as tests) it is this layout next to the .exe:
    //
    //   MyApp.exe
    //   Info.json          (optional - "name"/"version")
    //   Resources/
    //     Fonts/
    //     Images/
    //
    // Sibling to Application, not a member of it - Application owns Win32
    // app/window lifecycle, Bundle is purely a path resolver. Simpler
    // singleton than Application's (no need for its std::atomic
    // single-instantiation guard - that exists because Application wraps a
    // genuinely unique-per-process Win32 registration; Bundle has no such
    // constraint) - a plain Meyer's-singleton instead.
    class Bundle {
    public:
        static Bundle& instance();

        Bundle(const Bundle&) = delete;
        Bundle& operator=(const Bundle&) = delete;

        // Directory containing the running .exe (no trailing slash),
        // computed once via GetModuleFileNameW() and cached - unless
        // overridden, see setExecutableDirOverride() below.
        const std::string& executableDir() const {
            return executableDir_;
        }

        // Overrides executableDir() (and, via it, resourcesDir()) for a
        // host where the running process's own exe directory isn't the
        // right root - e.g. NativeEditControls.dll hosted inside
        // devenv.exe, whose own exe directory has nothing to do with
        // whichever project's .newui files are actually being edited.
        // Pass "" to reset to the real, OS-derived value. Mutates this
        // shared singleton, so it isn't safe for two callers needing
        // different roots active at the same time - a real limitation
        // for two Designer documents from different projects open at
        // once, accepted for now rather than making Bundle non-singleton.
        // Also invalidates the cached Info.json read (appName()/
        // appVersion()), since that resolves against executableDir() too.
        void setExecutableDirOverride(const std::string& dir);

        // executableDir() + "/Resources", or an Apple bundle's own resource directory.
        const std::string& resourcesDir() const {
            return resourcesDir_;
        }

        // resourcesDir() + "/" + relativePath, if that file exists - else
        // "". Fails fast rather than throwing, matching this codebase's
        // bool/empty-return error handling elsewhere rather than
        // exceptions.
        std::string resourcePath(const std::string& relativePath) const;

        // Registers every .ttf / .otf under resourcesDir() + "/" + relativeDir (subfolders too) with
        // FontManager::addFontDirectory(), so text drawn by blend2d finds them by name - how an application
        // ships its own fonts. Returns how many it registered; 0 if the folder does not exist. Call it once at
        // startup, before text is drawn; see FontManager::addFontFile() for what sees them.
        std::size_t loadFonts(const std::string& relativeDir = "Fonts") const;

        // Loads relativePath (resolved via resourcePath()) as a BLImage.
        // BMP/JPEG/PNG/QOI all work out of the box - blend2d builds those
        // codecs in unconditionally. A ".svg" path is instead rasterized
        // via renderSvgFile() (svgimage.h) at a fixed kDefaultSvgRasterSize
        // x kDefaultSvgRasterSize - svgandme has no reliable way to ask an
        // SVG for its own "natural" size (see renderSvgFile()'s own
        // comment). Returns false, leaving outImage untouched, if the path
        // doesn't resolve or isn't a loadable image.
        bool loadImage(const std::string& relativePath, BLImage& outImage) const;

        // Same as loadImage() above, but rasterizes a ".svg" path at
        // exactly width x height instead of the fixed kDefaultSvgRasterSize
        // default - for a caller that knows the real pixel size it needs
        // up front (a small toolbar/tree-row icon, e.g.) and wants a crisp
        // render at that size rather than a blit-time downscale of a
        // 32x32 default. A non-SVG path ignores width/height entirely
        // (BLImage::read_from_file() has no resize step of its own) and
        // behaves exactly like the two-argument overload.
        bool loadImage(const std::string& relativePath, BLImage& outImage, int width, int height) const;

        // loadImage(relativePath, outImage, width, height) above, but
        // rasterized/decoded at most once per (relativePath, width,
        // height) for this Bundle's lifetime - every later call with the
        // same three arguments returns the same cached BLImage (a cheap
        // BLImage copy, itself copy-on-write) instead of re-reading and
        // re-parsing the file. Meant for exactly the case that motivated
        // it: a small, fixed set of UI icons repeatedly painted (Item's
        // own paintItemIcon() helper, items.cpp) - not a general-purpose
        // image cache with any eviction policy, since that fixed-set
        // assumption is what makes "never evict" acceptable here. Returns
        // false (outImage untouched) under the same conditions
        // loadImage() would, without polluting the cache with a failed
        // lookup's default-constructed BLImage.
        bool loadCachedImage(const std::string& relativePath, BLImage& outImage, int width = kDefaultSvgRasterSize, int height = kDefaultSvgRasterSize) const;

        // loadCachedImage() with what an SVG draws in currentColor drawn in `color` (black otherwise); cached per color.
        bool loadCachedImage(const std::string& relativePath, BLImage& outImage, int width, int height, BLRgba32 currentColor) const;

        // Reads relativePath (resolved via resourcePath()) as text.
        // Returns "" if the path doesn't resolve or can't be read - not
        // distinguishable from a genuinely empty file; callers that need
        // to tell those apart should use resourcePath() directly instead.
        std::string loadTextFile(const std::string& relativePath) const;

        // Loads "<frame.getName()>.newui" (resolved via resourcePath(),
        // same failure contract as loadTextFile()) into frame in place -
        // every property the file describes, including everything under
        // its nested "rootView" property (recursively, down through
        // childViews), is applied directly onto the already-live frame/
        // rootView objects; nothing here is freshly constructed. Returns
        // false if frame.getName() is empty, the file doesn't resolve, or
        // it isn't valid JSON5.
        bool loadFrame(Frame& frame) const;

        // Delegates to loadFrame(dialog.frame()) - see Dialog::frame().
        bool loadDialog(Dialog& dialog) const;

        // Same as loadFrame(), but reads absolutePath directly - never
        // touches executableDir()/resourcesDir(). For a document outside
        // this app's own resource bundle (see loadRootViewFromFile()).
        // frame.getName() isn't consulted for resolution here.
        bool loadFrameFromFile(Frame& frame, const std::string& absolutePath) const;

        // Loads just the "rootView" node of "<bundleName>.newui" into
        // target in place - no Frame required, for a standalone RootView
        // (see RootView's Frame-less constructor). Returns false for any
        // of loadFrame()'s own failure reasons (bundleName empty, file
        // missing/invalid).
        //
        // Templated (defined + explicitly instantiated in bundle.cpp, not
        // inline here - same "declare in the header, define + explicitly
        // instantiate in the .cpp" shape as any templated member that
        // doesn't need to be usable for every possible T at every call
        // site) so a registered proxy class (Class::proxy()/proxyFor(),
        // reflection.h - e.g. RootViewProxy, cpp_codetools' own
        // design-time stand-in for a real RootView, which can't be loaded
        // through this as a real RootView& at all since it's a genuinely
        // different, unrelated type - see RootViewProxy's own class
        // comment) can be loaded the same way a real RootView is, reusing
        // this method's own file-resolution/parsing, not a hand-rolled
        // duplicate. Add a new explicit instantiation in bundle.cpp for
        // any future T that needs this.
        //
        // designMode, when true, propagates Component::setDesignTime(true)
        // (via Class::trySetDesignTime()) onto every freshly-constructed
        // child read while rebuilding target's own childViews - readNested()
        // itself never consults a "type" tag for target's own top-level
        // node (it always trusts T, this call's own static type - see
        // reflection.h's readNested()), so designMode only ever affects
        // target's *descendants*, not target itself. Defaults to false
        // (ordinary, non-design-time load) - a real running app loading its
        // own RootView normally should never mark its own content as
        // design-time; a design-time caller (e.g. cpp_codetools' own
        // DesignerEditor, loading into a RootViewProxy) passes true
        // explicitly. Bundle has no built-in notion of which T "means"
        // design-time - that's the caller's call, not something to infer
        // from T here.
        //
        // IMPORTANT, real trap already hit once: this only actually
        // matters for a target tree that stays *unattached* to any
        // RootView (Component::isDesignTime() is what reads the flag this
        // sets). The moment a loaded child is addChild()'d onto a real
        // RootView, View::isDesignTime() takes over (it hides Component's
        // own method by name, not override) and unconditionally defers to
        // rootView_->isDesignTime() instead - so designMode's per-child
        // propagation is silently moot for anything actually hosted in a
        // window. For that case (e.g. DesignerEditor's own RootViewProxy,
        // itself a child of a real, hosting RootView), call
        // rootView->setDesignTime(true) once on that outer, real RootView
        // instead - every attached descendant already defers to it, no
        // per-load propagation needed at all.
        template<typename T>
        bool loadRootView(T& target, const std::string& bundleName, bool designMode = false) const;

        // Same as loadRootView() above, but resolves absolutePath directly -
        // never touches executableDir()/resourcesDir(). For a document
        // outside this app's own resource bundle (a user's project file).
        // Bundle resolves this app's own resources only, never a
        // per-document root - don't use setExecutableDirOverride() for this.
        template<typename T>
        bool loadRootViewFromFile(T& target, const std::string& absolutePath, bool designMode = false) const;

        // Loads just the "rootView" node of
        // "<rootView.getFrame()->getName()>.newui" into rootView in place -
        // the owning Frame's own properties are untouched. rootView must
        // already be attached to a live Frame (rootView.getFrame() !=
        // nullptr); returns false otherwise, or for any of loadFrame()'s
        // own failure reasons. Thin wrapper over the bundleName overload
        // above.
        bool loadRootView(RootView& rootView) const;

        // Loads just the "animations" block of "<frame.getName()>.newui"
        // into AnimationManager::instance() (via the real addAnimation()/
        // addKey() calls, resolving each saved target against frame's own,
        // already-live rootView tree) - unlike loadFrame(), frame's own
        // properties (including rootView) are left completely untouched,
        // so this is safe to call on a Frame whose UI was already built
        // some other way (by hand, or via an earlier loadFrame() call) -
        // calling loadFrame() again afterward would duplicate every child
        // in rootView's own childViews (its add-only reconstruction has
        // no way to know a child it's about to add already exists - see
        // ObjectReader::read()'s own comment on that). Returns false for
        // any of loadFrame()'s own failure reasons, or if the file has no
        // "animations" block at all.
        bool loadAnimations(Frame& frame) const;

        // Loads "<name>.newui" as a freshly Class::createInstance()'d
        // View - the concrete type is whatever the file's own root "type"
        // tag names (a registered, default-constructible View subclass -
        // View itself, SubView, or any real widget), not something the
        // caller picks. Returns nullptr if name is empty, the file doesn't
        // resolve, isn't valid JSON5, or its "type" can't be resolved/
        // constructed this way. Caller owns the returned View.
        View* loadView(const std::string& name) const;

        // Writes frame.getName() + ".newui" under resourcesDir() (created
        // first if it doesn't exist yet) via ObjectWriter - frame's own
        // registered properties (title, bounds, name, ...; its real
        // runtime class if it's ever a Frame subclass, e.g. PopupFrame),
        // plus its rootView (and rootView's own childViews subtree)
        // nested under a "rootView" key - see Frame::rootView()'s own
        // comment for why that link needs writeNested() rather than an
        // ordinary registered property. Returns false if frame.getName()
        // is empty or the file couldn't be written.
        bool writeFrame(Frame& frame, bool writeDefaults = false) const;

        // Every write*() below takes a trailing writeDefaults (default false): false leaves out each
        // property still at its default value, so the file only carries what was changed; true writes
        // every property regardless (see ObjectWriter::setWriteDefaults()).

        // Delegates to writeFrame(dialog.frame()) - see Dialog::frame().
        bool writeDialog(Dialog& dialog, bool writeDefaults = false) const;

        // Writes "<name>.newui" under resourcesDir() from view - the
        // written "type" tag (and full property set) comes from view's
        // own real runtime class (classinfo(typeid(view))), not whatever
        // static type the caller happens to hold it as, so a SubView (or
        // any concrete widget) round-trips as itself, symmetric with
        // loadView()'s own polymorphic reconstruction. Returns false if
        // name is empty, view's runtime class isn't registered, or the
        // file couldn't be written.
        bool writeView(View& view, const std::string& name, bool writeDefaults = false) const;

        // Write-side counterpart to loadRootView(T&, bundleName) - for a
        // standalone RootView (or registered proxy - see loadRootView()'s
        // own comment) with no owning Frame. Unlike writeFrame() (which
        // always writes the whole Frame fresh), this preserves every
        // other top-level key an existing "<bundleName>.newui" already
        // has (title, bounds, animations, ...) - only "rootView" is
        // replaced - so editing a Frame-less view of a file a real Frame
        // elsewhere still loadFrame()s from doesn't silently drop that
        // Frame's own data. Returns false if bundleName is empty or the
        // file couldn't be written. Same templated/explicit-instantiation
        // shape as loadRootView() - see its own comment.
        //
        // designMode, when true, writes target's real Class::proxyFor()
        // name (e.g. "RootView") as the "rootView" node's own "type" tag
        // instead of target's actual class name (e.g. "RootViewProxy") -
        // see ObjectWriter::isDesignMode()/Class::proxyFor()'s own
        // comments - so a file written from a design-time proxy tree still
        // reads as an ordinary RootView-shaped document. A no-op for a T
        // with no registered proxyFor() (RootView itself, in particular),
        // so callers that never use proxies don't need to pass this at
        // all. Defaults to false, same reasoning as loadRootView()'s own
        // designMode parameter.
        template<typename T>
        bool writeRootView(T& target, const std::string& bundleName, bool designMode = false, bool writeDefaults = false) const;

        // Write-side counterpart to loadRootViewFromFile(). Same
        // preserve-other-keys behavior as writeRootView(), resolved
        // directly against absolutePath. Doesn't create the containing
        // directory - the document is expected to already live there.
        template<typename T>
        bool writeRootViewToFile(T& target, const std::string& absolutePath, bool designMode = false, bool writeDefaults = false) const;

        // Text counterparts of the *FromFile/*ToFile functions above - the same document format,
        // for an editor that shows or edits a document's text (a designer's Source view). The file
        // versions are built on these.
        //
        // writeRootViewToText(): target's tree as document text, keeping every other top-level key
        // of existingText (e.g. the frame's title) as it is - existingText may be empty.
        template<typename T>
        std::string writeRootViewToText(T& target, const std::string& existingText, bool designMode = false, bool writeDefaults = false) const;
        // loadRootViewFromText(): reads text's "rootView" into target. False - with a message such
        // as "line 3, column 5: ..." in *error, if given - when text doesn't parse or has no
        // "rootView" object; target is untouched then.
        template<typename T>
        bool loadRootViewFromText(T& target, const std::string& text, bool designMode = false,
            std::string* error = nullptr) const;
        // The frame title a document's text holds (its top-level "title"), read without building anything; empty
        // when it has none or doesn't parse.
        static std::string frameTitleFromText(const std::string& text);
        // text (a document, or empty) with its top-level "title" set to title, or removed when title is empty; the
        // other keys are kept. Text that doesn't parse is treated as empty.
        static std::string withFrameTitle(const std::string& text, const std::string& title);
        // Frame-level keys (title, ...) and animations from document text.
        bool loadFrameFromText(Frame& frame, const std::string& text) const;

        // Lazily parsed once from executableDir() + "\Info.json" (a plain
        // JSON5 read - Bundle isn't part of the View hierarchy).
        // appName() falls back to
        // Application::instance().getName() if Info.json is missing or
        // has no "name" key - re-read live on every such call (not cached
        // itself, unlike the Info.json-provided value), so it tracks a
        // later Application::setName() rather than freezing on whatever
        // name was current the first time appName() happened to be
        // called. appVersion() falls back to "" (Application has no
        // version concept to fall back to).
        const std::string& appName() const;
        const std::string& appVersion() const;

        // Info.json's optional "company" key - "" if the file or the key is absent. Used by
        // SettingsManager to pick the settings folder (<root>\<company>\<app>); no fallback.
        const std::string& company() const;

        // Info.json's optional "identifier" key, reverse-DNS ("org.example.MyApp") - "" if the file or the key is
        // absent; no fallback. On Linux it is the windows' app id, which the desktop matches to the app's .desktop
        // file (named <identifier>.desktop); without it the app id is Application::getName().
        const std::string& appIdentifier() const;

    private:
        Bundle();

        void ensureInfoLoaded() const;

        // Shared by loadFrame()/loadRootView()/loadView() - see its own
        // comment in bundle.cpp.
        bool parseNewuiFile(const std::string& name, reflection::ObjectReader& outReader) const;

        // Shared by writeFrame()/writeView() - see its own comment in
        // bundle.cpp.
        bool writeTextFile(const std::string& relativePath, const std::string& contents) const;

        std::string executableDir_;
        std::string resourcesDir_;
        bool packaged_ = false;  // inside an Apple .app bundle

        mutable bool infoLoaded_ = false;
        mutable std::string appName_;      // from Info.json only ("" if absent) - never overwritten by the fallback
        mutable std::string appVersion_;
        mutable std::string company_;
        mutable std::string identifier_;
        mutable std::string resolvedAppName_;  // scratch buffer for appName()'s live Application fallback

        // loadCachedImage()'s own cache - keyed by "<relativePath>@<width>x<height>"
        // rather than a struct key, since std::unordered_map has no
        // built-in tuple/struct hashing and this table is small/short-
        // lived enough (one Bundle singleton, a handful of distinct icon
        // sizes) that the string concatenation cost is irrelevant next to
        // the SVG parse it's avoiding.
        mutable std::unordered_map<std::string, BLImage> imageCache_;
    };

}

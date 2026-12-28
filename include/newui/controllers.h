#pragma once
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "newui/newui.h"
#include "newui/component.h"
#include "newui/font.h"
#include "newui/geometry.h"
#include "newui/models.h"

namespace newui {
    class Frame;
    class View;
    class SubView;
    class Animation;
    class Item;
    class ListItem;
    class TreeItem;
    class TableItem;

    // The C in MVC - owns/observes a Model, reacting to its onChanged via
    // modelChanged(). Deliberately not View-aware at all: a basic Control
    // (controls.h) doesn't need one of these - it's just a View reacting to
    // its own mouse/keyboard input, no real data behind it. Controller (and
    // ViewController below, which extends it) are for the more complex
    // case: a widget (e.g. a future ListView/TreeView) or a whole screen
    // whose content is driven by real data.
    //
    // A data-driven Control is expected to *have a Controller* (composition),
    // not inherit from it: it owns it as a component through its
    // setController() (TextField, ListView, ...), never by value or in a
    // smart pointer, and keeps a plain pointer - keeps the View-hierarchy class
    // (presentation) and the Controller (data mediation) as separate
    // collaborators rather than one class doing both jobs. ViewController
    // is the one place this codebase does inherit from Controller directly:
    // a screen-level controller genuinely *is* one, not just "has one."
    class Controller : public Component {
    public:
        Controller() = default;
        virtual ~Controller();

        // A model nobody owns becomes the controller's; one owned elsewhere is only used and must outlive the
        // controller. The model replaced (or dropped with nullptr) is freed if the controller owned it.
        // Subclasses narrow this to their own model type but hold nothing of their own.
        void setModel(Model* val);

        const Model* model() const { return model_; }
        Model* model() { return model_; }

        // Fired whenever model()'s onChanged fires, once a Model is set
        // (see setModel()). Override to react; returning
        // SyncReturn::Handled vs Ignored only matters if something else is
        // also subscribed to the same Model's onChanged directly and cares
        // about early-out - see Delegate::syncCall()'s doc comment in
        // delegate.h. Default does nothing and reports Ignored.
        virtual SyncReturn modelChanged(Model&) { return SyncReturn::Ignored; }

        // The effective control size of the view that owns this controller (a list view owns the controller it made; a drop-down
        // owns the one its popup list shares), Regular when no view owns it: what automatic row heights and item text follow.
        //@reflect ignore=true
        ControlSize ownerControlSize() const;

    protected:
        void notification(Component& component, Operation operation) override;
        void freeOwnedComponent(Component& component) override;

    private:
        Model* model_ = nullptr;
        Connection modelChangedConnection_;
    };

    // Drives one Frame (a top-level window) over its lifetime, modeled on AppKit's NSWindowController: the Frame is made and loaded first,
    // but the native window - and with it the root view, the HWND other windows must be owned by, and everything that needs a live window -
    // only exists once the application creates it. This controller waits for that (Frame::onCreated) and then calls frameDidLoad() once, so a
    // subclass's constructor does nothing but store what it was given, and everything that needs the window is built in frameDidLoad().
    //
    // The other window events are forwarded the same way (frameShouldClose / frameWillClose / frameDidResize), so a subclass overrides what it
    // needs and never subscribes to the Frame itself.
    //
    // The controller belongs to its frame: attach it with frame->addComponent(new T(*frame)) and the frame frees it. Whether the user
    // closes the window or the frame is free()d, the controller is freed after the window and views are gone, so its
    // beforeDestruction() and destructor must not read them (frameWillClose() still can). What the views refer to may therefore be a
    // member of the controller.
    // It does not own the Frame. This is enforced when it loads: a controller its frame does not own asserts in debug
    // builds, does not run frameDidLoad(), and reports it in loadError() (which quits the application when the window was being created).
    //
    // A controller made for a Frame whose window already exists is loaded by calling load() once it is attached to the frame; load() is a
    // no-op after the first successful call and is also what a caller uses to run frameDidLoad() for a Frame that will never get a native
    // window.
    //
    // Setup: the frame owns the FrameController, and the root view owns the controllers for the window's features:
    //
    //     auto* frame = Application::instance().createFrame<Frame>();
    //     frame->addComponent(new MainController(*frame));
    //
    //     void frameDidLoad() override {
    //         search_ = frame().rootView().createOwned<SearchController>(frame().rootView());
    //     }
    //
    // The root view frees what it owns, last added first, as the first step of its own teardown (the window's WM_DESTROY): every view and the
    // native window still exist, so a feature controller's beforeDestruction() may still read them (to save window placement, say), and no
    // view has been torn down yet. Subscriptions a controller makes with Component::connect() end before its beforeDestruction() runs, so
    // nothing calls back into a controller on its way out. Override beforeDestruction() to stop what would otherwise reach it later:
    // background work (cancel, then wait), then the work it queued (RunLoop::cancelPosts(this)), and run-loop actions it registered.
    // A vetoed close frees nothing. Something that can outlive such a controller is told when it goes (onFreeing()).
    class FrameController : public Controller {
    public:
        explicit FrameController(Frame& frame);
        ~FrameController() override;

        FrameController(const FrameController&) = delete;
        FrameController& operator=(const FrameController&) = delete;

        Frame& frame() const { return frame_; }
        // True once frameDidLoad() has run.
        bool isLoaded() const { return loaded_; }
        // Runs frameDidLoad() if it has not run yet and the frame owns this. Called by Frame::onCreated. An exception from frameDidLoad() is caught (it would unwind
        // through the window procedure) and kept in loadError(); created by the application, a failed load also quits the loop.
        void load();
        // Why the last load() failed (the exception frameDidLoad() ended with, or that the frame does not own this); empty when it succeeded.
        const std::string& loadError() const { return loadError_; }

    protected:
        // The window and its root view exist (Frame::frameHandle() is valid). Build everything that needs them here.
        virtual void frameDidLoad() {}
        // The user asked to close (title bar X, Alt+F4); set canClose to false to keep the window open.
        virtual void frameShouldClose(bool& canClose) { (void)canClose; }
        // The close was not vetoed; the window is about to go.
        virtual void frameWillClose() {}
        virtual void frameDidResize(const Size& size) { (void)size; }

    private:
        SyncReturn handleCreated(Frame&);
        SyncReturn handleClosing(Frame&, bool& canClose);
        SyncReturn handleSized(Frame&, const Size& size);

        Frame& frame_;
        bool loaded_ = false;
        std::string loadError_;
        Connection createdConnection_;
        Connection closingConnection_;
        Connection sizedConnection_;
    };

    // Who frees a child ViewController added with ViewController::addChildController().
    enum class ChildOwnership {
        Caller,  // whoever made it, as for any other object
        Parent,  // the parent controller owns it (Component::addComponent): a heap object, freed when the parent is free()d
    };

    // The VC in MVC - owns exactly one root SubView (view()), lazily built
    // via loadView()/viewDidLoad(), plus an appear/disappear lifecycle and
    // parent/child containment - modeled on UIKit's UIViewController, sized
    // down to what this toolkit actually needs (no navigation stack, no
    // storyboard-equivalent - loadView() is the *only* way a view gets
    // built here, not a rarely-overridden fallback the way it is in real
    // UIKit).
    //
    // present()/dismiss() (and the addChildController()/
    // removeFromParentController() convenience wrappers around them) do
    // three things together as one operation, unlike UIKit's more granular
    // addChild()+view.addSubview()+didMove(toParent:) split: attach the
    // view into its container, run containment bookkeeping, and drive the
    // appear/disappear lifecycle - including, optionally, a real animated
    // transition (see appearingAnimation()/disappearingAnimation()).
    // Combining them is a deliberate simplification for this toolkit: with
    // nothing else to coordinate multiple independent container APIs
    // against (UIKit keeps its steps separate partly for that flexibility),
    // one call that can't be misused (forgetting the view-attach half, or
    // firing lifecycle callbacks without ever attaching the view) is more
    // valuable here than matching UIKit's exact call shape.
    class ViewController : public Controller {
    public:
        ViewController() = default;

        // Child controllers still listed here are left without a parentController().
        //
        // Does NOT fire viewWillDisappear()/viewDidDisappear() - calling a
        // virtual function from a destructor never reaches an overriding
        // subclass's version (its part of the object is already gone by
        // the time ~ViewController runs), so this only does the non-
        // virtual cleanup: detach view() from its container if still
        // attached, then free() it - unless a component owns it
        // (it is then left to that owner), or it has been destroyed already.
        // Call dismiss() first for a clean lifecycle-callback-driven teardown.
        virtual ~ViewController();

        // Lazily builds view() on first access (loadView(), then
        // viewDidLoad() - see those). Never rebuilt afterward, even across
        // present()/dismiss() cycles.
        SubView* view();

        bool isViewLoaded() const { return view_ != nullptr; }

        ViewController* parentController() const { return parentController_; }
        const std::vector<ViewController*>& childControllers() const { return childControllers_; }

        // Attaches view() into container, firing viewWillAppear() then -
        // once appearingAnimation() (if any) finishes playing -
        // viewDidAppear(). If parent is non-null, also registers this as
        // one of parent's childControllers() (parentController()). Pass
        // parent=nullptr for a top-level ViewController with no parent
        // controller (e.g. the app's main screen, presented straight into
        // a RootView).
        void present(View* container, ViewController* parent = nullptr);

        // Reverse of present(): fires viewWillDisappear(), then - once
        // disappearingAnimation() (if any) finishes playing - detaches
        // view() from its container, clears containment, and fires
        // viewDidDisappear(). A no-op if not currently presented. Safe to
        // present() again afterward - view() itself isn't destroyed here.
        void dismiss();

        // Convenience for the common case: presenting into a parent
        // controller's own view(). Equivalent to
        // child->present(view(), this).
        //
        // With ChildOwnership::Parent this controller also takes ownership of
        // child, which must be a heap object nothing else deletes. Dismissing
        // either one frees nothing; the child is freed when this controller is,
        // and goes with it however this controller is ended (free(), its own
        // owner, or `delete`). If ownership is refused (see
        // Component::addComponent) nothing is presented.
        void addChildController(ViewController* child, ChildOwnership ownership = ChildOwnership::Caller);

        // Convenience matching addChildController() above - equivalent to
        // dismiss().
        void removeFromParentController() { dismiss(); }

    protected:
        // Builds and returns this controller's root view. Called at most
        // once, the first time view() is accessed - required override,
        // unlike UIKit's loadView() (which can be skipped entirely when a
        // storyboard/XIB builds the view instead; this toolkit has no such
        // alternative).
        virtual SubView* loadView() = 0;

        // One-time setup after loadView() - the view exists but isn't
        // necessarily attached to anything live yet (rootView() may still
        // be null). Default does nothing.
        virtual void viewDidLoad() {}

        // view() has just been attached to container (see present()) -
        // rootView()/getBounds() etc. are valid, but if appearingAnimation()
        // provided a transition, it hasn't played yet (the view may be at
        // its pre-transition state, e.g. transparent/off-screen).
        virtual void viewWillAppear() {}

        // view() is fully "in" - attached, and appearingAnimation() (if
        // any) has finished playing.
        virtual void viewDidAppear() {}

        // view() is about to disappear - still fully attached/valid;
        // disappearingAnimation() (if any) hasn't played yet. The usual
        // place to stop anything viewWillAppear()/viewDidAppear() started
        // (timers, subscriptions) - matches the common real-world UIKit
        // advice to pair start/stop in the "will" hooks rather than
        // waiting for "did", so cleanup doesn't depend on a transition
        // actually finishing.
        virtual void viewWillDisappear() {}

        // view() has just been detached from its container (see
        // dismiss()) - disappearingAnimation() (if any) has already
        // played.
        virtual void viewDidDisappear() {}

        // Optional real transition, built via AnimationManager::addAnimation()
        // and returned here - e.g. a fade/slide keyed on one of view()'s
        // fields (registered through PropertyManager, see animation.h) or
        // any other ObservableProperty. Default nullptr: viewDidAppear()/
        // the actual detach+viewDidDisappear() then follow viewWillAppear()/
        // viewWillDisappear() immediately, with no gap - the common case
        // costs nothing. When provided, present()/dismiss() defer until
        // AnimationManager::currentFrame() reaches the returned Animation's
        // endTime().
        virtual Animation* appearingAnimation() { return nullptr; }
        virtual Animation* disappearingAnimation() { return nullptr; }

    private:
        void finishAppearing();
        void finishDisappearing();
        void waitForAnimationThen(Animation* animation, void (ViewController::* onComplete)());

        SubView* view_ = nullptr;
        // The view was destroyed by its parent or owner (view_ was cleared from its onFreeing()); it is not built again.
        bool viewGone_ = false;
        // Where a wait for an animation is queued, until it finishes; cancelled if this goes first.
        RunLoop* animationLoop_ = nullptr;
        View* container_ = nullptr;
        ViewController* parentController_ = nullptr;
        std::vector<ViewController*> childControllers_;
    };

    // Owns/tracks a set of open Document instances (models.h) - the app-
    // wide coordinator half of this toolkit's document-based-app support,
    // modeled on (a deliberately scoped-down version of) AppKit's
    // NSDocumentController: tracks documents(), which one is
    // activeDocument(), and add/open/close. There's no per-document
    // "window controller" class here the way AppKit has NSWindowController -
    // a screen showing one Document is just an ordinary ViewController
    // with setModel(document) called on it (Controller::setModel(), Document
    // being a Model), so nothing new is needed for that half.
    //
    // No document-type-to-class factory/registry (NSDocumentController's
    // "which NSDocument subclass handles this file extension" mapping) -
    // out of scope until there's more than one concrete Document subclass
    // to map between; a caller constructs the right concrete Document
    // itself (`new MyTextDocument()`) and hands it to addDocument()/
    // openDocument().
    //
    // closeDocument() itself never prompts - it just closes. Unsaved-
    // changes protection is the separate, opt-in confirmDiscardChanges()/
    // closeDocumentWithPrompt() below - anything about to throw a modified
    // Document away (close, New, Open over it) should go through one of
    // them. The prompt UI is a replaceable policy (setUnsavedChangesHandler()
    // / setSavePathProvider()), defaulting to a Yes/No/Cancel message box
    // and a Save As file dialog - same "give hooks, don't force a specific
    // UI policy" principle as Model::updateAllViews() not dictating what
    // "repaint to reflect new data" looks like either.
    //
    // Not itself wired to any particular View (e.g. a TabControl showing
    // one tab per document) - subscribe onDocumentAdded()/
    // onDocumentWillClose()/onActiveDocumentChanged() to drive whatever
    // widget represents "which documents are open" in a real app; keeping
    // DocumentController ignorant of which widget that is is what lets a
    // single-window (tabbed) app and a future multi-window app share it
    // unchanged.
    // What the user chose when asked about a modified Document's unsaved changes.
    enum class UnsavedChangesChoice {
        Save,
        Discard,
        Cancel,
    };

    class DocumentController : public Controller {
    public:
        DocumentController() = default;

        typedef std::function<UnsavedChangesChoice(Document&)> UnsavedChangesHandler;
        // Returns the path to save an untitled Document to, or "" if the user cancelled.
        typedef std::function<std::string(Document&)> SavePathProvider;

        // Replace the default UI (message box / Save As dialog) - e.g. a custom in-app View, or a
        // canned answer for tests. Passing an empty function restores the default.
        void setUnsavedChangesHandler(UnsavedChangesHandler handler) { unsavedChangesHandler_ = std::move(handler); }
        void setSavePathProvider(SavePathProvider provider) { savePathProvider_ = std::move(provider); }

        // Returns the path to open, or "" if the user cancelled. Default: the native Open dialog.
        typedef std::function<std::string()> OpenPathProvider;
        void setOpenPathProvider(OpenPathProvider provider) { openPathProvider_ = std::move(provider); }
        // Told when a load/save fails (message is already worded, e.g. "Could not save C:\x.svg").
        // Default: an error message box.
        typedef std::function<void(const std::string& message)> ErrorHandler;
        void setErrorHandler(ErrorHandler handler) { errorHandler_ = std::move(handler); }

        // The UI hooks the commands below go through. Defaults use the handlers set above, else the native
        // dialogs / message boxes; a derived controller overrides them to supply its own file filters, owner
        // window and error reporting.
        virtual UnsavedChangesChoice askUnsavedChanges(Document& document);
        virtual std::string chooseSavePath(Document& document);  // "" = cancelled
        virtual std::string chooseOpenPath();                    // "" = cancelled
        virtual void reportError(const std::string& message);

        // ---- File commands on one Document (single-document apps keep reusing theirs; none of these
        // touch documents() - they work on a Document that was never addDocument()'d too) ----

        // Save: writes to filePath(), or goes to saveDocumentAs() when the document has none yet.
        // False on cancel or failure (failures are reported through the error handler).
        bool saveDocument(Document& document);
        // Save As: asks for a path (SavePathProvider) and saves there.
        bool saveDocumentAs(Document& document);
        // Open: confirmDiscardChanges(), then asks for a path (OpenPathProvider) unless `path` is given and
        // loads it into the document. False on cancel/failure; on a failed load the document keeps its content.
        bool openInto(Document& document, const std::string& path = std::string());
        // New: confirmDiscardChanges(), then clearContent() (the caller empties its own data) and
        // Document::reset(). False if the user cancelled.
        bool newInto(Document& document, const std::function<void()>& clearContent);

        // True if it's fine to proceed with throwing document's current state away: it isn't
        // modified, or the user chose Discard, or chose Save and the save succeeded. False if the
        // user cancelled, cancelled the Save As picker, or the save failed (the document is left
        // untouched, still modified). Never modifies documents() itself.
        bool confirmDiscardChanges(Document& document);

        // confirmDiscardChanges(*document), then closeDocument(document) if allowed. Returns false
        // (document left open) if it wasn't. A null/unregistered document is a no-op returning true.
        bool closeDocumentWithPrompt(Document* document);

        // The documents are components this owns: they go with it, without onDocumentWillClose() (call closeDocument() on
        // each first for a notified shutdown).

        typedef Delegate<DocumentController, Document&> DocumentEventDelegate;
        typedef Delegate<DocumentController> ActiveDocumentChangedDelegate;

        // Fired right after document is added to documents() (see
        // addDocument()/openDocument()) - e.g. to build the tab/window
        // representing it.
        DocumentEventDelegate onDocumentAdded;

        // Fired right before document is removed from documents() and
        // deleted (see closeDocument()) - document is still fully valid
        // here (isModified()/filePath() etc. all still readable).
        DocumentEventDelegate onDocumentWillClose;

        // Fired whenever activeDocument() changes, including to nullptr
        // (the last open document was just closed).
        ActiveDocumentChangedDelegate onActiveDocumentChanged;

        const std::vector<Document*>& documents() const { return documents_; }

        Document* activeDocument() const { return activeDocument_; }

        // A no-op if document isn't in documents() (including nullptr,
        // for "no active document") other than nullptr itself.
        void setActiveDocument(Document* document);

        // Owns document (a heap object, addComponent) - registers it, fires
        // onDocumentAdded(), and makes it activeDocument(). A no-op for a
        // null or already-registered document.
        void addDocument(Document* document);

        // Convenience: addDocument(document) then document->load(path).
        // document is added either way (even if the load fails) - the
        // caller decides whether to closeDocument() it or leave it as an
        // empty/unsaved document the user can retry Open or Save As on.
        // Returns load()'s result.
        bool openDocument(Document* document, const std::string& path);

        // Removes document from documents() and frees it - see this
        // class's own comment on why no unsaved-changes prompt happens
        // here. Fires onDocumentWillClose() first, then - if document was
        // activeDocument() - moves to whichever document is now last in
        // documents() (or nullptr, if none remain), firing
        // onActiveDocumentChanged(). A no-op if document isn't in
        // documents() (including nullptr).
        void closeDocument(Document* document);

    protected:
        // A document freed some other way leaves documents().
        void notification(Component& component, Operation operation) override;

    private:
        std::vector<Document*> documents_;
        Document* activeDocument_ = nullptr;
        UnsavedChangesHandler unsavedChangesHandler_;
        SavePathProvider savePathProvider_;
        OpenPathProvider openPathProvider_;
        ErrorHandler errorHandler_;
    };

    // Owns/recycles Item instances (items.h) for a widget walking a
    // Model's currently-visible range (a future ListView/TreeView/
    // TableView) - see items-plan.md and Item's own class comment for the
    // full ownership story: the owning SubView borrows an Item from
    // createItem(), paints with it, then hands it back via releaseItem()
    // once done - it never deletes an Item itself.
    //
    // Extends Controller (not just Model access - createItem()/
    // releaseItem() too) since "which Item to construct, and how to reuse
    // one" is real controller-level policy, same category of thing as
    // Controller::modelChanged() reacting to the Model - not something a
    // basic Control (controls.h) needs either.
    //
    // No createItem() declared here - deliberately: ListController/
    // TreeController/TableController below each take the index shape
    // natural to their own kind of Model access (a plain std::size_t, a
    // row/col pair, a root-to-node path), so there's no single signature
    // to declare virtual at this level. What *is* shared across all three
    // is everything index-independent: which class name to instantiate,
    // reflection-based construction of it, and pooling already-built
    // instances for reuse - all provided here.
    class ItemController : public Controller {
    public:
        ItemController() = default;
        virtual ~ItemController() = default;

        const std::string& defaultItemClassName() const { return defaultItemClassName_; }
        void setDefaultItemClassName(const std::string& name) { defaultItemClassName_ = name; }

        // Returns item to the pool for later reuse by
        // takeFromPoolOrInstantiate() - this ItemController owns it from
        // this point on, same as if it had just constructed it itself. A
        // no-op for nullptr.
        virtual void releaseItem(Item* item);

        // The pixel size (both dimensions) an icon returned by iconFor()
        // (declared per-shape on ListController/TreeController/
        // TableController below, not here - see their own comments for
        // why) should be rasterized/painted at, and the gap left between
        // it and the text that follows. Shape-independent, so it lives
        // here rather than being duplicated per subclass; a subclass
        // overrides these instead of iconFor() alone if it wants a
        // different icon size for its own rows. ListItem/TreeItem/
        // TableItem's own default paint() (items.cpp) is the only thing
        // that actually calls these - a fully custom Item::paint()
        // override (ToolboxItem, e.g.) is free to ignore both and lay out
        // however it likes, including calling paintItemIcon() itself with
        // its own numbers.
        virtual float iconSize() const { return 0.0f; }
        virtual float iconGap() const { return 6.0f; }

    protected:
        // Reflection-based construction: looks up className via
        // reflection::classinfo() and constructs a fresh instance via its
        // registered default constructor (see reflection.md - every
        // concrete class under include/newui, including Item's own
        // subclasses, gets one of these auto-generated by reflectgen, no
        // manual registration needed). Throws std::runtime_error on any
        // failure - unknown class name, an abstract class, no default
        // constructor, or registerReflectionData() (reflection.md) never
        // having been called at all (a real, confirmed live trap - see
        // ListView's own class comment, controls.h) - rather than
        // returning nullptr: a caller that configured (or defaulted to) a
        // real Item class name expects a real Item back, every time: a
        // silent null here previously meant a whole ListView could render
        // as nothing at all with no crash, no error, no visible clue why.
        // Never returns nullptr.
        Item* instantiateItem(const std::string& className) const;

        // Pops a pooled Item if one's available (see releaseItem()),
        // otherwise instantiateItem(className). Assumes - not enforced -
        // that a given ItemController instance's pool only ever holds
        // instances of its own defaultItemClassName(): nothing here
        // filters the pool by dynamic type before popping, since nothing
        // in this class ever pools an Item of any other class than the
        // one its own createItem() (see ListController/TreeController/
        // TableController below) instantiates.
        Item* takeFromPoolOrInstantiate(const std::string& className);

    private:
        std::string defaultItemClassName_;
        std::vector<std::unique_ptr<Item>> pool_;
    };

    // ItemController for a flat, 0-based-indexed list.
    // @reflect category=controllers
    class ListController : public ItemController {
    public:
        ListController();

        // Default ignores index entirely and just instantiates
        // defaultItemClassName() (or reuses a pooled one) - per items-
        // plan.md, this is the method a subclass overrides to pick a
        // different Item class for particular indices (e.g. a header row
        // mixed in among ordinary data rows).
        virtual ListItem* createItem(std::size_t index);

        // A Bundle-relative resource path (see Bundle::resourcePath()) to
        // paint alongside index's own row, or std::nullopt for no icon -
        // default. Deliberately controller-level, not Model-level: an
        // icon is a presentation decision (which glyph represents this
        // row), not data the row's own Model actually holds, matching
        // Controller's existing "behavior/presentation policy, not
        // content" role here (createItem() picks which Item class to use
        // per the same reasoning). ListItem::paint()'s own default
        // (items.cpp) is the only thing that calls this.
        virtual std::optional<std::string> iconFor(std::size_t index) const { return std::nullopt; }

        // Narrows Controller's own model()/setModel() to ListModel
        // specifically - hides (not overrides; no covariant relationship
        // between a plain Model* and a ListModel*) Controller::model()/
        // setModel() for any caller holding this as a ListController,
        // giving a compile-time guarantee that whatever's attached is
        // genuinely list-shaped (models.h - ListModel's own class comment)
        // for any caller going through *this* pair. Controller::model()/
        // Controller::setModel() are non-virtual, though, so they're still
        // reachable - and the compile-time guarantee bypassable - via a
        // Controller&/Controller* to this same object. model() below uses
        // dynamic_cast (not static_cast) specifically to catch that: a
        // real, non-null Model that isn't actually a ListModel throws
        // rather than silently handing back a pointer that isn't really of
        // the type it claims - the same "fail loud on a genuinely broken
        // invariant" convention Button::paint()'s own font check already
        // uses (throw std::runtime_error, controls.cpp).
        ListModel* model() {
            Model* base = Controller::model();
            if (base == nullptr) {
                return nullptr;
            }
            ListModel* asListModel = dynamic_cast<ListModel*>(base);
            if (asListModel == nullptr) {
                throw std::runtime_error("ListController::model: attached Model is not a ListModel");
            }
            return asListModel;
        }

        const ListModel* model() const {
            const Model* base = Controller::model();
            if (base == nullptr) {
                return nullptr;
            }
            const ListModel* asListModel = dynamic_cast<const ListModel*>(base);
            if (asListModel == nullptr) {
                throw std::runtime_error("ListController::model: attached Model is not a ListModel");
            }
            return asListModel;
        }

        // Controller::setModel()'s ownership rule, narrowed to a ListModel. This is also the setter
        // reflection uses, so a saved design's model is rebuilt and attached on load.
        void setModel(ListModel* model) {
            Controller::setModel(model);
        }

        // "How many rows" - a plain forwarder to Model::size() (models.h),
        // null-checked so every caller (ListView, controls.h) doesn't have
        // to. Not itself the customization point (Model::size() is) - see
        // Model::size()'s own doc comment for why "how many items" lives
        // on Model rather than here.
        std::size_t itemCount() const { return model() != nullptr ? model()->size() : 0; }

        // Fired whenever model()'s own onChanged fires (via modelChanged()
        // below) - a real ListView (controls.h) subscribes to this rather
        // than to model()->onChanged directly, keeping the View->
        // Controller->Model chain Controller's own class comment
        // describes; also usable by any future non-ListView consumer of a
        // ListController.
        typedef Delegate<ListController> DataChangedDelegate;
        DataChangedDelegate onDataChanged;

        // The row height as set: 0 (the default) is automatic, which resolvedItemHeight() makes the row height of the UI font at
        // the control size of the view that owns this controller (FontManager::uiControlHeight()), so rows follow the control
        // size, the DPI and the text size. The saved value, like ViewStyle::font(): an automatic height is never pinned.
        float defaultItemHeight() const { return defaultItemHeight_; }
        void setDefaultItemHeight(float height) { defaultItemHeight_ = height > 0.0f ? height : 0.0f; }
        //@reflect ignore=true
        float resolvedItemHeight() const;

        // The row height for index - default just returns
        // resolvedItemHeight() (a plain, uniform row height) regardless of
        // index; a subclass overrides this to vary height per row based
        // on that row's own content (e.g. a taller row for an image, a
        // shorter one for a plain text row) - the ListView (controls.h)
        // painting/scrolling/hit-testing that row consults this, not a
        // fixed constant of its own, so a customized ListController can
        // change it without ListView needing to know why.
        virtual float itemHeight(std::size_t index) const { return resolvedItemHeight(); }

        // Sum of itemHeight(i) for every i in [0, itemCount()) - the real
        // total content height a ListView needs for its own
        // onQueryContentSize. O(itemCount()) - a plain loop, not cached;
        // fine for the list sizes this phase targets. A future
        // optimization, if this ever needs to scale further, would cache
        // cumulative offsets and invalidate them from onDataChanged
        // (above) rather than recomputing here on every call.
        float totalHeight() const;

        // The row rect's own top-left Y (content-space, unscrolled) for
        // index - sum of itemHeight(i) for every i < index. Same O(index)
        // cost/caching note as totalHeight() above.
        float itemOffset(std::size_t index) const;

        // The index whose row rect actually contains contentY (content-
        // space, unscrolled - itemOffset(index) <= contentY <
        // itemOffset(index) + itemHeight(index)). Same linear-scan
        // cost/caching note as totalHeight()/itemOffset() above. Returns
        // itemCount() (one past the last valid index) if contentY is at
        // or beyond totalHeight(), or if itemCount() is 0.
        std::size_t indexAt(float contentY) const;

    protected:
        SyncReturn modelChanged(Model& sender) override {
            onDataChanged(*this);
            return SyncReturn::Handled;
        }

    private:
        float defaultItemHeight_ = 0.0f;
    };

    // ItemController for a tree, addressed by path - the sequence of
    // child indices from the root down to a given node (an empty path is
    // the root itself).
    //
    // A tree needs one real thing ListController didn't: turning "which
    // nodes are currently visible" (real hierarchy + expand/collapse
    // state) into the same flat, indexable row space ListController
    // already offered for free (a plain 0-based item count). visibleCount()/
    // pathAt() below are that flattening - see their own doc comments for
    // why the result is cached, unlike every other O(itemCount()) loop in
    // this class (and in ListController) that deliberately isn't.
    // @reflect category=controllers
    class TreeController : public ItemController {
    public:
        TreeController();

        // Default ignores path entirely - see ListController::createItem()'s
        // own comment.
        virtual TreeItem* createItem(const std::vector<std::size_t>& path);

        // See ListController::iconFor()'s own comment - same reasoning,
        // just keyed by path instead of a flat index.
        virtual std::optional<std::string> iconFor(const std::vector<std::size_t>& path) const { return std::nullopt; }

        // Narrows Controller's own model()/setModel() to TreeModel
        // specifically - same dynamic_cast+throw pattern
        // ListController::model()/setModel() already use (their own doc
        // comment explains the non-virtual-Controller::setModel()-bypass
        // this catches) - see models.h's TreeModel for why this type.
        TreeModel* model() {
            Model* base = Controller::model();
            if (base == nullptr) {
                return nullptr;
            }
            TreeModel* asTreeModel = dynamic_cast<TreeModel*>(base);
            if (asTreeModel == nullptr) {
                throw std::runtime_error("TreeController::model: attached Model is not a TreeModel");
            }
            return asTreeModel;
        }

        const TreeModel* model() const {
            const Model* base = Controller::model();
            if (base == nullptr) {
                return nullptr;
            }
            const TreeModel* asTreeModel = dynamic_cast<const TreeModel*>(base);
            if (asTreeModel == nullptr) {
                throw std::runtime_error("TreeController::model: attached Model is not a TreeModel");
            }
            return asTreeModel;
        }

        // Controller::setModel()'s ownership rule, narrowed to a TreeModel.
        void setModel(TreeModel* model) {
            Controller::setModel(model);
            invalidateVisibleList();
        }

        // Whether path is currently expanded (its own children, if any,
        // count toward visibleCount()/pathAt() below) - collapsed
        // (false) for any path never explicitly expanded, including one
        // that doesn't currently exist in the model at all.
        bool isExpanded(const std::vector<std::size_t>& path) const {
            return expandedPaths_.count(path) != 0;
        }

        // Setting a path's expand state to what it already was is a
        // no-op - no invalidation, no onDataChanged. Otherwise
        // invalidates the cached visible list (below) and fires
        // onDataChanged, same as a real model mutation - a hosting
        // TreeView needs to know either way that "how many visible rows,
        // and which ones" may have changed.
        void setExpanded(const std::vector<std::size_t>& path, bool expanded) {
            bool wasExpanded = isExpanded(path);
            if (wasExpanded == expanded) {
                return;
            }
            if (expanded) {
                expandedPaths_.insert(path);
            } else {
                expandedPaths_.erase(path);
            }
            invalidateVisibleList();
            onDataChanged(*this);
        }

        // Replaces the whole expand state in one step: onDataChanged fires once, or not at all when nothing changes.
        //@reflect ignore=true
        void setExpandedPaths(std::set<std::vector<std::size_t>> paths) {
            if (paths == expandedPaths_) {
                return;
            }
            expandedPaths_ = std::move(paths);
            invalidateVisibleList();
            onDataChanged(*this);
        }
        //@reflect ignore=true
        const std::set<std::vector<std::size_t>>& expandedPaths() const { return expandedPaths_; }

        void toggleExpanded(const std::vector<std::size_t>& path) {
            setExpanded(path, !isExpanded(path));
        }

        // How many rows are currently visible, given the real hierarchy
        // (TreeModel::childCount()) and expand state above - the tree
        // analog of ListController::itemCount(). Rebuilds the cached
        // visible list first if anything invalidated it since the last
        // call (see rebuildVisibleListIfNeeded()'s own doc comment).
        std::size_t visibleCount() const {
            rebuildVisibleListIfNeeded();
            return visiblePaths_.size();
        }

        // Which tree path a given visible row actually is - the other
        // half of the flattening visibleCount() above describes.
        // Undefined for visibleIndex >= visibleCount() (matches
        // std::vector::operator[]'s own contract - callers here are
        // always TreeView's own already-range-checked loops/lookups).
        const std::vector<std::size_t>& pathAt(std::size_t visibleIndex) const {
            rebuildVisibleListIfNeeded();
            return visiblePaths_[visibleIndex];
        }

        // The visible row index path is currently sitting at, if it's
        // visible at all (every ancestor expanded) - std::nullopt
        // otherwise (path is collapsed-away, or doesn't exist). A linear
        // search over the cached visible list - used by TreeView's own
        // Shift+click range-select to resolve its anchor path back to a
        // row index.
        std::optional<std::size_t> visibleIndexOf(const std::vector<std::size_t>& path) const {
            rebuildVisibleListIfNeeded();
            for (std::size_t i = 0; i < visiblePaths_.size(); ++i) {
                if (visiblePaths_[i] == path) {
                    return i;
                }
            }
            return std::nullopt;
        }

        // 0 (the default) is automatic - see ListController::defaultItemHeight().
        float defaultItemHeight() const { return defaultItemHeight_; }
        void setDefaultItemHeight(float height) { defaultItemHeight_ = height > 0.0f ? height : 0.0f; }
        //@reflect ignore=true
        float resolvedItemHeight() const;

        // The row height for visibleIndex - default just returns
        // resolvedItemHeight() regardless of index; a subclass overrides
        // this to vary height per row (by depth, or by that row's own
        // content) - same idea as ListController::itemHeight(), just
        // keyed by visible row index instead of a flat item index.
        virtual float itemHeight(std::size_t visibleIndex) const { return resolvedItemHeight(); }

        // Sum of itemHeight(i) for every i in [0, visibleCount()) - same
        // O(visibleCount()) plain-loop shape (not cached) as
        // ListController::totalHeight(); the expensive part (flattening
        // the real hierarchy) is what's cached, in rebuildVisibleListIfNeeded()
        // below, not this summation.
        float totalHeight() const;

        // Sum of itemHeight(i) for every i < visibleIndex - same shape
        // as ListController::itemOffset().
        float itemOffset(std::size_t visibleIndex) const;

        // The visible row index whose row rect contains contentY - same
        // shape as ListController::indexAt().
        std::size_t indexAt(float contentY) const;

        // Fired whenever model()'s own onChanged fires, or expand state
        // actually changes (setExpanded()/toggleExpanded() above) - a
        // real TreeView (controls.h) subscribes to this rather than to
        // model()->onChanged directly, same View->Controller->Model chain
        // reasoning ListController::onDataChanged already documents.
        typedef Delegate<TreeController> DataChangedDelegate;
        DataChangedDelegate onDataChanged;

    protected:
        SyncReturn modelChanged(Model& sender) override {
            invalidateVisibleList();
            onDataChanged(*this);
            return SyncReturn::Handled;
        }

    private:
        void invalidateVisibleList() { visibleListDirty_ = true; }

        // Rebuilds visiblePaths_ from scratch (a recursive-descent walk:
        // TreeModel::childCount() + isExpanded() at each level) only if
        // invalidateVisibleList() was called since the last rebuild -
        // unlike ListController's own deliberately-uncached O(n) loops
        // (Part 60's own reasoning: cheap enough to just redo per call),
        // this cache is load-bearing: TreeView::paint()'s per-row loop
        // calls pathAt() once per visible row, and re-walking the whole
        // hierarchy from scratch on every one of those would be real,
        // avoidable O(n) work per row instead of once per frame.
        void rebuildVisibleListIfNeeded() const;
        void appendVisibleChildren(const std::vector<std::size_t>& parentPath) const;

        std::set<std::vector<std::size_t>> expandedPaths_;
        mutable std::vector<std::vector<std::size_t>> visiblePaths_;
        mutable bool visibleListDirty_ = true;
        float defaultItemHeight_ = 0.0f;
    };

    // ItemController for a table, addressed by (row, col).
    // @reflect category=controllers
    class TableController : public ItemController {
    public:
        TableController();

        // Default ignores row/col entirely - see ListController::createItem()'s
        // own comment.
        virtual TableItem* createItem(std::size_t row, std::size_t col);

        // See ListController::iconFor()'s own comment - same reasoning,
        // just keyed by (row, col) instead of a flat index.
        virtual std::optional<std::string> iconFor(std::size_t row, std::size_t col) const { return std::nullopt; }

        // Same narrowing as ListController::model()/setModel() - attached Model must be a
        // TableModel (models.h), checked with dynamic_cast.
        TableModel* model() {
            Model* base = Controller::model();
            if (base == nullptr) {
                return nullptr;
            }
            TableModel* asTableModel = dynamic_cast<TableModel*>(base);
            if (asTableModel == nullptr) {
                throw std::runtime_error("TableController::model: attached Model is not a TableModel");
            }
            return asTableModel;
        }

        const TableModel* model() const {
            const Model* base = Controller::model();
            if (base == nullptr) {
                return nullptr;
            }
            const TableModel* asTableModel = dynamic_cast<const TableModel*>(base);
            if (asTableModel == nullptr) {
                throw std::runtime_error("TableController::model: attached Model is not a TableModel");
            }
            return asTableModel;
        }

        void setModel(TableModel* model) {
            Controller::setModel(model);
        }

        std::size_t rowCount() const { return model() != nullptr ? model()->rowCount() : 0; }
        std::size_t columnCount() const { return model() != nullptr ? model()->columnCount() : 0; }

        // Fired whenever model()'s own onChanged fires - same contract as
        // ListController::onDataChanged.
        typedef Delegate<TableController> DataChangedDelegate;
        DataChangedDelegate onDataChanged;

        // Rows are uniform height, so row <-> y is O(1) arithmetic, never a loop: a table is
        // expected to hold far more rows than a list (see TableView's own comment), and
        // ListController's O(n) offset scans would not survive a million of them.
        // As set; 0 (the default) is automatic: 22 px at Regular and 100%, scaled with the UI text size of the owning view's
        // control size (resolvedRowHeight()). The saved value - an automatic height is never pinned.
        float rowHeight() const { return rowHeight_; }
        void setRowHeight(float height) { rowHeight_ = height > 0.0f ? height : 0.0f; }
        //@reflect ignore=true
        float resolvedRowHeight() const;

        // Header strip above the first row (and the matching gutter width to the left of the
        // first column, where row numbers are painted). 0 hides either. A negative header height (the default) is automatic:
        // 24 px at Regular and 100%, scaled like the rows (resolvedHeaderHeight()).
        float headerHeight() const { return headerHeight_; }
        void setHeaderHeight(float height) { headerHeight_ = height; }
        //@reflect ignore=true
        float resolvedHeaderHeight() const;
        float rowHeaderWidth() const { return rowHeaderWidth_; }
        void setRowHeaderWidth(float width) { rowHeaderWidth_ = width; }

        // Width of one column. Columns without an explicit setColumnWidth() use
        // defaultColumnWidth().
        float defaultColumnWidth() const { return defaultColumnWidth_; }
        void setDefaultColumnWidth(float width) { defaultColumnWidth_ = width; }
        float columnWidth(std::size_t column) const;
        void setColumnWidth(std::size_t column, float width);

        // Content-space geometry (header/gutter excluded): total scrollable size, the x of a
        // column's left edge, and the inverse lookups. columnAt()/rowAt() return columnCount()/
        // rowCount() (one past the end) when the coordinate is outside the table.
        float totalWidth() const;
        float totalHeight() const { return float(double(rowCount()) * double(resolvedRowHeight())); }
        float columnOffset(std::size_t column) const;
        std::size_t columnAt(float contentX) const;
        std::size_t rowAt(float contentY) const;
        float rowOffset(std::size_t row) const { return float(double(row) * double(resolvedRowHeight())); }

    protected:
        SyncReturn modelChanged(Model& sender) override {
            onDataChanged(*this);
            return SyncReturn::Handled;
        }

    private:
        float rowHeight_ = 0.0f;
        float headerHeight_ = -1.0f;
        float rowHeaderWidth_ = 56.0f;
        float defaultColumnWidth_ = 100.0f;
        // Only columns whose width was explicitly set are stored - a sparse map, so a table with
        // many columns pays for what's customized only.
        std::map<std::size_t, float> columnWidths_;
    };

} // namespace newui

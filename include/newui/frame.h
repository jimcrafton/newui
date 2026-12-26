#pragma once

#include <newui/newui.h>
#include <newui/component.h>
#include <newui/delegate.h>
#include <newui/geometry.h>
#include <newui/rootview.h>
#include <tuple>
#include <map>
#include <string>
#include <type_traits>
#include <vector>
#include <newui/binding.h>
#include <newui/models.h>


namespace newui {


class Frame;
class RunLoop;

// Marks a Frame as handling one of its window messages (its own window's, or its root view's) for as long as it lives. Used by
// the frames' window procedures: free()ing a frame in that time is a mistake. Only the pointer is kept.
// @reflect ignore=true
class FrameDispatchScope {
public:
	explicit FrameDispatchScope(const Frame* frame);
	~FrameDispatchScope();

	FrameDispatchScope(const FrameDispatchScope&) = delete;
	FrameDispatchScope& operator=(const FrameDispatchScope&) = delete;

	// True while the calling thread is inside a scope for frame.
	static bool contains(const Frame* frame);

private:
	bool entered_;
};

// A top-level window and its RootView. A Frame is a Component, so it can own others and be owned (component.h):
//
//     auto* frame = Application::instance().createFrame<Frame>();      // the application owns it
//     frame->addComponent(new MyFrameController(*frame));              // the frame owns its controller
//     auto* tool = frame->createOwned<ToolFrame>();                    // and its tool window
//     tool->initialize(frame->frameHandle());                          // the native owner is a separate matter
//
// The frame owns its root view. free() takes the whole frame down, in this order: beforeDestruction(); what the frame owns,
// last added first (owned tool and popup frames go while this window still exists); the native window, which frees what the
// root view owns and then the views (WM_DESTROY); the frame object. free() asserts inside one of the frame's own event handlers:
// close the window with a posted WM_CLOSE instead. Closing is not freeing: WM_CLOSE keeps its meaning for each kind of frame. A window destroyed
// from outside free() (the user closing it, Windows destroying it with its owner window) tears its views down, and an owned
// frame then frees itself on the next run-loop turn, so it does not outlive its window (a Dialog does not: its views stay readable until it is
// freed). A Frame that nothing owns behaves as any other object, on the stack or deleted.
//

namespace detail { struct MacAccess; struct WaylandAccess; }


// @reflect proxy=FrameProxy
class Frame : public Component {
public:
    Frame();
    ~Frame() override;

	typedef Delegate<Frame, std::string, std::string> TitleChangedDelegate;
		
	typedef Delegate<Frame, const Size&> SizeChangedDelegate;
	typedef Delegate<Frame, const Point&> PosChangedDelegate;
	typedef Delegate<Frame> CreatedDelegate;
	typedef Delegate<Frame> DestroyedDelegate;
	typedef Delegate<Frame> ClosedDelegate;
	

    void setTitle(const std::string& title);
	std::string getTitle() const {
		return title_;
	}

	// name() / setName() (Component) identify this Frame's own saved-layout file - Bundle::loadFrame()/loadDialog()/
	// loadRootView() (bundle.h) resolve "<name>.newui" from it, not from getTitle() (which is the visible window caption,
	// changes at runtime, and has no filesystem-safe-character guarantee).
	//@reflect ignore=true
	std::string getName() const {
		return name_;
	}

	// Creates the native window. True without doing anything if it already exists.
	bool initialize() override;

	// ---- Data binding (binding.h) -------------------------------------------------------------
	// A Frame owns its bindings and converters; both lists are saved to and loaded from the .newui file
	// ("bindings": [...], "converters": [...]). Bundle::loadFrame() calls resolveBindings() once the whole
	// tree is built, so register any sources first.

	// @reflect collection add=addBinding remove=removeBinding
	const std::vector<Binding*>& bindings() const { return bindings_; }
	// Takes ownership. Not resolved until the next resolveBindings() (or Binding::resolve()).
	void addBinding(Binding* binding);
	// Unbinds and detaches without deleting - the caller owns binding again.
	void removeBinding(Binding* binding);

	// @reflect collection add=addConverter remove=removeConverter
	const std::vector<Converter*>& converters() const { return converters_; }
	void addConverter(Converter* converter);
	void removeConverter(Converter* converter);

	// Groups declared in the file ("groups": [...]) - only needed for group-level rules.
	// @reflect collection add=addGroup remove=removeGroup
	const std::vector<BindingGroup*>& groups() const { return groups_; }
	// Takes ownership.
	void addGroup(BindingGroup* group);
	// The caller owns group again.
	void removeGroup(BindingGroup* group);

	// The group named name (the bindings whose Binding::group() is name; "" is the default group). Made
	// on demand if the file didn't declare it. Owned by the Frame.
	//@reflect ignore=true
	BindingGroup& bindingGroup(const std::string& name = std::string());

	// The converter whose name() is name; nullptr if none.
	//@reflect ignore=true
	const Converter* findConverter(const std::string& name) const;

	// Makes object available to bindings as source name. object is not owned and must outlive the
	// bindings that use it (or the Frame). A Model is bound by key; anything else by reflected property.
	//@reflect ignore=true
	template<typename T>
	void setBindingSource(const std::string& name, T& object) {
		BindingSource source;
		source.object = const_cast<void*>(static_cast<const void*>(&object));
		source.type = std::type_index(typeid(T));
		if constexpr (std::is_polymorphic<T>::value) {
			source.object = dynamic_cast<void*>(&object);
			source.type = std::type_index(typeid(object));
			source.component = dynamic_cast<Component*>(&object);
			source.model = dynamic_cast<Model*>(&object);
		}
		bindingSources_[name] = source;
	}
	//@reflect ignore=true
	void removeBindingSource(const std::string& name) { bindingSources_.erase(name); }
	//@reflect ignore=true
	bool findBindingSource(const std::string& name, BindingSource& out) const;

	// Resolves every binding (Binding::resolve()), reporting the ones that fail on stderr and leaving
	// them unconnected. Safe to call again, e.g. after registering a late source. True if all resolved.
	//@reflect ignore=true
	bool resolveBindings();

	// Before the window exists, the outer window rectangle it is made with. Afterwards the same: the window is moved
	// and sized to it (on Wayland only sized, and only while it is floating). A resize by the user or the system comes
	// back through here too, with the size the platform reports.
	void setBounds(const Rect& bounds);

	const Rect& getBounds() const {
		return bounds_;
	}


	// The outer window rectangle (title bar and borders included) in screen coordinates, read from the native window; an empty
	// rect while there is no window. getBounds() holds the client size and is not updated when the window moves.
	//@reflect ignore=true
	Rect windowRect() const;

	// Whether the window is maximized, or minimized and will be maximized when restored. False without a window.
	//@reflect ignore=true
	bool isMaximized() const;
	// Maximizes the shown window; does nothing before the window exists.
	//@reflect ignore=true
	void maximize();
	// The outer rectangle the window has, or goes back to when it is no longer maximized or minimized, as windowRect() measures: what
	// setBounds() takes to put it there again. (On the Mac and Wayland, the rectangle it has now.) Empty without a window.
	//@reflect ignore=true
	Rect normalRect() const;
	// The Screen::name (system.h) of the screen most of the window is on; empty when unknown.
	//@reflect ignore=true
	std::string screenName() const;

	std::tuple<Frame*, RootView*> getTarget(NativeWindowHandle hwnd) ;


	TitleChangedDelegate onTitleChanged;
	
	CreatedDelegate onCreated;
	DestroyedDelegate onDestroyed;
	ClosedDelegate onClosed;

	// Fired on WM_CLOSE (titlebar X, Alt+F4, system menu Close) before anything is torn down. A subscriber
	// that sets canClose to false vetoes it: the window stays open and onClosed does not fire - the hook for
	// a "save changes?" prompt. Starts true. Code that calls DestroyWindow directly bypasses it.
	typedef Delegate<Frame, bool&> ClosingDelegate;
	ClosingDelegate onClosing;

	// Asks the window to close, as the title-bar X does: posted, so it is safe from the frame's own handlers (a
	// button's click), and onClosing can veto it. Does nothing before the window exists.
	//@reflect ignore=true
	void requestClose();

	SizeChangedDelegate onSizeChanged;
	PosChangedDelegate onPosChanged;

	//@reflect ignore=true
	NativeWindowHandle frameHandle() const {
		return frameHandle_;
	}

	// The Frame (or Dialog, PopupFrame, ...) behind window; null for any window that is not a newui frame's.
	static Frame* fromHandle(NativeWindowHandle window);   // Windows; null elsewhere

	// Reflectgen-registered as an addressable-only "rootView" property
	// (.property<false>(...), reflection.h's TypedProperty AssumeCopyable
	// override) - RootView isn't copy-constructible (its
	// std::unique_ptr<Overlay> overlay_ deletes the implicit copy ctor), but
	// address()/write()/read() never need to copy a ValueT the way get()/
	// set()'s by-value paths do, so the property still works for
	// ObjectReader/ObjectWriter's normal per-property walk - see
	// reflectgen.py's collect_property_accessors() for how this getter
	// shape gets picked up. Bundle::loadFrame()/writeFrame() (bundle.cpp) no
	// longer need a separate manual bridge for this because of it.
	RootView& rootView() {
		return *rootView_;
	}

	const RootView& rootView() const {
		return *rootView_;
	}

	// Forces a fresh paint of the whole rootView_ tree (so this always
	// reflects current state, not whatever was last drawn before some
	// change - e.g. a Light/Dark mode toggle) and dumps the result to
	// path via BLImage::write_to_file() - codec picked from path's own
	// extension (".png"/".bmp"/".qoi", whatever blend2d has a codec
	// for). Returns false if there's no live window yet (rootView_'s
	// backing buffer is only created by RootView::resizeImageBuffer(),
	// itself only reachable once a real HWND exists - see
	// Frame::initialize()) or the encode/write itself fails (bad
	// extension, unwritable path, ...).
	bool renderAllViewsToFile(const std::string& path);

    protected:
	// Dispatches through the vtable from the static WndProc below, so a
	// derived class (PopupFrame) overriding this gets called automatically
	// with no need for its own WndProc - see WndProc's own comment.
	virtual bool handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT);

	// Reused as-is by PopupFrame::initialize() as its own wcex.lpfnWndProc -
	// this already does nothing Frame-specific beyond the GWLP_USERDATA/
	// CREATESTRUCT dance and dispatching to thisPtr->handleMessage(...),
	// which resolves virtually, so a PopupFrame registered with this same
	// function still gets PopupFrame::handleMessage() called.
	static NativeLResult WndProc(NativeWindowHandle hWnd, NativeMessage message, NativeWParam wParam, NativeLParam lParam);

	// Both just wrap rootView_->initialize()/destroy() - nothing about
	// either is specific to Frame's own WS_OVERLAPPEDWINDOW styling, so
	// PopupFrame's own WM_CREATE/WM_DESTROY handling reuses them directly.
	bool frameCreated();
	void destroy();

	void markDestroyingTree() override;
	// Takes the native window down before the root view is freed. Any other component but a Frame waits until the owned
	// frames, the window and the root view are gone, as when the window is closed.
	void freeOwnedComponent(Component& component) override;
	void tearDownForFree() override;
	// Forgets a root view that was freed some other way.
	void notification(Component& component, Operation operation) override;

	// Asked once the window has been destroyed from WM_DESTROY: an owned frame that free() did not take it down for frees
	// itself on the next turn of the run loop. Dialog turns this off.
	virtual bool freesWithWindow() const { return true; }

    protected:
    std::string title_;
	Rect bounds_;




	RootView* rootView_ = nullptr;

	std::vector<Binding*> bindings_;
	std::vector<BindingGroup*> groups_;
	std::vector<Converter*> converters_;
	std::map<std::string, BindingSource> bindingSources_;

	NativeWindowHandle frameHandle_ = nullptr;
	NativeWindowProc defaultWndProc_ = nullptr;
	NativeWindowProc wndProc_ = nullptr;

	void sizeChange(const Size& newSize);
	void updateViewBounds();

	// True for a frame whose class moves its own window after setBounds() (PopupFrame::moveTo(), ToolFrame): then
	// setBounds() only keeps the record.
	//@reflect ignore=true
	virtual bool placesOwnWindow() const { return false; }


    private:
	// Its window is gone while the window procedure (and often one of this frame's own handlers) is still on the stack:
	// marks it Destroying and queues its free(), which the destructor withdraws if it goes some other way first.
	void freeAfterWindowGone();

	// From WM_DESTROY on.
	bool windowGoing_ = false;
	// sizeChange() in progress: the bounds come from the window, not for it.
	bool sizeFromWindow_ = false;
	RunLoop* freeLoop_ = nullptr;

	// The macOS window delegate (src/macos) and the Wayland toplevel (src/linux/wayland) play the part of WndProc.
	friend struct detail::MacAccess;
	friend struct detail::WaylandAccess;

};

}

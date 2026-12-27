#pragma once

#include <newui/view.h>
#include <newui/rootview.h>
#include <deque>

namespace newui {

class TextInputClient;

// Heap-only, like View - see View's class comment. Construct with
// new SubView(...), not on the stack.
// @reflect category=containers
class SubView : public View {
public:
    SubView();
    virtual ~SubView();

	

	void setBounds(const Rect& bounds) override;
	void setVisible(bool visible) override;

	LayoutParams* layoutParams() const {
		return layoutParams_.get();
	}

	// Attaches per-child metadata for whichever Layout this SubView's
	// parent uses to arrange it (e.g. std::make_unique<AnchorLayoutParams>
	// (Anchor::Left | Anchor::Right)) - see Layout, and the parent
	// View's setLayout()/updateLayout(). Does not itself trigger a
	// re-arrange; call parent()->updateLayout() (or the RootView's, if
	// this SubView is a direct child of one) afterward if the parent's
	// Layout has already run at least once and needs to pick up the
	// change immediately.
	void setLayoutParams(std::unique_ptr<LayoutParams> params) {
		layoutParams_ = std::move(params);
	}

	void setParentView(RootView* parentView) {
		parentView_ = parentView;
	}

	// Non-owning upward back-reference to the owning RootView - reachable
	// downward already via that RootView's own childViews - same "would
	// recurse straight back into the tree ObjectReader/ObjectWriter are
	// already walking" reasoning View::rootView() (view.h) is ignore-
	// annotated for.
	//@reflect ignore=true
	RootView* parentView() const {
		return parentView_;
	}

	// True when a pen tip pressing at localPt should reach this view straight from the pointer messages
	// (RootView::penMessage()), without the wait for Windows' mouse messages. A view with a drag source never does.
	//@reflect ignore=true
	virtual bool takesPenDirectly(const Point& localPt) const {
		return true;
	}

	// The text being edited in this view, for the system's input methods (textinputclient.h); null when there is none. Not owned:
	// whoever sets it takes it away again before it goes. TextField and TextControl need none.
	//@reflect ignore=true
	TextInputClient* textInputClient() const {
		return textInputClient_;
	}
	//@reflect ignore=true
	void setTextInputClient(TextInputClient* client) {
		textInputClient_ = client;
	}

	virtual bool initialize() override;
	virtual void destroy() override;

	virtual void addChild(SubView* child) override;
	virtual void removeChild(SubView* child) override;
private:
    RootView* parentView_ = nullptr;
    TextInputClient* textInputClient_ = nullptr;

	

	std::unique_ptr<LayoutParams> layoutParams_;
};

}

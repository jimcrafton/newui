#include "drop_routing.h"

#include "newui/dragndrop.h"
#include "newui/rootview.h"
#include "newui/subview.h"
#include "newui/view.h"

namespace newui {

    namespace {

        bool wantsText(const DropTarget& target) {
            return !target.onTextDropped.empty() || !target.onTextDroppedAt.empty();
        }

        // True if view has its own DropTarget (View::dropTarget(), never allocated just by asking) with a listener that also
        // matches something the drag offers - files, then image, then text (see DropTarget's class comment).
        bool viewAccepts(View* view, const detail::DropOffer& offer) {
            DropTarget* target = view->dropTarget();
            if (target == nullptr) {
                return false;
            }
            return (offer.files && !target->onFilesDropped.empty())
                || (offer.image && !target->onImageDropped.empty())
                || (offer.text != nullptr && wantsText(*target));
        }

        // Hit-tests the tree at clientPt, then walks from the hit View (or rootView itself) up through parent() for the first
        // View that accepts - like RootView::canPerformCommand(), an ancestor can answer for an uninterested descendant.
        View* findDropTargetView(RootView& rootView, const Point& clientPt, const detail::DropOffer& offer) {
            Point localPt;
            SubView* hit = rootView.hitTestChildren(clientPt, localPt);
            View* start = (hit != nullptr) ? static_cast<View*>(hit) : static_cast<View*>(&rootView);
            for (View* v = start; v != nullptr; v = v->parent()) {
                if (viewAccepts(v, offer)) {
                    return v;
                }
            }
            return nullptr;
        }

        // Lets a text hover handler refuse this point; true if the drop is still on.
        bool askTextTarget(View& view, const Point& clientPt, const std::u16string* text) {
            DropTarget* target = view.dropTarget();
            DropEffect proposed = DropEffect::Copy;
            if (text != nullptr && !target->onTextDragOver.empty()) {
                target->onTextDragOver(*target, *text, view.rootToLocal(clientPt), proposed);
            }
            return proposed != DropEffect::None;
        }

    }

    namespace detail {

        void endDropHover(View*& hoverView) {
            if (hoverView == nullptr) {
                return;
            }
            View* view = hoverView;
            hoverView = nullptr;
            if (DropTarget* target = view->dropTarget(); target != nullptr && !target->onDragLeave.empty()) {
                target->onDragLeave(*target);
            }
        }

        bool updateDropHover(RootView& rootView, const Point& clientPt, const DropOffer& offer, View*& hoverView) {
            View* view = findDropTargetView(rootView, clientPt, offer);
            if (view != hoverView) {
                endDropHover(hoverView);
            }
            if (view == nullptr) {
                return false;
            }
            hoverView = view;
            return askTextTarget(*view, clientPt, offer.text);
        }

        bool performDrop(RootView& rootView, const Point& clientPt, const DropOffer& offer, const DropPayload& payload,
                         bool canCopy, View*& hoverView) {
            View* view = findDropTargetView(rootView, clientPt, offer);

            // A hover handler gets the same chance to refuse at the drop point that it had while hovering.
            const bool accepted = view != nullptr && askTextTarget(*view, clientPt, offer.text) && canCopy;

            // The hover ends here either way - subscribers clear their feedback off onDragLeave alone.
            endDropHover(hoverView);
            if (!accepted) {
                return false;
            }

            DropTarget* target = view->dropTarget();
            std::vector<std::wstring> paths;
            BLImage image;
            if (offer.files && !target->onFilesDropped.empty() && payload.files(paths)) {
                target->onFilesDropped(*target, paths);
            } else if (offer.image && !target->onImageDropped.empty() && payload.image(image)) {
                target->onImageDropped(*target, image);
            } else if (offer.text != nullptr && wantsText(*target)) {
                if (!target->onTextDroppedAt.empty()) {
                    target->onTextDroppedAt(*target, *offer.text, view->rootToLocal(clientPt));
                }
                if (!target->onTextDropped.empty()) {
                    target->onTextDropped(*target, *offer.text);
                }
            }
            return true;
        }

    }

}

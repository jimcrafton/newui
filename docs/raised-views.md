# Raised views

A view that has to reach past the view it sits in (a dock that magnifies out of a toolbar, a card or
preview that opens over the content) is marked raised: `view->setRaised(true)`, or `raised: true` in a
`.newui` file. It stays an ordinary child of its parent: the parent owns it, its bounds are in the
parent's space, the parent's layout places it, and its events, focus and style work as usual. Only the
order changes:

- The `RootView` paints raised views after the whole tree and before its `Overlay`, clipped by none of
  their ancestors (only by the window and the region being repainted). The one raised last is on top; a
  raised view inside another raised view is above it. `RootView::raisedViews()` lists them in that order.
- Mouse and drag-and-drop hit-testing (`RootView::hitTest()`) tries raised views first, topmost first,
  then the tree.
- A raised view shows only while it and all its ancestors are visible.
- Moving, hiding or scrolling an ancestor repaints the raised views inside it (`redrawRaisedWithin()`).

Usually a raised view is also layout-ignored (`setLayoutIgnored(true)`) so that it can be bigger than the
place its parent's layout would give it. Its bounds then often cover more than it draws: override
`View::hitsAt(localPt)` to return false where it is see-through, and points there go to whatever lies
beneath. `hitsAt()` works for any view, raised or not; it is asked after the view's children.

A raised view that is not attached to a `RootView` (a subtree being built) paints and hit-tests inside its
parent as usual. [examples/raised1.cpp](../examples/raised1.cpp) is a dock of snapshots in a top bar, magnified like the macOS dock,
with a preview that springs open below it.

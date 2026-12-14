#include "sketchcolor.h"
#include "sketchdocument.h"
#include "sketchobject.h"
#include "cursorset.h"
#include "shapetools.h"
#include "pathops.h"
#include "imagetrace.h"
#include "imagedata.h"
#include "pdfexport.h"
#include "gzip.h"
#include "sketchsvg.h"
#include "gzip.h"
#include "sketchexport.h"
#include "numberscrubber.h"

#include <newui/keyboard_constants.h>
#include "newui/win32/winheaders.h"
#include <newui/mouse_constants.h>
#include "sketchbin.h"
#include "testowner.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>

#include <gtest/gtest.h>

// Headless coverage of sketch's model layer: SketchColor, SketchObject (geometry, bounds, hit
// testing) and SketchDocument (ids, ordering, hit testing). Painting needs a live window.

using namespace sketch;

TEST(SketchColor, RgbRoundTripsThroughHex) {
    SketchColor color = SketchColor::fromHex("#336699");
    EXPECT_EQ(color.space(), ColorSpace::RGB);
    EXPECT_EQ(color.toHex(), "#336699");
    BLRgba32 rgba = color.toRgba32();
    EXPECT_EQ(rgba.r(), 0x33u);
    EXPECT_EQ(rgba.g(), 0x66u);
    EXPECT_EQ(rgba.b(), 0x99u);
    EXPECT_EQ(rgba.a(), 0xFFu);
}

TEST(SketchColor, HexAcceptsOptionalHashAndAlpha) {
    SketchColor color = SketchColor::fromHex("ff000080");
    EXPECT_EQ(color.toHex(), "#ff0000");
    EXPECT_NEAR(color.alpha(), 128.0f / 255.0f, 1e-4f);
}

TEST(SketchColor, MalformedHexThrows) {
    EXPECT_THROW(SketchColor::fromHex("#12345"), std::runtime_error);
    EXPECT_THROW(SketchColor::fromHex("#gg0000"), std::runtime_error);
    EXPECT_THROW(SketchColor::fromHex(""), std::runtime_error);
}

TEST(SketchColor, CmykKeepsItsSpaceAndConvertsNaively) {
    SketchColor color = SketchColor::cmyk(0.0f, 1.0f, 1.0f, 0.0f);
    EXPECT_EQ(color.space(), ColorSpace::CMYK);
    EXPECT_FLOAT_EQ(color.component(1), 1.0f);
    EXPECT_EQ(color.toHex(), "#ff0000");
    EXPECT_EQ(SketchColor::cmyk(0, 0, 0, 1).toHex(), "#000000");
    EXPECT_EQ(SketchColor::cmyk(0, 0, 0, 0).toHex(), "#ffffff");
}

TEST(SketchColor, GrayAndHsb) {
    EXPECT_EQ(SketchColor::gray(1.0f).toHex(), "#ffffff");
    EXPECT_EQ(SketchColor::gray(0.0f).toHex(), "#000000");
    EXPECT_EQ(SketchColor::hsb(0.0f, 1.0f, 1.0f).toHex(), "#ff0000");
    EXPECT_EQ(SketchColor::hsb(1.0f / 3.0f, 1.0f, 1.0f).toHex(), "#00ff00");
    // Hue wraps: a full turn is the same color.
    EXPECT_EQ(SketchColor::hsb(1.0f, 1.0f, 1.0f).toHex(), "#ff0000");
}

TEST(SketchColor, ComponentsAndAlphaClamp) {
    SketchColor color = SketchColor::rgb(2.0f, -1.0f, 0.5f, 7.0f);
    EXPECT_FLOAT_EQ(color.component(0), 1.0f);
    EXPECT_FLOAT_EQ(color.component(1), 0.0f);
    EXPECT_FLOAT_EQ(color.alpha(), 1.0f);
    color.setAlpha(-3.0f);
    EXPECT_FLOAT_EQ(color.alpha(), 0.0f);
}

TEST(SketchColor, EqualityComparesSpaceAndComponents) {
    EXPECT_EQ(SketchColor::rgb(1, 0, 0), SketchColor::rgb(1, 0, 0));
    EXPECT_NE(SketchColor::rgb(1, 0, 0), SketchColor::rgb(0, 1, 0));
    // Same display color, different authoring space: not equal.
    EXPECT_NE(SketchColor::rgb(1, 0, 0), SketchColor::cmyk(0, 1, 1, 0));
}

TEST(SketchPaint, NoneAndSolid) {
    EXPECT_TRUE(SketchPaint::none().isNone());
    SketchPaint paint = SketchPaint::solid(SketchColor::gray(0.5f));
    EXPECT_FALSE(paint.isNone());
    EXPECT_EQ(paint.kind(), SketchPaint::Kind::Solid);
    EXPECT_EQ(paint.color(), SketchColor::gray(0.5f));
}

TEST(SketchObject, FactoriesSetTypeAndClosedness) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 10, 10));
    EXPECT_EQ(rect->type(), SketchObjectType::Rect);
    EXPECT_TRUE(rect->isClosed());

    std::unique_ptr<SketchObject> line(SketchObject::makeLine(0, 0, 10, 10));
    EXPECT_EQ(line->type(), SketchObjectType::Line);
    EXPECT_FALSE(line->isClosed());

    std::unique_ptr<SketchObject> poly(SketchObject::makePolyline({BLPoint(0, 0), BLPoint(5, 5), BLPoint(10, 0)}));
    EXPECT_FALSE(poly->isClosed());
    std::unique_ptr<SketchObject> gon(SketchObject::makePolygon({BLPoint(0, 0), BLPoint(5, 5), BLPoint(10, 0)}));
    EXPECT_TRUE(gon->isClosed());
}

TEST(SketchObject, BoundsIncludeHalfTheStroke) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(10, 20, 100, 50));
    rect->setStrokeWidth(4.0);
    BLBox box = rect->bounds();
    EXPECT_NEAR(box.x0, 8.0, 1e-6);
    EXPECT_NEAR(box.y0, 18.0, 1e-6);
    EXPECT_NEAR(box.x1, 112.0, 1e-6);
    EXPECT_NEAR(box.y1, 72.0, 1e-6);
}

TEST(SketchObject, EllipseBounds) {
    std::unique_ptr<SketchObject> ellipse(SketchObject::makeEllipse(50, 50, 30, 20));
    ellipse->setStroke(SketchPaint::none());
    BLBox box = ellipse->bounds();
    EXPECT_NEAR(box.x0, 20.0, 1e-3);
    EXPECT_NEAR(box.x1, 80.0, 1e-3);
    EXPECT_NEAR(box.y0, 30.0, 1e-3);
    EXPECT_NEAR(box.y1, 70.0, 1e-3);
}

TEST(SketchObject, HitTestFillInteriorAndMiss) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 100));
    EXPECT_TRUE(rect->hitTest(BLPoint(50, 50), 2.0));
    EXPECT_FALSE(rect->hitTest(BLPoint(150, 50), 2.0));
}

TEST(SketchObject, HitTestUnfilledShapeOnlyHitsTheStroke) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 100));
    rect->setFill(SketchPaint::none());
    EXPECT_FALSE(rect->hitTest(BLPoint(50, 50), 2.0));
    EXPECT_TRUE(rect->hitTest(BLPoint(50, 1), 2.0));
}

TEST(SketchObject, HitTestLineUsesTolerance) {
    std::unique_ptr<SketchObject> line(SketchObject::makeLine(0, 0, 100, 0));
    EXPECT_TRUE(line->hitTest(BLPoint(50, 2), 3.0));
    EXPECT_FALSE(line->hitTest(BLPoint(50, 20), 3.0));
}

TEST(SketchObject, SettersRejectOutOfRange) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 1, 1));
    rect->setOpacity(0.5);
    EXPECT_DOUBLE_EQ(rect->opacity(), 0.5);
    EXPECT_THROW(rect->setOpacity(3.0), std::runtime_error);
    EXPECT_THROW(rect->setOpacity(-1.0), std::runtime_error);
    EXPECT_DOUBLE_EQ(rect->opacity(), 0.5);
    EXPECT_THROW(rect->setStrokeWidth(-1.0), std::runtime_error);
}

TEST(SketchDocument, AddAssignsIncreasingIdsAndKeepsOrder) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_TRUE(doc.empty());
    SketchObject& a = doc.add(SketchObject::makeRect(0, 0, 10, 10));
    SketchObject& b = doc.add(SketchObject::makeRect(5, 5, 10, 10));
    EXPECT_NE(a.id(), 0u);
    EXPECT_LT(a.id(), b.id());
    EXPECT_EQ(doc.objectCount(), 2u);
    EXPECT_EQ(&doc.object(0), &a);
    EXPECT_EQ(&doc.object(1), &b);
    EXPECT_THROW(doc.object(2), std::runtime_error);
}

TEST(SketchDocument, FindAndRemoveById) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    EXPECT_NE(doc.findById(id), nullptr);
    EXPECT_EQ(doc.findById(id + 100), nullptr);
    EXPECT_TRUE(doc.remove(id));
    EXPECT_FALSE(doc.remove(id));
    EXPECT_TRUE(doc.empty());
}

TEST(SketchDocument, IdsAreNotReusedAfterRemove) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t first = doc.add(SketchObject::makeRect(0, 0, 1, 1)).id();
    doc.remove(first);
    EXPECT_GT(doc.add(SketchObject::makeRect(0, 0, 1, 1)).id(), first);
}

TEST(SketchDocument, HitTestPicksTopmostVisibleUnlocked) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& bottom = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    SketchObject& top = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    EXPECT_EQ(doc.hitTest(BLPoint(50, 50), 2.0), &top);
    top.setLocked(true);
    EXPECT_EQ(doc.hitTest(BLPoint(50, 50), 2.0), &bottom);
    bottom.setVisible(false);
    EXPECT_EQ(doc.hitTest(BLPoint(50, 50), 2.0), nullptr);
}

TEST(SketchDocument, ChangesMarkItModified) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_FALSE(doc.isModified());
    doc.add(SketchObject::makeRect(0, 0, 1, 1));
    EXPECT_TRUE(doc.isModified());
}

TEST(SketchDocument, ClearObjectsKeepsPageSettings) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(300, 200);
    doc.setPpi(96);
    doc.add(SketchObject::makeRect(0, 0, 10, 10));
    doc.add(SketchObject::makeEllipse(5, 5, 3, 3));
    EXPECT_FALSE(doc.empty());
    doc.clearObjects();
    EXPECT_TRUE(doc.empty());
    EXPECT_FLOAT_EQ(doc.pageWidth(), 300.0f);
    EXPECT_FLOAT_EQ(doc.pageHeight(), 200.0f);
    EXPECT_FLOAT_EQ(doc.ppi(), 96.0f);
}

TEST(SketchDocument, BadPageSizeThrows) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_THROW(doc.setPageSize(0, 10), std::runtime_error);
    EXPECT_THROW(doc.setPpi(-1), std::runtime_error);
}

TEST(SketchDocument, SvgIoIsNotYetAvailable) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_FALSE(doc.load("nonexistent.svg"));
}

TEST(SketchObject, TransformBakesIntoGeometry) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 10, 10));
    rect->transform(BLMatrix2D::make_translation(5, 7));
    BLBox box = rect->geometryBounds();
    EXPECT_NEAR(box.x0, 5.0, 1e-9);
    EXPECT_NEAR(box.y1, 17.0, 1e-9);
    EXPECT_DOUBLE_EQ(rect->strokeWidth(), 1.0);
}

TEST(SketchObject, CloneCopiesAppearanceButNotId) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 10, 10));
    rect->setId(9);
    rect->setStrokeWidth(3.0);
    rect->setName("r");
    std::unique_ptr<SketchObject> copy(rect->clone());
    EXPECT_EQ(copy->id(), 0u);
    EXPECT_EQ(copy->name(), "r");
    EXPECT_DOUBLE_EQ(copy->strokeWidth(), 3.0);
    EXPECT_EQ(copy->type(), SketchObjectType::Rect);
}

TEST(SketchSelection, SetFiltersUnknownAndDuplicateIds) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a, a, 999});
    ASSERT_EQ(doc.selection().size(), 1u);
    EXPECT_TRUE(doc.isSelected(a));
}

TEST(SketchSelection, RemovedObjectLeavesSelection) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    doc.remove(a);
    EXPECT_TRUE(doc.selection().empty());
}

TEST(SketchSelection, BoundsAreTheUnionOfGeometry) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    std::size_t b = doc.add(SketchObject::makeRect(20, 30, 10, 10)).id();
    BLBox box;
    EXPECT_FALSE(doc.selectionBounds(box));
    doc.setSelection({a, b});
    ASSERT_TRUE(doc.selectionBounds(box));
    EXPECT_NEAR(box.x0, 0.0, 1e-9);
    EXPECT_NEAR(box.x1, 30.0, 1e-9);
    EXPECT_NEAR(box.y1, 40.0, 1e-9);
}

TEST(SketchSelection, FiresChangedOnlyWhenItChanges) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    int fired = 0;
    doc.onSelectionChanged += [&fired](SketchDocument&) { ++fired; return newui::SyncReturn::Handled; };
    doc.setSelection({a});
    doc.setSelection({a});
    EXPECT_EQ(fired, 1);
}

TEST(SketchUndo, AddUndoableUndoRedo) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.addUndoable(SketchObject::makeRect(0, 0, 10, 10), "Draw").id();
    EXPECT_EQ(doc.objectCount(), 1u);
    EXPECT_TRUE(doc.isSelected(id));
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 0u);
    EXPECT_TRUE(doc.selection().empty());
    doc.undoStack().redo();
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_EQ(doc.object(0).id(), id);
    EXPECT_TRUE(doc.isSelected(id));
}

TEST(SketchUndo, DeleteSelectionRestoresStackOrder) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 1, 1)).id();
    std::size_t b = doc.add(SketchObject::makeRect(0, 0, 1, 1)).id();
    std::size_t c = doc.add(SketchObject::makeRect(0, 0, 1, 1)).id();
    doc.setSelection({a, c});
    doc.deleteSelection();
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_EQ(doc.object(0).id(), b);
    doc.undoStack().undo();
    ASSERT_EQ(doc.objectCount(), 3u);
    EXPECT_EQ(doc.object(0).id(), a);
    EXPECT_EQ(doc.object(1).id(), b);
    EXPECT_EQ(doc.object(2).id(), c);
    EXPECT_TRUE(doc.isSelected(a));
    EXPECT_TRUE(doc.isSelected(c));
    doc.undoStack().redo();
    EXPECT_EQ(doc.objectCount(), 1u);
}

TEST(SketchUndo, DuplicateOffsetsAndSelectsCopies) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    doc.duplicateSelection(5, 5);
    ASSERT_EQ(doc.objectCount(), 2u);
    ASSERT_EQ(doc.selection().size(), 1u);
    EXPECT_NE(doc.selection()[0], a);
    EXPECT_NEAR(doc.object(1).geometryBounds().x0, 5.0, 1e-9);
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 1u);
    doc.undoStack().redo();
    EXPECT_EQ(doc.objectCount(), 2u);
}

TEST(SketchUndo, TransformObjectsUndoRestoresOutline) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.transformObjects({a}, BLMatrix2D::make_translation(100, 0), "Move");
    EXPECT_NEAR(doc.findById(a)->geometryBounds().x0, 100.0, 1e-9);
    doc.undoStack().undo();
    EXPECT_NEAR(doc.findById(a)->geometryBounds().x0, 0.0, 1e-9);
    doc.undoStack().redo();
    EXPECT_NEAR(doc.findById(a)->geometryBounds().x0, 100.0, 1e-9);
}

TEST(SketchUndo, CommitGeometryRecordsALiveDrag) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    auto before = doc.snapshotSelection();
    doc.findById(a)->transform(BLMatrix2D::make_scaling(2.0));  // the live drag edit
    doc.commitGeometry(before, "Resize");
    EXPECT_NEAR(doc.findById(a)->geometryBounds().x1, 20.0, 1e-9);
    doc.undoStack().undo();
    EXPECT_NEAR(doc.findById(a)->geometryBounds().x1, 10.0, 1e-9);
    doc.undoStack().redo();
    EXPECT_NEAR(doc.findById(a)->geometryBounds().x1, 20.0, 1e-9);
}

TEST(SketchObject, RotateAboutCenterStaysPut) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 50));
    BLMatrix2D m = BLMatrix2D::make_translation(-50, -25);  // 90 degrees about the center (50, 25)
    m.post_rotate(1.5707963267948966);
    m.post_translate(50, 25);
    rect->transform(m);
    BLBox box = rect->geometryBounds();
    EXPECT_NEAR(box.x0, 25.0, 1e-6);
    EXPECT_NEAR(box.x1, 75.0, 1e-6);
    EXPECT_NEAR(box.y0, -25.0, 1e-6);
    EXPECT_NEAR(box.y1, 75.0, 1e-6);
}

TEST(SketchFrame, UprightWhenNotRotated) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(10, 20, 100, 50)).id();
    doc.setSelection({a});
    SelectionFrame frame;
    ASSERT_TRUE(doc.selectionFrame(frame));
    EXPECT_NEAR(frame.angle, 0.0, 1e-12);
    EXPECT_NEAR(frame.local.x0, 10.0, 1e-9);
    EXPECT_NEAR(frame.local.y1, 70.0, 1e-9);
}

TEST(SketchFrame, FollowsTheObjectsRotation) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 100, 50)).id();
    doc.setSelection({a});
    const double angle = 0.5;
    SketchObject* object = doc.findById(a);
    BLMatrix2D m = BLMatrix2D::make_translation(-50, -25);
    m.post_rotate(angle);
    m.post_translate(50, 25);
    object->transform(m);
    object->setFrameAngle(angle);

    SelectionFrame frame;
    ASSERT_TRUE(doc.selectionFrame(frame));
    EXPECT_NEAR(frame.angle, angle, 1e-12);
    // In the rotated frame the box is again 100 x 50, and its center is the rotation center.
    EXPECT_NEAR(frame.local.x1 - frame.local.x0, 100.0, 1e-6);
    EXPECT_NEAR(frame.local.y1 - frame.local.y0, 50.0, 1e-6);
    EXPECT_NEAR(frame.center().x, 50.0, 1e-6);
    EXPECT_NEAR(frame.center().y, 25.0, 1e-6);
    // toLocal inverts toWorld.
    BLPoint world = frame.toWorld(12.0, 34.0);
    BLPoint back = frame.toLocal(world);
    EXPECT_NEAR(back.x, 12.0, 1e-9);
    EXPECT_NEAR(back.y, 34.0, 1e-9);
}

TEST(SketchFrame, MixedAnglesFallBackToUpright) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    std::size_t b = doc.add(SketchObject::makeRect(20, 0, 10, 10)).id();
    doc.findById(b)->setFrameAngle(0.7);
    doc.setSelection({a, b});
    SelectionFrame frame;
    ASSERT_TRUE(doc.selectionFrame(frame));
    EXPECT_DOUBLE_EQ(frame.angle, 0.0);
}

TEST(SketchFrame, UndoRestoresTheFrameAngle) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    auto before = doc.snapshotSelection();
    doc.findById(a)->transform(BLMatrix2D::make_rotation(0.3));
    doc.findById(a)->setFrameAngle(0.3);
    doc.commitGeometry(before, "Rotate");
    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(doc.findById(a)->frameAngle(), 0.0);
    doc.undoStack().redo();
    EXPECT_DOUBLE_EQ(doc.findById(a)->frameAngle(), 0.3);
}

TEST(SketchFrame, CloneKeepsTheFrameAngle) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 10, 10));
    rect->setFrameAngle(1.1);
    std::unique_ptr<SketchObject> copy(rect->clone());
    EXPECT_DOUBLE_EQ(copy->frameAngle(), 1.1);
}

TEST(SketchObject, WarpMapsEveryVertex) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 10, 10));
    rect->warp([](const BLPoint& p) { return BLPoint(p.x * 2.0 + 1.0, p.y + 5.0); });
    BLBox box = rect->geometryBounds();
    EXPECT_NEAR(box.x0, 1.0, 1e-9);
    EXPECT_NEAR(box.x1, 21.0, 1e-9);
    EXPECT_NEAR(box.y0, 5.0, 1e-9);
    EXPECT_NEAR(box.y1, 15.0, 1e-9);
    EXPECT_TRUE(rect->isClosed());
}

TEST(SketchObject, WarpKeepsCurvesAndClosure) {
    std::unique_ptr<SketchObject> ellipse(SketchObject::makeEllipse(0, 0, 10, 10));
    std::size_t before = ellipse->geometry().size();
    ellipse->warp([](const BLPoint& p) { return BLPoint(p.x + 100.0, p.y); });
    EXPECT_EQ(ellipse->geometry().size(), before);
    EXPECT_NEAR(ellipse->geometryBounds().x0, 90.0, 1e-6);
}

TEST(SketchOrigin, DefaultsToTheCenterAndRidesWithTheFrame) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 100, 50)).id();
    doc.setSelection({a});
    SelectionFrame frame;
    ASSERT_TRUE(doc.selectionFrame(frame));
    BLPoint origin = doc.selectionOrigin(frame);
    EXPECT_NEAR(origin.x, 50.0, 1e-9);
    EXPECT_NEAR(origin.y, 25.0, 1e-9);

    doc.setSelectionOrigin(frame, BLPoint(0, 0));  // move the pivot to the top-left corner
    origin = doc.selectionOrigin(frame);
    EXPECT_NEAR(origin.x, 0.0, 1e-9);
    EXPECT_NEAR(origin.y, 0.0, 1e-9);

    // Scale the object 2x about the corner: the origin fraction keeps pointing at the same corner.
    doc.findById(a)->transform(BLMatrix2D::make_scaling(2.0));
    doc.selectionFrame(frame);
    origin = doc.selectionOrigin(frame);
    EXPECT_NEAR(origin.x, 0.0, 1e-9);
    doc.findById(a)->transform(BLMatrix2D::make_translation(30, 0));
    doc.selectionFrame(frame);
    EXPECT_NEAR(doc.selectionOrigin(frame).x, 30.0, 1e-9);
}

TEST(SketchOrigin, ResetsWhenTheSelectionChanges) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 100, 50)).id();
    std::size_t b = doc.add(SketchObject::makeRect(0, 0, 100, 50)).id();
    doc.setSelection({a});
    SelectionFrame frame;
    doc.selectionFrame(frame);
    doc.setSelectionOrigin(frame, BLPoint(0, 0));
    doc.setSelection({b});
    doc.selectionFrame(frame);
    EXPECT_NEAR(doc.selectionOrigin(frame).x, 50.0, 1e-9);
}

TEST(SketchFrame, RotatedGroupKeepsItsOwnAngleWhenMembersDiffer) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    std::size_t b = doc.add(SketchObject::makeRect(20, 0, 10, 10)).id();
    doc.findById(b)->setFrameAngle(0.7);
    doc.setSelection({a, b});
    SelectionFrame frame;
    ASSERT_TRUE(doc.selectionFrame(frame));
    EXPECT_DOUBLE_EQ(frame.angle, 0.0);

    doc.setGroupAngle(0.4);
    ASSERT_TRUE(doc.selectionFrame(frame));
    EXPECT_DOUBLE_EQ(frame.angle, 0.4);

    // A shared member angle wins over the stored group angle (they agree after a group rotation).
    doc.findById(a)->setFrameAngle(0.7);
    ASSERT_TRUE(doc.selectionFrame(frame));
    EXPECT_DOUBLE_EQ(frame.angle, 0.7);

    // Changing the selection drops the group angle.
    doc.findById(a)->setFrameAngle(0.0);
    doc.setSelection({b, a});
    EXPECT_FALSE(doc.groupAngle().has_value());
}

TEST(SketchFrame, UndoRestoresTheGroupAngle) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    std::size_t b = doc.add(SketchObject::makeRect(20, 0, 10, 10)).id();
    doc.findById(b)->setFrameAngle(0.7);
    doc.setSelection({a, b});
    auto before = doc.snapshotSelection();
    FrameState groupBefore = doc.frameState();
    doc.findById(a)->setFrameAngle(0.3);
    doc.findById(b)->setFrameAngle(1.0);
    doc.setGroupAngle(0.3);
    doc.commitGeometry(before, "Rotate", groupBefore);
    doc.undoStack().undo();
    EXPECT_FALSE(doc.groupAngle().has_value());
    EXPECT_DOUBLE_EQ(doc.findById(b)->frameAngle(), 0.7);
    doc.undoStack().redo();
    ASSERT_TRUE(doc.groupAngle().has_value());
    EXPECT_DOUBLE_EQ(*doc.groupAngle(), 0.3);
}

TEST(SketchQuad, MapAndUnmapRoundTrip) {
    QuadFrame quad;
    quad.p[0] = BLPoint(0, 0);
    quad.p[1] = BLPoint(100, 10);
    quad.p[2] = BLPoint(80, 90);
    quad.p[3] = BLPoint(-10, 60);
    EXPECT_NEAR(quad.map(0, 0).x, 0.0, 1e-9);
    EXPECT_NEAR(quad.map(1, 0).x, 100.0, 1e-9);
    EXPECT_NEAR(quad.map(1, 1).y, 90.0, 1e-9);
    EXPECT_NEAR(quad.map(0, 1).x, -10.0, 1e-9);
    for (double u : {0.0, 0.25, 0.5, 1.0}) {
        for (double v : {0.0, 0.3, 0.5, 1.0}) {
            double ru = -1, rv = -1;
            ASSERT_TRUE(quad.unmap(quad.map(u, v), ru, rv));
            EXPECT_NEAR(ru, u, 1e-9);
            EXPECT_NEAR(rv, v, 1e-9);
        }
    }
}

TEST(SketchQuad, RectangleFrameAsQuadMatchesItsBox) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(10, 20, 100, 50)).id();
    doc.setSelection({a});
    SelectionFrame frame;
    ASSERT_TRUE(doc.selectionFrame(frame));
    QuadFrame quad = frame.asQuad();
    EXPECT_NEAR(quad.p[0].x, 10.0, 1e-9);
    EXPECT_NEAR(quad.p[2].y, 70.0, 1e-9);
    BLPoint mid = frame.pointAt(0.5, 0.5);
    EXPECT_NEAR(mid.x, 60.0, 1e-9);
    EXPECT_NEAR(mid.y, 45.0, 1e-9);
}

TEST(SketchQuad, FrameQuadSurvivesTransformsAndUndo) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    QuadFrame quad;
    quad.p[0] = BLPoint(0, 0);
    quad.p[1] = BLPoint(12, 1);
    quad.p[2] = BLPoint(10, 10);
    quad.p[3] = BLPoint(-1, 9);
    doc.setQuadFrame(quad);
    doc.transformObjects({a}, BLMatrix2D::make_translation(100, 0), "Move");
    ASSERT_TRUE(doc.quadFrame().has_value());
    EXPECT_NEAR(doc.quadFrame()->p[1].x, 112.0, 1e-9);
    SelectionFrame frame;
    ASSERT_TRUE(doc.selectionFrame(frame));
    ASSERT_TRUE(frame.quad.has_value());
    doc.undoStack().undo();
    EXPECT_NEAR(doc.quadFrame()->p[1].x, 12.0, 1e-9);
    doc.setSelection({});
    EXPECT_FALSE(doc.quadFrame().has_value());
}

TEST(SketchQuad, OriginFollowsTheQuad) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    QuadFrame quad;
    quad.p[0] = BLPoint(0, 0);
    quad.p[1] = BLPoint(20, 0);
    quad.p[2] = BLPoint(20, 20);
    quad.p[3] = BLPoint(0, 20);
    doc.setQuadFrame(quad);
    SelectionFrame frame;
    doc.selectionFrame(frame);
    doc.setSelectionOrigin(frame, BLPoint(20, 20));
    doc.transformObjects({a}, BLMatrix2D::make_translation(5, 5), "Move");
    doc.selectionFrame(frame);
    BLPoint origin = doc.selectionOrigin(frame);
    EXPECT_NEAR(origin.x, 25.0, 1e-9);
    EXPECT_NEAR(origin.y, 25.0, 1e-9);
}

TEST(SketchQuad, ResetBoundingBoxStraightensTheFrameAndUndoes) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    std::size_t b = doc.add(SketchObject::makeRect(20, 0, 10, 10)).id();
    EXPECT_FALSE(doc.resetBoundingBox());  // nothing selected
    doc.setSelection({a, b});
    EXPECT_FALSE(doc.resetBoundingBox());  // already upright
    doc.findById(a)->setFrameAngle(0.5);
    doc.setGroupAngle(0.2);
    QuadFrame quad;
    quad.p[0] = BLPoint(0, 0);
    quad.p[1] = BLPoint(30, 2);
    quad.p[2] = BLPoint(30, 10);
    quad.p[3] = BLPoint(0, 10);
    doc.setQuadFrame(quad);

    EXPECT_TRUE(doc.resetBoundingBox());
    EXPECT_DOUBLE_EQ(doc.findById(a)->frameAngle(), 0.0);
    EXPECT_FALSE(doc.groupAngle().has_value());
    EXPECT_FALSE(doc.quadFrame().has_value());
    SelectionFrame frame;
    ASSERT_TRUE(doc.selectionFrame(frame));
    EXPECT_DOUBLE_EQ(frame.angle, 0.0);
    EXPECT_FALSE(frame.quad.has_value());

    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(doc.findById(a)->frameAngle(), 0.5);
    ASSERT_TRUE(doc.groupAngle().has_value());
    EXPECT_TRUE(doc.quadFrame().has_value());
}

TEST(SketchStyle, LiveEditsThenOneUndoStep) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    SketchPaint original = doc.findById(a)->fill();
    auto before = doc.snapshotStyle();
    doc.setSelectionFill(SketchPaint::solid(SketchColor::fromHex("#112233")));
    doc.setSelectionFill(SketchPaint::solid(SketchColor::fromHex("#445566")));  // a drag: many live changes
    EXPECT_TRUE(doc.commitStyle(before, "Change Fill"));
    EXPECT_EQ(doc.findById(a)->fill().color().toHex(), "#445566");
    doc.undoStack().undo();
    EXPECT_EQ(doc.findById(a)->fill(), original);
    EXPECT_FALSE(doc.undoStack().canUndo());
    doc.undoStack().redo();
    EXPECT_EQ(doc.findById(a)->fill().color().toHex(), "#445566");
}

TEST(SketchStyle, CommitWithNoDifferenceRecordsNothing) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    auto before = doc.snapshotStyle();
    EXPECT_FALSE(doc.commitStyle(before, "Nothing"));
    EXPECT_FALSE(doc.undoStack().canUndo());
}

TEST(SketchStyle, StrokeWidthAndOpacityUndo) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    auto before = doc.snapshotStyle();
    doc.setSelectionStrokeWidth(6.0);
    doc.setSelectionOpacity(0.25);
    doc.commitStyle(before, "Style");
    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(doc.findById(a)->strokeWidth(), 1.0);
    EXPECT_DOUBLE_EQ(doc.findById(a)->opacity(), 1.0);
}

TEST(SketchStyle, DefaultsApplyToNewShapesAndFireChanged) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    int changes = 0;
    doc.onChanged += [&changes](SketchDocument&) { ++changes; return newui::SyncReturn::Handled; };
    doc.setDefaultFill(SketchPaint::none());
    doc.setDefaultStrokeWidth(5.0);
    EXPECT_TRUE(doc.defaultFill().isNone());
    EXPECT_DOUBLE_EQ(doc.defaultStrokeWidth(), 5.0);
    EXPECT_EQ(changes, 2);
}

TEST(SketchStyle, PaintEquality) {
    EXPECT_EQ(SketchPaint::none(), SketchPaint::none());
    EXPECT_EQ(SketchPaint::solid(SketchColor::gray(0.5f)), SketchPaint::solid(SketchColor::gray(0.5f)));
    EXPECT_NE(SketchPaint::none(), SketchPaint::solid(SketchColor::gray(0.5f)));
}

namespace {
    // Renders one object onto a transparent w x h image and returns its pixels (0xAARRGGBB, premultiplied).
    std::vector<std::uint32_t> render(const SketchObject& object, int w, int h) {
        BLImage image(w, h, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.clear_all();
        object.paint(ctx);
        ctx.end();
        BLImageData data;
        image.get_data(&data);
        std::vector<std::uint32_t> pixels(std::size_t(w) * std::size_t(h));
        for (int y = 0; y < h; ++y) {
            const std::uint32_t* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + std::ptrdiff_t(y) * data.stride);
            for (int x = 0; x < w; ++x) {
                pixels[std::size_t(y) * std::size_t(w) + std::size_t(x)] = row[x];
            }
        }
        return pixels;
    }

    SketchGradient redToBlue() {
        SketchGradient gradient;
        gradient.stops.push_back({0.0, SketchColor::rgb(1, 0, 0)});
        gradient.stops.push_back({1.0, SketchColor::rgb(0, 0, 1)});
        return gradient;
    }
}

TEST(SketchGradient, ColorAtInterpolatesAndClamps) {
    SketchGradient gradient = redToBlue();
    EXPECT_EQ(gradient.colorAt(-1.0).toHex(), "#ff0000");
    EXPECT_EQ(gradient.colorAt(2.0).toHex(), "#0000ff");
    SketchColor mid = gradient.colorAt(0.5);
    EXPECT_NEAR(double(mid.toRgba32().r()), 128.0, 1.5);
    EXPECT_NEAR(double(mid.toRgba32().b()), 128.0, 1.5);
}

TEST(SketchGradient, ReverseAndSort) {
    SketchGradient gradient = redToBlue();
    gradient.stops.push_back({0.25, SketchColor::rgb(0, 1, 0)});
    gradient.sortStops();
    EXPECT_DOUBLE_EQ(gradient.stops[1].offset, 0.25);
    gradient.reverse();
    EXPECT_EQ(gradient.stops.front().color.toHex(), "#0000ff");
    EXPECT_DOUBLE_EQ(gradient.stops[1].offset, 0.75);
}

TEST(SketchGradient, PaintKindsAndEquality) {
    SketchPaint linear = SketchPaint::linear(redToBlue());
    SketchPaint radial = SketchPaint::radial(redToBlue());
    EXPECT_TRUE(linear.isGradient());
    EXPECT_FALSE(linear.isNone());
    EXPECT_EQ(linear.color().toHex(), "#ff0000");  // first stop stands in for color-only callers
    EXPECT_NE(linear, radial);
    EXPECT_EQ(linear, SketchPaint::linear(redToBlue()));
    SketchGradient other = redToBlue();
    other.angleDegrees = 45.0;
    EXPECT_NE(linear, SketchPaint::linear(other));
}

TEST(SketchGradient, LinearGradientRendersLeftToRight) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 40));
    rect->setStroke(SketchPaint::none());
    rect->setFill(SketchPaint::linear(redToBlue()));
    std::vector<std::uint32_t> px = render(*rect, 100, 40);
    std::uint32_t left = px[20 * 100 + 3], right = px[20 * 100 + 96];
    EXPECT_GT((left >> 16) & 0xFF, 200u);   // red end
    EXPECT_LT(left & 0xFF, 40u);
    EXPECT_GT(right & 0xFF, 200u);          // blue end
    EXPECT_LT((right >> 16) & 0xFF, 40u);
}

TEST(SketchGradient, AngleTurnsTheGradient) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 40, 100));
    rect->setStroke(SketchPaint::none());
    SketchGradient gradient = redToBlue();
    gradient.angleDegrees = 90.0;  // top to bottom
    rect->setFill(SketchPaint::linear(gradient));
    std::vector<std::uint32_t> px = render(*rect, 40, 100);
    std::uint32_t top = px[3 * 40 + 20], bottom = px[96 * 40 + 20];
    EXPECT_GT((top >> 16) & 0xFF, 200u);
    EXPECT_GT(bottom & 0xFF, 200u);
}

TEST(SketchGradient, RadialGradientRunsFromCenterOut) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 100));
    rect->setStroke(SketchPaint::none());
    rect->setFill(SketchPaint::radial(redToBlue()));
    std::vector<std::uint32_t> px = render(*rect, 100, 100);
    std::uint32_t center = px[50 * 100 + 50], edge = px[50 * 100 + 98];
    EXPECT_GT((center >> 16) & 0xFF, 200u);
    EXPECT_GT(edge & 0xFF, 200u);
}

TEST(SketchGradient, GradientFollowsTheObjectWhenItMoves) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 40));
    rect->setStroke(SketchPaint::none());
    rect->setFill(SketchPaint::linear(redToBlue()));
    rect->transform(BLMatrix2D::make_translation(100, 0));
    std::vector<std::uint32_t> px = render(*rect, 200, 40);
    EXPECT_GT((px[20 * 200 + 103] >> 16) & 0xFF, 200u);  // still red at its (new) left edge
    EXPECT_GT(px[20 * 200 + 196] & 0xFF, 200u);
}

TEST(SketchGradient, GradientEditsUndoLikeAnyStyle) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    auto before = doc.snapshotStyle();
    doc.setSelectionFill(SketchPaint::linear(redToBlue()));
    EXPECT_TRUE(doc.commitStyle(before, "Gradient"));
    EXPECT_TRUE(doc.findById(a)->fill().isGradient());
    doc.undoStack().undo();
    EXPECT_FALSE(doc.findById(a)->fill().isGradient());
}

TEST(SketchGradient, ExplicitAxisIsKeptRelativeToTheBox) {
    SketchGradient gradient = redToBlue();
    BLBox box(10, 20, 110, 70);  // 100 x 50
    BLPoint start, end;
    gradient.axisPoints(box, false, start, end);  // derived: edge to edge through the center
    EXPECT_NEAR(start.x, 10.0, 1e-9);
    EXPECT_NEAR(end.x, 110.0, 1e-9);
    EXPECT_NEAR(start.y, 45.0, 1e-9);

    gradient.setAxis(box, BLPoint(30, 30), BLPoint(60, 70));
    EXPECT_TRUE(gradient.hasAxis);
    EXPECT_NEAR(gradient.angleDegrees, std::atan2(40.0, 30.0) * 180.0 / 3.14159265358979323846, 1e-9);
    // The same fractions over a moved and doubled box.
    gradient.axisPoints(BLBox(0, 0, 200, 100), false, start, end);
    EXPECT_NEAR(start.x, 40.0, 1e-9);
    EXPECT_NEAR(start.y, 20.0, 1e-9);
    EXPECT_NEAR(end.x, 100.0, 1e-9);
    EXPECT_NEAR(end.y, 100.0, 1e-9);

    // Turning the angle of an explicit axis keeps its midpoint and length.
    gradient.axisPoints(box, false, start, end);
    double length = std::hypot(end.x - start.x, end.y - start.y);
    gradient.setAngle(box, 0.0);
    BLPoint s2, e2;
    gradient.axisPoints(box, false, s2, e2);
    EXPECT_NEAR(s2.y, e2.y, 1e-9);
    EXPECT_NEAR(e2.x - s2.x, length, 1e-9);
    EXPECT_NEAR((s2.x + e2.x) * 0.5, (start.x + end.x) * 0.5, 1e-9);
}

TEST(SketchGradient, AxisChangesTheRenderedGradient) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 40));
    rect->setStroke(SketchPaint::none());
    SketchGradient gradient = redToBlue();
    gradient.setAxis(rect->geometryBounds(), BLPoint(60, 20), BLPoint(100, 20));  // red until x = 60, then fades to blue
    rect->setFill(SketchPaint::linear(gradient));
    std::vector<std::uint32_t> px = render(*rect, 100, 40);
    EXPECT_GT((px[20 * 100 + 30] >> 16) & 0xFF, 240u);  // padded red before the start
    EXPECT_LT(px[20 * 100 + 30] & 0xFF, 15u);
    EXPECT_GT(px[20 * 100 + 97] & 0xFF, 200u);
}

TEST(SketchGradient, RadialAxisSetsCenterAndRadius) {
    SketchGradient gradient = redToBlue();
    BLBox box(0, 0, 100, 100);
    gradient.setAxis(box, BLPoint(25, 25), BLPoint(25, 75));
    BLPoint center, edge;
    gradient.axisPoints(box, true, center, edge);
    EXPECT_NEAR(center.x, 25.0, 1e-9);
    EXPECT_NEAR(std::hypot(edge.x - center.x, edge.y - center.y), 50.0, 1e-9);
}

TEST(SketchGradient, AspectSquashesARadialGradientIntoAnEllipse) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 100));
    rect->setStroke(SketchPaint::none());
    SketchGradient gradient = redToBlue();
    // Center in the middle, radius 40 along x, half of that across (y).
    gradient.setAxis(rect->geometryBounds(), BLPoint(50, 50), BLPoint(90, 50));
    gradient.axisAspect = 0.5;
    rect->setFill(SketchPaint::radial(gradient));
    std::vector<std::uint32_t> px = render(*rect, 100, 100);
    // 10 px out along x (a quarter of the way) is mostly red; 25 px out along y is past the 20 px ellipse
    // edge, so fully blue - a circle of radius 40 would still be purple there.
    EXPECT_GT((px[50 * 100 + 60] >> 16) & 0xFF, px[50 * 100 + 60] & 0xFF);
    EXPECT_GT(px[75 * 100 + 50] & 0xFF, 240u);
    EXPECT_LT((px[75 * 100 + 50] >> 16) & 0xFF, 20u);

    BLMatrix2D m = gradient.axisMatrix(BLPoint(50, 50), BLPoint(90, 50), true);
    BLPoint p = m.map_point(90, 50);
    EXPECT_NEAR(p.x, 90.0, 1e-9);
    BLPoint q = m.map_point(50, 90);
    EXPECT_NEAR(q.y, 70.0, 1e-9);
}

TEST(SketchGradient, SkewLeansTheLinesOfEqualColor) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(0, 0, 100, 100));
    rect->setStroke(SketchPaint::none());
    SketchGradient gradient = redToBlue();
    gradient.setAxis(rect->geometryBounds(), BLPoint(0, 50), BLPoint(100, 50));
    gradient.axisSkew = 1.0;  // t = (x - (y - 50)) / 100
    rect->setFill(SketchPaint::linear(gradient));
    std::vector<std::uint32_t> px = render(*rect, 100, 100);
    EXPECT_GT((px[95 * 100 + 50] >> 16) & 0xFF, 200u);  // lower middle: t = 0.05, red
    EXPECT_GT(px[5 * 100 + 50] & 0xFF, 200u);            // upper middle: t = 0.95, blue
}

TEST(SketchGradient, AlongStrokeFollowsThePathNotTheBox) {
    std::vector<BLPoint> corner = {BLPoint(10, 10), BLPoint(10, 90), BLPoint(90, 90)};
    std::unique_ptr<SketchObject> line(SketchObject::makePolyline(corner));
    line->setFill(SketchPaint::none());
    line->setStrokeWidth(10.0);
    SketchGradient gradient = redToBlue();
    gradient.alongStroke = true;
    line->setStroke(SketchPaint::linear(gradient));
    std::vector<std::uint32_t> px = render(*line, 100, 100);
    std::uint32_t start = px[15 * 100 + 10], bend = px[88 * 100 + 10], end = px[90 * 100 + 88];
    EXPECT_GT((start >> 16) & 0xFF, 200u);   // the first end is red
    EXPECT_GT(end & 0xFF, 200u);              // the last end is blue
    // Halfway along the path (at the bend) both colors are present; a box gradient would still be pure red here.
    EXPECT_GT(bend & 0xFF, 80u);
    EXPECT_GT((bend >> 16) & 0xFF, 80u);
    // The same stroke with the plain box gradient is red along the whole left leg (a left-to-right gradient).
    gradient.alongStroke = false;
    line->setStroke(SketchPaint::linear(gradient));
    px = render(*line, 100, 100);
    EXPECT_LT(px[88 * 100 + 10] & 0xFF, 60u);
}

// ---- Arrange / align / transform / lock / hide ---------------------------------------------------

namespace {
    // Three squares a, b, c (back to front) at x = 0, 100, 200.
    struct Row {
        TestOwner owner;
        SketchDocument& doc = *owner.make<SketchDocument>();
        std::size_t a = 0, b = 0, c = 0;
        Row() {
            a = doc.add(SketchObject::makeRect(0, 10, 40, 40)).id();
            b = doc.add(SketchObject::makeRect(100, 20, 20, 20)).id();
            c = doc.add(SketchObject::makeRect(200, 0, 60, 80)).id();
        }
        std::vector<std::size_t> order() const {
            std::vector<std::size_t> ids;
            for (std::size_t i = 0; i < doc.objectCount(); ++i) { ids.push_back(doc.object(i).id()); }
            return ids;
        }
    };
}

TEST(SketchArrange, BringToFrontAndSendToBackUndo) {
    Row row;
    row.doc.setSelection({row.a});
    EXPECT_TRUE(row.doc.arrangeSelection(SketchDocument::ArrangeOp::BringToFront));
    EXPECT_EQ(row.order(), (std::vector<std::size_t>{row.b, row.c, row.a}));
    row.doc.undoStack().undo();
    EXPECT_EQ(row.order(), (std::vector<std::size_t>{row.a, row.b, row.c}));
    row.doc.undoStack().redo();
    EXPECT_EQ(row.order(), (std::vector<std::size_t>{row.b, row.c, row.a}));
    row.doc.setSelection({row.c});
    EXPECT_TRUE(row.doc.arrangeSelection(SketchDocument::ArrangeOp::SendToBack));
    EXPECT_EQ(row.order(), (std::vector<std::size_t>{row.c, row.b, row.a}));
}

TEST(SketchArrange, ForwardAndBackwardStepOneNeighborAndDoNothingAtTheEnds) {
    Row row;
    row.doc.setSelection({row.b});
    EXPECT_TRUE(row.doc.arrangeSelection(SketchDocument::ArrangeOp::BringForward));
    EXPECT_EQ(row.order(), (std::vector<std::size_t>{row.a, row.c, row.b}));
    EXPECT_FALSE(row.doc.arrangeSelection(SketchDocument::ArrangeOp::BringForward));  // already in front
    EXPECT_TRUE(row.doc.arrangeSelection(SketchDocument::ArrangeOp::SendBackward));
    EXPECT_EQ(row.order(), (std::vector<std::size_t>{row.a, row.b, row.c}));
    // Two together keep their relative order and each steps past one unselected neighbor.
    row.doc.setSelection({row.a, row.b});
    EXPECT_TRUE(row.doc.arrangeSelection(SketchDocument::ArrangeOp::BringForward));
    EXPECT_EQ(row.order(), (std::vector<std::size_t>{row.c, row.a, row.b}));
    EXPECT_FALSE(row.doc.arrangeSelection(SketchDocument::ArrangeOp::BringToFront));
}

TEST(SketchAlign, ObjectsLineUpOnTheirCombinedBoundsAndUndo) {
    Row row;
    row.doc.setSelection({row.a, row.b, row.c});
    EXPECT_TRUE(row.doc.alignSelection(SketchDocument::AlignMode::Top));
    EXPECT_NEAR(row.doc.findById(row.a)->geometryBounds().y0, 0.0, 1e-9);
    EXPECT_NEAR(row.doc.findById(row.b)->geometryBounds().y0, 0.0, 1e-9);
    EXPECT_FALSE(row.doc.alignSelection(SketchDocument::AlignMode::Top));  // nothing left to move
    EXPECT_TRUE(row.doc.alignSelection(SketchDocument::AlignMode::Right));
    EXPECT_NEAR(row.doc.findById(row.a)->geometryBounds().x1, 260.0, 1e-9);
    row.doc.undoStack().undo();
    EXPECT_NEAR(row.doc.findById(row.a)->geometryBounds().x0, 0.0, 1e-9);
    row.doc.setSelection({row.a, row.b, row.c});
    EXPECT_TRUE(row.doc.alignSelection(SketchDocument::AlignMode::Middle));
    EXPECT_NEAR((row.doc.findById(row.b)->geometryBounds().y0 + row.doc.findById(row.b)->geometryBounds().y1) * 0.5, 40.0, 1e-9);
}

TEST(SketchDistribute, EdgesAndCentersGoEvenlyBetweenTheOutermost) {
    Row row;
    row.doc.transformObjects({row.b}, BLMatrix2D::make_translation(-70, 0), "Move");   // b at x = 30
    row.doc.setSelection({row.a, row.b, row.c});
    EXPECT_TRUE(row.doc.distributeSelection(SketchDocument::AlignMode::Left));
    EXPECT_NEAR(row.doc.findById(row.a)->geometryBounds().x0, 0.0, 1e-9);
    EXPECT_NEAR(row.doc.findById(row.b)->geometryBounds().x0, 100.0, 1e-9);
    EXPECT_NEAR(row.doc.findById(row.c)->geometryBounds().x0, 200.0, 1e-9);
    EXPECT_FALSE(row.doc.distributeSelection(SketchDocument::AlignMode::Left));   // already even
    row.doc.undoStack().undo();
    EXPECT_NEAR(row.doc.findById(row.b)->geometryBounds().x0, 30.0, 1e-9);
    // Centers: a at 20 and c at 230, so b's center goes to 125.
    EXPECT_TRUE(row.doc.distributeSelection(SketchDocument::AlignMode::Center));
    EXPECT_NEAR(row.doc.findById(row.b)->geometryBounds().x0, 115.0, 1e-9);
    // Vertically the tops are 10, 20 and 0: in order c, a, b - a is already halfway between the other two.
    EXPECT_FALSE(row.doc.distributeSelection(SketchDocument::AlignMode::Top));
    row.doc.transformObjects({row.a}, BLMatrix2D::make_translation(0, 4), "Move");   // tops 14, 20, 0: a is no longer halfway
    EXPECT_TRUE(row.doc.distributeSelection(SketchDocument::AlignMode::Top));
    EXPECT_NEAR(row.doc.findById(row.a)->geometryBounds().y0, 10.0, 1e-9);
}

TEST(SketchDistribute, NeedsThreeObjects) {
    Row row;
    row.doc.setSelection({row.a, row.b});
    EXPECT_FALSE(row.doc.distributeSelection(SketchDocument::AlignMode::Left));
    EXPECT_FALSE(row.doc.distributeSpacing(true));
}

TEST(SketchDistribute, SpacingMakesTheGapsEqual) {
    Row row;   // widths 40, 20 and 60 across 0 .. 260: the gaps come out at 70
    row.doc.setSelection({row.a, row.b, row.c});
    EXPECT_TRUE(row.doc.distributeSpacing(true));
    EXPECT_NEAR(row.doc.findById(row.a)->geometryBounds().x0, 0.0, 1e-9);
    EXPECT_NEAR(row.doc.findById(row.b)->geometryBounds().x0, 110.0, 1e-9);
    EXPECT_NEAR(row.doc.findById(row.c)->geometryBounds().x1, 260.0, 1e-9);
    EXPECT_FALSE(row.doc.distributeSpacing(true));
    row.doc.undoStack().undo();
    EXPECT_NEAR(row.doc.findById(row.b)->geometryBounds().x0, 100.0, 1e-9);
    // A given gap: the first stays and the others follow it at that distance.
    EXPECT_TRUE(row.doc.distributeSpacing(true, 10.0));
    EXPECT_NEAR(row.doc.findById(row.b)->geometryBounds().x0, 50.0, 1e-9);
    EXPECT_NEAR(row.doc.findById(row.c)->geometryBounds().x0, 80.0, 1e-9);
    // Down the page: heights 40, 20 and 80, tops 10, 20 and 0 -> in order c, a, b.
    EXPECT_TRUE(row.doc.distributeSpacing(false, 5.0));
    EXPECT_NEAR(row.doc.findById(row.c)->geometryBounds().y0, 0.0, 1e-9);
    EXPECT_NEAR(row.doc.findById(row.a)->geometryBounds().y0, 85.0, 1e-9);
    EXPECT_NEAR(row.doc.findById(row.b)->geometryBounds().y0, 130.0, 1e-9);
}

TEST(SketchDistribute, AGroupMovesAsOnePiece) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 10, 40, 40)).id();
    std::size_t b = doc.add(SketchObject::makeRect(100, 20, 20, 20)).id();
    std::size_t c = doc.add(SketchObject::makeRect(200, 0, 60, 80)).id();
    std::size_t d = doc.add(SketchObject::makeRect(300, 0, 10, 10)).id();
    doc.setSelection({a, b});
    ASSERT_TRUE(doc.groupSelection());
    doc.setSelection({a, b, c, d});
    EXPECT_TRUE(doc.distributeSpacing(true));   // pieces 0..120, 200..260 and 300..310: the gaps are 60
    EXPECT_NEAR(doc.findById(a)->geometryBounds().x0, 0.0, 1e-9);
    EXPECT_NEAR(doc.findById(b)->geometryBounds().x0, 100.0, 1e-9);   // the group's members keep their places
    EXPECT_NEAR(doc.findById(c)->geometryBounds().x0, 180.0, 1e-9);
    EXPECT_NEAR(doc.findById(d)->geometryBounds().x0, 300.0, 1e-9);
}

TEST(SketchTransformTools, MatricesPivotAboutTheOrigin) {
    BLPoint r = SketchDocument::rotationAbout(BLPoint(10, 0), 1.5707963267948966).map_point(BLPoint(20, 0));
    EXPECT_NEAR(r.x, 10.0, 1e-9);
    EXPECT_NEAR(r.y, 10.0, 1e-9);
    BLPoint s = SketchDocument::scalingAbout(BLPoint(10, 10), 2.0, 3.0).map_point(BLPoint(20, 20));
    EXPECT_NEAR(s.x, 30.0, 1e-9);
    EXPECT_NEAR(s.y, 40.0, 1e-9);
    // Across a horizontal line through (10, 10), a vertical one, and the diagonal through the origin.
    BLPoint h = SketchDocument::reflectionAcross(BLPoint(10, 10), 0.0).map_point(BLPoint(15, 20));
    EXPECT_NEAR(h.x, 15.0, 1e-9);
    EXPECT_NEAR(h.y, 0.0, 1e-9);
    BLPoint v = SketchDocument::reflectionAcross(BLPoint(10, 10), 1.5707963267948966).map_point(BLPoint(15, 20));
    EXPECT_NEAR(v.x, 5.0, 1e-9);
    EXPECT_NEAR(v.y, 20.0, 1e-9);
    BLPoint d = SketchDocument::reflectionAcross(BLPoint(0, 0), 0.7853981633974483).map_point(BLPoint(1, 0));
    EXPECT_NEAR(d.x, 0.0, 1e-9);
    EXPECT_NEAR(d.y, 1.0, 1e-9);
    BLPoint on = SketchDocument::reflectionAcross(BLPoint(10, 10), 0.3).map_point(BLPoint(10, 10));   // the origin stays
    EXPECT_NEAR(on.x, 10.0, 1e-9);
    EXPECT_NEAR(on.y, 10.0, 1e-9);
}

TEST(SketchTransformTools, ATransformedCopyLeavesTheOriginalAndIsOneUndoStep) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(SketchObject::makeRect(10, 10, 20, 20)).id();
    doc.setSelection({id});
    doc.duplicateTransformed(SketchDocument::reflectionAcross(BLPoint(50, 0), 1.5707963267948966), -1.0, 3.14159265358979323846, "Reflect Copy");
    ASSERT_EQ(doc.objectCount(), 2u);
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x0, 10.0, 1e-9);   // the original has not moved
    ASSERT_EQ(doc.selection().size(), 1u);
    const SketchObject* copy = doc.findById(doc.selection()[0]);
    ASSERT_NE(copy, nullptr);
    EXPECT_NE(copy->id(), id);
    EXPECT_NEAR(copy->geometryBounds().x0, 70.0, 1e-9);   // mirrored across x = 50
    EXPECT_NEAR(copy->geometryBounds().x1, 90.0, 1e-9);
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 1u);
}

TEST(SketchAlign, OneObjectAlignsToThePage) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(300, 200);
    std::size_t id = doc.add(SketchObject::makeRect(10, 10, 100, 50)).id();
    doc.setSelection({id});
    EXPECT_TRUE(doc.alignSelection(SketchDocument::AlignMode::Center));
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x0, 100.0, 1e-9);
    EXPECT_TRUE(doc.alignSelection(SketchDocument::AlignMode::Bottom));
    EXPECT_NEAR(doc.findById(id)->geometryBounds().y1, 200.0, 1e-9);
}

TEST(SketchTransform, Rotate90AndFlipTurnTheFrameToo) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(SketchObject::makeRect(0, 0, 100, 20)).id();
    doc.setSelection({id});
    EXPECT_TRUE(doc.rotateSelection90(true));
    BLBox box = doc.findById(id)->geometryBounds();
    EXPECT_NEAR(box.x1 - box.x0, 20.0, 1e-6);
    EXPECT_NEAR(box.y1 - box.y0, 100.0, 1e-6);
    EXPECT_NEAR((box.x0 + box.x1) * 0.5, 50.0, 1e-6);  // about its center
    EXPECT_NEAR(doc.findById(id)->frameAngle(), 3.14159265358979323846 * 0.5, 1e-9);
    doc.undoStack().undo();
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x1, 100.0, 1e-6);
    EXPECT_NEAR(doc.findById(id)->frameAngle(), 0.0, 1e-12);

    doc.add(SketchObject::makeRect(300, 0, 10, 10));
    doc.setSelection({id, doc.object(1).id()});
    EXPECT_TRUE(doc.flipSelection(true));  // mirrored about x = 155
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x0, 210.0, 1e-6);
    EXPECT_NEAR(doc.object(1).geometryBounds().x1, 10.0, 1e-6);
    EXPECT_TRUE(doc.flipSelection(false));
    EXPECT_EQ(doc.undoStack().undoDescription(), "Flip Vertical");
}

TEST(SketchLockHide, HiddenAndLockedObjectsLeaveTheSelectionAndComeBack) {
    Row row;
    row.doc.setSelection({row.a, row.b});
    EXPECT_TRUE(row.doc.hideSelection());
    EXPECT_FALSE(row.doc.findById(row.a)->isVisible());
    EXPECT_TRUE(row.doc.selection().empty());
    EXPECT_EQ(row.doc.hitTest(BLPoint(20, 30), 1.0), nullptr);
    row.doc.setSelection({row.c});
    EXPECT_TRUE(row.doc.lockSelection());
    EXPECT_TRUE(row.doc.findById(row.c)->isLocked());
    EXPECT_TRUE(row.doc.selection().empty());
    EXPECT_TRUE(row.doc.showAll());
    EXPECT_TRUE(row.doc.findById(row.a)->isVisible());
    EXPECT_FALSE(row.doc.showAll());  // nothing hidden any more
    EXPECT_TRUE(row.doc.unlockAll());
    EXPECT_FALSE(row.doc.findById(row.c)->isLocked());
    row.doc.undoStack().undo();  // back to locked
    EXPECT_TRUE(row.doc.findById(row.c)->isLocked());
}

TEST(SketchClipboard, CopySelectionAsSvgAndPasteIsOneUndoStep) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_TRUE(doc.selectionToSvg().empty());
    std::size_t a = doc.add(SketchObject::makeRect(10, 10, 40, 30)).id();
    std::size_t b = doc.add(SketchObject::makeEllipse(100, 100, 20, 20)).id();
    doc.add(SketchObject::makeLine(0, 0, 5, 5));
    doc.setSelection({a, b});
    std::string svg = doc.selectionToSvg();
    ASSERT_FALSE(svg.empty());

    EXPECT_FALSE(doc.pasteSvg("not svg at all", 0, 0));
    ASSERT_TRUE(doc.pasteSvg(svg, 12, 12));
    ASSERT_EQ(doc.objectCount(), 5u);
    EXPECT_EQ(doc.selection().size(), 2u);  // the pasted objects are selected
    BLBox pasted = doc.object(3).bounds();
    BLBox original = doc.object(0).bounds();
    EXPECT_NEAR(pasted.x0 - original.x0, 12.0, 1e-6);
    EXPECT_NEAR(pasted.y0 - original.y0, 12.0, 1e-6);
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 3u);
    doc.undoStack().redo();
    EXPECT_EQ(doc.objectCount(), 5u);
}

TEST(SketchStrokeOptions, WidthProfileTapersRendersAndRoundTrips) {
    std::unique_ptr<SketchObject> line(SketchObject::makeLine(0, 50, 100, 50));
    line->setStrokeWidth(10.0);
    line->setStroke(SketchPaint::solid(SketchColor::fromHex("#000000")));
    StrokeOptions taper;
    taper.widths = {WidthPoint{0.0, 1.0, 1.0}, WidthPoint{1.0, 0.1, 0.1}};
    line->setStrokeOptions(taper);
    std::vector<std::uint32_t> px = render(*line, 100, 100);
    EXPECT_GT(px[46 * 100 + 5] >> 24, 200u);   // wide near the start (half width ~4.5)
    EXPECT_EQ(px[46 * 100 + 95] >> 24, 0u);    // thin near the end
    EXPECT_GT(px[50 * 100 + 95] >> 24, 100u);  // still drawn on the centerline

    BLPoint p, n;
    ASSERT_TRUE(line->pathSample(0.25, p, n));
    EXPECT_NEAR(p.x, 25.0, 1e-6);
    EXPECT_NEAR(std::fabs(n.y), 1.0, 1e-6);
    double t = 0.0, d = 0.0;
    ASSERT_TRUE(line->nearestOnPath(BLPoint(60, 53), t, d));
    EXPECT_NEAR(t, 0.6, 1e-6);
    EXPECT_NEAR(d, 3.0, 1e-6);
    EXPECT_NEAR(widthScaleAt(taper.widths, 0.5, true), 0.55, 1e-6);  // the middle of the ease

    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.add(line->clone());
    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    ASSERT_EQ(copy.object(0).strokeOptions().widths.size(), 2u);
    EXPECT_NEAR(copy.object(0).strokeOptions().widths[1].left, 0.1, 1e-9);
}

TEST(SketchBlend, ModesBlendWithWhatIsBelowUndoAndSave) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(SketchObject::makeRect(10, 10, 50, 50)).id();
    doc.findById(id)->setFill(SketchPaint::solid(SketchColor::fromHex("#ffffff")));
    doc.findById(id)->setStroke(SketchPaint::none());
    doc.setSelection({id});

    auto pixelOverWhite = [&](const SketchObject& object) {
        BLImage image(80, 80, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.fill_all(BLRgba32(0xFFFFFFFFu));
        object.paint(ctx);
        ctx.end();
        BLImageData data;
        image.get_data(&data);
        return reinterpret_cast<const std::uint32_t*>(data.pixel_data)[30 * (data.stride / 4) + 30] & 0x00FFFFFFu;
    };
    EXPECT_EQ(pixelOverWhite(*doc.findById(id)), 0x00FFFFFFu);  // Normal: white over white

    auto before = doc.snapshotStyle();
    doc.setSelectionBlendMode(BlendMode::Difference);
    EXPECT_TRUE(doc.commitStyle(before, "Blend Mode"));
    EXPECT_EQ(pixelOverWhite(*doc.findById(id)), 0x00000000u);  // white difference white = black
    doc.undoStack().undo();
    EXPECT_EQ(doc.findById(id)->blendMode(), BlendMode::Normal);
    doc.undoStack().redo();
    EXPECT_EQ(doc.findById(id)->blendMode(), BlendMode::Difference);
    std::unique_ptr<SketchObject> copyOf(doc.findById(id)->clone());
    EXPECT_EQ(copyOf->blendMode(), BlendMode::Difference);

    auto& loaded = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), loaded));
    EXPECT_EQ(loaded.object(0).blendMode(), BlendMode::Difference);
    EXPECT_STREQ(blendModeName(BlendMode::ColorDodge), "Color Dodge");
    EXPECT_EQ(blendModeFromCss("soft-light"), BlendMode::SoftLight);
}

TEST(SketchGroups, GroupSelectUngroupArrangeAlignDuplicateAndSave) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    std::size_t b = doc.add(SketchObject::makeRect(100, 0, 10, 10)).id();
    std::size_t c = doc.add(SketchObject::makeRect(200, 0, 10, 10)).id();
    doc.setSelection({a});
    EXPECT_FALSE(doc.groupSelection());  // needs two objects
    doc.setSelection({a, c});
    EXPECT_FALSE(doc.canUngroup());
    ASSERT_TRUE(doc.groupSelection());
    // The members sit together where the topmost one was: b, a, c.
    EXPECT_EQ(doc.object(0).id(), b);
    EXPECT_EQ(doc.object(1).id(), a);
    EXPECT_EQ(doc.object(2).id(), c);
    ASSERT_EQ(doc.findById(a)->groups().size(), 1u);
    EXPECT_EQ(doc.findById(a)->groups(), doc.findById(c)->groups());
    EXPECT_EQ(doc.withGroupMembers({a}), (std::vector<std::size_t>{a, c}));
    EXPECT_EQ(doc.withGroupMembers({b}), (std::vector<std::size_t>{b}));

    doc.undoStack().undo();
    EXPECT_TRUE(doc.findById(a)->groups().empty());
    EXPECT_EQ(doc.object(0).id(), a);
    doc.undoStack().redo();
    EXPECT_FALSE(doc.findById(c)->groups().empty());

    // Sending the loose object forward steps past the whole group, not into it.
    doc.setSelection({b});
    ASSERT_TRUE(doc.arrangeSelection(SketchDocument::ArrangeOp::BringForward));
    EXPECT_EQ(doc.object(0).id(), a);
    EXPECT_EQ(doc.object(1).id(), c);
    EXPECT_EQ(doc.object(2).id(), b);

    // Aligning a group and an object treats the group as one piece.
    doc.setSelection({a, c, b});
    ASSERT_TRUE(doc.alignSelection(SketchDocument::AlignMode::Left));
    EXPECT_NEAR(doc.findById(c)->geometryBounds().x0, 200.0, 1e-9);  // c stayed with a
    EXPECT_NEAR(doc.findById(b)->geometryBounds().x0, 0.0, 1e-9);

    // The file keeps the group as a <g>.
    auto& loaded = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), loaded));
    ASSERT_EQ(loaded.objectCount(), 3u);
    EXPECT_FALSE(loaded.object(0).groups().empty());
    EXPECT_EQ(loaded.object(0).groups(), loaded.object(1).groups());
    EXPECT_TRUE(loaded.object(2).groups().empty());

    // A duplicate is a group of its own.
    doc.setSelection({a, c});
    doc.duplicateSelection(5, 5);
    ASSERT_EQ(doc.objectCount(), 5u);
    EXPECT_FALSE(doc.object(3).groups().empty());
    EXPECT_NE(doc.object(3).groups(), doc.object(0).groups());
    EXPECT_EQ(doc.object(3).groups(), doc.object(4).groups());

    doc.setSelection({a, c});
    ASSERT_TRUE(doc.ungroupSelection());
    EXPECT_TRUE(doc.findById(a)->groups().empty());
    EXPECT_FALSE(doc.canUngroup());
    doc.undoStack().undo();
    EXPECT_FALSE(doc.findById(a)->groups().empty());
}

TEST(SketchAppearance, StackPaintsInOrderHitTestsAndSaves) {
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(20, 20, 40, 40));
    rect->setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    rect->setStroke(SketchPaint::none());
    // A second fill on top (blue, half the rectangle's width would show nothing different - so use opacity): 50% blue.
    std::vector<AppearanceItem> items = rect->appearance();
    AppearanceItem blue = AppearanceItem::makeFill(SketchPaint::solid(SketchColor::fromHex("#0000ff")));
    blue.opacity = 0.5;
    items.push_back(blue);
    // And a thick stroke below everything: it only shows outside the fills.
    AppearanceItem wide = AppearanceItem::makeStroke(SketchPaint::solid(SketchColor::fromHex("#00ff00")), 20.0);
    items.insert(items.begin(), wide);
    rect->setAppearance(items);
    ASSERT_EQ(rect->appearance().size(), 4u);  // wide stroke, red fill, no-paint stroke, blue fill

    std::vector<std::uint32_t> px = render(*rect, 100, 100);
    std::uint32_t center = px[40 * 100 + 40];
    EXPECT_GT((center >> 16) & 0xFFu, 100u);   // red shows through half-transparent blue
    EXPECT_GT(center & 0xFFu, 100u);           // and so does the blue
    std::uint32_t outside = px[40 * 100 + 15]; // inside the stroke's reach, left of the rect
    EXPECT_GT((outside >> 8) & 0xFFu, 200u);   // green
    EXPECT_EQ(outside & 0xFFu, 0u);

    // Hiding the item drops it from painting and the hit test; its bounds shrink too.
    EXPECT_TRUE(rect->hitTest(BLPoint(15, 40), 0.5));  // on the wide stroke
    items = rect->appearance();
    items[0].visible = false;
    rect->setAppearance(items);
    EXPECT_FALSE(rect->hitTest(BLPoint(15, 40), 0.5));
    EXPECT_LT(rect->bounds().x1 - rect->bounds().x0, 41.0);

    // The primary accessors still mean the first fill / first stroke.
    EXPECT_EQ(rect->fill().color().toHex(), "#ff0000");
    EXPECT_EQ(rect->stroke().color().toHex(), "#00ff00");  // the first stroke is the wide one
    EXPECT_DOUBLE_EQ(rect->strokeWidth(), 20.0);

    // Undo goes through StyleState; the file keeps the whole stack.
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(rect->clone()).id();
    doc.setSelection({id});
    auto before = doc.snapshotStyle();
    std::vector<AppearanceItem> edited = doc.findById(id)->appearance();
    edited.pop_back();
    doc.findById(id)->setAppearance(edited);
    EXPECT_TRUE(doc.commitStyle(before, "Delete Item"));
    EXPECT_EQ(doc.findById(id)->appearance().size(), 3u);
    doc.undoStack().undo();
    EXPECT_EQ(doc.findById(id)->appearance().size(), 4u);

    auto& loaded = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), loaded));
    ASSERT_EQ(loaded.objectCount(), 1u);
    const std::vector<AppearanceItem>& back = loaded.object(0).appearance();
    ASSERT_EQ(back.size(), 4u);
    EXPECT_EQ(back[0].kind, AppearanceKind::Stroke);
    EXPECT_FALSE(back[0].visible);
    EXPECT_DOUBLE_EQ(back[0].strokeWidth, 20.0);
    EXPECT_EQ(back[3].kind, AppearanceKind::Fill);
    EXPECT_DOUBLE_EQ(back[3].opacity, 0.5);
}

TEST(SketchAppearance, ActiveItemEditsAddDuplicateDeleteMoveAndClear) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(SketchObject::makeRect(0, 0, 50, 50)).id();
    doc.setSelection({id});
    SketchObject* object = doc.findById(id);
    ASSERT_EQ(object->appearance().size(), 2u);  // fill, stroke

    ASSERT_TRUE(doc.addAppearanceItem(AppearanceKind::Stroke));
    ASSERT_EQ(object->appearance().size(), 3u);
    EXPECT_EQ(object->activeIndex(AppearanceKind::Stroke), 2u);
    // The panels' accessors follow the active item: this edit lands on the new stroke, not the first.
    object->setStrokeWidth(9.0);
    EXPECT_DOUBLE_EQ(object->appearance()[2].strokeWidth, 9.0);
    EXPECT_DOUBLE_EQ(object->appearance()[1].strokeWidth, 1.0);

    doc.setActiveItem(AppearanceKind::Stroke, 1);  // choose the first stroke again - not an undo step
    EXPECT_DOUBLE_EQ(object->strokeWidth(), 1.0);

    doc.setActiveItem(AppearanceKind::Stroke, 2);
    ASSERT_TRUE(doc.duplicateActiveItem(AppearanceKind::Stroke));
    ASSERT_EQ(object->appearance().size(), 4u);
    EXPECT_EQ(object->activeIndex(AppearanceKind::Stroke), 3u);
    EXPECT_DOUBLE_EQ(object->appearance()[3].strokeWidth, 9.0);
    object->setStrokeWidth(5.0);  // make the copy differ so moving it is visible

    ASSERT_TRUE(doc.moveActiveItem(AppearanceKind::Stroke, -1));
    EXPECT_EQ(object->activeIndex(AppearanceKind::Stroke), 2u);
    EXPECT_FALSE(doc.moveActiveItem(AppearanceKind::Stroke, 1) && doc.moveActiveItem(AppearanceKind::Stroke, 1) && doc.moveActiveItem(AppearanceKind::Stroke, 1));  // runs off the top

    // Live per-item opacity / blend / visibility, committed as one step.
    auto before = doc.snapshotStyle();
    doc.setSelectionItemOpacity(AppearanceKind::Stroke, 0.25);
    doc.setSelectionItemBlendMode(AppearanceKind::Stroke, BlendMode::Multiply);
    doc.setSelectionItemVisible(AppearanceKind::Stroke, false);
    EXPECT_TRUE(doc.commitStyle(before, "Item"));
    const AppearanceItem& edited = object->activeItem(AppearanceKind::Stroke);
    EXPECT_DOUBLE_EQ(edited.opacity, 0.25);
    EXPECT_EQ(edited.blendMode, BlendMode::Multiply);
    EXPECT_FALSE(edited.visible);
    doc.undoStack().undo();
    EXPECT_TRUE(object->activeItem(AppearanceKind::Stroke).visible);

    // Deleting walks back to a neighbour; the last item of a kind turns None instead of vanishing.
    std::size_t before_count = object->appearance().size();
    while (object->appearance().size() > 2) {
        ASSERT_TRUE(doc.deleteActiveItem(AppearanceKind::Stroke));
    }
    EXPECT_EQ(object->appearance().size(), 2u);
    EXPECT_GT(before_count, 2u);
    ASSERT_TRUE(doc.deleteActiveItem(AppearanceKind::Stroke));  // the last stroke
    EXPECT_EQ(object->appearance().size(), 2u);
    EXPECT_TRUE(object->stroke().isNone());
    doc.undoStack().undo();
    EXPECT_FALSE(object->stroke().isNone());

    object->setOpacity(0.5);
    ASSERT_TRUE(doc.clearAppearance());
    EXPECT_TRUE(object->fill().isNone());
    EXPECT_TRUE(object->stroke().isNone());
    EXPECT_DOUBLE_EQ(object->opacity(), 1.0);
    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(object->opacity(), 0.5);
    EXPECT_FALSE(object->fill().isNone());
}

TEST(SketchLayers, ObjectAndGroupOpacityBlendAsOnePiece) {
    // A black fill with a black stroke overlapping it, at 50% object opacity: where they overlap the result is still
    // 50% - not 75%, as it would be if each were drawn at 50% on its own.
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(20, 20, 40, 40));
    rect->setFill(SketchPaint::solid(SketchColor::fromHex("#000000")));
    rect->setStroke(SketchPaint::solid(SketchColor::fromHex("#000000")));
    rect->setStrokeWidth(20.0);
    rect->setOpacity(0.5);
    std::vector<std::uint32_t> px = render(*rect, 100, 100);
    std::uint32_t overlap = px[30 * 100 + 30] >> 24;   // inside the fill and within the stroke's inner half
    std::uint32_t strokeOnly = px[15 * 100 + 40] >> 24;  // outside the rect, stroke only
    EXPECT_NEAR(double(overlap), 128.0, 3.0);
    EXPECT_NEAR(double(strokeOnly), 128.0, 3.0);

    // Under a user transform with a fractional offset and a scale the layer still lines up with the direct drawing.
    BLImage image(100, 100, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();
    ctx.translate(3.25, 1.5);
    ctx.scale(0.5);
    SketchObject* half = rect->clone();
    half->setOpacity(0.5);  // goes through a layer under a fractional, scaled transform
    half->paint(ctx);
    ctx.end();
    delete half;

    // A group with opacity: its members blend as one, undo restores it with the objects.
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(10, 10, 40, 40)).id();
    std::size_t b = doc.add(SketchObject::makeRect(30, 30, 40, 40)).id();
    for (std::size_t id : {a, b}) {
        doc.findById(id)->setFill(SketchPaint::solid(SketchColor::fromHex("#000000")));
        doc.findById(id)->setStroke(SketchPaint::none());
    }
    doc.setSelection({a, b});
    ASSERT_TRUE(doc.groupSelection());
    EXPECT_EQ(doc.selectedGroup(), doc.findById(a)->groups().front());
    auto before = doc.snapshotStyle();
    doc.setSelectionGroupOpacity(0.5);
    EXPECT_TRUE(doc.commitStyle(before, "Group Opacity"));
    BLImage canvas(100, 100, BL_FORMAT_PRGB32);
    {
        BLContext c2(canvas);
        c2.clear_all();
        doc.paint(c2);
        c2.end();
    }
    BLImageData data;
    canvas.get_data(&data);
    const std::uint32_t* pixels = reinterpret_cast<const std::uint32_t*>(data.pixel_data);
    std::size_t stride = std::size_t(data.stride) / 4;
    EXPECT_NEAR(double(pixels[40 * stride + 40] >> 24), 128.0, 3.0);  // the squares overlap here - still 50%
    EXPECT_NEAR(double(pixels[20 * stride + 20] >> 24), 128.0, 3.0);
    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(doc.groupProps(doc.findById(a)->groups().front()).opacity, 1.0);

    // Saved and read back.
    doc.undoStack().redo();
    auto& loaded = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), loaded));
    ASSERT_EQ(loaded.objectCount(), 2u);
    EXPECT_DOUBLE_EQ(loaded.groupProps(loaded.object(0).groups().front()).opacity, 0.5);
}

TEST(SketchEffects, ShadowBlurRoundCornersAndSave) {
    auto make = []() {
        std::unique_ptr<SketchObject> rect(SketchObject::makeRect(20, 20, 40, 40));
        rect->setFill(SketchPaint::solid(SketchColor::fromHex("#000000")));
        rect->setStroke(SketchPaint::none());
        return rect;
    };
    auto alphaAt = [](const std::vector<std::uint32_t>& px, int x, int y) { return px[std::size_t(y) * 100 + std::size_t(x)] >> 24; };

    // Drop shadow: cast behind, offset down-right (4, 4), so it shows just outside the bottom-right corner only.
    std::unique_ptr<SketchObject> shadowed = make();
    std::vector<AppearanceItem> items = shadowed->appearance();
    items.push_back(AppearanceItem::makeEffect(EffectKind::DropShadow));
    shadowed->setAppearance(items);
    EXPECT_GT(shadowed->effectPad(), 18.0);  // 3 x softness + offset
    std::vector<std::uint32_t> px = render(*shadowed, 100, 100);
    EXPECT_GT(alphaAt(px, 63, 63), 20u);
    EXPECT_EQ(alphaAt(px, 6, 6), 0u);          // far up-left of the rect: no shadow there
    EXPECT_GT(alphaAt(px, 40, 40), 200u);      // the rect itself is still on top
    items[2].visible = false;
    shadowed->setAppearance(items);
    px = render(*shadowed, 100, 100);
    EXPECT_EQ(alphaAt(px, 63, 63), 0u);

    // Gaussian blur softens the edges of what is below it.
    std::unique_ptr<SketchObject> blurred = make();
    items = blurred->appearance();
    items.push_back(AppearanceItem::makeEffect(EffectKind::GaussianBlur));
    blurred->setAppearance(items);
    px = render(*blurred, 100, 100);
    EXPECT_GT(alphaAt(px, 62, 40), 0u);        // bled past the edge
    EXPECT_LT(alphaAt(px, 58, 40), 255u);      // and thinned inside it
    EXPECT_GT(alphaAt(px, 40, 40), 200u);

    // Round corners cut the corner of a rectangle but not the middle of its sides.
    std::unique_ptr<SketchObject> rounded = make();
    items = rounded->appearance();
    AppearanceItem round = AppearanceItem::makeEffect(EffectKind::RoundCorners);
    round.radius = 12.0;
    items.push_back(round);
    rounded->setAppearance(items);
    px = render(*rounded, 100, 100);
    EXPECT_EQ(alphaAt(px, 21, 21), 0u);
    EXPECT_GT(alphaAt(px, 40, 21), 200u);
    EXPECT_GT(alphaAt(px, 40, 40), 200u);

    // Effects survive undo snapshots and the file.
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(shadowed->clone()).id();
    doc.setSelection({id});
    ASSERT_TRUE(doc.addEffect(EffectKind::RoundCorners));
    EXPECT_EQ(doc.findById(id)->appearance().size(), 4u);
    ASSERT_TRUE(doc.changeActiveEffect([](AppearanceItem& e) { e.radius = 3.0; }, "Round Corners"));
    auto& loaded = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), loaded));
    const std::vector<AppearanceItem>& back = loaded.object(0).appearance();
    ASSERT_EQ(back.size(), 4u);
    EXPECT_EQ(back[2].kind, AppearanceKind::Effect);
    EXPECT_EQ(back[2].effect, EffectKind::DropShadow);
    EXPECT_FALSE(back[2].visible);
    EXPECT_DOUBLE_EQ(back[3].radius, 3.0);
    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(doc.findById(id)->appearance()[3].radius, 10.0);
    ASSERT_TRUE(doc.deleteActiveItem(AppearanceKind::Effect));  // effects can all be removed
    EXPECT_EQ(doc.findById(id)->appearance().size(), 3u);
}

TEST(SketchStrokeOptions, DashesRenderAndRoundTrip) {
    std::unique_ptr<SketchObject> line(SketchObject::makeLine(0, 50, 100, 50));
    line->setStrokeWidth(10.0);
    line->setStroke(SketchPaint::solid(SketchColor::fromHex("#000000")));
    StrokeOptions dashed;
    dashed.dashes = {20.0, 20.0};
    line->setStrokeOptions(dashed);
    std::vector<std::uint32_t> px = render(*line, 100, 100);
    EXPECT_GT(px[50 * 100 + 10] >> 24, 200u);  // inside the first dash
    EXPECT_EQ(px[50 * 100 + 30] >> 24, 0u);    // inside the first gap
    EXPECT_GT(px[50 * 100 + 50] >> 24, 200u);  // second dash

    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.add(line->clone());
    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    EXPECT_EQ(copy.object(0).strokeOptions().dashes, (std::vector<double>{20.0, 20.0}));
}

TEST(SketchStrokeOptions, CapsJoinsAndMiterRenderUndoAndSave) {
    // A round cap reaches half a stroke width past the end of the line; a butt cap does not.
    std::unique_ptr<SketchObject> line(SketchObject::makeLine(30, 50, 70, 50));
    line->setStrokeWidth(20.0);
    line->setStroke(SketchPaint::solid(SketchColor::fromHex("#000000")));
    std::vector<std::uint32_t> px = render(*line, 100, 100);
    EXPECT_EQ(px[50 * 100 + 25] >> 24, 0u);  // butt: nothing left of x = 30
    StrokeOptions round;
    round.cap = StrokeCap::Round;
    line->setStrokeOptions(round);
    px = render(*line, 100, 100);
    EXPECT_GT(px[50 * 100 + 25] >> 24, 200u);
    EXPECT_EQ(px[50 * 100 + 15] >> 24, 0u);
    EXPECT_TRUE(line->hitTest(BLPoint(22, 50), 0.5));  // hit testing sees the cap too
    line->setStrokeOptions(StrokeOptions());
    EXPECT_FALSE(line->hitTest(BLPoint(22, 50), 0.5));

    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(SketchObject::makePolyline({BLPoint(0, 0), BLPoint(50, 50), BLPoint(100, 0)})).id();
    doc.setSelection({id});
    auto before = doc.snapshotStyle();
    doc.changeSelectionStrokeOptions([](StrokeOptions& o) { o.join = StrokeJoin::Round; o.miterLimit = 3.0; });
    EXPECT_TRUE(doc.commitStyle(before, "Round Join"));
    EXPECT_EQ(doc.findById(id)->strokeOptions().join, StrokeJoin::Round);
    doc.undoStack().undo();
    EXPECT_EQ(doc.findById(id)->strokeOptions().join, StrokeJoin::Miter);
    doc.undoStack().redo();

    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    EXPECT_EQ(copy.object(0).strokeOptions().join, StrokeJoin::Round);
    EXPECT_DOUBLE_EQ(copy.object(0).strokeOptions().miterLimit, 3.0);
    EXPECT_EQ(copy.object(0).strokeOptions().cap, StrokeCap::Butt);
}

// ---- SVG round trip -------------------------------------------------------------------------

namespace {
    SketchDocument& roundTrip(TestOwner& owner, const SketchDocument& source) {
        auto& copy = *owner.make<SketchDocument>();
        EXPECT_TRUE(documentFromSvg(svgFromDocument(source), copy));
        return copy;
    }
}

TEST(SketchSvg, PageAndObjectsRoundTrip) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(400, 300);
    doc.setPpi(144);
    SketchObject& rect = doc.add(SketchObject::makeRoundRect(10, 20, 100, 60, 8));
    rect.setName("Card & <co>");
    rect.setFill(SketchPaint::solid(SketchColor::fromHex("#336699")));
    rect.setStroke(SketchPaint::none());
    rect.setOpacity(0.5);
    rect.setLocked(true);
    SketchObject& line = doc.add(SketchObject::makeLine(0, 0, 50, 50));
    line.setVisible(false);
    line.setStrokeWidth(3.0);

    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    EXPECT_FLOAT_EQ(copy.pageWidth(), 400.0f);
    EXPECT_FLOAT_EQ(copy.pageHeight(), 300.0f);
    EXPECT_FLOAT_EQ(copy.ppi(), 144.0f);
    ASSERT_EQ(copy.objectCount(), 2u);
    const SketchObject& a = copy.object(0);
    EXPECT_EQ(a.type(), SketchObjectType::RoundRect);
    EXPECT_EQ(a.name(), "Card & <co>");
    EXPECT_EQ(a.fill().color().toHex(), "#336699");
    EXPECT_TRUE(a.stroke().isNone());
    EXPECT_DOUBLE_EQ(a.opacity(), 0.5);
    EXPECT_TRUE(a.isLocked());
    EXPECT_NEAR(a.geometryBounds().x0, 10.0, 1e-3);
    EXPECT_NEAR(a.geometryBounds().x1, 110.0, 1e-3);
    const SketchObject& b = copy.object(1);
    EXPECT_EQ(b.type(), SketchObjectType::Line);
    EXPECT_FALSE(b.isVisible());
    EXPECT_DOUBLE_EQ(b.strokeWidth(), 3.0);
}

TEST(SketchSvg, CmykColorsSurviveTheRoundTrip) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& o = doc.add(SketchObject::makeRect(0, 0, 10, 10));
    o.setFill(SketchPaint::solid(SketchColor::cmyk(0.1f, 0.2f, 0.3f, 0.4f, 0.75f)));
    o.setStroke(SketchPaint::solid(SketchColor::gray(0.25f)));
    auto& copy = roundTrip(owner, doc);
    ASSERT_EQ(copy.objectCount(), 1u);
    const SketchColor& fill = copy.object(0).fill().color();
    EXPECT_EQ(fill.space(), ColorSpace::CMYK);
    EXPECT_NEAR(fill.component(0), 0.1f, 1e-4);
    EXPECT_NEAR(fill.component(3), 0.4f, 1e-4);
    EXPECT_NEAR(fill.alpha(), 0.75f, 1e-4);
    EXPECT_EQ(copy.object(0).stroke().color().space(), ColorSpace::Gray);
}

TEST(SketchSvg, GradientsRoundTrip) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& o = doc.add(SketchObject::makeRect(10, 10, 100, 50));
    SketchGradient g;
    g.stops.push_back({0.0, SketchColor::fromHex("#ff0000")});
    g.stops.push_back({0.4, SketchColor::cmyk(1, 0, 0, 0)});
    g.stops.push_back({1.0, SketchColor::fromHex("#0000ff80")});
    g.angleDegrees = 35.0;
    g.spread = GradientSpread::Reflect;
    o.setFill(SketchPaint::linear(g));
    o.setStroke(SketchPaint::radial(g));

    auto& copy = roundTrip(owner, doc);
    ASSERT_EQ(copy.objectCount(), 1u);
    const SketchPaint& fill = copy.object(0).fill();
    ASSERT_EQ(fill.kind(), SketchPaint::Kind::Linear);
    EXPECT_NEAR(fill.gradient().angleDegrees, 35.0, 1e-3);
    EXPECT_EQ(fill.gradient().spread, GradientSpread::Reflect);
    ASSERT_EQ(fill.gradient().stops.size(), 3u);
    EXPECT_NEAR(fill.gradient().stops[1].offset, 0.4, 1e-5);
    EXPECT_EQ(fill.gradient().stops[1].color.space(), ColorSpace::CMYK);
    EXPECT_NEAR(fill.gradient().stops[2].color.alpha(), 0.5f, 0.01f);
    EXPECT_EQ(copy.object(0).stroke().kind(), SketchPaint::Kind::Radial);
}

TEST(SketchSvg, GradientAxisRoundTripsAndFollowsTheObject) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& o = doc.add(SketchObject::makeRect(10, 10, 100, 50));
    SketchGradient g = SketchGradient::fromColor(SketchColor::fromHex("#ff0000"));
    g.setAxis(o.geometryBounds(), BLPoint(30, 20), BLPoint(90, 50));
    o.setFill(SketchPaint::linear(g));
    SketchObject& c = doc.add(SketchObject::makeEllipse(200, 100, 40, 40));
    SketchGradient r = SketchGradient::fromColor(SketchColor::fromHex("#00ff00"));
    r.setAxis(c.geometryBounds(), BLPoint(190, 90), BLPoint(190, 130));
    c.setFill(SketchPaint::radial(r));

    auto& copy = roundTrip(owner, doc);
    ASSERT_EQ(copy.objectCount(), 2u);
    for (std::size_t i = 0; i < 2; ++i) {
        const SketchObject& was = doc.object(i);
        const SketchObject& now = copy.object(i);
        bool radial = i == 1;
        EXPECT_EQ(now.fill().kind(), was.fill().kind());
        ASSERT_TRUE(now.fill().gradient().hasAxis);
        BLPoint s0, e0, s1, e1;
        was.fill().gradient().axisPoints(was.geometryBounds(), radial, s0, e0);
        now.fill().gradient().axisPoints(now.geometryBounds(), radial, s1, e1);
        EXPECT_NEAR(s0.x, s1.x, 1e-3);
        EXPECT_NEAR(s0.y, s1.y, 1e-3);
        EXPECT_NEAR(e0.x, e1.x, 1e-3);
        EXPECT_NEAR(e0.y, e1.y, 1e-3);
    }
    // The axis is relative to the box, so moving the object moves it along.
    copy.object(0).transform(BLMatrix2D::make_translation(50, 0));
    BLPoint moved, ignored;
    copy.object(0).fill().gradient().axisPoints(copy.object(0).geometryBounds(), false, moved, ignored);
    EXPECT_NEAR(moved.x, 80.0, 1e-3);
}

TEST(SketchSvg, ForeignGradientVectorsAreKept) {
    const char* svg =
        "<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100'>"
        "<defs><linearGradient id='a' gradientUnits='userSpaceOnUse' x1='20' y1='10' x2='60' y2='10'>"
        "<stop offset='0' stop-color='red'/><stop offset='1' stop-color='blue'/></linearGradient>"
        "<radialGradient id='b' cx='0.25' cy='0.5' r='0.25'><stop offset='0' stop-color='red'/><stop offset='1' stop-color='blue'/></radialGradient></defs>"
        "<rect x='10' y='0' width='100' height='20' fill='url(#a)'/>"
        "<rect x='0' y='0' width='40' height='40' fill='url(#b)'/></svg>";
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, doc));
    ASSERT_EQ(doc.objectCount(), 2u);
    BLPoint start, end;
    doc.object(0).fill().gradient().axisPoints(doc.object(0).geometryBounds(), false, start, end);
    EXPECT_NEAR(start.x, 20.0, 1e-6);
    EXPECT_NEAR(end.x, 60.0, 1e-6);
    EXPECT_NEAR(start.y, 10.0, 1e-6);
    doc.object(1).fill().gradient().axisPoints(doc.object(1).geometryBounds(), true, start, end);
    EXPECT_NEAR(start.x, 10.0, 1e-6);   // 0.25 of 40
    EXPECT_NEAR(start.y, 20.0, 1e-6);
    EXPECT_NEAR(end.x - start.x, 10.0, 1e-6);  // r = 0.25 of 40
}

TEST(SketchSvg, EllipticalRadialAspectRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& o = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    SketchGradient g = SketchGradient::fromColor(SketchColor::fromHex("#ff0000"));
    g.setAxis(o.geometryBounds(), BLPoint(50, 50), BLPoint(80, 80));
    g.axisAspect = 0.4;
    o.setFill(SketchPaint::radial(g));
    std::string svg = svgFromDocument(doc);
    EXPECT_NE(svg.find("gradientTransform"), std::string::npos);  // other viewers see the ellipse too
    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, copy));
    EXPECT_NEAR(copy.object(0).fill().gradient().axisAspect, 0.4, 1e-4);
}

TEST(SketchSvg, ForeignGradientTransformBecomesAxisAndAspect) {
    const char* svg =
        "<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100'>"
        "<defs><radialGradient id='b' gradientUnits='userSpaceOnUse' cx='50' cy='50' r='20' gradientTransform='translate(0 0) rotate(0 50 50) scale(1 1)'>"
        "<stop offset='0' stop-color='red'/><stop offset='1' stop-color='blue'/></radialGradient>"
        "<linearGradient id='a' gradientUnits='userSpaceOnUse' x1='0' y1='0' x2='10' y2='0' gradientTransform='translate(20 30) scale(2)'>"
        "<stop offset='0' stop-color='red'/><stop offset='1' stop-color='blue'/></linearGradient>"
        "<radialGradient id='c' gradientUnits='userSpaceOnUse' cx='0' cy='0' r='10' gradientTransform='translate(50 50) scale(3 1.5)'>"
        "<stop offset='0' stop-color='red'/><stop offset='1' stop-color='blue'/></radialGradient></defs>"
        "<rect width='100' height='100' fill='url(#b)'/><rect width='100' height='100' fill='url(#a)'/><rect width='100' height='100' fill='url(#c)'/></svg>";
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, doc));
    ASSERT_EQ(doc.objectCount(), 3u);
    BLPoint start, end;
    doc.object(1).fill().gradient().axisPoints(doc.object(1).geometryBounds(), false, start, end);
    EXPECT_NEAR(start.x, 20.0, 1e-6);
    EXPECT_NEAR(start.y, 30.0, 1e-6);
    EXPECT_NEAR(end.x, 40.0, 1e-6);  // 10 * 2 + 20
    doc.object(2).fill().gradient().axisPoints(doc.object(2).geometryBounds(), true, start, end);
    EXPECT_NEAR(start.x, 50.0, 1e-6);
    EXPECT_NEAR(end.x - start.x, 30.0, 1e-6);  // r = 10 scaled 3x along x
    EXPECT_NEAR(doc.object(2).fill().gradient().axisAspect, 0.5, 1e-6);  // 1.5 / 3
}

TEST(SketchSvg, SkewAndAlongStrokeRoundTrip) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& o = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    SketchGradient g = SketchGradient::fromColor(SketchColor::fromHex("#ff0000"));
    g.setAxis(o.geometryBounds(), BLPoint(0, 50), BLPoint(100, 50));
    g.axisSkew = 0.75;
    o.setFill(SketchPaint::linear(g));
    SketchGradient along = SketchGradient::fromColor(SketchColor::fromHex("#00ff00"));
    along.alongStroke = true;
    o.setStroke(SketchPaint::linear(along));
    std::string svg = svgFromDocument(doc);
    EXPECT_NE(svg.find("gradientTransform"), std::string::npos);
    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, copy));
    EXPECT_NEAR(copy.object(0).fill().gradient().axisSkew, 0.75, 1e-4);
    EXPECT_TRUE(copy.object(0).stroke().gradient().alongStroke);
    EXPECT_FALSE(copy.object(0).fill().gradient().alongStroke);
}

TEST(SketchSvg, ForeignSkewIsKept) {
    const char* svg =
        "<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100'>"
        "<defs><linearGradient id='a' gradientUnits='userSpaceOnUse' x1='0' y1='0' x2='100' y2='0' gradientTransform='skewX(45)'>"
        "<stop offset='0' stop-color='red'/><stop offset='1' stop-color='blue'/></linearGradient>"
        "<radialGradient id='b' gradientUnits='userSpaceOnUse' cx='50' cy='50' r='20' gradientTransform='rotate(0 50 50) translate(50 50) skewX(30) translate(-50 -50)'>"
        "<stop offset='0' stop-color='red'/><stop offset='1' stop-color='blue'/></radialGradient></defs>"
        "<rect width='100' height='100' fill='url(#a)'/><rect width='100' height='100' fill='url(#b)'/></svg>";
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, doc));
    ASSERT_EQ(doc.objectCount(), 2u);
    EXPECT_NEAR(doc.object(0).fill().gradient().axisSkew, 1.0, 1e-6);
    EXPECT_NEAR(doc.object(1).fill().gradient().axisSkew, std::tan(30.0 * 3.14159265358979323846 / 180.0), 1e-6);
    EXPECT_NEAR(doc.object(1).fill().gradient().axisAspect, 1.0, 1e-6);
}

TEST(SketchSvg, RotatedObjectsKeepTheirFrameAngle) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& o = doc.add(SketchObject::makeRect(0, 0, 40, 20));
    o.transform(BLMatrix2D::make_rotation(0.5, 0.0, 0.0));
    o.setFrameAngle(0.5);
    auto& copy = roundTrip(owner, doc);
    ASSERT_EQ(copy.objectCount(), 1u);
    EXPECT_NEAR(copy.object(0).frameAngle(), 0.5, 1e-5);
    EXPECT_NEAR(copy.object(0).geometryBounds().x1, o.geometryBounds().x1, 1e-3);
}

TEST(SketchSvg, ReadsForeignSvgShapesGroupsAndTransforms) {
    const char* svg =
        "<?xml version='1.0'?><!-- hi --><svg xmlns='http://www.w3.org/2000/svg' width='200' height='100' viewBox='0 0 100 50'>"
        "<defs><linearGradient id='g'><stop offset='0' stop-color='red'/><stop offset='100%' style='stop-color:#00f'/></linearGradient></defs>"
        "<g fill='#0f0' stroke='black' transform='translate(10,5)'>"
        "<rect x='0' y='0' width='20' height='10' rx='2'/>"
        "<circle cx='50' cy='20' r='5' fill='url(#g)'/>"
        "<path d='M0 0 h10 v10 h-10 z m20 0 l5 5' style='fill:rgb(255,0,0);stroke:none'/>"
        "<polygon points='0,0 10,0 5,8'/>"
        "<text>skipped</text>"
        "</g></svg>";
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, doc));
    EXPECT_FLOAT_EQ(doc.pageWidth(), 200.0f);
    ASSERT_EQ(doc.objectCount(), 4u);
    EXPECT_EQ(doc.object(0).type(), SketchObjectType::RoundRect);
    // viewBox scale 2 and translate(10,5): the rect's left edge lands at x = 20.
    EXPECT_NEAR(doc.object(0).geometryBounds().x0, 20.0, 1e-3);
    EXPECT_EQ(doc.object(0).fill().color().toHex(), "#00ff00");
    EXPECT_EQ(doc.object(1).type(), SketchObjectType::Ellipse);
    EXPECT_EQ(doc.object(1).fill().kind(), SketchPaint::Kind::Linear);
    EXPECT_EQ(doc.object(1).fill().gradient().stops.size(), 2u);
    EXPECT_EQ(doc.object(2).fill().color().toHex(), "#ff0000");
    EXPECT_TRUE(doc.object(2).stroke().isNone());
    EXPECT_EQ(doc.object(3).type(), SketchObjectType::Polygon);
}

TEST(SketchSvg, PathCommandsAndArcsParse) {
    const char* svg = "<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100'>"
        "<path d='M10,10 C 20,0 30,0 40,10 S 60,20 70,10 Q 80,0 90,10 T 95,15 A 5 5 0 0 1 90 20 L 10 20 Z'/></svg>";
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, doc));
    ASSERT_EQ(doc.objectCount(), 1u);
    BLBox b = doc.object(0).geometryBounds();
    EXPECT_NEAR(b.x0, 10.0, 1e-3);
    EXPECT_GE(b.x1, 94.9);
    EXPECT_GE(b.y1, 19.9);
}

TEST(SketchSvg, MalformedInputIsRejectedAndLeavesTheDocumentAlone) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.add(SketchObject::makeRect(0, 0, 5, 5));
    EXPECT_FALSE(documentFromSvg("<svg><g></svg>", doc));
    EXPECT_FALSE(documentFromSvg("not xml at all", doc));
    EXPECT_FALSE(documentFromSvg("<html></html>", doc));
    EXPECT_EQ(doc.objectCount(), 1u);
}

TEST(SketchSvg, SavesAndLoadsThroughTheDocumentFileApi) {
    std::string path = (std::filesystem::temp_directory_path() / "sketch_test_roundtrip.svg").string();
    TestOwner owner;
    {
        auto& doc = *owner.make<SketchDocument>();
        doc.add(SketchObject::makeEllipse(50, 50, 20, 10));
        ASSERT_TRUE(doc.save(path));
        EXPECT_FALSE(doc.isModified());
    }
    auto& loaded = *owner.make<SketchDocument>();
    ASSERT_TRUE(loaded.load(path));
    EXPECT_EQ(loaded.objectCount(), 1u);
    EXPECT_EQ(loaded.filePath(), path);
    EXPECT_FALSE(loaded.isModified());
    std::filesystem::remove(path);
    std::filesystem::remove(path + ".bak");
    EXPECT_FALSE(loaded.load("Z:/definitely/not/here.svg"));
}

// ---- Color conversion and the document color mode ---------------------------------------------

TEST(SketchColorConvert, RgbToCmykAndBackIsExact) {
    SketchColor rgb = SketchColor::rgb(0.2f, 0.4f, 0.6f, 0.5f);
    SketchColor cmyk = rgb.convertedTo(ColorSpace::CMYK);
    EXPECT_EQ(cmyk.space(), ColorSpace::CMYK);
    EXPECT_NEAR(cmyk.component(3), 0.4f, 1e-5);  // K = 1 - max
    EXPECT_FLOAT_EQ(cmyk.alpha(), 0.5f);
    SketchColor back = cmyk.convertedTo(ColorSpace::RGB);
    EXPECT_NEAR(back.component(0), 0.2f, 1e-5);
    EXPECT_NEAR(back.component(1), 0.4f, 1e-5);
    EXPECT_NEAR(back.component(2), 0.6f, 1e-5);
}

TEST(SketchColorConvert, BlackAndWhiteInCmyk) {
    SketchColor black = SketchColor::rgb(0, 0, 0).convertedTo(ColorSpace::CMYK);
    EXPECT_FLOAT_EQ(black.component(3), 1.0f);
    EXPECT_FLOAT_EQ(black.component(0), 0.0f);
    SketchColor white = SketchColor::rgb(1, 1, 1).convertedTo(ColorSpace::CMYK);
    EXPECT_FLOAT_EQ(white.component(3), 0.0f);
}

TEST(SketchColorConvert, HsbAndGrayRoundTripThroughRgb) {
    SketchColor red = SketchColor::rgb(1, 0, 0).convertedTo(ColorSpace::HSB);
    EXPECT_NEAR(red.component(0), 0.0f, 1e-5);
    EXPECT_NEAR(red.component(1), 1.0f, 1e-5);
    SketchColor teal = SketchColor::rgb(0.1f, 0.6f, 0.5f);
    SketchColor back = teal.convertedTo(ColorSpace::HSB).convertedTo(ColorSpace::RGB);
    EXPECT_NEAR(back.component(0), 0.1f, 1e-4);
    EXPECT_NEAR(back.component(1), 0.6f, 1e-4);
    EXPECT_NEAR(back.component(2), 0.5f, 1e-4);
    EXPECT_NEAR(SketchColor::rgb(0.5f, 0.5f, 0.5f).convertedTo(ColorSpace::Gray).component(0), 0.5f, 1e-5);
    EXPECT_EQ(SketchColor::gray(0.3f).convertedTo(ColorSpace::Gray), SketchColor::gray(0.3f));
}

TEST(SketchDocument, ColorModeConversionIsOneUndoStep) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& o = doc.add(SketchObject::makeRect(0, 0, 10, 10));
    SketchGradient g;
    g.stops.push_back({0.0, SketchColor::rgb(1, 0, 0)});
    g.stops.push_back({1.0, SketchColor::rgb(0, 0, 1)});
    o.setFill(SketchPaint::linear(g));
    o.setStroke(SketchPaint::solid(SketchColor::rgb(0.2f, 0.4f, 0.6f)));
    std::size_t id = o.id();
    doc.undoStack().clear();

    EXPECT_FALSE(doc.convertToColorMode(ColorSpace::RGB));  // already RGB
    EXPECT_TRUE(doc.convertToColorMode(ColorSpace::CMYK));
    EXPECT_EQ(doc.colorMode(), ColorSpace::CMYK);
    EXPECT_EQ(doc.findById(id)->stroke().color().space(), ColorSpace::CMYK);
    EXPECT_EQ(doc.findById(id)->fill().gradient().stops[1].color.space(), ColorSpace::CMYK);
    EXPECT_EQ(doc.defaultFill().color().space(), ColorSpace::CMYK);

    doc.undoStack().undo();
    EXPECT_EQ(doc.colorMode(), ColorSpace::RGB);
    EXPECT_EQ(doc.findById(id)->stroke().color().space(), ColorSpace::RGB);
    EXPECT_EQ(doc.defaultFill().color().space(), ColorSpace::RGB);
    EXPECT_FALSE(doc.undoStack().canUndo());
    doc.undoStack().redo();
    EXPECT_EQ(doc.colorMode(), ColorSpace::CMYK);
}

TEST(SketchDocument, OnlyRgbAndCmykAreDocumentModes) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_THROW(doc.setColorMode(ColorSpace::Gray), std::runtime_error);
    EXPECT_THROW(doc.convertToColorMode(ColorSpace::HSB), std::runtime_error);
}

TEST(SketchSvg, ColorModeRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setColorMode(ColorSpace::CMYK);
    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    EXPECT_EQ(copy.colorMode(), ColorSpace::CMYK);
    EXPECT_EQ(copy.defaultFill().color().space(), ColorSpace::CMYK);
    // A file without the attribute is an RGB document, even when loaded over a CMYK one.
    ASSERT_TRUE(documentFromSvg("<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10'/>", copy));
    EXPECT_EQ(copy.colorMode(), ColorSpace::RGB);
}

// ---- New Document model --------------------------------------------------------------------------

#include "newdocumentmodel.h"

TEST(NewDocumentModel, StartsAsLetterCmyk) {
    NewDocumentModel model;
    EXPECT_EQ(model.name(), "Untitled-1");
    EXPECT_NEAR(model.widthPoints(), 612.0, 1e-6);
    EXPECT_NEAR(model.heightPoints(), 792.0, 1e-6);
    EXPECT_EQ(model.colorMode(), ColorSpace::CMYK);
    EXPECT_EQ(model.pixelWidth(), 2550);
    EXPECT_EQ(model.pixelHeight(), 3300);
    EXPECT_FALSE(model.isLandscape());
}

TEST(NewDocumentModel, LoadSetupShowsAnExistingPageInPoints) {
    NewDocumentModel model;
    model.loadSetup(595.0, 842.0, 150.0, ColorSpace::RGB, PageBackground::Transparent);
    EXPECT_EQ(model.unit(), LengthUnit::Points);
    EXPECT_DOUBLE_EQ(model.widthPoints(), 595.0);
    EXPECT_DOUBLE_EQ(model.heightPoints(), 842.0);
    EXPECT_DOUBLE_EQ(model.ppi(), 150.0);
    EXPECT_EQ(model.colorMode(), ColorSpace::RGB);
    EXPECT_EQ(model.background(), PageBackground::Transparent);
    model.setUnit(LengthUnit::Inches);  // converting keeps the page the same physical size
    EXPECT_NEAR(model.width(), 595.0 / 72.0, 1e-9);
    EXPECT_NEAR(model.widthPoints(), 595.0, 1e-9);
}

TEST(NewDocumentModel, UnitChangeKeepsThePhysicalSize) {
    NewDocumentModel model;
    model.setUnit(LengthUnit::Millimeters);
    EXPECT_NEAR(model.width(), 215.9, 0.01);
    EXPECT_NEAR(model.height(), 279.4, 0.01);
    EXPECT_NEAR(model.widthPoints(), 612.0, 1e-6);
    model.setUnit(LengthUnit::Pixels);  // 300 ppi
    EXPECT_NEAR(model.width(), 2550.0, 1e-6);
    EXPECT_NEAR(model.widthPoints(), 612.0, 1e-6);
}

TEST(NewDocumentModel, PixelUnitsFollowThePpi) {
    NewDocumentModel model;
    model.loadPreset(NewDocumentModel::presets()[10]);  // Full HD, px @ 72
    EXPECT_NEAR(model.widthPoints(), 1920.0, 1e-6);
    model.setPpi(144.0);  // same pixel count, half the physical size
    EXPECT_NEAR(model.widthPoints(), 960.0, 1e-6);
    EXPECT_EQ(model.pixelWidth(), 1920);
    model.setPpi(-5.0);  // ignored
    EXPECT_NEAR(model.ppi(), 144.0, 1e-9);
}

TEST(NewDocumentModel, OrientationSwapsOnlyWhenNeeded) {
    NewDocumentModel model;  // 8.5 x 11 portrait
    model.setLandscape(false);
    EXPECT_NEAR(model.width(), 8.5, 1e-9);
    model.setLandscape(true);
    EXPECT_NEAR(model.width(), 11.0, 1e-9);
    EXPECT_NEAR(model.height(), 8.5, 1e-9);
    EXPECT_TRUE(model.isLandscape());
    model.setLandscape(true);
    EXPECT_NEAR(model.width(), 11.0, 1e-9);
}

TEST(NewDocumentModel, KeepProportionsScalesTheOtherSide) {
    NewDocumentModel model;
    model.loadPreset(NewDocumentModel::presets()[19]);  // App icon would be square; use A4 instead
    model.loadPreset(NewDocumentModel::presets()[4]);   // A4 210 x 297 mm
    model.setKeepProportions(true);
    model.setWidth(105.0);
    EXPECT_NEAR(model.height(), 148.5, 0.01);
    model.setHeight(594.0);
    EXPECT_NEAR(model.width(), 420.0, 0.01);
    model.setKeepProportions(false);
    model.setWidth(100.0);
    EXPECT_NEAR(model.height(), 594.0, 1e-9);
    model.setWidth(0.0);  // ignored
    EXPECT_NEAR(model.width(), 100.0, 1e-9);
}

TEST(NewDocumentModel, PresetsAndCategories) {
    std::vector<std::string> categories = NewDocumentModel::categories();
    ASSERT_EQ(categories.size(), 4u);
    EXPECT_EQ(categories[0], "Print");
    EXPECT_EQ(categories[3], "Art");
    EXPECT_EQ(NewDocumentModel::presetsIn("Print").size(), 10u);
    EXPECT_EQ(NewDocumentModel::presetsIn("Web").size(), 6u);
    EXPECT_EQ(NewDocumentModel::rowText(NewDocumentModel::presets()[0]), "Letter   8.5 x 11 in   CMYK, 300 ppi");
}

TEST(NewDocumentModel, SummaryAndLabels) {
    NewDocumentModel model;
    EXPECT_EQ(model.widthLabel(), "8.5 in");
    EXPECT_EQ(model.heightLabel(), "11 in");
    EXPECT_EQ(model.summary(), "612 x 792 pt  =  8.5 x 11 in  =  215.9 x 279.4 mm\n2550 x 3300 px at 300 ppi  -  CMYK  -  Portrait");
}

TEST(NewDocumentModel, OnlyRgbAndCmykColorModes) {
    NewDocumentModel model;
    model.setColorMode(ColorSpace::HSB);
    EXPECT_EQ(model.colorMode(), ColorSpace::RGB);
    model.setColorMode(ColorSpace::CMYK);
    EXPECT_EQ(model.colorMode(), ColorSpace::CMYK);
}

TEST(SketchSvg, PageBackgroundRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_TRUE(doc.pageBackground().has_value());  // white by default
    doc.add(SketchObject::makeRect(0, 0, 5, 5));
    std::string svg = svgFromDocument(doc);
    EXPECT_NE(svg.find("id=\"pageBackground\""), std::string::npos);  // a real rect for other viewers

    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, copy));
    EXPECT_EQ(copy.objectCount(), 1u);  // the background rect is not an object
    ASSERT_TRUE(copy.pageBackground().has_value());
    EXPECT_EQ(copy.pageBackground()->toHex(), "#ffffff");

    doc.setPageBackground(SketchColor::cmyk(0.1f, 0.0f, 0.0f, 0.0f));
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    EXPECT_EQ(copy.pageBackground()->space(), ColorSpace::CMYK);

    doc.setPageBackground(std::nullopt);
    std::string transparent = svgFromDocument(doc);
    EXPECT_EQ(transparent.find("id=\"pageBackground\""), std::string::npos);
    ASSERT_TRUE(documentFromSvg(transparent, copy));
    EXPECT_FALSE(copy.pageBackground().has_value());
}

// ---- Graphic Styles --------------------------------------------------------------------------------------------------

namespace {
    // A document with one selected rectangle wearing a distinctive look: blue fill, red 3 pt stroke, a drop shadow, 60% opacity.
    SketchObject& addStyledRect(SketchDocument& doc) {
        SketchObject& rect = doc.add(SketchObject::makeRect(10, 10, 80, 40));
        std::vector<AppearanceItem> items = {AppearanceItem::makeFill(SketchPaint::solid(SketchColor::fromHex("#0000ff"))),
            AppearanceItem::makeStroke(SketchPaint::solid(SketchColor::fromHex("#ff0000")), 3.0), AppearanceItem::makeEffect(EffectKind::DropShadow)};
        rect.setAppearance(items);
        rect.setOpacity(0.6);
        rect.setBlendMode(BlendMode::Multiply);
        doc.setSelection({rect.id()});
        return rect;
    }
}

TEST(SketchGraphicStyles, ANewDocumentStartsWithTheStarterStyles) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_EQ(doc.graphicStyles().size(), defaultGraphicStyles().size());
    ASSERT_GE(doc.graphicStyles().size(), 5u);
    EXPECT_EQ(doc.graphicStyles()[0].name, "Default");
    EXPECT_EQ(doc.graphicStyles()[1].items.back().kind, AppearanceKind::Effect);   // Sunset + shadow
    EXPECT_NEAR(doc.graphicStyles().back().opacity, 0.55, 1e-9);                    // Ghost
}

TEST(SketchGraphicStyles, SavingTheSelectionAddsANamedStyleAndIsOneUndoStep) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t before = doc.graphicStyles().size();
    EXPECT_FALSE(doc.addGraphicStyleFromSelection());   // nothing selected
    addStyledRect(doc);
    doc.undoStack().clear();
    ASSERT_TRUE(doc.addGraphicStyleFromSelection());
    ASSERT_EQ(doc.graphicStyles().size(), before + 1);
    const GraphicStyle& saved = doc.graphicStyles().back();
    EXPECT_EQ(saved.items.size(), 3u);
    EXPECT_EQ(saved.blendMode, BlendMode::Multiply);
    EXPECT_NEAR(saved.opacity, 0.6, 1e-9);
    EXPECT_EQ(saved.name, "Style " + std::to_string(before + 1));
    ASSERT_TRUE(doc.addGraphicStyleFromSelection());
    EXPECT_NE(doc.graphicStyles()[before].name, doc.graphicStyles()[before + 1].name);   // names stay unique
    doc.undoStack().undo();
    EXPECT_EQ(doc.graphicStyles().size(), before + 1);
    doc.undoStack().undo();
    EXPECT_EQ(doc.graphicStyles().size(), before);
    doc.undoStack().redo();
    EXPECT_EQ(doc.graphicStyles().size(), before + 1);
}

TEST(SketchGraphicStyles, ApplyingReplacesTheSelectionsWholeAppearanceAndUndoes) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    addStyledRect(doc);
    ASSERT_TRUE(doc.addGraphicStyleFromSelection());
    std::size_t index = doc.graphicStyles().size() - 1;

    SketchObject& other = doc.add(SketchObject::makeEllipse(100, 100, 30, 30));
    other.setFill(SketchPaint::solid(SketchColor::fromHex("#00ff00")));
    doc.setSelection({other.id()});
    doc.undoStack().clear();
    ASSERT_TRUE(doc.applyGraphicStyle(index));
    EXPECT_EQ(other.appearance().size(), 3u);
    EXPECT_EQ(other.fill().color().toHex(), "#0000ff");
    EXPECT_EQ(other.stroke().color().toHex(), "#ff0000");
    EXPECT_NEAR(other.opacity(), 0.6, 1e-9);
    EXPECT_EQ(other.blendMode(), BlendMode::Multiply);
    EXPECT_FALSE(doc.applyGraphicStyle(index));   // already wearing it: nothing changes, no step
    doc.undoStack().undo();
    EXPECT_EQ(other.appearance().size(), 2u);
    EXPECT_EQ(other.fill().color().toHex(), "#00ff00");
    EXPECT_EQ(other.opacity(), 1.0);

    doc.clearSelection();
    EXPECT_FALSE(doc.applyGraphicStyle(index));    // nothing selected
    doc.setSelection({other.id()});
    EXPECT_FALSE(doc.applyGraphicStyle(9999));     // no such style
}

TEST(SketchGraphicStyles, DeletingRemovesOneStyleAndUndoes) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t count = doc.graphicStyles().size();
    std::string second = doc.graphicStyles()[1].name;
    EXPECT_FALSE(doc.deleteGraphicStyle(count));
    ASSERT_TRUE(doc.deleteGraphicStyle(0));
    EXPECT_EQ(doc.graphicStyles().size(), count - 1);
    EXPECT_EQ(doc.graphicStyles()[0].name, second);
    doc.undoStack().undo();
    EXPECT_EQ(doc.graphicStyles()[0].name, "Default");
    EXPECT_EQ(doc.graphicStyles().size(), count);
}

TEST(SketchGraphicStyles, StylesRoundTripThroughSvg) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    addStyledRect(doc);
    ASSERT_TRUE(doc.addGraphicStyleFromSelection());
    std::string svg = svgFromDocument(doc);
    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, copy));
    ASSERT_EQ(copy.graphicStyles().size(), doc.graphicStyles().size());
    for (std::size_t i = 0; i < doc.graphicStyles().size(); ++i) {
        const GraphicStyle& a = doc.graphicStyles()[i];
        const GraphicStyle& b = copy.graphicStyles()[i];
        EXPECT_EQ(a.name, b.name) << i;
        EXPECT_EQ(a.items.size(), b.items.size()) << a.name;
        EXPECT_NEAR(a.opacity, b.opacity, 1e-6) << a.name;
        EXPECT_EQ(a.blendMode, b.blendMode) << a.name;
    }
    const GraphicStyle& saved = copy.graphicStyles().back();
    EXPECT_EQ(saved.items[1].paint.color().toHex(), "#ff0000");
    EXPECT_NEAR(saved.items[1].strokeWidth, 3.0, 1e-6);
    EXPECT_EQ(saved.items[2].kind, AppearanceKind::Effect);
    // The styles are metadata, not drawing: the file still holds just the one real object.
    EXPECT_EQ(copy.objectCount(), 1u);
    // Gradient and dashed starter styles keep their look.
    EXPECT_TRUE(copy.graphicStyles()[1].items[0].paint.isGradient());   // Sunset + shadow
    EXPECT_FALSE(copy.graphicStyles()[4].items[1].strokeOptions.dashes.empty());   // Dashed red
}

TEST(SketchGraphicStyles, AnEmptyListSurvivesAndAFileWithoutStylesGetsTheStarterSet) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setGraphicStyles({});
    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    EXPECT_TRUE(copy.graphicStyles().empty());   // the user deleted them all: they stay deleted

    auto& plain = *owner.make<SketchDocument>();
    plain.setGraphicStyles({});
    ASSERT_TRUE(documentFromSvg("<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10'><rect width='5' height='5'/></svg>", plain));
    EXPECT_EQ(plain.graphicStyles().size(), defaultGraphicStyles().size());   // a foreign SVG has none of its own
}

TEST(SketchGraphicStyles, ColorModeConversionConvertsTheStylesToo) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(doc.convertToColorMode(ColorSpace::CMYK));
    EXPECT_EQ(doc.graphicStyles()[2].items[0].paint.color().space(), ColorSpace::CMYK);   // Blue card's fill
    doc.undoStack().undo();
    EXPECT_EQ(doc.graphicStyles()[2].items[0].paint.color().space(), ColorSpace::RGB);
}

// ---- Drawing tool geometry (shapetools.h) ----------------------------------------------------------------------------

TEST(SketchShapeTools, RegularPolygonsAndStars) {
    std::vector<BLPoint> hexagon = regularPolygonPoints(BLPoint(50, 50), 10.0, 6, -1.5707963267948966);
    ASSERT_EQ(hexagon.size(), 6u);
    EXPECT_NEAR(hexagon[0].x, 50.0, 1e-9);   // the first corner points straight up (y grows downward)
    EXPECT_NEAR(hexagon[0].y, 40.0, 1e-9);
    for (const BLPoint& p : hexagon) {
        EXPECT_NEAR(std::hypot(p.x - 50.0, p.y - 50.0), 10.0, 1e-9);
    }
    EXPECT_EQ(regularPolygonPoints(BLPoint(0, 0), 5.0, 1, 0.0).size(), 3u);   // fewer than three sides clamps to a triangle

    std::vector<BLPoint> star = starPoints(BLPoint(0, 0), 10.0, 0.5, 5, -1.5707963267948966);
    ASSERT_EQ(star.size(), 10u);
    EXPECT_NEAR(std::hypot(star[0].x, star[0].y), 10.0, 1e-9);   // outer corner
    EXPECT_NEAR(std::hypot(star[1].x, star[1].y), 5.0, 1e-9);    // inner corner
}

TEST(SketchShapeTools, SimplifyKeepsTheShapeWithinTolerance) {
    std::vector<BLPoint> line;
    for (int i = 0; i <= 100; ++i) {
        line.push_back(BLPoint(double(i), 0.01 * double(i % 2)));   // a straight line with tiny noise
    }
    std::vector<BLPoint> simple = simplifyPolyline(line, 0.5);
    EXPECT_EQ(simple.size(), 2u);
    EXPECT_NEAR(simple.front().x, 0.0, 1e-9);
    EXPECT_NEAR(simple.back().x, 100.0, 1e-9);

    std::vector<BLPoint> corner = {BLPoint(0, 0), BLPoint(5, 0), BLPoint(10, 0), BLPoint(10, 5), BLPoint(10, 10)};
    std::vector<BLPoint> kept = simplifyPolyline(corner, 0.5);
    ASSERT_EQ(kept.size(), 3u);                       // the corner survives
    EXPECT_NEAR(kept[1].x, 10.0, 1e-9);
    EXPECT_NEAR(kept[1].y, 0.0, 1e-9);
    EXPECT_EQ(simplifyPolyline({BLPoint(1, 1), BLPoint(2, 2)}, 1.0).size(), 2u);
}

TEST(SketchShapeTools, SmoothPathPassesThroughEveryPoint) {
    std::vector<BLPoint> points = {BLPoint(0, 0), BLPoint(10, 10), BLPoint(20, 0), BLPoint(30, 10)};
    BLPath path = smoothPath(points);
    EXPECT_EQ(path.size(), 1u + 3u * 3u);            // a move and three cubics of three vertices each
    const BLPoint* v = path.vertex_data();
    EXPECT_NEAR(v[3].x, 10.0, 1e-9);                 // each cubic ends on the next point
    EXPECT_NEAR(v[6].x, 20.0, 1e-9);
    EXPECT_NEAR(v[9].x, 30.0, 1e-9);
    EXPECT_EQ(smoothPath({BLPoint(0, 0), BLPoint(4, 4)}).size(), 2u);   // two points: a plain line
    EXPECT_EQ(smoothPath({}).size(), 0u);
}

TEST(SketchShapeTools, PenPathUsesLinesForCornersAndCubicsForHandles) {
    PenAnchor a, b, c;
    a.point = BLPoint(0, 0);
    b.point = BLPoint(10, 0);
    c.point = BLPoint(10, 10);
    BLPath corners = penPath({a, b, c}, false);
    EXPECT_EQ(corners.size(), 3u);                    // move, line, line
    b.out = BLPoint(15, 0);
    b.hasOut = true;
    BLPath curved = penPath({a, b, c}, false);
    EXPECT_EQ(curved.size(), 1u + 1u + 3u);           // move, line a-b, cubic b-c
    BLPath closed = penPath({a, b, c}, true);
    SketchObject* shape = SketchObject::makePath(closed);
    EXPECT_TRUE(shape->isClosed());
    delete shape;
    EXPECT_EQ(penPath({}, false).size(), 0u);
}

// ---- Cursor hotspots (cursorset.h) -----------------------------------------------------------------------------------

TEST(SketchCursors, HotspotsAreReadFromTheJsonFile) {
    std::map<std::string, CursorHotspot> spots = parseCursorHotspots(
        R"({ "select": { "x": 7, "y": 3, "size": 32 },
  "pen": { "x": 6, "y": 27, "size": 32 } })");
    ASSERT_EQ(spots.size(), 2u);
    EXPECT_EQ(spots["select"].x, 7);
    EXPECT_EQ(spots["select"].y, 3);
    EXPECT_EQ(spots["pen"].x, 6);
    EXPECT_EQ(spots["pen"].y, 27);
    EXPECT_EQ(spots["pen"].size, 32);
    EXPECT_TRUE(parseCursorHotspots("").empty());
    EXPECT_TRUE(parseCursorHotspots("not json").empty());
    // An entry that cannot be read ends the scan but keeps what came before it.
    EXPECT_EQ(parseCursorHotspots("{ \"a\": { \"x\": 1 }, \"b\": { \"x\": oops } }").size(), 1u);
}

TEST(SketchShapeTools, PathsSplitIntoAnchorsAndBackWithoutChange) {
    // A rectangle: one closed outline of four corners, no handles (the closing line is folded into the first anchor).
    std::unique_ptr<SketchObject> rect(SketchObject::makeRect(10, 20, 100, 50));
    std::vector<SubPath> subs = pathToSubPaths(rect->geometry());
    ASSERT_EQ(subs.size(), 1u);
    EXPECT_TRUE(subs[0].closed);
    EXPECT_EQ(subs[0].anchors.size(), 4u);
    for (const PenAnchor& a : subs[0].anchors) {
        EXPECT_FALSE(a.hasIn || a.hasOut);
    }
    BLBox before, after;
    rect->geometry().get_bounding_box(&before);
    subPathsToPath(subs).get_bounding_box(&after);
    EXPECT_NEAR(before.x0, after.x0, 1e-9);
    EXPECT_NEAR(before.y1, after.y1, 1e-9);

    // An ellipse: four smooth anchors with handles on both sides.
    std::unique_ptr<SketchObject> oval(SketchObject::makeEllipse(50, 50, 30, 20));
    std::vector<SubPath> ovalSubs = pathToSubPaths(oval->geometry());
    ASSERT_EQ(ovalSubs.size(), 1u);
    EXPECT_EQ(ovalSubs[0].anchors.size(), 4u);
    for (const PenAnchor& a : ovalSubs[0].anchors) {
        EXPECT_TRUE(a.hasIn && a.hasOut);
    }

    // A pen path round-trips exactly, and a corner anchor keeps no phantom handle.
    PenAnchor a, b, c;
    a.point = BLPoint(0, 0);
    b.point = BLPoint(10, 0);
    b.out = BLPoint(15, 5);
    b.hasOut = true;
    c.point = BLPoint(20, 10);
    BLPath path = penPath({a, b, c}, false);
    std::vector<SubPath> penSubs = pathToSubPaths(path);
    ASSERT_EQ(penSubs.size(), 1u);
    ASSERT_EQ(penSubs[0].anchors.size(), 3u);
    EXPECT_FALSE(penSubs[0].closed);
    EXPECT_FALSE(penSubs[0].anchors[0].hasOut);   // the line a-b has no handles
    EXPECT_TRUE(penSubs[0].anchors[1].hasOut);
    EXPECT_FALSE(penSubs[0].anchors[1].hasIn);    // the cubic b-c starts with b's handle and ends with c's own (none: on the anchor)
    EXPECT_FALSE(penSubs[0].anchors[2].hasIn);
    EXPECT_EQ(subPathsToPath(penSubs).size(), path.size());
    EXPECT_TRUE(pathToSubPaths(BLPath()).empty());
}

// ---- Cursor images: the SVG must SCALE to the requested size, not be cropped to it ------------------------------------

#include <newui/svgimage.h>

namespace {
    // The box of pixels with any alpha in an image: {x0, y0, x1, y1}, or all -1 when empty.
    std::array<int, 4> opaqueBox(const BLImage& image) {
        BLImageData data;
        const_cast<BLImage&>(image).get_data(&data);
        int x0 = 1 << 20, y0 = 1 << 20, x1 = -1, y1 = -1;
        for (int y = 0; y < data.size.h; ++y) {
            const std::uint32_t* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + std::size_t(y) * std::size_t(data.stride));
            for (int x = 0; x < data.size.w; ++x) {
                if ((row[x] >> 24) != 0) {
                    if (x < x0) { x0 = x; } if (y < y0) { y0 = y; } if (x > x1) { x1 = x; } if (y > y1) { y1 = y; }
                }
            }
        }
        return x1 < 0 ? std::array<int, 4>{-1, -1, -1, -1} : std::array<int, 4>{x0, y0, x1, y1};
    }
}

TEST(SketchCursors, ASvgCursorScalesToTheSizeItIsRenderedAt) {
    std::filesystem::path file = std::filesystem::path(__FILE__).parent_path().parent_path() / "Resources" / "cursors" / "select.svg";
    ASSERT_TRUE(std::filesystem::exists(file)) << file;
    BLImage fullImage, halfImage;
    ASSERT_TRUE(newui::renderSvgFile(file.string(), 32, 32, fullImage));
    ASSERT_TRUE(newui::renderSvgFile(file.string(), 16, 16, halfImage));
    std::array<int, 4> a = opaqueBox(fullImage), b = opaqueBox(halfImage);
    // The arrow spans about x 5..25, y 1..30 of the 32 px drawing. At 16 px it must span about half of that - all of it,
    // not just the corner that happens to fit (a cropped image reaches the 16 px edge and is as big as before).
    EXPECT_LT(b[2], 15) << "the arrow runs off the right edge: the drawing was cropped, not scaled";
    EXPECT_LT(b[3], 15) << "the arrow runs off the bottom edge: the drawing was cropped, not scaled";
    EXPECT_NEAR(double(b[3] - b[1]) * 2.0, double(a[3] - a[1]), 4.0);
    EXPECT_NEAR(double(b[2] - b[0]) * 2.0, double(a[2] - a[0]), 4.0);
}

TEST(SketchShapeTools, RegularPolygonsAndStarsAreRecognisedFromTheirCorners) {
    RegularShape shape;
    std::vector<BLPoint> pentagon = regularPolygonPoints(BLPoint(100, 80), 40.0, 5, -1.2);
    ASSERT_TRUE(analyzeRegularShape(pentagon, shape));
    EXPECT_FALSE(shape.star);
    EXPECT_EQ(shape.points, 5);
    EXPECT_NEAR(shape.center.x, 100.0, 1e-9);
    EXPECT_NEAR(shape.outer, 40.0, 1e-9);
    EXPECT_NEAR(shape.firstAngle, -1.2, 1e-9);

    std::vector<BLPoint> star = starPoints(BLPoint(10, 20), 50.0, 0.4, 7, 0.3);
    ASSERT_TRUE(analyzeRegularShape(star, shape));
    EXPECT_TRUE(shape.star);
    EXPECT_EQ(shape.points, 7);
    EXPECT_NEAR(shape.outer, 50.0, 1e-9);
    EXPECT_NEAR(shape.ratio(), 0.4, 1e-9);
    EXPECT_NEAR(shape.firstAngle, 0.3, 1e-9);

    // The shape that comes back from its own numbers is the shape it was (the first corner is where it was).
    BLPath again = regularShapePath(shape);
    EXPECT_EQ(again.size(), star.size() + 1);   // the corners and a close
    EXPECT_NEAR(again.vertex_data()[0].x, star[0].x, 1e-9);

    // Not regular: squashed, edited, or too few corners.
    std::vector<BLPoint> squashed = pentagon;
    for (BLPoint& p : squashed) { p.y = 80.0 + (p.y - 80.0) * 0.5; }
    EXPECT_FALSE(analyzeRegularShape(squashed, shape));
    std::vector<BLPoint> moved = pentagon;
    moved[2].x += 5.0;
    EXPECT_FALSE(analyzeRegularShape(moved, shape));
    EXPECT_FALSE(analyzeRegularShape({BLPoint(0, 0), BLPoint(1, 1)}, shape));

    // A star whose first listed corner is an inner one is still a star (the outer corners are the other parity).
    std::vector<BLPoint> shifted(star.begin() + 1, star.end());
    shifted.push_back(star.front());
    ASSERT_TRUE(analyzeRegularShape(shifted, shape));
    EXPECT_TRUE(shape.star);
    EXPECT_EQ(shape.points, 7);
}

TEST(SketchShapeTools, RoundedRectanglesAreRecognisedWithTheirRadiusAndRebuilt) {
    std::unique_ptr<SketchObject> plain(SketchObject::makeRect(10, 20, 100, 50));
    RoundRectShape shape;
    ASSERT_TRUE(analyzeRoundRect(plain->geometry(), 0.0, shape));
    EXPECT_NEAR(shape.radius, 0.0, 1e-9);
    EXPECT_NEAR(shape.box.x1, 110.0, 1e-9);

    std::unique_ptr<SketchObject> round(SketchObject::makeRoundRect(10, 20, 100, 50, 12.0));
    ASSERT_TRUE(analyzeRoundRect(round->geometry(), 0.0, shape));
    EXPECT_NEAR(shape.radius, 12.0, 1e-6);
    EXPECT_NEAR(shape.box.x0, 10.0, 1e-9);
    EXPECT_NEAR(shape.box.y1, 70.0, 1e-9);

    shape.radius = 20.0;
    std::unique_ptr<SketchObject> bigger(SketchObject::makePath(roundRectPath(shape)));
    RoundRectShape again;
    ASSERT_TRUE(analyzeRoundRect(bigger->geometry(), 0.0, again));
    EXPECT_NEAR(again.radius, 20.0, 1e-6);
    shape.radius = 999.0;   // clamped to half the shorter side
    RoundRectShape clamped;
    ASSERT_TRUE(analyzeRoundRect(roundRectPath(shape), 0.0, clamped));
    EXPECT_NEAR(clamped.radius, 25.0, 1e-6);

    // Turned by the frame angle: the same box and radius come out.
    BLPath turned = round->geometry();
    turned.transform(BLMatrix2D::make_rotation(0.5));
    RoundRectShape rotated;
    ASSERT_TRUE(analyzeRoundRect(turned, 0.5, rotated));
    EXPECT_NEAR(rotated.radius, 12.0, 1e-6);
    EXPECT_NEAR(rotated.box.x1 - rotated.box.x0, 100.0, 1e-6);

    // An ellipse or a triangle is no rounded rectangle.
    std::unique_ptr<SketchObject> oval(SketchObject::makeEllipse(50, 50, 30, 20));
    EXPECT_FALSE(analyzeRoundRect(oval->geometry(), 0.0, shape));
    std::unique_ptr<SketchObject> triangle(SketchObject::makePolygon({BLPoint(0, 0), BLPoint(10, 0), BLPoint(5, 8)}));
    EXPECT_FALSE(analyzeRoundRect(triangle->geometry(), 0.0, shape));
}

TEST(SketchShapeTools, ArcsAreRebuiltAndRecognisedFromTheirOutline) {
    ArcShape arc;
    arc.center = BLPoint(100, 80);
    arc.radius = 40.0;
    arc.start = -0.5;
    arc.sweep = 2.4;   // more than a quarter turn: several segments
    BLPath path = arcPath(arc);
    EXPECT_GT(path.size(), 0u);
    ArcShape found;
    ASSERT_TRUE(analyzeArc(path, found));
    EXPECT_NEAR(found.center.x, 100.0, 1e-3);
    EXPECT_NEAR(found.center.y, 80.0, 1e-3);
    EXPECT_NEAR(found.radius, 40.0, 0.05);
    EXPECT_NEAR(found.start, -0.5, 1e-3);
    EXPECT_NEAR(found.sweep, 2.4, 1e-3);
    EXPECT_NEAR(arc.endPoint().x, 100.0 + 40.0 * std::cos(1.9), 1e-9);

    // A short arc (one segment), a negative sweep and a nearly full circle.
    arc.sweep = 0.9;
    ASSERT_TRUE(analyzeArc(arcPath(arc), found));
    EXPECT_NEAR(found.sweep, 0.9, 1e-3);
    arc.sweep = -2.0;
    ASSERT_TRUE(analyzeArc(arcPath(arc), found));
    EXPECT_NEAR(found.sweep, -2.0, 1e-3);
    arc.sweep = 6.0;
    ASSERT_TRUE(analyzeArc(arcPath(arc), found));
    EXPECT_NEAR(found.sweep, 6.0, 1e-3);

    // Not arcs: a straight line, a closed outline, a wavy curve.
    BLPath line;
    line.move_to(0, 0);
    line.line_to(10, 10);
    EXPECT_FALSE(analyzeArc(line, found));
    std::unique_ptr<SketchObject> oval(SketchObject::makeEllipse(50, 50, 30, 30));
    EXPECT_FALSE(analyzeArc(oval->geometry(), found));
    EXPECT_FALSE(analyzeArc(smoothPath({BLPoint(0, 0), BLPoint(10, 10), BLPoint(20, 0), BLPoint(30, 10)}), found));
    EXPECT_EQ(arcPath(ArcShape()).size(), 0u);
}

namespace {
    // The largest distance from any of `points` to the nearest sample of the curve through `anchors` (the curve sampled finely).
    double deviation(const std::vector<BLPoint>& points, const std::vector<PenAnchor>& anchors) {
        std::vector<BLPoint> curve;
        for (std::size_t i = 0; i + 1 < anchors.size(); ++i) {
            BLPoint p0 = anchors[i].point, p3 = anchors[i + 1].point;
            BLPoint p1 = anchors[i].hasOut ? anchors[i].out : p0, p2 = anchors[i + 1].hasIn ? anchors[i + 1].in : p3;
            for (int k = 0; k <= 200; ++k) {
                double t = k / 200.0, s = 1.0 - t;
                curve.push_back(BLPoint(s * s * s * p0.x + 3 * s * s * t * p1.x + 3 * s * t * t * p2.x + t * t * t * p3.x,
                    s * s * s * p0.y + 3 * s * s * t * p1.y + 3 * s * t * t * p2.y + t * t * t * p3.y));
            }
        }
        double worst = 0.0;
        for (const BLPoint& p : points) {
            double nearest = 1e18;
            for (const BLPoint& c : curve) {
                nearest = std::min(nearest, std::hypot(p.x - c.x, p.y - c.y));
            }
            worst = std::max(worst, nearest);
        }
        return worst;
    }
}

TEST(SketchFitCurve, AStraightStrokeNeedsTwoPoints) {
    std::vector<BLPoint> points;
    for (int i = 0; i <= 60; ++i) {
        points.push_back(BLPoint(i * 2.0, 10.0 + 0.3 * ((i * 7) % 5 - 2)));   // a line with a little jitter
    }
    std::vector<PenAnchor> anchors = fitCurve(points, 2.0);
    EXPECT_EQ(anchors.size(), 2u);
    EXPECT_LE(deviation(points, anchors), 2.0);
}

TEST(SketchFitCurve, ASmoothArcNeedsOneOrTwoSegmentsAndStaysClose) {
    std::vector<BLPoint> points;
    for (int i = 0; i <= 100; ++i) {
        double a = 3.14159265358979 * i / 100.0;   // a half circle of radius 80
        points.push_back(BLPoint(100.0 + 80.0 * std::cos(a), 100.0 + 80.0 * std::sin(a)));
    }
    std::vector<PenAnchor> anchors = fitCurve(points, 2.0);
    EXPECT_LE(anchors.size(), 4u);
    EXPECT_GE(anchors.size(), 2u);
    EXPECT_LE(deviation(points, anchors), 2.5);
    EXPECT_NEAR(anchors.front().point.x, 180.0, 1e-9);   // the ends are the first and last sample
    EXPECT_NEAR(anchors.back().point.x, 20.0, 1e-9);
    EXPECT_TRUE(anchors.front().hasOut && anchors.back().hasIn);
}

TEST(SketchFitCurve, AWavyLineKeepsOnlyAFewPoints) {
    std::vector<BLPoint> points;
    for (int i = 0; i <= 200; ++i) {
        points.push_back(BLPoint(i * 2.0, 100.0 + 40.0 * std::sin(i * 2.0 / 60.0)));   // about 1.3 periods
    }
    std::vector<PenAnchor> anchors = fitCurve(points, 2.0);
    EXPECT_LE(anchors.size(), 8u);
    EXPECT_LE(deviation(points, anchors), 2.5);
}

TEST(SketchFitCurve, ASharpCornerStaysSharp) {
    std::vector<BLPoint> points;
    for (int i = 0; i <= 40; ++i) { points.push_back(BLPoint(i * 3.0, 0.0)); }          // right...
    for (int i = 1; i <= 40; ++i) { points.push_back(BLPoint(120.0, i * 3.0)); }        // ...then down: a 90 degree corner
    std::vector<PenAnchor> anchors = fitCurve(points, 2.0);
    EXPECT_EQ(anchors.size(), 3u);   // start, the corner, end
    EXPECT_NEAR(anchors[1].point.x, 120.0, 4.0);
    EXPECT_NEAR(anchors[1].point.y, 0.0, 4.0);
    EXPECT_LE(deviation(points, anchors), 2.5);
}

TEST(SketchFitCurve, DegenerateInput) {
    EXPECT_TRUE(fitCurve({}, 2.0).empty());
    EXPECT_EQ(fitCurve({BLPoint(1, 1)}, 2.0).size(), 1u);
    EXPECT_EQ(fitCurve({BLPoint(1, 1), BLPoint(1, 1), BLPoint(1, 1)}, 2.0).size(), 1u);   // repeats collapse
    EXPECT_EQ(fitCurve({BLPoint(0, 0), BLPoint(5, 5)}, 2.0).size(), 2u);
}

namespace {
    // The farthest any point of the fitted curve is from the drawn stroke (the stroke sampled densely enough that the nearest sample will do).
    double overshoot(const std::vector<BLPoint>& stroke, const std::vector<PenAnchor>& anchors) {
        double worst = 0.0;
        for (std::size_t i = 0; i + 1 < anchors.size(); ++i) {
            BLPoint p0 = anchors[i].point, p3 = anchors[i + 1].point;
            BLPoint p1 = anchors[i].hasOut ? anchors[i].out : p0, p2 = anchors[i + 1].hasIn ? anchors[i + 1].in : p3;
            for (int k = 0; k <= 100; ++k) {
                double t = k / 100.0, s = 1.0 - t;
                BLPoint c(s * s * s * p0.x + 3 * s * s * t * p1.x + 3 * s * t * t * p2.x + t * t * t * p3.x,
                    s * s * s * p0.y + 3 * s * s * t * p1.y + 3 * s * t * t * p2.y + t * t * t * p3.y);
                double nearest = 1e18;
                for (const BLPoint& p : stroke) {
                    nearest = std::min(nearest, std::hypot(p.x - c.x, p.y - c.y));
                }
                worst = std::max(worst, nearest);
            }
        }
        return worst;
    }
}

TEST(SketchFitCurve, AnAcuteShakyCornerHasNoHook) {
    // Down and to the left, then a sharp turn back toward the right (a turn of over 100 degrees), drawn with a shaky hand.
    std::vector<BLPoint> stroke;
    for (int i = 0; i <= 60; ++i) {
        double t = i / 60.0;
        stroke.push_back(BLPoint(100.0 - 60.0 * t + 0.8 * ((i * 7) % 5 - 2), 0.0 + 120.0 * t + 0.8 * ((i * 3) % 4 - 1.5)));
    }
    for (int i = 1; i <= 60; ++i) {
        double t = i / 60.0;
        stroke.push_back(BLPoint(40.0 + 200.0 * t + 0.8 * ((i * 5) % 5 - 2), 120.0 + 25.0 * t + 0.8 * ((i * 3) % 4 - 1.5)));
    }
    std::vector<PenAnchor> anchors = fitCurve(smoothPolyline(stroke, 2), 2.5);
    EXPECT_LE(overshoot(stroke, anchors), 3.5) << "the fitted curve strays from the stroke (a hook at the corner)";
    EXPECT_LE(deviation(stroke, anchors), 4.0);
    // The corner is one anchor, at the tip of the turn.
    bool atTip = false;
    for (const PenAnchor& a : anchors) {
        atTip = atTip || (std::fabs(a.point.x - 40.0) < 5.0 && std::fabs(a.point.y - 120.0) < 5.0);
    }
    EXPECT_TRUE(atTip);
    EXPECT_LE(anchors.size(), 6u);
}

TEST(SketchFitCurve, HandlesNeverRunLongerThanTheirChord) {
    std::vector<BLPoint> stroke;
    for (int i = 0; i <= 80; ++i) {
        double a = 3.14159265358979 * 1.8 * i / 80.0;   // most of a circle
        stroke.push_back(BLPoint(100.0 + 50.0 * std::cos(a), 100.0 + 50.0 * std::sin(a)));
    }
    std::vector<PenAnchor> anchors = fitCurve(stroke, 1.5);
    for (std::size_t i = 0; i + 1 < anchors.size(); ++i) {
        double chord = std::hypot(anchors[i + 1].point.x - anchors[i].point.x, anchors[i + 1].point.y - anchors[i].point.y);
        EXPECT_LE(std::hypot(anchors[i].out.x - anchors[i].point.x, anchors[i].out.y - anchors[i].point.y), chord * 1.0001);
        EXPECT_LE(std::hypot(anchors[i + 1].in.x - anchors[i + 1].point.x, anchors[i + 1].in.y - anchors[i + 1].point.y), chord * 1.0001);
    }
    EXPECT_LE(overshoot(stroke, anchors), 2.5);
}

// ---- Text objects ----

TEST(SketchText, OutlineSitsOnTheBaselineAndGrowsWithTheWordsAndSize) {
    std::unique_ptr<SketchObject> text(SketchObject::makeText("Hi", "", 24.0, BLPoint(100.0, 50.0)));
    ASSERT_TRUE(text->isText());
    BLBox box = text->geometryBounds();
    EXPECT_GE(box.x0, 99.0);
    EXPECT_LE(box.y1, 50.5) << "H and i stand on the baseline";
    EXPECT_LT(box.y0, 50.0 - 10.0) << "the capitals rise well above it";
    double width = box.x1 - box.x0;
    text->setText("Hi there");
    EXPECT_GT(text->geometryBounds().x1 - text->geometryBounds().x0, width * 2.0);
    text->setText("Hi\nthere");
    EXPECT_GT(text->geometryBounds().y1, 50.0 + 10.0) << "a second line sits below the first";
    text->setFontSize(48.0);
    EXPECT_GT(text->geometryBounds().y1 - text->geometryBounds().y0, 40.0);
}

TEST(SketchText, MovingKeepsLaterEditsWhereTheTextWas) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& text = doc.add(SketchObject::makeText("Hi", "", 24.0, BLPoint(100.0, 50.0)));
    std::size_t id = text.id();
    doc.transformObjects({id}, BLMatrix2D::make_translation(30.0, 20.0), "Move");
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x0, 130.0, 3.0);
    doc.findById(id)->setText("Hi!");
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x0, 130.0, 3.0) << "editing the words does not send the text back";
    EXPECT_LE(doc.findById(id)->geometryBounds().y1, 70.5);
    doc.findById(id)->setText("Hi");
    doc.undoStack().undo();
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x0, 100.0, 3.0);
    doc.findById(id)->setText("Hi!");
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x0, 100.0, 3.0) << "after undoing the move the placement is the old one too";
    EXPECT_LE(doc.findById(id)->geometryBounds().y1, 50.5);
}

TEST(SketchSvg, TextKeepsItsWordsFontAndPlacement) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& plain = doc.add(SketchObject::makeText("Line one\nLine \"two\" & <more>", "", 30.0, BLPoint(40.0, 80.0)));
    plain.setFill(SketchPaint::solid(SketchColor::fromHex("#336699")));
    plain.transform(BLMatrix2D::make_scaling(1.5, 1.5));
    SketchObject& styled = doc.add(SketchObject::makeText("Fancy", "", 20.0, BLPoint(10.0, 200.0)));
    AppearanceItem extra = AppearanceItem::makeStroke(SketchPaint::solid(SketchColor::gray(0.0f)), 2.0);
    std::vector<AppearanceItem> items = styled.appearance();
    items.push_back(extra);
    styled.setAppearance(items);

    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    ASSERT_EQ(copy.objectCount(), 2u);
    for (std::size_t i = 0; i < 2; ++i) {
        const SketchObject& a = doc.object(i);
        SketchObject& b = copy.object(i);
        ASSERT_TRUE(b.isText()) << i;
        EXPECT_EQ(b.text(), a.text());
        EXPECT_DOUBLE_EQ(b.fontSize(), a.fontSize());
        EXPECT_NEAR(b.textMatrix().m00, a.textMatrix().m00, 1e-4);
        EXPECT_NEAR(b.textMatrix().m20, a.textMatrix().m20, 1e-3);
        EXPECT_NEAR(b.geometryBounds().x0, a.geometryBounds().x0, 1e-2);
        EXPECT_NEAR(b.geometryBounds().y1, a.geometryBounds().y1, 1e-2);
        std::string words = b.text();
        b.setText(words + "!");   // the restored placement puts an edit in the same spot
        EXPECT_NEAR(b.geometryBounds().x0, a.geometryBounds().x0, 1e-2);
    }
}

// ---- gzip and .svgz ----

TEST(SketchGzip, RoundTripsAndRejectsDamagedData) {
    std::string text;
    for (int i = 0; i < 2000; ++i) {
        text += "<path d=\"M" + std::to_string(i) + " 0 L10 10\"/>\n";
    }
    std::string packed = gzipCompress(text);
    EXPECT_TRUE(isGzip(packed));
    EXPECT_FALSE(isGzip(text));
    EXPECT_LT(packed.size(), text.size() / 4) << "repetitive text shrinks a lot";
    std::string back;
    ASSERT_TRUE(gzipDecompress(packed, back));
    EXPECT_EQ(back, text);

    std::string empty;
    ASSERT_TRUE(gzipDecompress(gzipCompress(""), empty));
    EXPECT_TRUE(empty.empty());

    std::string cut = packed.substr(0, packed.size() / 2);
    EXPECT_FALSE(gzipDecompress(cut, back)) << "a cut-short stream is refused";
    std::string damaged = packed;
    damaged[damaged.size() / 2] = char(damaged[damaged.size() / 2] ^ 0x55);
    EXPECT_FALSE(gzipDecompress(damaged, back));
    EXPECT_FALSE(gzipDecompress("plain text, not gzip", back));
}

TEST(SketchSvg, SvgzFilesSaveAndLoadAndShrink) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    for (int i = 0; i < 200; ++i) {
        doc.add(SketchObject::makeRect(i, i * 2, 30, 20)).setName("Box " + std::to_string(i));
    }
    doc.add(SketchObject::makeText("Fine & dandy", "", 18.0, BLPoint(5.0, 50.0)));
    std::filesystem::path folder = std::filesystem::temp_directory_path();
    std::string plain = (folder / "sketch_test_a.svg").string();
    std::string packed = (folder / "sketch_test_b.SVGZ").string();
    ASSERT_TRUE(doc.save(plain));
    ASSERT_TRUE(doc.save(packed));
    EXPECT_LT(std::filesystem::file_size(packed), std::filesystem::file_size(plain) / 3);

    auto& fromPacked = *owner.make<SketchDocument>();
    auto& fromPlain = *owner.make<SketchDocument>();
    ASSERT_TRUE(fromPacked.load(packed));
    ASSERT_TRUE(fromPlain.load(plain));
    EXPECT_EQ(fromPacked.objectCount(), 201u);
    EXPECT_EQ(svgFromDocument(fromPacked), svgFromDocument(fromPlain));
    EXPECT_TRUE(fromPacked.object(200).isText());

    // A gzip stream is recognised by its bytes, whatever the file is called.
    std::string renamed = (folder / "sketch_test_c.svg").string();
    std::filesystem::copy_file(packed, renamed, std::filesystem::copy_options::overwrite_existing);
    auto& fromRenamed = *owner.make<SketchDocument>();
    EXPECT_TRUE(fromRenamed.load(renamed));
    std::filesystem::remove(plain);
    std::filesystem::remove(packed);
    std::filesystem::remove(renamed);
}

// ---- how long a big document takes (SKETCH_PERF_SHAPES = shape count, default 5000) ----

TEST(SketchPerf, LargeDocumentSaveAndLoadTimes) {
    std::size_t count = 5000;
    if (const char* text = std::getenv("SKETCH_PERF_SHAPES")) {
        count = std::max<std::size_t>(1, std::strtoull(text, nullptr, 10));
    }
    using Clock = std::chrono::steady_clock;
    auto since = [](Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };

    auto start = Clock::now();
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(20000, 20000);
    for (std::size_t i = 0; i < count; ++i) {
        double x = double(i % 500) * 36.0, y = double(i / 500) * 36.0;
        SketchObject* object = nullptr;
        switch (i % 5) {
            case 0: object = SketchObject::makeRect(x, y, 30, 30); break;
            case 1: object = SketchObject::makeEllipse(x + 15, y + 15, 15, 12); break;
            case 2: object = SketchObject::makePolygon({BLPoint(x, y), BLPoint(x + 30, y + 5), BLPoint(x + 15, y + 30)}); break;
            case 3: {
                BLPath path;
                path.move_to(x, y);
                path.cubic_to(x + 10, y - 10, x + 20, y + 40, x + 30, y + 30);
                object = SketchObject::makePath(path);
                break;
            }
            default: object = SketchObject::makeLine(x, y, x + 30, y + 30); break;
        }
        SketchObject& added = doc.add(object);
        added.setFill(SketchPaint::solid(SketchColor::gray(float(i % 7) / 7.0f)));
    }
    double build = since(start);

    start = Clock::now();
    std::string svg = svgFromDocument(doc);
    double write = since(start);
    start = Clock::now();
    std::string packed = gzipCompress(svg);
    double compress = since(start);
    start = Clock::now();
    std::string inflated;
    ASSERT_TRUE(gzipDecompress(packed, inflated));
    double decompress = since(start);
    start = Clock::now();
    auto& copy = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, copy));
    double parse = since(start);

    // The same document as .skb, raw and gzipped.
    start = Clock::now();
    std::string raw = binaryFromDocument(doc, false);
    double binWrite = since(start);
    start = Clock::now();
    std::string binPacked = binaryFromDocument(doc, true);
    double binPackedWrite = since(start);
    auto& fromRaw = *owner.make<SketchDocument>();
    auto& fromPacked = *owner.make<SketchDocument>();
    start = Clock::now();
    ASSERT_TRUE(documentFromBinary(raw, fromRaw));
    double binRead = since(start);
    start = Clock::now();
    ASSERT_TRUE(documentFromBinary(binPacked, fromPacked));
    double binPackedRead = since(start);
    EXPECT_EQ(fromRaw.objectCount(), count);
    EXPECT_EQ(fromPacked.objectCount(), count);
    std::printf("PERF %zu shapes as .skb: raw %.1f MB write %.0f ms read %.0f ms (%.2f us/shape) | gzipped %.1f MB write %.0f ms read %.0f ms\n",
        count, double(raw.size()) / 1048576.0, binWrite, binRead, binRead * 1000.0 / double(count), double(binPacked.size()) / 1048576.0,
        binPackedWrite, binPackedRead);

    EXPECT_EQ(copy.objectCount(), count);
    EXPECT_EQ(inflated, svg);
    EXPECT_LT(packed.size(), svg.size());
    std::printf("PERF %zu shapes: build %.0f ms | svg %.1f MB write %.0f ms | gzip %.1f MB (%.1fx) %.0f ms, inflate %.0f ms | read+parse %.0f ms (%.2f us/shape)\n",
        count, build, double(svg.size()) / 1048576.0, write, double(packed.size()) / 1048576.0, double(svg.size()) / double(packed.size()),
        compress, decompress, parse, parse * 1000.0 / double(count));
}

// A real, large drawing: examples/peacockspider.svg (skipped when the file is not there).
TEST(SketchPerf, PeacockSpiderExample) {
    std::filesystem::path file = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path() / "examples" / "peacockspider.svg";
    if (!std::filesystem::exists(file)) {
        GTEST_SKIP() << file.string() << " not found";
    }
    using Clock = std::chrono::steady_clock;
    auto since = [](Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
    auto start = Clock::now();
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    bool loaded = doc.load(file.string());
    double load = since(start);
    ASSERT_TRUE(loaded);
    start = Clock::now();
    std::string svg = svgFromDocument(doc);
    double write = since(start);
    std::string packed = gzipCompress(svg);
    std::printf("PEACOCK %.1f MB file: %zu objects, load %.0f ms, rewrite as sketch SVG %.1f MB in %.0f ms (gzip %.1f MB)\n",
        double(std::filesystem::file_size(file)) / 1048576.0, doc.objectCount(), load, double(svg.size()) / 1048576.0, write,
        double(packed.size()) / 1048576.0);
    EXPECT_GT(doc.objectCount(), 100u);
    std::string raw = binaryFromDocument(doc, false), binPacked = binaryFromDocument(doc, true);
    auto& back = *owner.make<SketchDocument>();
    start = Clock::now();
    ASSERT_TRUE(documentFromBinary(binPacked, back));
    std::printf("PEACOCK as .skb: raw %.1f MB, gzipped %.1f MB, read %.0f ms\n", double(raw.size()) / 1048576.0, double(binPacked.size()) / 1048576.0, since(start));
    EXPECT_EQ(back.objectCount(), doc.objectCount());
}

// ---- the binary format (.skb) ----

namespace {
    // "" when equal, else a short description of the first place two long strings differ (a failed EXPECT_EQ would print megabytes).
    std::string firstDifference(const std::string& a, const std::string& b) {
        std::size_t i = 0;
        while (i < a.size() && i < b.size() && a[i] == b[i]) {
            ++i;
        }
        if (i == a.size() && i == b.size()) {
            return std::string();
        }
        auto around = [i](const std::string& s) { return s.substr(i > 60 ? i - 60 : 0, 140); };
        return "differ at byte " + std::to_string(i) + ":\n  first : " + around(a) + "\n  second: " + around(b);
    }

    // A document that uses most of what the format carries.
    void fillRichDocument(SketchDocument& doc) {
        doc.setPageSize(500, 400);
        doc.setPpi(144);
        doc.setPageBackground(SketchColor::rgb(0.9f, 0.95f, 1.0f));
        doc.setColorMode(ColorSpace::CMYK);
        SketchObject& card = doc.add(SketchObject::makeRoundRect(10, 20, 100, 60, 8));
        card.setName("Card & <co>");
        card.setOpacity(0.5);
        card.setBlendMode(BlendMode::Multiply);
        card.setLocked(true);
        SketchGradient gradient = SketchGradient::fromColor(SketchColor::cmyk(0.2f, 0.4f, 0.6f, 0.1f));
        gradient.setAxis(card.geometryBounds(), BLPoint(20, 30), BLPoint(90, 70));
        card.setFill(SketchPaint::linear(gradient));
        StrokeOptions options;
        options.cap = StrokeCap::Round;
        options.dashes = {4.0, 2.0};
        options.widths = {{0.0, 0.5, 0.5}, {1.0, 1.5, 1.0}};
        card.setStroke(SketchPaint::solid(SketchColor::gray(0.2f, 0.8f)));
        card.setStrokeWidth(3.0);
        card.setStrokeOptions(options);
        std::vector<AppearanceItem> items = card.appearance();
        AppearanceItem shadow = AppearanceItem::makeEffect(EffectKind::DropShadow);
        shadow.offsetX = 7.5;
        items.push_back(shadow);
        items.push_back(AppearanceItem::makeFill(SketchPaint::radial(SketchGradient::fromColor(SketchColor::rgb(1, 0, 0)))));
        card.setAppearance(items);
        card.setActiveIndices(0, 1, 2);
        card.transform(BLMatrix2D::make_rotation(0.3));
        card.setFrameAngle(0.3);

        SketchObject& a = doc.add(SketchObject::makeEllipse(200, 100, 40, 30));
        SketchObject& b = doc.add(SketchObject::makeLine(0, 0, 50, 60));
        std::size_t outer = doc.newGroupId(), inner = doc.newGroupId();
        a.setGroups({outer, inner});
        b.setGroups({outer});
        GroupProps props;
        props.opacity = 0.4;
        props.blendMode = BlendMode::Screen;
        doc.setGroupProps(outer, props);
        BLPath curve;
        curve.move_to(5, 5);
        curve.quad_to(20, 40, 50, 5);
        curve.cubic_to(60, 0, 70, 30, 90, 20);
        curve.close();
        doc.add(SketchObject::makePath(curve)).setVisible(false);
        doc.add(SketchObject::makeText("Fine\nand \"dandy\" \xC3\xA9", "", 22.0, BLPoint(40, 300)));
        doc.setGraphicStyles({GraphicStyle{"Mine", {AppearanceItem::makeFill(SketchPaint::solid(SketchColor::gray(0.5f))),
            AppearanceItem::makeStroke(SketchPaint::none(), 2.0)}, 0.7, BlendMode::Overlay}});
    }
}

TEST(SketchBinary, ADocumentRoundTripsWithNothingLost) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    fillRichDocument(doc);
    for (bool compress : {true, false}) {
        std::string file = binaryFromDocument(doc, compress);
        ASSERT_TRUE(isBinaryDocument(file));
        auto& copy = *owner.make<SketchDocument>();
        copy.add(SketchObject::makeRect(0, 0, 1, 1));   // replaced by the load
        ASSERT_TRUE(documentFromBinary(file, copy)) << "compress " << compress;
        ASSERT_EQ(copy.objectCount(), doc.objectCount());
        // The SVG writer reads every part of the model, so equal SVG means equal documents.
        EXPECT_EQ(firstDifference(svgFromDocument(copy), svgFromDocument(doc)), "");
        EXPECT_TRUE(copy.object(4).isText());
        EXPECT_EQ(copy.object(4).text(), doc.object(4).text());
        EXPECT_EQ(copy.object(0).activeEffectIndex(), 2u);
        EXPECT_EQ(copy.object(1).groups().size(), 2u);
        EXPECT_EQ(copy.object(1).groups()[0], copy.object(2).groups()[0]) << "members of a group share it";
        EXPECT_DOUBLE_EQ(copy.groupProps(copy.object(1).groups()[0]).opacity, 0.4);
        EXPECT_EQ(copy.graphicStyles().size(), 1u);
        EXPECT_EQ(copy.colorMode(), ColorSpace::CMYK);
        EXPECT_FALSE(copy.undoStack().canUndo());
        // Geometry comes back to within a 32-bit float step (the outlines are stored as float steps).
        BLBox x = doc.object(0).geometryBounds(), y = copy.object(0).geometryBounds();
        EXPECT_NEAR(x.x0, y.x0, 1e-4);
        EXPECT_NEAR(x.y1, y.y1, 1e-4);
    }
}

TEST(SketchBinary, SharedAppearancesAreWrittenOnce) {
    TestOwner owner;
    auto& one = *owner.make<SketchDocument>();
    auto& many = *owner.make<SketchDocument>();
    one.add(SketchObject::makeRect(0, 0, 10, 10));
    for (int i = 0; i < 1000; ++i) {
        many.add(SketchObject::makeRect(i, 0, 10, 10));
    }
    std::size_t base = binaryFromDocument(one, false).size();
    std::size_t big = binaryFromDocument(many, false).size();
    EXPECT_LT(big, base + 1000 * 150) << "each extra rectangle costs its outline and a few bytes, not another appearance";
}

TEST(SketchBinary, DamagedFilesAreRefusedWithoutHarm) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    fillRichDocument(doc);
    std::string file = binaryFromDocument(doc, false);
    auto& keep = *owner.make<SketchDocument>();
    keep.add(SketchObject::makeRect(1, 2, 3, 4));
    EXPECT_FALSE(documentFromBinary("", keep));
    EXPECT_FALSE(documentFromBinary("SKB1", keep));
    EXPECT_FALSE(documentFromBinary("not a sketch file at all", keep));
    // Every cut-short prefix is refused (and the document stays as it was).
    for (std::size_t length = 0; length < file.size(); length += 7) {
        EXPECT_FALSE(documentFromBinary(file.substr(0, length), keep)) << "prefix of " << length;
    }
    EXPECT_EQ(keep.objectCount(), 1u);
    // Flipped bytes anywhere must never crash; they may load (a changed number) or be refused.
    for (std::size_t at = 8; at < file.size(); at += 3) {
        std::string damaged = file;
        damaged[at] = char(damaged[at] ^ 0xA5);
        TestOwner scratch;
        auto& target = *scratch.make<SketchDocument>();
        documentFromBinary(damaged, target);
    }
    // A newer version than this reader knows is refused.
    std::string future = file;
    future[4] = 9;
    EXPECT_FALSE(documentFromBinary(future, keep));
    // An unknown chunk is skipped.
    std::string extra = file;
    std::string chunk = "ZZZZ";
    std::uint64_t size = 3;
    chunk.append(reinterpret_cast<const char*>(&size), 8);
    chunk += "abc";
    extra.insert(8, chunk);
    auto& skipped = *owner.make<SketchDocument>();
    EXPECT_TRUE(documentFromBinary(extra, skipped));
    EXPECT_EQ(skipped.objectCount(), doc.objectCount());
}

TEST(SketchBinary, FilesSaveAndLoadByExtensionAndByContent) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    fillRichDocument(doc);
    std::filesystem::path folder = std::filesystem::temp_directory_path();
    std::string path = (folder / "sketch_test_d.skb").string();
    ASSERT_TRUE(doc.save(path));
    std::ifstream in(path, std::ios::binary);
    char magic[4] = {};
    in.read(magic, 4);
    EXPECT_EQ(std::string(magic, 4), "SKB1");
    in.close();
    auto& loaded = *owner.make<SketchDocument>();
    ASSERT_TRUE(loaded.load(path));
    EXPECT_EQ(firstDifference(svgFromDocument(loaded), svgFromDocument(doc)), "");
    std::string renamed = (folder / "sketch_test_e.svg").string();
    std::filesystem::copy_file(path, renamed, std::filesystem::copy_options::overwrite_existing);
    auto& fromRenamed = *owner.make<SketchDocument>();
    EXPECT_TRUE(fromRenamed.load(renamed)) << "a binary file is recognised by its bytes";
    std::filesystem::remove(path);
    std::filesystem::remove(renamed);
}

// ---- Inner Shadow, Offset Path, Roughen ----

namespace {
    // The bounds of what an object paints, found by painting it into an image and looking for non-transparent pixels.
    bool paintedBox(const SketchObject& object, int size, BLBox& box) {
        BLImage image(size, size, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.clear_all();
        object.paint(ctx);
        ctx.end();
        BLImageData data;
        image.get_data(&data);
        int x0 = size, y0 = size, x1 = -1, y1 = -1;
        for (int y = 0; y < size; ++y) {
            const uint32_t* row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(data.pixel_data) + std::ptrdiff_t(y) * data.stride);
            for (int x = 0; x < size; ++x) {
                if ((row[x] >> 24) > 8) {
                    x0 = std::min(x0, x);
                    x1 = std::max(x1, x);
                    y0 = std::min(y0, y);
                    y1 = std::max(y1, y);
                }
            }
        }
        box = BLBox(x0, y0, x1 + 1, y1 + 1);
        return x1 >= 0;
    }

    uint32_t pixelAt(const SketchObject& object, int size, int px, int py) {
        BLImage image(size, size, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.clear_all();
        object.paint(ctx);
        ctx.end();
        BLImageData data;
        image.get_data(&data);
        return reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(data.pixel_data) + std::ptrdiff_t(py) * data.stride)[px];
    }

    void addEffect(SketchObject& object, const AppearanceItem& effect) {
        std::vector<AppearanceItem> items = object.appearance();
        items.push_back(effect);
        object.setAppearance(items);
    }
}

TEST(SketchEffects, OffsetPathGrowsAndShrinksTheOutline) {
    std::unique_ptr<SketchObject> grown(SketchObject::makeRect(40, 40, 60, 40));
    grown->setStroke(SketchPaint::none());
    AppearanceItem offset = AppearanceItem::makeEffect(EffectKind::OffsetPath);
    offset.radius = 10.0;
    addEffect(*grown, offset);
    BLBox box;
    ASSERT_TRUE(paintedBox(*grown, 200, box));
    EXPECT_NEAR(box.x0, 30.0, 1.5);
    EXPECT_NEAR(box.x1, 110.0, 1.5);
    EXPECT_NEAR(box.y0, 30.0, 1.5);
    EXPECT_NEAR(box.y1, 90.0, 1.5);
    EXPECT_LE(grown->paintBounds().x0, 40.0 - 10.0) << "the paint bounds cover the grown outline";
    EXPECT_NEAR(grown->geometryBounds().x0, 40.0, 1e-9) << "the outline of the object itself is unchanged";

    std::unique_ptr<SketchObject> shrunk(SketchObject::makeRect(40, 40, 60, 40));
    shrunk->setStroke(SketchPaint::none());
    offset.radius = -10.0;
    addEffect(*shrunk, offset);
    ASSERT_TRUE(paintedBox(*shrunk, 200, box));
    EXPECT_NEAR(box.x0, 50.0, 1.5);
    EXPECT_NEAR(box.x1, 90.0, 1.5);
    EXPECT_NEAR(box.y0, 50.0, 1.5);
    EXPECT_NEAR(box.y1, 70.0, 1.5);

    // Orientation does not matter: the same rectangle drawn the other way round grows the same way.
    std::unique_ptr<SketchObject> reversed(SketchObject::makePolygon({BLPoint(40, 40), BLPoint(40, 80), BLPoint(100, 80), BLPoint(100, 40)}));
    reversed->setStroke(SketchPaint::none());
    offset.radius = 10.0;
    addEffect(*reversed, offset);
    ASSERT_TRUE(paintedBox(*reversed, 200, box));
    EXPECT_NEAR(box.x0, 30.0, 1.5);
    EXPECT_NEAR(box.x1, 110.0, 1.5);
}

TEST(SketchEffects, RoughenIsRepeatableAndStaysNearTheOutline) {
    std::unique_ptr<SketchObject> plain(SketchObject::makeRect(40, 40, 100, 100));
    plain->setStroke(SketchPaint::none());
    std::unique_ptr<SketchObject> rough(plain->clone());
    AppearanceItem effect = AppearanceItem::makeEffect(EffectKind::Roughen);
    effect.radius = 4.0;
    effect.offsetX = 10.0;
    addEffect(*rough, effect);
    BLBox a, b;
    ASSERT_TRUE(paintedBox(*plain, 200, a));
    ASSERT_TRUE(paintedBox(*rough, 200, b));
    EXPECT_NE(a.x0, b.x0) << "the outline moved";
    EXPECT_GE(b.x0, a.x0 - 5.0) << "by no more than the size";
    EXPECT_LE(b.x1, a.x1 + 5.0);
    // The same seed gives the same shape; another seed a different one.
    std::unique_ptr<SketchObject> again(rough->clone());
    EXPECT_EQ(pixelAt(*rough, 200, 90, 38), pixelAt(*again, 200, 90, 38));
    std::vector<AppearanceItem> items = again->appearance();
    items.back().offsetY = 7.0;
    again->setAppearance(items);
    bool differs = false;
    for (int x = 40; x < 140 && !differs; x += 3) {
        differs = pixelAt(*rough, 200, x, 40) != pixelAt(*again, 200, x, 40);
    }
    EXPECT_TRUE(differs);
    // Moving the object moves the wobble with it, unchanged.
    std::unique_ptr<SketchObject> moved(rough->clone());
    moved->transform(BLMatrix2D::make_translation(20, 0));
    EXPECT_EQ(pixelAt(*rough, 200, 90, 38), pixelAt(*moved, 200, 110, 38));
    // Size 0 does nothing.
    std::vector<AppearanceItem> zero = rough->appearance();
    zero.back().radius = 0.0;
    rough->setAppearance(zero);
    BLBox d;
    ASSERT_TRUE(paintedBox(*rough, 200, d));
    EXPECT_EQ(d.x0, a.x0);
}

TEST(SketchEffects, InnerShadowStaysInsideAndDarkensTheEdgesItIsCastFrom) {
    std::unique_ptr<SketchObject> shape(SketchObject::makeRect(50, 50, 100, 100));
    shape->setStroke(SketchPaint::none());
    shape->setFill(SketchPaint::solid(SketchColor::rgb(1, 1, 1)));
    AppearanceItem shadow = AppearanceItem::makeEffect(EffectKind::InnerShadow);
    shadow.offsetX = 12.0;
    shadow.offsetY = 12.0;
    shadow.softness = 4.0;
    shadow.opacity = 1.0;
    shadow.blendMode = BlendMode::Normal;
    addEffect(*shape, shadow);
    BLBox box;
    ASSERT_TRUE(paintedBox(*shape, 200, box));
    EXPECT_NEAR(box.x0, 50.0, 1.5) << "nothing is cast outside the shape";
    EXPECT_NEAR(box.x1, 150.0, 1.5);
    EXPECT_NEAR(shape->paintBounds().x0, 50.0, 1e-9) << "an inner shadow has no reach";
    auto green = [&](int x, int y) { return (pixelAt(*shape, 200, x, y) >> 8) & 255u; };
    EXPECT_LT(green(54, 54), 110u) << "next to the top-left edges, where the offset pushes the shade in, it is dark";
    EXPECT_GT(green(120, 120), 230u) << "far from them the shape stays white";
    EXPECT_GT(green(146, 146), 230u) << "and the edges away from the light stay clear";
}

TEST(SketchEffects, NewEffectsSurviveSvgAndBinaryAndHaveNames) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& object = doc.add(SketchObject::makeRect(0, 0, 50, 50));
    std::vector<AppearanceItem> items = object.appearance();
    items.push_back(AppearanceItem::makeEffect(EffectKind::InnerShadow));
    AppearanceItem offset = AppearanceItem::makeEffect(EffectKind::OffsetPath);
    offset.radius = -3.5;
    items.push_back(offset);
    AppearanceItem rough = AppearanceItem::makeEffect(EffectKind::Roughen);
    rough.radius = 1.25;
    rough.offsetX = 6.0;
    rough.offsetY = 9.0;
    items.push_back(rough);
    object.setAppearance(items);
    EXPECT_STREQ(effectName(EffectKind::InnerShadow), "Inner Shadow");
    EXPECT_STREQ(effectName(EffectKind::OffsetPath), "Offset Path");
    EXPECT_STREQ(effectName(EffectKind::Roughen), "Roughen");
    EXPECT_TRUE(isGeometryEffect(EffectKind::Roughen));
    EXPECT_FALSE(isGeometryEffect(EffectKind::InnerShadow));
    EXPECT_TRUE(isTintedEffect(EffectKind::InnerShadow));

    auto& fromSvg = *owner.make<SketchDocument>();
    auto& fromBinary = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), fromSvg));
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), fromBinary));
    for (SketchDocument* copy : {&fromSvg, &fromBinary}) {
        const std::vector<AppearanceItem>& back = copy->object(0).appearance();
        ASSERT_EQ(back.size(), 5u);
        EXPECT_EQ(back[2].effect, EffectKind::InnerShadow);
        EXPECT_EQ(back[3].effect, EffectKind::OffsetPath);
        EXPECT_DOUBLE_EQ(back[3].radius, -3.5);
        EXPECT_EQ(back[4].effect, EffectKind::Roughen);
        EXPECT_DOUBLE_EQ(back[4].radius, 1.25);
        EXPECT_DOUBLE_EQ(back[4].offsetX, 6.0);
        EXPECT_DOUBLE_EQ(back[4].offsetY, 9.0);
    }
}

// ---- path operations (cutting tools and Pathfinder) ----

namespace {
    Loop box(double x0, double y0, double x1, double y1) { return Loop{BLPoint(x0, y0), BLPoint(x1, y0), BLPoint(x1, y1), BLPoint(x0, y1)}; }
    // The area a set of outlines fills: outer outlines count positive, holes negative (as combineLoops produces them).
    double filled(const Loops& loops) {
        double total = 0.0;
        for (const Loop& loop : loops) { total += signedArea(loop); }
        return total;
    }
}

TEST(SketchPathOps, BooleanOperationsOnOverlappingRectangles) {
    Loops a{box(0, 0, 100, 100)}, b{box(50, 50, 150, 150)};
    EXPECT_NEAR(filled(combineLoops(a, b, BoolOp::Union)), 10000 + 10000 - 2500, 1e-3);
    EXPECT_NEAR(filled(combineLoops(a, b, BoolOp::Intersect)), 2500, 1e-3);
    EXPECT_NEAR(filled(combineLoops(a, b, BoolOp::Subtract)), 7500, 1e-3);
    EXPECT_NEAR(filled(combineLoops(b, a, BoolOp::Subtract)), 7500, 1e-3);
    EXPECT_NEAR(filled(combineLoops(a, b, BoolOp::Exclude)), 15000, 1e-3);
    // One outline for the union, shaped like two squares joined; the subtraction is an L with six corners.
    EXPECT_EQ(combineLoops(a, b, BoolOp::Union).size(), 1u);
    ASSERT_EQ(combineLoops(a, b, BoolOp::Subtract).size(), 1u);
    EXPECT_EQ(combineLoops(a, b, BoolOp::Subtract)[0].size(), 6u);
    EXPECT_EQ(combineLoops(a, b, BoolOp::Exclude).size(), 2u);
}

TEST(SketchPathOps, HolesDisjointAndTouchingShapes) {
    Loops big{box(0, 0, 100, 100)}, inner{box(30, 30, 70, 70)};
    Loops ring = combineLoops(big, inner, BoolOp::Subtract);
    ASSERT_EQ(ring.size(), 2u);
    EXPECT_NEAR(filled(ring), 10000 - 1600, 1e-3);
    std::vector<Loops> regions = splitIntoRegions(ring);
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_EQ(regions[0].size(), 2u) << "the hole belongs to the outline around it";
    EXPECT_TRUE(pointInLoops(BLPoint(10, 10), ring));
    EXPECT_FALSE(pointInLoops(BLPoint(50, 50), ring));

    Loops apart{box(200, 0, 300, 100)};
    EXPECT_EQ(combineLoops(big, apart, BoolOp::Union).size(), 2u);
    EXPECT_TRUE(combineLoops(big, apart, BoolOp::Intersect).empty());
    EXPECT_NEAR(filled(combineLoops(big, apart, BoolOp::Subtract)), 10000, 1e-3);

    // Shapes that share an edge: the seam disappears.
    Loops next{box(100, 0, 200, 100)};
    Loops joined = combineLoops(big, next, BoolOp::Union);
    ASSERT_EQ(joined.size(), 1u);
    EXPECT_NEAR(filled(joined), 20000, 1e-3);
    EXPECT_EQ(joined[0].size(), 4u);
    EXPECT_TRUE(combineLoops(big, next, BoolOp::Intersect).empty());
    // The same shape twice.
    EXPECT_NEAR(filled(combineLoops(big, big, BoolOp::Union)), 10000, 1e-3);
    EXPECT_NEAR(filled(combineLoops(big, big, BoolOp::Intersect)), 10000, 1e-3);
    EXPECT_TRUE(combineLoops(big, big, BoolOp::Subtract).empty());
    EXPECT_TRUE(combineLoops(big, big, BoolOp::Exclude).empty());
    // An outline that touches another only at a corner.
    Loops corner{box(100, 100, 150, 150)};
    EXPECT_NEAR(filled(combineLoops(big, corner, BoolOp::Union)), 12500, 1e-3);
}

TEST(SketchPathOps, CurvesAreFlattenedAndCombined) {
    BLPath circleA, circleB;
    circleA.add_circle(BLCircle(100, 100, 50));
    circleB.add_circle(BLCircle(150, 100, 50));
    Loops a = flattenToLoops(circleA, 0.01), b = flattenToLoops(circleB, 0.01);
    const double pi = 3.14159265358979;
    EXPECT_NEAR(std::fabs(filled(a)), pi * 2500, 6.0);
    double lens = 2 * 2500 * std::acos(0.5) - 25 * std::sqrt(3.0) * 50;   // overlap of two circles of radius 50 whose centers are 50 apart
    EXPECT_NEAR(filled(combineLoops(a, b, BoolOp::Intersect)), lens, 12.0);
    EXPECT_NEAR(filled(combineLoops(a, b, BoolOp::Union)), 2 * pi * 2500 - lens, 20.0);
    BLPath out = loopsToPath(combineLoops(a, b, BoolOp::Union));
    BLBox bounds;
    out.get_bounding_box(&bounds);
    EXPECT_NEAR(bounds.x0, 50.0, 0.1);
    EXPECT_NEAR(bounds.x1, 200.0, 0.1);
}

TEST(SketchPathOps, AnOutlineThatCrossesItselfIsUnderstood) {
    // A stroke polygon from a path that loops back over itself overlaps itself.
    std::vector<BLPoint> scribble{BLPoint(10, 50), BLPoint(90, 50), BLPoint(90, 60), BLPoint(50, 60), BLPoint(50, 30), BLPoint(50, 90)};
    Loops pen = strokeToLoops(scribble, 8.0);
    ASSERT_FALSE(pen.empty());
    Loops sheet{box(0, 0, 100, 100)};
    Loops left = combineLoops(sheet, pen, BoolOp::Subtract);
    EXPECT_FALSE(pointInLoops(BLPoint(50, 50), left)) << "inside the stroke";
    EXPECT_TRUE(pointInLoops(BLPoint(20, 20), left));
    EXPECT_FALSE(pointInLoops(BLPoint(30, 50), left));
    double removed = 10000 - filled(left);
    EXPECT_GT(removed, 80 * 8 * 0.8);
    EXPECT_LT(removed, 80 * 8 + 40 * 8 + 60 * 8 + 120);
    for (const Loop& loop : left) {
        EXPECT_NE(signedArea(loop), 0.0);
    }
}

TEST(SketchPathOps, AKnifeLineDividesAShapeWithoutGapOrLoss) {
    Loops sheet{box(0, 0, 100, 100)};
    std::vector<Loops> pieces = cutAlongLine(sheet, {BLPoint(50, -20), BLPoint(50, 120)});
    ASSERT_EQ(pieces.size(), 2u);
    EXPECT_NEAR(filled(pieces[0]) + filled(pieces[1]), 10000, 1e-3);
    EXPECT_NEAR(filled(pieces[0]), 5000, 1e-3);
    // A slanting, bent cut.
    pieces = cutAlongLine(sheet, {BLPoint(-10, 30), BLPoint(60, 50), BLPoint(110, 20)});
    ASSERT_EQ(pieces.size(), 2u);
    EXPECT_NEAR(filled(pieces[0]) + filled(pieces[1]), 10000, 1e-2);
    // A line that misses the shape divides nothing.
    EXPECT_TRUE(cutAlongLine(sheet, {BLPoint(200, -20), BLPoint(200, 120)}).empty());
    // A shape with a hole cut across it comes out as two pieces, one of them carrying half the hole's edge.
    Loops donut = combineLoops(sheet, Loops{box(40, 40, 60, 60)}, BoolOp::Subtract);
    pieces = cutAlongLine(donut, {BLPoint(50, -20), BLPoint(50, 120)});
    ASSERT_EQ(pieces.size(), 2u);
    EXPECT_NEAR(filled(pieces[0]) + filled(pieces[1]), 10000 - 400, 1e-2);
    // A cut that stops inside still divides the shape along its extension (documented).
    EXPECT_EQ(cutAlongLine(sheet, {BLPoint(50, -20), BLPoint(50, 60)}).size(), 2u);
}

TEST(SketchPathOps, ClippingALineLeavesTheOutsideParts) {
    Loops hole{box(40, 0, 60, 100)};
    bool touched = false;
    std::vector<std::vector<BLPoint>> parts = clipLineOutside({BLPoint(0, 50), BLPoint(100, 50)}, false, hole, touched);
    EXPECT_TRUE(touched);
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_NEAR(parts[0].back().x, 40.0, 1e-9);
    EXPECT_NEAR(parts[1].front().x, 60.0, 1e-9);
    parts = clipLineOutside({BLPoint(0, 200), BLPoint(100, 200)}, false, hole, touched);
    EXPECT_FALSE(touched);
    EXPECT_TRUE(parts.empty());
    // A closed outline cut open once comes back as one open piece (the seam is not a break).
    std::vector<std::vector<BLPoint>> ring = clipLineOutside({BLPoint(0, 0), BLPoint(100, 0), BLPoint(100, 100), BLPoint(0, 100)}, true,
        Loops{box(90, -10, 110, 10)}, touched);
    EXPECT_TRUE(touched);
    ASSERT_EQ(ring.size(), 1u);
    EXPECT_NEAR(ring[0].front().x, 100.0, 1e-9);
    EXPECT_NEAR(ring[0].front().y, 10.0, 1e-9);
    EXPECT_NEAR(ring[0].back().x, 90.0, 1e-9);
    EXPECT_NEAR(ring[0].back().y, 0.0, 1e-9);
}

TEST(SketchPathOps, ScissorsCutAPathKeepingItsCurves) {
    SubPath square;
    square.closed = true;
    for (BLPoint p : {BLPoint(0, 0), BLPoint(100, 0), BLPoint(100, 100), BLPoint(0, 100)}) {
        PenAnchor a;
        a.point = p;
        square.anchors.push_back(a);
    }
    std::size_t segment = 0;
    double t = 0.0, distance = 0.0;
    ASSERT_TRUE(nearestOnSubPath(square, BLPoint(40, 3), segment, t, distance));
    EXPECT_EQ(segment, 0u);
    EXPECT_NEAR(t, 0.4, 1e-9);
    EXPECT_NEAR(distance, 3.0, 1e-9);
    std::vector<SubPath> pieces;
    ASSERT_TRUE(splitSubPath(square, segment, t, pieces));
    ASSERT_EQ(pieces.size(), 1u) << "a closed outline opens into one path";
    EXPECT_FALSE(pieces[0].closed);
    ASSERT_EQ(pieces[0].anchors.size(), 6u);
    EXPECT_NEAR(pieces[0].anchors.front().point.x, 40.0, 1e-9);
    EXPECT_NEAR(pieces[0].anchors.back().point.x, 40.0, 1e-9);
    EXPECT_NEAR(pieces[0].anchors[1].point.x, 100.0, 1e-9);

    // A curve: the two halves still follow the original.
    SubPath arc;
    PenAnchor a0, a1;
    a0.point = BLPoint(0, 0);
    a0.out = BLPoint(0, 60);
    a0.hasOut = true;
    a1.point = BLPoint(100, 0);
    a1.in = BLPoint(100, 60);
    a1.hasIn = true;
    arc.anchors = {a0, a1};
    ASSERT_TRUE(splitSubPath(arc, 0, 0.5, pieces));
    ASSERT_EQ(pieces.size(), 2u);
    BLPoint mid(0.125 * 0 + 0.375 * 0 + 0.375 * 100 + 0.125 * 100, 0.125 * 0 + 0.375 * 60 + 0.375 * 60 + 0.125 * 0);
    EXPECT_NEAR(pieces[0].anchors.back().point.x, mid.x, 1e-9);
    EXPECT_NEAR(pieces[0].anchors.back().point.y, mid.y, 1e-9);
    EXPECT_TRUE(pieces[0].anchors.back().hasIn);
    EXPECT_FALSE(pieces[0].anchors.back().hasOut);
    EXPECT_FALSE(pieces[1].anchors.front().hasIn);
    EXPECT_TRUE(pieces[1].anchors.front().hasOut);
    BLPath whole = subPathsToPath({arc}), first = subPathsToPath({pieces[0]}), second = subPathsToPath({pieces[1]});
    BLBox wb, fb, sb;
    whole.get_bounding_box(&wb);
    first.get_bounding_box(&fb);
    second.get_bounding_box(&sb);
    EXPECT_NEAR(std::min(fb.y0, sb.y0), wb.y0, 1e-6);
    EXPECT_NEAR(std::max(fb.y1, sb.y1), wb.y1, 1e-6);

    // An open path: cutting an end does nothing; a middle anchor splits it in two.
    SubPath line;
    for (BLPoint p : {BLPoint(0, 0), BLPoint(50, 0), BLPoint(100, 0)}) {
        PenAnchor a;
        a.point = p;
        line.anchors.push_back(a);
    }
    EXPECT_FALSE(splitSubPath(line, 0, 0.0, pieces));
    ASSERT_TRUE(splitSubPath(line, 0, 1.0, pieces));
    ASSERT_EQ(pieces.size(), 2u);
    EXPECT_EQ(pieces[0].anchors.size(), 2u);
    EXPECT_EQ(pieces[1].anchors.size(), 2u);
}

// ---- the document's cutting and combining commands ----

namespace {
    // The area the object's outline encloses (non-zero rule), from its flattened outline.
    double areaOf(const SketchObject& object) {
        Loops flat = flattenToLoops(object.geometry(), 0.01);
        Loops cleaned = combineLoops(flat, Loops{}, BoolOp::Union);
        double total = 0.0;
        for (const Loop& loop : cleaned) { total += signedArea(loop); }
        return total;
    }
}

TEST(SketchCutting, PathfinderCombinesTheSelectionIntoOnePath) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& a = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    SketchObject& b = doc.add(SketchObject::makeRect(50, 50, 100, 100));
    a.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    b.setFill(SketchPaint::solid(SketchColor::fromHex("#0000ff")));
    std::size_t idA = a.id(), idB = b.id();
    doc.setSelection({idA, idB});
    ASSERT_TRUE(doc.combineSelection(BoolOp::Union));
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_EQ(doc.object(0).type(), SketchObjectType::Path);
    EXPECT_NEAR(areaOf(doc.object(0)), 17500.0, 1.0);
    EXPECT_EQ(doc.object(0).fill().color().toHex(), "#0000ff") << "Unite wears the look of the top object";
    EXPECT_EQ(doc.selection().size(), 1u);
    doc.undoStack().undo();
    ASSERT_EQ(doc.objectCount(), 2u);
    EXPECT_EQ(doc.object(0).id(), idA);
    EXPECT_EQ(doc.object(1).id(), idB);
    EXPECT_EQ(doc.selection().size(), 2u) << "undo selects the originals again";
    doc.undoStack().redo();
    EXPECT_EQ(doc.objectCount(), 1u);
    doc.undoStack().undo();

    doc.setSelection({idA, idB});
    ASSERT_TRUE(doc.combineSelection(BoolOp::Subtract));
    EXPECT_NEAR(areaOf(doc.object(0)), 7500.0, 1.0);
    EXPECT_EQ(doc.object(0).fill().color().toHex(), "#ff0000") << "Minus Front keeps the look of the lowest object";
    doc.undoStack().undo();
    doc.setSelection({idA, idB});
    ASSERT_TRUE(doc.combineSelection(BoolOp::Intersect));
    EXPECT_NEAR(areaOf(doc.object(0)), 2500.0, 1.0);
    doc.undoStack().undo();
    doc.setSelection({idA, idB});
    ASSERT_TRUE(doc.combineSelection(BoolOp::Exclude));
    EXPECT_NEAR(areaOf(doc.object(0)), 15000.0, 1.0);
    doc.undoStack().undo();

    // Not enough selected, or nothing left: nothing changes.
    doc.setSelection({idA});
    EXPECT_FALSE(doc.combineSelection(BoolOp::Union));
    SketchObject& distant = doc.add(SketchObject::makeRect(500, 500, 10, 10));
    doc.setSelection({idA, distant.id()});
    EXPECT_FALSE(doc.combineSelection(BoolOp::Intersect));
    EXPECT_EQ(doc.objectCount(), 3u);
}

TEST(SketchCutting, ResultsKeepTheirPlaceInTheStack) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 100, 100)).id();
    std::size_t b = doc.add(SketchObject::makeRect(300, 300, 10, 10)).id();
    std::size_t c = doc.add(SketchObject::makeRect(50, 50, 100, 100)).id();
    doc.setSelection({a, c});
    ASSERT_TRUE(doc.combineSelection(BoolOp::Union));
    ASSERT_EQ(doc.objectCount(), 2u);
    EXPECT_EQ(doc.object(0).id(), b);
    EXPECT_NE(doc.object(1).id(), a) << "the united shape is on top, where the top object was";
    doc.undoStack().undo();
    ASSERT_EQ(doc.objectCount(), 3u);
    EXPECT_EQ(doc.object(0).id(), a);
    EXPECT_EQ(doc.object(1).id(), b);
    EXPECT_EQ(doc.object(2).id(), c);
}

TEST(SketchCutting, TheKnifeDividesFilledShapesAndSkipsTheRest) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& card = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    SketchObject& locked = doc.add(SketchObject::makeRect(0, 200, 100, 100));
    locked.setLocked(true);
    SketchObject& aside = doc.add(SketchObject::makeRect(300, 0, 100, 100));
    card.setName("Card");
    (void)aside;
    // The line as drawn crosses only the first shape (the locked one is never touched; the last is out of its way).
    ASSERT_TRUE(doc.knifeCut({BLPoint(50, -10), BLPoint(50, 110)}));
    ASSERT_EQ(doc.objectCount(), 4u);
    double total = 0.0;
    int pieces = 0;
    for (std::size_t i = 0; i < doc.objectCount(); ++i) {
        if (doc.object(i).name() == "Card") {
            total += areaOf(doc.object(i));
            ++pieces;
            EXPECT_EQ(doc.object(i).type(), SketchObjectType::Path);
        }
    }
    EXPECT_EQ(pieces, 2);
    EXPECT_NEAR(total, 10000.0, 1.0) << "the pieces together are the shape, with no gap";
    EXPECT_EQ(doc.selection().size(), 2u) << "the pieces are selected";
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 3u);
    // A line that misses everything changes nothing.
    EXPECT_FALSE(doc.knifeCut({BLPoint(200, -10), BLPoint(200, 110)}));
    // A line across two shapes cuts both - unless some of them are selected, and then only those.
    std::size_t asideId = doc.object(2).id();
    doc.clearSelection();
    ASSERT_TRUE(doc.knifeCut({BLPoint(50, 50), BLPoint(350, 50)}));
    EXPECT_EQ(doc.objectCount(), 5u) << "both shapes were cut (2 pieces each) and the locked one was left alone";
    doc.undoStack().undo();
    doc.setSelection({asideId});
    ASSERT_TRUE(doc.knifeCut({BLPoint(50, 50), BLPoint(350, 50)}));
    EXPECT_EQ(doc.objectCount(), 4u) << "only the selected shape was cut";
    EXPECT_NE(doc.findById(card.id()), nullptr) << "the card is still whole";
}

TEST(SketchCutting, TheEraserRemovesWhatItTouches) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& card = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    card.setName("Card");
    std::size_t line = doc.add(SketchObject::makeLine(0, 200, 100, 200)).id();
    // A stroke across the middle of the card, and of the line: the card falls into two pieces, the line into two lines.
    ASSERT_TRUE(doc.erase({BLPoint(50, -20), BLPoint(50, 220)}, 20.0));
    int cardPieces = 0, lines = 0;
    double total = 0.0;
    for (std::size_t i = 0; i < doc.objectCount(); ++i) {
        if (doc.object(i).name() == "Card") {
            ++cardPieces;
            total += areaOf(doc.object(i));
        } else {
            ++lines;
            EXPECT_NE(doc.object(i).id(), line);
        }
    }
    EXPECT_EQ(cardPieces, 2);
    EXPECT_NEAR(total, 100.0 * 80.0, 3.0) << "a 20 point wide stroke took a 20 wide slice";
    EXPECT_EQ(lines, 2);
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 2u);
    EXPECT_EQ(doc.object(1).id(), line);
    // Rubbing out a whole small shape removes it; a stroke that touches nothing does nothing.
    EXPECT_FALSE(doc.erase({BLPoint(300, 300), BLPoint(320, 300)}, 10.0));
    doc.clearSelection();   // (undo selected the objects it brought back, and a selection limits the eraser to it)
    SketchObject& dot = doc.add(SketchObject::makeRect(500, 500, 6, 6));
    std::size_t dotId = dot.id();
    EXPECT_TRUE(doc.erase({BLPoint(503, 503)}, 30.0));
    EXPECT_EQ(doc.findById(dotId), nullptr);
    doc.undoStack().undo();
    EXPECT_NE(doc.findById(dotId), nullptr);
}

TEST(SketchCutting, TheScissorsOpenAClosedPathAndDivideAnOpenOne) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& square = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    square.setName("Square");
    std::size_t squareId = square.id();
    EXPECT_FALSE(doc.scissorsCut(BLPoint(50, 50), 5.0)) << "the middle of a shape is not on its path";
    ASSERT_TRUE(doc.scissorsCut(BLPoint(40, 3), 5.0));
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_NE(doc.object(0).id(), squareId);
    EXPECT_EQ(doc.object(0).name(), "Square");
    std::vector<SubPath> subs = pathToSubPaths(doc.object(0).geometry());
    ASSERT_EQ(subs.size(), 1u);
    EXPECT_FALSE(subs[0].closed);
    EXPECT_EQ(subs[0].anchors.size(), 6u);
    EXPECT_NEAR(subs[0].anchors.front().point.x, 40.0, 1e-6);
    doc.undoStack().undo();
    EXPECT_EQ(doc.object(0).id(), squareId);

    doc.clearObjects();
    doc.add(SketchObject::makeLine(0, 0, 100, 0));
    ASSERT_TRUE(doc.scissorsCut(BLPoint(30, 2), 5.0));
    ASSERT_EQ(doc.objectCount(), 2u);
    BLBox first = doc.object(0).geometryBounds(), second = doc.object(1).geometryBounds();
    EXPECT_NEAR(first.x0, 0.0, 1e-6);
    EXPECT_NEAR(first.x1, 30.0, 1e-6);
    EXPECT_NEAR(second.x0, 30.0, 1e-6);
    EXPECT_NEAR(second.x1, 100.0, 1e-6);
    EXPECT_FALSE(doc.scissorsCut(BLPoint(0, 0), 5.0)) << "cutting at the end of an open path changes nothing";
    EXPECT_EQ(doc.objectCount(), 2u);
}

// ---- image export and Object > Path ----

TEST(SketchExport, RendersThePageAtTheRequestedScale) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(100, 50);
    doc.setPageBackground(SketchColor::rgb(1.0f, 1.0f, 1.0f));
    SketchObject& square = doc.add(SketchObject::makeRect(10, 10, 20, 20));
    square.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    square.setStroke(SketchPaint::none());
    BLImage image;
    ASSERT_TRUE(renderPageImage(doc, 2.0, image));
    EXPECT_EQ(image.width(), 200);
    EXPECT_EQ(image.height(), 100);
    BLImageData data;
    image.get_data(&data);
    auto pixel = [&](int x, int y) { return reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(data.pixel_data) + std::ptrdiff_t(y) * data.stride)[x]; };
    EXPECT_EQ(pixel(40, 40) & 0xFFFFFFu, 0xFF0000u) << "inside the square (scaled by 2)";
    EXPECT_EQ(pixel(150, 80) & 0xFFFFFFu, 0xFFFFFFu) << "the page color elsewhere";
    // No page color: transparent.
    doc.setPageBackground(std::nullopt);
    ASSERT_TRUE(renderPageImage(doc, 1.0, image));
    image.get_data(&data);
    EXPECT_EQ(reinterpret_cast<const uint32_t*>(data.pixel_data)[0] >> 24, 0u);
    // Silly sizes are refused.
    EXPECT_FALSE(renderPageImage(doc, 0.0, image));
    EXPECT_FALSE(renderPageImage(doc, 1.0e6, image));
}

TEST(SketchExport, WritesPngAndBmpFilesByExtension) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(64, 32);
    doc.setPageBackground(std::nullopt);
    doc.add(SketchObject::makeRect(0, 0, 32, 32));
    std::filesystem::path folder = std::filesystem::temp_directory_path();
    std::string png = (folder / "sketch_export_test.PNG").string(), jpg = (folder / "sketch_export_test.bmp").string();
    ASSERT_TRUE(exportPageImage(doc, png, 1.0));
    ASSERT_TRUE(exportPageImage(doc, jpg, 2.0));
    EXPECT_FALSE(exportPageImage(doc, (folder / "sketch_export_test.jpg").string(), 1.0)) << "no JPEG writer";
    BLImage back;
    ASSERT_EQ(back.read_from_file(png.c_str()), BL_SUCCESS);
    EXPECT_EQ(back.width(), 64);
    EXPECT_EQ(back.height(), 32);
    ASSERT_EQ(back.read_from_file(jpg.c_str()), BL_SUCCESS);
    EXPECT_EQ(back.width(), 128);
    EXPECT_FALSE(exportPageImage(doc, "Z:/no/such/folder/x.png", 1.0));
    EXPECT_NEAR(exportScaleFor(doc), double(doc.ppi()) / 72.0, 1e-9);
    std::filesystem::remove(png);
    std::filesystem::remove(jpg);
}

TEST(SketchPathCommands, ReverseJoinAndSimplify) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& line = doc.add(SketchObject::makeLine(0, 0, 10, 0));
    std::size_t lineId = line.id();
    doc.setSelection({lineId});
    ASSERT_TRUE(doc.reverseSelection());
    std::vector<SubPath> subs = pathToSubPaths(doc.findById(lineId)->geometry());
    ASSERT_EQ(subs.size(), 1u);
    EXPECT_NEAR(subs[0].anchors.front().point.x, 10.0, 1e-9);
    doc.undoStack().undo();
    EXPECT_NEAR(pathToSubPaths(doc.findById(lineId)->geometry())[0].anchors.front().point.x, 0.0, 1e-9);

    // One open path: join closes it.
    BLPath triangle;
    triangle.move_to(0, 0);
    triangle.line_to(100, 0);
    triangle.line_to(50, 80);
    SketchObject& open = doc.add(SketchObject::makePath(triangle));
    doc.setSelection({open.id()});
    ASSERT_TRUE(doc.joinSelection());
    EXPECT_TRUE(pathToSubPaths(doc.findById(open.id())->geometry())[0].closed);
    doc.undoStack().undo();
    EXPECT_FALSE(pathToSubPaths(doc.findById(open.id())->geometry())[0].closed);

    // Two open paths whose ends are near each other are chained (the second one turned round when needed).
    doc.clearObjects();
    std::size_t a = doc.add(SketchObject::makeLine(0, 0, 50, 0)).id();
    std::size_t b = doc.add(SketchObject::makeLine(100, 0, 50, 0)).id();   // runs toward the first
    doc.setSelection({a, b});
    ASSERT_TRUE(doc.joinSelection());
    ASSERT_EQ(doc.objectCount(), 1u);
    subs = pathToSubPaths(doc.object(0).geometry());
    ASSERT_EQ(subs.size(), 1u);
    EXPECT_EQ(subs[0].anchors.size(), 3u) << "meeting ends become one anchor";
    EXPECT_FALSE(subs[0].closed);
    EXPECT_NEAR(subs[0].anchors.back().point.x, 100.0, 1e-9);
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 2u);
    doc.setSelection({});
    EXPECT_FALSE(doc.joinSelection());

    // Simplify: a hundred points along a gentle wave become a few anchors that stay on it.
    doc.clearObjects();
    std::vector<BLPoint> wave;
    for (int i = 0; i <= 100; ++i) { wave.push_back(BLPoint(i * 2.0, 20.0 * std::sin(i * 0.06))); }
    SketchObject& dense = doc.add(SketchObject::makePolyline(wave));
    doc.setSelection({dense.id()});
    ASSERT_TRUE(doc.simplifySelection(0.5));
    std::vector<SubPath> simple = pathToSubPaths(doc.object(0).geometry());
    ASSERT_EQ(simple.size(), 1u);
    EXPECT_LT(simple[0].anchors.size(), 12u);
    EXPECT_GE(simple[0].anchors.size(), 2u);
    BLBox box = doc.object(0).geometryBounds();
    EXPECT_NEAR(box.x1, 200.0, 0.5);
    EXPECT_NEAR(box.y0, -20.0 * std::sin(1.57 / 0.06 * 0.06) * 1.0 + 0.0, 40.0) << "still the same wave, give or take";
    doc.undoStack().undo();
    EXPECT_EQ(pathToSubPaths(doc.object(0).geometry())[0].anchors.size(), 101u);
}

TEST(SketchPathCommands, OutlineStrokeTurnsTheStrokeIntoAShape) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& line = doc.add(SketchObject::makeLine(0, 0, 100, 0));
    line.setStroke(SketchPaint::solid(SketchColor::fromHex("#00aa00")));
    line.setStrokeWidth(10.0);
    doc.setSelection({line.id()});
    ASSERT_TRUE(doc.outlineStroke());
    ASSERT_EQ(doc.objectCount(), 1u) << "a line has no fill: only the outlined stroke remains";
    const SketchObject& ring = doc.object(0);
    EXPECT_EQ(ring.fill().color().toHex(), "#00aa00") << "it wears the stroke's color as a fill";
    EXPECT_TRUE(ring.stroke().isNone());
    BLBox box = ring.geometryBounds();
    EXPECT_NEAR(box.y1 - box.y0, 10.0, 1e-6);
    EXPECT_NEAR(box.x1 - box.x0, 100.0, 1e-6) << "butt caps add nothing";
    doc.undoStack().undo();
    EXPECT_EQ(doc.object(0).type(), SketchObjectType::Line);

    // A filled, stroked rectangle: the fill stays, the stroke becomes a ring above it.
    doc.clearObjects();
    SketchObject& card = doc.add(SketchObject::makeRect(0, 0, 100, 60));
    card.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    card.setStroke(SketchPaint::solid(SketchColor::fromHex("#0000ff")));
    card.setStrokeWidth(4.0);
    doc.setSelection({card.id()});
    ASSERT_TRUE(doc.outlineStroke());
    ASSERT_EQ(doc.objectCount(), 2u);
    EXPECT_EQ(doc.object(0).fill().color().toHex(), "#ff0000");
    EXPECT_TRUE(doc.object(0).stroke().isNone());
    EXPECT_EQ(doc.object(1).fill().color().toHex(), "#0000ff");
    BLBox outer = doc.object(1).geometryBounds();
    EXPECT_NEAR(outer.x1 - outer.x0, 104.0, 0.1) << "the ring reaches half the weight past the outline";
    // Nothing to outline: no stroke.
    doc.setSelection({doc.object(0).id()});
    EXPECT_FALSE(doc.outlineStroke());
}

// ---- numeric transforms and Transform Again ----

TEST(SketchTransform, SetBoxMovesAndResizesTheSelection) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& a = doc.add(SketchObject::makeRect(10, 20, 100, 50));
    doc.setSelection({a.id()});
    ASSERT_TRUE(doc.setSelectionBox(BLBox(30, 40, 230, 140)));   // twice as wide and tall, moved
    BLBox box = doc.object(0).geometryBounds();
    EXPECT_NEAR(box.x0, 30.0, 1e-9);
    EXPECT_NEAR(box.y0, 40.0, 1e-9);
    EXPECT_NEAR(box.x1, 230.0, 1e-9);
    EXPECT_NEAR(box.y1, 140.0, 1e-9);
    EXPECT_EQ(doc.undoStack().undoDescription(), "Resize");
    doc.undoStack().undo();
    EXPECT_NEAR(doc.object(0).geometryBounds().x1, 110.0, 1e-9);
    ASSERT_TRUE(doc.setSelectionBox(BLBox(0, 0, 100, 50)));   // the same size: only a move
    EXPECT_EQ(doc.undoStack().undoDescription(), "Move");
    EXPECT_FALSE(doc.setSelectionBox(BLBox(0, 0, 100, 50))) << "nothing to change";
    EXPECT_FALSE(doc.setSelectionBox(BLBox(0, 0, -5, 50))) << "a negative size is refused";
    // A straight line has no height: it can move and change its length, nothing else.
    doc.clearObjects();
    SketchObject& line = doc.add(SketchObject::makeLine(0, 0, 100, 0));
    doc.setSelection({line.id()});
    ASSERT_TRUE(doc.setSelectionBox(BLBox(10, 5, 60, 5)));
    EXPECT_NEAR(doc.object(0).geometryBounds().x0, 10.0, 1e-9);
    EXPECT_NEAR(doc.object(0).geometryBounds().x1, 60.0, 1e-9);
    EXPECT_NEAR(doc.object(0).geometryBounds().y0, 5.0, 1e-9);
    // Nothing selected: nothing happens.
    doc.clearSelection();
    EXPECT_FALSE(doc.setSelectionBox(BLBox(0, 0, 10, 10)));
}

TEST(SketchTransform, RotateByAnAngleTurnsTheFrameToo) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& a = doc.add(SketchObject::makeRect(0, 0, 100, 20));
    doc.setSelection({a.id()});
    const double pi = 3.14159265358979323846;
    ASSERT_TRUE(doc.rotateSelectionBy(pi / 2.0));
    BLBox box = doc.object(0).geometryBounds();
    EXPECT_NEAR(box.x1 - box.x0, 20.0, 1e-6) << "a quarter turn swaps the sides";
    EXPECT_NEAR(box.y1 - box.y0, 100.0, 1e-6);
    EXPECT_NEAR((box.x0 + box.x1) / 2.0, 50.0, 1e-6) << "about the center";
    EXPECT_NEAR(doc.object(0).frameAngle(), pi / 2.0, 1e-9);
    doc.undoStack().undo();
    EXPECT_NEAR(doc.object(0).frameAngle(), 0.0, 1e-9);
    EXPECT_FALSE(doc.rotateSelectionBy(0.0));
}

TEST(SketchTransform, TransformAgainRepeatsTheLastMoveOnTheSelection) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_FALSE(doc.canTransformAgain());
    SketchObject& a = doc.add(SketchObject::makeRect(0, 0, 10, 10));
    SketchObject& b = doc.add(SketchObject::makeRect(100, 0, 10, 10));
    std::size_t idB = b.id();
    doc.setSelection({a.id()});
    EXPECT_FALSE(doc.transformAgain());
    doc.transformObjects({a.id()}, BLMatrix2D::make_translation(15, 5), "Move");
    EXPECT_TRUE(doc.canTransformAgain());
    ASSERT_TRUE(doc.transformAgain());
    EXPECT_NEAR(doc.object(0).geometryBounds().x0, 30.0, 1e-9) << "moved by (15, 5) once more";
    EXPECT_NEAR(doc.object(0).geometryBounds().y0, 10.0, 1e-9);
    EXPECT_EQ(doc.undoStack().undoDescription(), "Transform Again");
    doc.setSelection({idB});
    ASSERT_TRUE(doc.transformAgain());
    EXPECT_NEAR(doc.findById(idB)->geometryBounds().x0, 115.0, 1e-9) << "and on whatever is selected now";
    doc.undoStack().undo();
    EXPECT_NEAR(doc.findById(idB)->geometryBounds().x0, 100.0, 1e-9);
    // A rotation is repeated about the same point, and the frames turn again.
    doc.setSelection({a.id()});
    const double pi = 3.14159265358979323846;
    doc.rotateSelectionBy(pi / 6.0);
    double first = doc.object(0).frameAngle();
    ASSERT_TRUE(doc.transformAgain());
    EXPECT_NEAR(doc.object(0).frameAngle(), first + pi / 6.0, 1e-9);
}

// ---- scrubbing numbers by dragging their captions ----

TEST(SketchScrub, StepsFollowTheModifierKeys) {
    EXPECT_DOUBLE_EQ(NumberScrubber::stepFor(1.0, 0), 1.0);
    EXPECT_DOUBLE_EQ(NumberScrubber::stepFor(1.0, newui::kmShift), 0.1);
    EXPECT_DOUBLE_EQ(NumberScrubber::stepFor(1.0, newui::kmShift | newui::kmCtrl), 0.01);
    EXPECT_DOUBLE_EQ(NumberScrubber::stepFor(0.5, newui::kmShift), 0.05) << "relative to the field's own unit";
    EXPECT_DOUBLE_EQ(NumberScrubber::stepFor(1.0, newui::kmCtrl), 1.0) << "Ctrl alone changes nothing";
    EXPECT_DOUBLE_EQ(NumberScrubber::roundToStep(12.34, 1.0), 12.0);
    EXPECT_DOUBLE_EQ(NumberScrubber::roundToStep(12.36, 0.1), 12.4);
    EXPECT_DOUBLE_EQ(NumberScrubber::roundToStep(0.1 + 0.2, 0.01), 0.3) << "no binary noise";
    EXPECT_DOUBLE_EQ(NumberScrubber::roundToStep(5.0, 0.0), 5.0) << "no step: unchanged";
}

TEST(SketchScrub, ADragOnALabelReportsValuesThenEnds) {
    TestOwner owner;
    auto& label = *owner.make<newui::Label>();
    std::vector<double> seen;
    bool began = false, ended = false, endedChanged = false;
    NumberScrubber::Callbacks callbacks;
    callbacks.begin = [&](double& value) { value = 10.0; began = true; return true; };
    callbacks.change = [&](double value) { seen.push_back(value); };
    callbacks.end = [&](bool changed) { ended = true; endedChanged = changed; };
    newui::Connections subscriptions;
    NumberScrubber::attach(subscriptions, label, 1.0, 0.0, 100.0, callbacks);
    label.onMouseDown(label, newui::Point(50, 5), std::uint32_t(newui::mbmLeftButton), 0u);
    EXPECT_TRUE(began);
    label.onMouseMove(label, newui::Point(53, 5), std::uint32_t(newui::mbmLeftButton), 0u);   // 3 px: 3 units
    label.onMouseMove(label, newui::Point(53, 40), std::uint32_t(newui::mbmLeftButton), 0u);  // only sideways counts
    label.onMouseMove(label, newui::Point(63, 5), std::uint32_t(newui::mbmLeftButton), std::uint32_t(newui::kmShift));   // 10 px with Shift: +1.0
    label.onMouseMove(label, newui::Point(73, 5), std::uint32_t(newui::mbmLeftButton), std::uint32_t(newui::kmShift | newui::kmCtrl));   // +0.1
    label.onMouseMove(label, newui::Point(-500, 5), std::uint32_t(newui::mbmLeftButton), 0u);   // far left: clamped at the minimum
    label.onMouseUp(label, newui::Point(-500, 5), std::uint32_t(newui::mbmLeftButton), 0u);
    ASSERT_EQ(seen.size(), 4u);
    EXPECT_DOUBLE_EQ(seen[0], 13.0);
    EXPECT_DOUBLE_EQ(seen[1], 14.0);
    EXPECT_DOUBLE_EQ(seen[2], 14.1);
    EXPECT_DOUBLE_EQ(seen[3], 0.0);
    EXPECT_TRUE(ended);
    EXPECT_TRUE(endedChanged);
    // A press with the right button, or a begin that says no, starts nothing.
    seen.clear();
    label.onMouseDown(label, newui::Point(0, 0), std::uint32_t(newui::mbmRightButton), 0u);
    label.onMouseMove(label, newui::Point(20, 0), std::uint32_t(0), 0u);
    EXPECT_TRUE(seen.empty());
}

// ---- ruler guides ----

TEST(SketchGuides, AreUndoableAndSurviveSvgAndBinary) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_TRUE(doc.guides().empty());
    std::size_t a = doc.addGuide(true, 100.0);
    std::size_t b = doc.addGuide(false, 50.5);
    EXPECT_EQ(a, 0u);
    EXPECT_EQ(b, 1u);
    ASSERT_EQ(doc.guides().size(), 2u);
    EXPECT_TRUE(doc.guides()[0].vertical);
    EXPECT_DOUBLE_EQ(doc.guides()[1].position, 50.5);
    EXPECT_TRUE(doc.isModified());

    EXPECT_TRUE(doc.moveGuide(0, 120.0));
    EXPECT_DOUBLE_EQ(doc.guides()[0].position, 120.0);
    EXPECT_FALSE(doc.moveGuide(0, 120.0)) << "no change";
    EXPECT_FALSE(doc.moveGuide(9, 1.0)) << "bad index";
    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(doc.guides()[0].position, 100.0);
    doc.undoStack().redo();

    auto& copy = *owner.make<SketchDocument>();
    auto& packed = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), copy));
    ASSERT_EQ(copy.guides().size(), 2u);
    EXPECT_TRUE(copy.guides()[0].vertical);
    EXPECT_DOUBLE_EQ(copy.guides()[0].position, 120.0);
    EXPECT_FALSE(copy.guides()[1].vertical);
    EXPECT_DOUBLE_EQ(copy.guides()[1].position, 50.5);
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), packed));
    ASSERT_EQ(packed.guides().size(), 2u);
    EXPECT_DOUBLE_EQ(packed.guides()[1].position, 50.5);

    EXPECT_TRUE(doc.removeGuide(0));
    ASSERT_EQ(doc.guides().size(), 1u);
    EXPECT_FALSE(doc.guides()[0].vertical);
    doc.undoStack().undo();
    ASSERT_EQ(doc.guides().size(), 2u);
    EXPECT_TRUE(doc.guides()[0].vertical) << "a deleted guide comes back in its place";
    EXPECT_TRUE(doc.clearGuides());
    EXPECT_TRUE(doc.guides().empty());
    EXPECT_FALSE(doc.clearGuides());
    doc.undoStack().undo();
    EXPECT_EQ(doc.guides().size(), 2u);
    doc.clearObjects();
    EXPECT_TRUE(doc.guides().empty()) << "a new document starts without guides";
    // A document with none writes no attribute, and one read from a file without it has none.
    auto& plain = *owner.make<SketchDocument>();
    EXPECT_EQ(svgFromDocument(plain).find("data-guides"), std::string::npos);
    ASSERT_TRUE(documentFromSvg("<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10' data-guides='v1 h2 x3 v'/>", plain));
    EXPECT_EQ(plain.guides().size(), 2u) << "bad entries are skipped";
}

// ---- layers ----

TEST(SketchLayers, TreeStackingVisibilityAndUndo) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_EQ(doc.layers().size(), 1u);
    std::size_t base = doc.activeLayer();
    std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    std::size_t top = doc.addLayer(0, "Top");
    EXPECT_EQ(doc.activeLayer(), top);
    std::size_t b = doc.add(SketchObject::makeRect(20, 0, 10, 10)).id();
    std::size_t sub = doc.addLayer(base, "Sub");
    std::size_t c = doc.add(SketchObject::makeRect(40, 0, 10, 10)).id();
    EXPECT_EQ(doc.layerDepth(sub), 1u);
    EXPECT_TRUE(doc.layerContains(base, sub));
    // Stacking: base's sublayer, then base's own objects, then the Top layer.
    ASSERT_EQ(doc.objectCount(), 3u);
    EXPECT_EQ(doc.object(0).id(), c);
    EXPECT_EQ(doc.object(1).id(), a);
    EXPECT_EQ(doc.object(2).id(), b);

    // Hiding a layer hides what is in it and its sublayers; own flags stay untouched.
    EXPECT_TRUE(doc.setLayerVisible(base, false));
    EXPECT_FALSE(doc.findById(a)->isVisible());
    EXPECT_FALSE(doc.findById(c)->isVisible());
    EXPECT_TRUE(doc.findById(a)->ownVisible());
    EXPECT_TRUE(doc.findById(b)->isVisible());
    doc.undoStack().undo();
    EXPECT_TRUE(doc.findById(a)->isVisible());
    EXPECT_TRUE(doc.setLayerLocked(top, true));
    EXPECT_TRUE(doc.findById(b)->isLocked());
    EXPECT_FALSE(doc.findById(b)->ownLocked());
    doc.setLayerLocked(top, false);

    // Moving the selection to another layer puts it on top of that layer; undo restores the order.
    doc.setSelection({a});
    EXPECT_TRUE(doc.moveSelectionToLayer(top));
    EXPECT_EQ(doc.findById(a)->layer(), top);
    EXPECT_EQ(doc.object(2).id(), a);
    doc.undoStack().undo();
    EXPECT_EQ(doc.findById(a)->layer(), base);
    EXPECT_EQ(doc.object(1).id(), a);

    // Reparenting, and no moving a layer into itself.
    EXPECT_FALSE(doc.moveLayer(base, sub, 0));
    EXPECT_TRUE(doc.moveLayer(top, base, 0));
    EXPECT_EQ(doc.findLayer(top)->parent, base);
    doc.undoStack().undo();
    EXPECT_EQ(doc.findLayer(top)->parent, 0u);

    // Saved in both formats.
    auto& svg = *owner.make<SketchDocument>();
    auto& bin = *owner.make<SketchDocument>();
    doc.renameLayer(top, "Top & <more>");
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), svg));
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), bin));
    for (SketchDocument* d : {&svg, &bin}) {
        ASSERT_EQ(d->layers().size(), 3u);
        EXPECT_EQ(d->findLayer(top)->name, "Top & <more>");
        EXPECT_EQ(d->findLayer(sub)->parent, base);
        EXPECT_EQ(d->layerObjectCount(base, true), 2u);
        EXPECT_EQ(d->layerObjectCount(top, false), 1u);
    }

    // Deleting a layer removes its sublayers and objects; undo brings them back in place; the last layer stays.
    EXPECT_TRUE(doc.deleteLayer(base));
    EXPECT_EQ(doc.objectCount(), 1u);
    EXPECT_EQ(doc.layers().size(), 1u);
    EXPECT_FALSE(doc.deleteLayer(top));
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 3u);
    EXPECT_EQ(doc.layers().size(), 3u);
    EXPECT_EQ(doc.object(0).id(), c);
    // Arrange stays inside the layer.
    doc.setSelection({a});
    EXPECT_FALSE(doc.arrangeSelection(SketchDocument::ArrangeOp::BringToFront)) << "a is already the topmost of its layer";
}

// ---- Shape Builder ----

TEST(SketchShapeBuilder, CellsAreJoinedOrErasedAndTheRestStaysWhole) {
    auto make = [](SketchDocument& doc) {
        std::size_t a = doc.add(SketchObject::makeRect(0, 0, 100, 100)).id();
        std::size_t b = doc.add(SketchObject::makeRect(50, 0, 100, 100)).id();
        doc.setSelection({a, b});
    };
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    make(doc);
    SketchDocument::ShapeBuilderModel model = doc.shapeBuilderModel();
    ASSERT_EQ(model.objects.size(), 2u);
    ASSERT_EQ(model.cells.size(), 3u) << "A alone, the overlap, B alone";
    std::size_t overlap = model.cells.size();
    for (std::size_t i = 0; i < model.cells.size(); ++i) {
        if (model.cells[i].members.size() == 2) {
            overlap = i;
        }
    }
    ASSERT_LT(overlap, model.cells.size());

    // Joining the overlap on its own makes it a shape; both rectangles lose it.
    ASSERT_TRUE(doc.shapeBuild({overlap}, false));
    EXPECT_EQ(doc.objectCount(), 3u);
    double total = 0.0;
    for (std::size_t i = 0; i < doc.objectCount(); ++i) {
        BLBox box = doc.object(i).geometryBounds();
        total += (box.x1 - box.x0) * (box.y1 - box.y0);
    }
    EXPECT_NEAR(total, 5000.0 * 3, 1e-6) << "A without the overlap, the overlap, B without it: three 50 x 100 pieces";
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 2u);

    // Erasing it leaves the two crescents.
    ASSERT_TRUE(doc.shapeBuild({overlap}, true));
    EXPECT_EQ(doc.objectCount(), 2u);
    EXPECT_NEAR(doc.object(0).geometryBounds().x1, 50.0, 1e-6);
    doc.undoStack().undo();

    // Joining every cell is the union: one shape.
    ASSERT_TRUE(doc.shapeBuild({0, 1, 2}, false));
    EXPECT_EQ(doc.objectCount(), 1u);
    EXPECT_NEAR(doc.object(0).geometryBounds().x1, 150.0, 1e-6);
    EXPECT_FALSE(doc.shapeBuild({}, false));
    EXPECT_FALSE(doc.shapeBuild({9}, false));
}

// ---- swatches and the eyedropper ----

TEST(SketchSwatches, AreUndoableAndSavedAndTheEyedropperCopiesALook) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_EQ(doc.swatches(), defaultSwatches());
    EXPECT_TRUE(doc.addSwatch("#AABBCC"));
    EXPECT_EQ(doc.swatches().back(), "#aabbcc");
    EXPECT_FALSE(doc.addSwatch("#aabbcc")) << "no duplicates";
    EXPECT_FALSE(doc.addSwatch("red")) << "hex only";
    auto& svg = *owner.make<SketchDocument>();
    auto& bin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), svg));
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), bin));
    EXPECT_EQ(svg.swatches(), doc.swatches());
    EXPECT_EQ(bin.swatches(), doc.swatches());
    EXPECT_TRUE(doc.deleteSwatch(0));
    EXPECT_EQ(doc.swatches().front(), "#555555");
    doc.undoStack().undo();
    EXPECT_EQ(doc.swatches().front(), "#000000");
    EXPECT_FALSE(doc.deleteSwatch(99));
    while (doc.swatches().size() < 24) {
        char hex[16];
        std::snprintf(hex, sizeof(hex), "#0000%02x", int(doc.swatches().size()) + 100);
        ASSERT_TRUE(doc.addSwatch(hex));
    }
    EXPECT_FALSE(doc.addSwatch("#fefefe")) << "at most 24";

    SketchObject& source = doc.add(SketchObject::makeRect(0, 0, 50, 50));
    source.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    source.setOpacity(0.5);
    SketchObject& target = doc.add(SketchObject::makeRect(100, 0, 50, 50));
    doc.setSelection({target.id()});
    ASSERT_TRUE(doc.sampleLook(BLPoint(25, 25), 2.0));
    EXPECT_EQ(target.fill().color().toHex(), "#ff0000");
    EXPECT_DOUBLE_EQ(target.opacity(), 0.5);
    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(target.opacity(), 1.0);
    EXPECT_FALSE(doc.sampleLook(BLPoint(500, 500), 2.0));
    // With only the source selected the look becomes the default for new shapes.
    doc.setSelection({source.id()});
    ASSERT_TRUE(doc.sampleLook(BLPoint(25, 25), 2.0));
    EXPECT_EQ(doc.defaultFill().color().toHex(), "#ff0000");
}

// ---- Select Same, Magic Wand, Lasso ----

TEST(SketchSelect, SameWandAndLasso) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    auto rect = [&doc](double x, const char* fill) -> SketchObject& {
        SketchObject& r = doc.add(SketchObject::makeRect(x, 0, 40, 40));
        r.setFill(SketchPaint::solid(SketchColor::fromHex(fill)));
        return r;
    };
    SketchObject& a = rect(0, "#ff0000");
    SketchObject& b = rect(100, "#ff0000");
    SketchObject& c = rect(200, "#00ff00");
    SketchObject& d = rect(300, "#fe0202");   // nearly red
    c.setOpacity(0.5);
    EXPECT_FALSE(doc.selectSame(SketchDocument::SameKind::FillColor)) << "nothing selected";
    doc.setSelection({a.id()});
    ASSERT_TRUE(doc.selectSame(SketchDocument::SameKind::FillColor));
    EXPECT_EQ(doc.selection().size(), 2u);
    EXPECT_TRUE(doc.isSelected(b.id()));
    doc.setSelection({c.id()});
    doc.selectSame(SketchDocument::SameKind::Opacity);
    EXPECT_EQ(doc.selection().size(), 1u);

    ASSERT_TRUE(doc.selectSimilar(a.id(), false, 0.08));
    EXPECT_EQ(doc.selection().size(), 3u) << "the wand tolerates a little difference (a, b and d)";
    EXPECT_FALSE(doc.isSelected(c.id()));
    ASSERT_TRUE(doc.selectSimilar(c.id(), true, 0.0));
    EXPECT_EQ(doc.selection().size(), 4u) << "adding keeps the selection";
    doc.setSelection({});
    doc.selectSimilar(a.id(), false, 0.0);
    EXPECT_FALSE(doc.isSelected(d.id())) << "with no tolerance only the exact color";

    // The lasso takes what it touches.
    doc.selectInPolygon({BLPoint(-10, -10), BLPoint(150, -10), BLPoint(150, 60), BLPoint(-10, 60)}, false);
    EXPECT_EQ(doc.selection().size(), 2u);
    doc.selectInPolygon({BLPoint(195, 20), BLPoint(205, 20), BLPoint(205, 25)}, true);
    EXPECT_EQ(doc.selection().size(), 3u) << "a loop wholly inside a shape touches it";
    doc.selectInPolygon({BLPoint(500, 500), BLPoint(510, 500), BLPoint(510, 510)}, false);
    EXPECT_TRUE(doc.selection().empty());
}

// ---- text style ----

TEST(SketchText, StyleChangesTheOutlineAndSurvivesUndoAndFiles) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& text = doc.add(SketchObject::makeText("Hello\nWorld wide", "", 24.0, BLPoint(10, 40)));
    doc.setSelection({text.id()});
    BLBox plain = text.geometryBounds();
    ASSERT_GT(plain.x1, plain.x0);
    EXPECT_TRUE(text.textStyle().isDefault());

    // Tracking widens it; undo brings the old outline back.
    ASSERT_TRUE(doc.changeSelectionText([](SketchObject& o) { TextStyle s = o.textStyle(); s.tracking = 5.0; o.setTextStyle(s); }, "Tracking"));
    EXPECT_GT(text.geometryBounds().x1 - text.geometryBounds().x0, plain.x1 - plain.x0 + 10.0);
    doc.undoStack().undo();
    EXPECT_NEAR(text.geometryBounds().x1, plain.x1, 1e-6);
    doc.undoStack().redo();

    // Leading spreads the lines; alignment moves the shorter line.
    TextStyle style;
    style.leading = 2.0;
    ASSERT_TRUE(doc.changeSelectionText([&style](SketchObject& o) { o.setTextStyle(style); }, "Leading"));
    EXPECT_GT(text.geometryBounds().y1 - text.geometryBounds().y0, (plain.y1 - plain.y0) * 1.3);
    EXPECT_NEAR(textLineHeight("", 24.0, style), textLineHeight("", 24.0, TextStyle()) * 2.0, 1e-9);
    TextStyle right;
    right.align = TextStyle::Right;
    EXPECT_GT(textLineOffset("Hi\nA much longer line", 0, "", 24.0, right), 10.0);
    EXPECT_NEAR(textLineOffset("Hi\nA much longer line", 1, "", 24.0, right), 0.0, 1e-9);
    EXPECT_NEAR(textLineOffset("Hi\nA much longer line", 0, "", 24.0, TextStyle()), 0.0, 1e-9);
    EXPECT_FALSE(doc.changeSelectionText([&style](SketchObject& o) { o.setTextStyle(style); }, "Again")) << "no change, no step";

    // Both file formats keep the style.
    style.bold = true;
    style.italic = true;
    style.align = TextStyle::Center;
    style.tracking = 1.5;
    doc.changeSelectionText([&style](SketchObject& o) { o.setTextStyle(style); }, "All");
    auto& svg = *owner.make<SketchDocument>();
    auto& bin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), svg));
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), bin));
    for (SketchDocument* d : {&svg, &bin}) {
        ASSERT_EQ(d->objectCount(), 1u);
        EXPECT_TRUE(d->object(0).textStyle() == style);
    }
    // Not text: nothing to change.
    auto& other = *owner.make<SketchDocument>();
    other.setSelection({other.add(SketchObject::makeRect(0, 0, 10, 10)).id()});
    EXPECT_FALSE(other.changeSelectionText([](SketchObject& o) { o.setFontSize(10.0); }, "x"));
}

// ---- Image Trace ----

TEST(SketchTrace, ABlockPictureBecomesStackedShapes) {
    // 20 x 20: white background, a red 8 x 8 square with a white 2 x 2 hole... and a transparent corner.
    const int w = 20, h = 20;
    std::vector<std::uint32_t> pixels(std::size_t(w * h), 0xFFFFFFFFu);
    for (int y = 4; y < 12; ++y) {
        for (int x = 4; x < 12; ++x) {
            pixels[std::size_t(y * w + x)] = 0xFFFF0000u;
        }
    }
    for (int y = 7; y < 9; ++y) {
        for (int x = 7; x < 9; ++x) {
            pixels[std::size_t(y * w + x)] = 0xFFFFFFFFu;
        }
    }
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            pixels[std::size_t(y * w + x)] = 0x00000000u;   // transparent
        }
    }
    TraceOptions options;
    options.colors = 2;
    options.minArea = 1.0;
    TraceResult trace = traceRgba(pixels, w, h, options);
    EXPECT_EQ(trace.width, w);
    ASSERT_EQ(trace.shapes.size(), 2u) << "the white background below, the red above";
    EXPECT_EQ(trace.shapes[0].rgb, 0xFFFFFFu) << "the largest color is the bottom layer";
    EXPECT_EQ(trace.shapes[1].rgb, 0xFF0000u);
    BLBox red;
    trace.shapes[1].path.get_bounding_box(&red);
    EXPECT_NEAR(red.x0, 4.0, 1.5);
    EXPECT_NEAR(red.x1, 12.0, 1.5);
    BLBox base;
    trace.shapes[0].path.get_bounding_box(&base);
    EXPECT_GT(base.x1 - base.x0, 15.0);
    // The red layer covers its own pixels only, and the hole in it is empty (the white shows through from below).
    BLPath hole = trace.shapes[1].path;
    EXPECT_TRUE(hole.hit_test(BLPoint(5.5, 5.5), BL_FILL_RULE_NON_ZERO) == BL_HIT_TEST_IN);
    EXPECT_FALSE(hole.hit_test(BLPoint(8.0, 8.0), BL_FILL_RULE_NON_ZERO) == BL_HIT_TEST_IN);

    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(200, 100);
    std::vector<std::size_t> ids = doc.addTrace(trace);
    ASSERT_EQ(ids.size(), 2u);
    EXPECT_EQ(doc.objectCount(), 2u);
    EXPECT_FALSE(doc.object(0).groups().empty()) << "the layers are one group";
    BLBox all;
    doc.selectionBounds(all);
    EXPECT_GE(all.x0, 0.0);
    EXPECT_LE(all.x1, 200.0);
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 0u);
    EXPECT_TRUE(doc.addTrace(TraceResult()).empty());
    EXPECT_TRUE(traceRgba({}, 0, 0).shapes.empty());
}


TEST(SketchTrace, ARenderedPictureCanBeLoadedAndTraced) {
    TestOwner owner;
    auto& source = *owner.make<SketchDocument>();
    source.setPageSize(120, 120);
    SketchObject& disc = source.add(SketchObject::makeEllipse(60, 60, 40, 40));
    disc.setFill(SketchPaint::solid(SketchColor::fromHex("#d02020")));
    disc.setStroke(SketchPaint::none());
    SketchObject& dot = source.add(SketchObject::makeEllipse(60, 60, 10, 10));
    dot.setFill(SketchPaint::solid(SketchColor::fromHex("#2020d0")));
    dot.setStroke(SketchPaint::none());
    std::string path = (std::filesystem::temp_directory_path() / "sketch_trace_test.png").string();
    ASSERT_TRUE(exportPageImage(source, path, 2.0));
    std::vector<std::uint32_t> pixels;
    int w = 0, h = 0;
    ASSERT_TRUE(loadImagePixels(path, pixels, w, h));
    EXPECT_EQ(w, 240);
    EXPECT_EQ(h, 240);
    TraceOptions options;
    options.colors = 3;
    TraceResult trace = traceRgba(pixels, w, h, options);
    EXPECT_EQ(trace.shapes.size(), 3u) << "white page, red disc, blue dot";
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_FALSE(doc.addTrace(trace).empty());
    std::filesystem::remove(path);
    EXPECT_FALSE(loadImagePixels((std::filesystem::temp_directory_path() / "no_such_picture.png").string(), pixels, w, h));
}


// ---- clipping masks ----

namespace {
    // A 100 x 100 page: a big red square, then a small circle on top as the would-be mask.
    std::pair<std::size_t, std::size_t> clipFixture(SketchDocument& doc) {
        doc.setPageSize(100, 100);
        SketchObject& square = doc.add(SketchObject::makeRect(0, 0, 100, 100));
        square.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
        square.setStroke(SketchPaint::none());
        std::size_t a = square.id();
        SketchObject& circle = doc.add(SketchObject::makeEllipse(50, 50, 20, 20));
        circle.setFill(SketchPaint::solid(SketchColor::fromHex("#00ff00")));
        circle.setStroke(SketchPaint::none());
        return {a, circle.id()};
    }

    bool isRed(std::uint32_t argb) { return ((argb >> 16) & 255u) > 200u && ((argb >> 8) & 255u) < 60u && (argb & 255u) < 60u; }
}

TEST(SketchClip, MakeCutsTheGroupToTheTopmostObjectAndUndoes) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    auto [square, circle] = clipFixture(doc);
    doc.setSelection({square, circle});
    EXPECT_TRUE(doc.canMakeClippingMask());
    ASSERT_TRUE(doc.makeClippingMask());
    std::size_t group = doc.findById(square)->groups().front();
    EXPECT_TRUE(doc.groupProps(group).clip);
    EXPECT_EQ(doc.clipMaskOf(group), doc.findById(circle));
    EXPECT_TRUE(doc.canReleaseClippingMask());
    EXPECT_FALSE(doc.canMakeClippingMask());

    std::string path = (std::filesystem::temp_directory_path() / "sketch_clip_test.png").string();
    std::vector<std::uint32_t> pixels;
    int w = 0, h = 0;
    ASSERT_TRUE(exportPageImage(doc, path, 1.0));
    ASSERT_TRUE(loadImagePixels(path, pixels, w, h));
    // The mask itself is not drawn (so no green), the square shows only inside the circle.
    EXPECT_TRUE(isRed(pixels[50 * w + 50])) << "inside the mask the square shows";
    EXPECT_FALSE(isRed(pixels[5 * w + 5])) << "outside the mask nothing shows";
    EXPECT_FALSE(isRed(pixels[50 * w + 90]));

    EXPECT_EQ(doc.hitTest(BLPoint(5, 5), 0.0), nullptr) << "clipped away parts cannot be picked";
    EXPECT_NE(doc.hitTest(BLPoint(50, 50), 0.0), nullptr);

    doc.undoStack().undo();
    EXPECT_TRUE(doc.findById(square)->groups().empty());
    ASSERT_TRUE(exportPageImage(doc, path, 1.0));
    ASSERT_TRUE(loadImagePixels(path, pixels, w, h));
    EXPECT_TRUE(isRed(pixels[5 * w + 5])) << "undone: the square shows fully";
    doc.undoStack().redo();
    EXPECT_TRUE(doc.groupProps(doc.findById(square)->groups().front()).clip);
    std::filesystem::remove(path);
}

TEST(SketchClip, ReleaseKeepsTheGroupAndUndoes) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    auto [square, circle] = clipFixture(doc);
    doc.setSelection({square, circle});
    ASSERT_TRUE(doc.makeClippingMask());
    doc.setSelection({square, circle});
    ASSERT_TRUE(doc.releaseClippingMask());
    std::size_t group = doc.findById(square)->groups().front();
    EXPECT_FALSE(doc.groupProps(group).clip);
    EXPECT_EQ(doc.clipMaskOf(group), nullptr);
    EXPECT_NE(doc.hitTest(BLPoint(5, 5), 0.0), nullptr);
    doc.undoStack().undo();
    EXPECT_TRUE(doc.groupProps(group).clip);
    // An existing plain group can be turned into a mask too.
    doc.undoStack().undo();
    doc.undoStack().undo();
    doc.setSelection({square, circle});
    ASSERT_TRUE(doc.groupSelection());
    doc.setSelection({square, circle});
    ASSERT_TRUE(doc.makeClippingMask());
    EXPECT_TRUE(doc.groupProps(doc.findById(square)->groups().front()).clip);
}

TEST(SketchClip, SurvivesSvgAndBinaryRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    auto [square, circle] = clipFixture(doc);
    doc.setSelection({square, circle});
    ASSERT_TRUE(doc.makeClippingMask());

    auto& fromSvg = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), fromSvg));
    ASSERT_EQ(fromSvg.objectCount(), 2u);
    std::size_t g1 = fromSvg.object(0).groups().front();
    EXPECT_TRUE(fromSvg.groupProps(g1).clip);

    auto& fromBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), fromBin));
    ASSERT_EQ(fromBin.objectCount(), 2u);
    std::size_t g2 = fromBin.object(0).groups().front();
    EXPECT_TRUE(fromBin.groupProps(g2).clip);
    EXPECT_NE(fromBin.clipMaskOf(g2), nullptr);
}

TEST(SketchClip, SelectionBoxIsTheVisiblePart) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    auto [square, circle] = clipFixture(doc);
    doc.setSelection({square, circle});
    ASSERT_TRUE(doc.makeClippingMask());
    doc.setSelection({square});
    BLBox box;
    ASSERT_TRUE(doc.selectionBounds(box));
    EXPECT_NEAR(box.x0, 30.0, 1e-6);
    EXPECT_NEAR(box.x1, 70.0, 1e-6);
    EXPECT_NEAR(box.y0, 30.0, 1e-6);
    EXPECT_NEAR(box.y1, 70.0, 1e-6);
}

TEST(SketchClip, AnOpenPathMasksByItsClosedShapeButALineCannot) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(100, 100);
    SketchObject& square = doc.add(SketchObject::makeRect(0, 0, 100, 100));
    square.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    square.setStroke(SketchPaint::none());
    std::size_t a = square.id();
    BLPath triangle;
    triangle.move_to(10, 10);
    triangle.line_to(90, 10);
    triangle.line_to(50, 90);
    std::size_t t = doc.add(SketchObject::makePath(triangle)).id();   // open: no close
    doc.setSelection({a, t});
    ASSERT_TRUE(doc.makeClippingMask());
    EXPECT_NE(doc.hitTest(BLPoint(50, 30), 0.0), nullptr) << "inside the implied triangle";
    EXPECT_EQ(doc.hitTest(BLPoint(10, 80), 0.0), nullptr) << "outside it";

    auto& other = *owner.make<SketchDocument>();
    other.setPageSize(100, 100);
    std::size_t b = other.add(SketchObject::makeRect(0, 0, 100, 100)).id();
    BLPath line;
    line.move_to(10, 50);
    line.line_to(90, 50);
    std::size_t l = other.add(SketchObject::makePath(line)).id();
    other.setSelection({b, l});
    EXPECT_FALSE(other.canMakeClippingMask()) << "a straight line encloses nothing";
    EXPECT_FALSE(other.makeClippingMask());
}

// ---- artboards ----

TEST(SketchArtboards, AdditionDeletionAndUndo) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_EQ(doc.artboards().size(), 1u);
    EXPECT_EQ(doc.artboards()[0].name, "Artboard 1");
    EXPECT_FALSE(doc.deleteArtboard(0)) << "the last artboard stays";
    std::size_t second = doc.addArtboardBesideLast();
    EXPECT_EQ(second, 1u);
    EXPECT_EQ(doc.activeArtboard(), 1u);
    EXPECT_EQ(doc.artboards()[1].name, "Artboard 2");
    EXPECT_NEAR(doc.artboards()[1].x, 612.0 + 40.0, 1e-9) << "beside the others, with a gap";
    EXPECT_EQ(doc.artboardAt(BLPoint(700, 100)), 1);
    EXPECT_EQ(doc.artboardAt(BLPoint(5, 5)), 0);
    EXPECT_EQ(doc.artboardAt(BLPoint(630, 100)), -1);
    BLBox all = doc.artboardsBounds();
    EXPECT_NEAR(all.x1, 612.0 + 40.0 + 612.0, 1e-9);

    Artboard moved = doc.artboards()[1];
    moved.x = 800;
    moved.width = 100;
    moved.name = "Cover";
    EXPECT_TRUE(doc.setArtboard(1, moved));
    EXPECT_FALSE(doc.setArtboard(1, moved)) << "no change, no step";
    EXPECT_EQ(doc.artboards()[1].name, "Cover");
    EXPECT_FLOAT_EQ(doc.pageWidth(), 100.0f) << "the active artboard is the page";
    doc.undoStack().undo();
    EXPECT_EQ(doc.artboards()[1].name, "Artboard 2");
    doc.undoStack().undo();
    EXPECT_EQ(doc.artboards().size(), 1u);
    doc.undoStack().redo();
    ASSERT_EQ(doc.artboards().size(), 2u);
    EXPECT_TRUE(doc.deleteArtboard(0));
    EXPECT_EQ(doc.artboards().size(), 1u);
    EXPECT_EQ(doc.activeArtboard(), 0u);
    doc.undoStack().undo();
    EXPECT_EQ(doc.artboards().size(), 2u);
}

TEST(SketchArtboards, AlignAndExportFollowTheActiveArtboard) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(100, 100);
    doc.addArtboard(Artboard{"Right", 300, 50, 200, 100});
    SketchObject& box = doc.add(SketchObject::makeRect(0, 0, 20, 20));
    box.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    box.setStroke(SketchPaint::none());
    std::size_t id = box.id();
    doc.setSelection({id});
    ASSERT_TRUE(doc.alignSelection(SketchDocument::AlignMode::Center));
    BLBox b = doc.findById(id)->geometryBounds();
    EXPECT_NEAR((b.x0 + b.x1) * 0.5, 400.0, 1e-6) << "centred on the active artboard";

    BLImage image;
    ASSERT_TRUE(renderArtboardImage(doc, 1, 1.0, image));
    EXPECT_EQ(image.width(), 200);
    EXPECT_EQ(image.height(), 100);
    BLImageData data;
    image.get_data(&data);
    auto at = [&data](int x, int y) { return reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + std::ptrdiff_t(y) * data.stride)[x]; };
    EXPECT_NE(at(100, 50) & 0x00FF0000u, 0u) << "the square, in the artboard's own pixels";
    BLImage first;
    ASSERT_TRUE(renderArtboardImage(doc, 0, 1.0, first));
    EXPECT_EQ(first.width(), 100);
    EXPECT_FALSE(renderArtboardImage(doc, 2, 1.0, first));
    EXPECT_EQ(artboardFilePath("C:/out/poster.png", "Artboard 2", 2), "C:/out/poster_2_Artboard-2.png");
    EXPECT_EQ(artboardFilePath("poster", "", 1), "poster_1");
}

TEST(SketchArtboards, SurviveSvgAndBinaryRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.addArtboard(Artboard{"Back Cover", 700, 20, 300, 400});
    SketchObject& dot = doc.add(SketchObject::makeRect(710, 30, 10, 10));
    dot.setFill(SketchPaint::solid(SketchColor::fromHex("#0000ff")));
    doc.setActiveArtboard(0);

    auto& fromSvg = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), fromSvg));
    ASSERT_EQ(fromSvg.artboards().size(), 2u);
    EXPECT_EQ(fromSvg.artboards()[1].name, "Back Cover");
    EXPECT_NEAR(fromSvg.artboards()[1].x, 700.0, 1e-6);
    EXPECT_NEAR(fromSvg.artboards()[1].height, 400.0, 1e-6);
    EXPECT_EQ(fromSvg.activeArtboard(), 0u);
    ASSERT_EQ(fromSvg.objectCount(), 1u);
    EXPECT_NEAR(fromSvg.object(0).geometryBounds().x0, 710.0, 1e-6) << "objects keep their canvas position";

    auto& fromBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), fromBin));
    ASSERT_EQ(fromBin.artboards().size(), 2u);
    EXPECT_EQ(fromBin.artboards()[1].name, "Back Cover");
    EXPECT_NEAR(fromBin.artboards()[1].width, 300.0, 1e-9);

    // A plain old file with no artboard list reads as one artboard of its page size.
    auto& plain = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200pt\" height=\"100pt\" viewBox=\"0 0 200 100\"></svg>", plain));
    ASSERT_EQ(plain.artboards().size(), 1u);
    EXPECT_NEAR(plain.artboards()[0].width, 200.0, 1e-6);
    EXPECT_NEAR(plain.artboards()[0].height, 100.0, 1e-6);
}

TEST(SketchArtboards, ATraceLandsOnTheActiveArtboard) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(100, 100);
    doc.addArtboard(Artboard{"Far", 1000, 500, 100, 100});
    TraceResult trace;
    trace.width = 10;
    trace.height = 10;
    TracedShape shape;
    shape.rgb = 0x336699;
    shape.path.add_rect(0, 0, 10, 10);
    trace.shapes.push_back(shape);
    ASSERT_FALSE(doc.addTrace(trace).empty());
    BLBox b = doc.object(0).geometryBounds();
    EXPECT_GE(b.x0, 1000.0);
    EXPECT_LE(b.x1, 1100.0);
    EXPECT_GE(b.y0, 500.0);
    EXPECT_LE(b.y1, 600.0);
}

// ---- symbols ----

namespace {
    std::uint32_t pixelAt(const SketchDocument& doc, int x, int y) {
        BLImage image;
        if (!renderPageImage(doc, 1.0, image)) {
            return 0;
        }
        BLImageData data;
        image.get_data(&data);
        return reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + std::ptrdiff_t(y) * data.stride)[x];
    }

    // A 100 x 100 page with one red 20 x 20 square at (10, 10), selected.
    std::size_t symbolFixture(SketchDocument& doc) {
        doc.setPageSize(100, 100);
        SketchObject& square = doc.add(SketchObject::makeRect(10, 10, 20, 20));
        square.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
        square.setStroke(SketchPaint::none());
        doc.setSelection({square.id()});
        return square.id();
    }
}

TEST(SketchSymbols, MakeReplacesTheSelectionWithAnInstanceAndUndoes) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    symbolFixture(doc);
    std::size_t id = doc.makeSymbol("Square");
    ASSERT_NE(id, 0u);
    ASSERT_EQ(doc.symbols().size(), 1u);
    EXPECT_EQ(doc.symbols()[0]->name, "Square");
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_TRUE(doc.object(0).isSymbol());
    EXPECT_EQ(doc.symbolUseCount(id), 1u);
    EXPECT_TRUE(isRed(pixelAt(doc, 20, 20))) << "the instance draws the artwork where it was";
    EXPECT_FALSE(isRed(pixelAt(doc, 60, 60)));
    EXPECT_NE(doc.hitTest(BLPoint(20, 20), 0.0), nullptr);
    doc.undoStack().undo();
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_FALSE(doc.object(0).isSymbol());
    doc.undoStack().redo();
    EXPECT_TRUE(doc.object(0).isSymbol());
    EXPECT_EQ(doc.symbolUseCount(id), 1u);
}

TEST(SketchSymbols, InstancesFollowTransformsAndRedefinition) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    symbolFixture(doc);
    std::size_t id = doc.makeSymbol("");
    EXPECT_EQ(doc.symbols()[0]->name, "Symbol 1");
    std::size_t second = doc.placeSymbol(id, BLPoint(70, 70));
    ASSERT_NE(second, 0u);
    EXPECT_EQ(doc.symbolUseCount(id), 2u);
    EXPECT_TRUE(isRed(pixelAt(doc, 70, 70))) << "centred where it was placed";

    // Transforms act on the instance like on any object (here a scale about its centre to 2 x).
    SketchObject* instance = doc.findById(second);
    BLBox before = instance->geometryBounds();
    BLMatrix2D scale = BLMatrix2D::make_translation(-70, -70);
    scale.post_scale(2.0, 2.0);
    scale.post_translate(70, 70);
    doc.transformObjects({second}, scale, "Scale");
    BLBox after = doc.findById(second)->geometryBounds();
    EXPECT_NEAR(after.x1 - after.x0, 2.0 * (before.x1 - before.x0), 1e-6);
    EXPECT_TRUE(isRed(pixelAt(doc, 85, 70))) << "the artwork is carried along with the instance";

    // Redefine: the selection (a blue circle) becomes the artwork, both instances follow and keep their place.
    SketchObject& blue = doc.add(SketchObject::makeEllipse(60, 20, 10, 10));
    blue.setFill(SketchPaint::solid(SketchColor::fromHex("#0000ff")));
    blue.setStroke(SketchPaint::none());
    doc.setSelection({blue.id()});
    ASSERT_TRUE(doc.redefineSymbol(id));
    EXPECT_EQ(doc.symbolUseCount(id), 2u);
    EXPECT_FALSE(isRed(pixelAt(doc, 20, 20))) << "the first instance now shows the new artwork";
    EXPECT_FALSE(isRed(pixelAt(doc, 70, 70)));
    doc.undoStack().undo();
    EXPECT_TRUE(isRed(pixelAt(doc, 70, 70))) << "undone: the old artwork is back";
    doc.setSelection({doc.object(0).id()});
    EXPECT_FALSE(doc.redefineSymbol(id)) << "a symbol cannot be redefined from its own instance";
}

TEST(SketchSymbols, BreakLinkAndLibraryHousekeeping) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    symbolFixture(doc);
    std::size_t id = doc.makeSymbol("Box");
    doc.setSelection({doc.object(0).id()});
    EXPECT_TRUE(doc.canBreakSymbolLink());
    EXPECT_FALSE(doc.deleteSymbol(id)) << "a symbol in use stays";
    ASSERT_TRUE(doc.breakSymbolLink());
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_FALSE(doc.object(0).isSymbol());
    BLBox b = doc.object(0).geometryBounds();
    EXPECT_NEAR(b.x0, 10.0, 1e-6);
    EXPECT_NEAR(b.x1, 30.0, 1e-6);
    EXPECT_TRUE(isRed(pixelAt(doc, 20, 20)));
    EXPECT_EQ(doc.symbolUseCount(id), 0u);
    EXPECT_TRUE(doc.renameSymbol(id, "Crate"));
    EXPECT_EQ(doc.findSymbol(id)->name, "Crate");
    doc.undoStack().undo();
    EXPECT_EQ(doc.findSymbol(id)->name, "Box");
    ASSERT_TRUE(doc.deleteSymbol(id));
    EXPECT_TRUE(doc.symbols().empty());
    doc.undoStack().undo();
    EXPECT_EQ(doc.symbols().size(), 1u);
}

TEST(SketchSymbols, SurviveSvgBinaryAndClipboardRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    symbolFixture(doc);
    std::size_t id = doc.makeSymbol("Box");
    std::size_t second = doc.placeSymbol(id, BLPoint(70, 70));
    ASSERT_NE(second, 0u);

    auto& fromSvg = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), fromSvg));
    ASSERT_EQ(fromSvg.symbols().size(), 1u);
    EXPECT_EQ(fromSvg.symbols()[0]->name, "Box");
    EXPECT_EQ(fromSvg.symbolUseCount(fromSvg.symbols()[0]->id), 2u);
    EXPECT_TRUE(isRed(pixelAt(fromSvg, 70, 70)));
    EXPECT_TRUE(isRed(pixelAt(fromSvg, 20, 20)));

    auto& fromBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), fromBin));
    ASSERT_EQ(fromBin.symbols().size(), 1u);
    EXPECT_EQ(fromBin.symbolUseCount(fromBin.symbols()[0]->id), 2u);
    EXPECT_TRUE(isRed(pixelAt(fromBin, 70, 70)));

    // Copy and paste into another document brings the artwork along, once.
    doc.setSelection({second});
    std::string clip = doc.selectionToSvg();
    auto& other = *owner.make<SketchDocument>();
    other.setPageSize(100, 100);
    ASSERT_TRUE(other.pasteSvg(clip, 0, 0));
    ASSERT_EQ(other.symbols().size(), 1u);
    EXPECT_TRUE(isRed(pixelAt(other, 70, 70)));
    ASSERT_TRUE(other.pasteSvg(clip, 5, 5));
    EXPECT_EQ(other.symbols().size(), 1u) << "the same artwork is not added twice";
    EXPECT_EQ(other.symbolUseCount(other.symbols()[0]->id), 2u);
}

// ---- patterns ----

TEST(SketchPatterns, MakeApplyAndTile) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(100, 100);
    // The tile: a 10 x 10 box with a red 5 x 5 square in its top left corner.
    doc.add(SketchObject::makeRect(0, 0, 10, 10)).setFill(SketchPaint::none());
    SketchObject& dot = doc.add(SketchObject::makeRect(0, 0, 5, 5));
    dot.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    dot.setStroke(SketchPaint::none());
    doc.object(0).setStroke(SketchPaint::none());
    doc.selectAll();
    std::size_t id = doc.makePattern("Dots");
    ASSERT_NE(id, 0u);
    EXPECT_EQ(doc.patterns().size(), 1u);
    EXPECT_EQ(doc.objectCount(), 2u) << "making a pattern leaves the artwork";
    doc.undoStack().undo();
    EXPECT_TRUE(doc.patterns().empty());
    doc.undoStack().redo();
    ASSERT_EQ(doc.patterns().size(), 1u);

    doc.clearSelection();
    SketchObject& area = doc.add(SketchObject::makeRect(20, 20, 60, 60));
    area.setStroke(SketchPaint::none());
    std::size_t areaId = area.id();
    doc.setSelection({areaId});
    ASSERT_TRUE(doc.applyPattern(id, false));
    EXPECT_TRUE(doc.findById(areaId)->fill().isPattern());
    EXPECT_EQ(doc.patternUseCount(id), 1u);
    EXPECT_FALSE(doc.deletePattern(id)) << "in use";
    // The red square repeats every 10 points from the origin: (21, 21) is inside one, (26, 21) is not.
    EXPECT_TRUE(isRed(pixelAt(doc, 22, 22)));
    EXPECT_FALSE(isRed(pixelAt(doc, 27, 22)));
    EXPECT_TRUE(isRed(pixelAt(doc, 32, 22)));

    ASSERT_TRUE(doc.setPatternTransform(2.0, 0.0));
    EXPECT_DOUBLE_EQ(doc.findById(areaId)->fill().patternScale(), 2.0);
    EXPECT_TRUE(isRed(pixelAt(doc, 22, 22)));
    EXPECT_TRUE(isRed(pixelAt(doc, 27, 22))) << "at twice the size the square is 10 points wide";
    EXPECT_FALSE(isRed(pixelAt(doc, 32, 22)));
    doc.undoStack().undo();
    EXPECT_DOUBLE_EQ(doc.findById(areaId)->fill().patternScale(), 1.0);
    EXPECT_NE(doc.selectedPatternPaint(), nullptr);
}

TEST(SketchPatterns, SurviveSvgBinaryAndClipboardRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(100, 100);
    SketchObject& dot = doc.add(SketchObject::makeRect(0, 0, 10, 10));
    dot.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    dot.setStroke(SketchPaint::none());
    doc.selectAll();
    std::size_t id = doc.makePattern("Red");
    SketchObject& area = doc.add(SketchObject::makeRect(20, 20, 60, 60));
    area.setStroke(SketchPaint::none());
    doc.setSelection({area.id()});
    ASSERT_TRUE(doc.applyPattern(id, false));
    doc.setPatternTransform(1.5, 0.0);

    auto& fromSvg = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), fromSvg));
    ASSERT_EQ(fromSvg.patterns().size(), 1u);
    EXPECT_EQ(fromSvg.patterns()[0]->name, "Red");
    ASSERT_EQ(fromSvg.objectCount(), 2u);
    EXPECT_TRUE(fromSvg.object(1).fill().isPattern());
    EXPECT_DOUBLE_EQ(fromSvg.object(1).fill().patternScale(), 1.5);
    EXPECT_TRUE(fromSvg.object(1).fill().patternDef() != nullptr);
    EXPECT_TRUE(isRed(pixelAt(fromSvg, 60, 60)));

    auto& fromBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), fromBin));
    ASSERT_EQ(fromBin.patterns().size(), 1u);
    ASSERT_EQ(fromBin.objectCount(), 2u);
    EXPECT_TRUE(fromBin.object(1).fill().isPattern());
    EXPECT_TRUE(fromBin.object(1).fill().patternDef() != nullptr);
    EXPECT_TRUE(isRed(pixelAt(fromBin, 60, 60)));

    doc.setSelection({doc.object(1).id()});
    std::string clip = doc.selectionToSvg();
    auto& other = *owner.make<SketchDocument>();
    other.setPageSize(100, 100);
    ASSERT_TRUE(other.pasteSvg(clip, 0, 0));
    ASSERT_TRUE(other.pasteSvg(clip, 3, 3));
    EXPECT_EQ(other.patterns().size(), 1u);
    EXPECT_TRUE(other.object(0).fill().isPattern());
    EXPECT_EQ(other.object(0).fill().patternDef(), other.object(1).fill().patternDef());
}

TEST(SketchSymbols, ASymbolCanHoldAPatternFill) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(100, 100);
    SketchObject& tile = doc.add(SketchObject::makeRect(10, 10, 40, 40));
    tile.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    doc.selectAll();
    std::size_t pattern = doc.makePattern("");
    ASSERT_TRUE(doc.applyPattern(pattern, false));
    ASSERT_NE(doc.makeSymbol(""), 0u);
    EXPECT_TRUE(isRed(pixelAt(doc, 20, 20)));
}

// ---- Brushes ------------------------------------------------------------------------------------------

namespace {
    std::shared_ptr<BrushDef> calligraphicBrush(double angle, double roundness) {
        auto brush = std::make_shared<BrushDef>();
        brush->id = 1;
        brush->name = "Nib";
        brush->angle = angle;
        brush->roundness = roundness;
        return brush;
    }

    // A brush whose artwork is one black rectangle of the given size.
    std::shared_ptr<BrushDef> rectangleBrush(BrushKind kind, double w, double h) {
        auto art = std::make_shared<SymbolDef>();
        art->box = BLBox(0, 0, w, h);
        art->content = std::make_shared<SketchDocument>();
        SketchObject* rect = SketchObject::makeRect(0, 0, w, h);
        rect->setFill(SketchPaint::solid(SketchColor::gray(0.0f)));
        rect->setStroke(SketchPaint::none());
        art->content->add(rect);
        auto brush = std::make_shared<BrushDef>();
        brush->id = 2;
        brush->name = "Block";
        brush->kind = kind;
        brush->art = art;
        return brush;
    }

    // A horizontal line from x = 10 to 90 at y = 50, stroked with `brush` at `weight`.
    std::unique_ptr<SketchObject> brushedLine(const std::shared_ptr<const BrushDef>& brush, double weight) {
        std::unique_ptr<SketchObject> line(SketchObject::makeLine(10, 50, 90, 50));
        line->setStroke(SketchPaint::solid(SketchColor::gray(0.0f)));
        line->setStrokeWidth(weight);
        StrokeOptions options;
        options.brush = brush;
        line->setStrokeOptions(options);
        return line;
    }

    bool inked(const std::vector<std::uint32_t>& pixels, int x, int y) { return (pixels[std::size_t(y) * 100 + std::size_t(x)] >> 24) > 128u; }

    BLBox boxOfPath(const BLPath& path) {
        BLBox box(0, 0, 0, 0);
        path.get_bounding_box(&box);
        return box;
    }
}

TEST(SketchBrushes, ANibSweepsOutAnOval) {
    BLPath line;
    line.move_to(10, 50);
    line.line_to(90, 50);
    // A flat nib 10 across and 1 thick, then the same turned upright.
    BLBox flat = boxOfPath(calligraphicBrush(0.0, 10.0)->nibOutline(line, 10.0));
    EXPECT_NEAR(flat.x0, 5.0, 1e-6);
    EXPECT_NEAR(flat.x1, 95.0, 1e-6);
    EXPECT_NEAR(flat.y1 - flat.y0, 1.0, 0.05);
    BLBox upright = boxOfPath(calligraphicBrush(90.0, 10.0)->nibOutline(line, 10.0));
    EXPECT_NEAR(upright.y1 - upright.y0, 10.0, 1e-6);
    EXPECT_NEAR(upright.x1 - upright.x0, 81.0, 0.05);
}

TEST(SketchBrushes, ACalligraphicStrokeIsThickOrThinWithTheDirection) {
    std::unique_ptr<SketchObject> line = brushedLine(calligraphicBrush(90.0, 10.0), 20.0);   // an upright nib drawing a horizontal line
    std::vector<std::uint32_t> px = render(*line, 100, 100);
    EXPECT_TRUE(inked(px, 50, 50));
    EXPECT_TRUE(inked(px, 50, 58));    // 20 tall at the middle
    EXPECT_FALSE(inked(px, 50, 65));
    BLBox box = line->bounds();
    EXPECT_NEAR(box.y0, 40.0, 1e-6);   // the bounds allow for the nib
    EXPECT_NEAR(box.y1, 60.0, 1e-6);
    std::unique_ptr<SketchObject> thin = brushedLine(calligraphicBrush(0.0, 10.0), 20.0);   // a flat nib: the same line comes out thin
    px = render(*thin, 100, 100);
    EXPECT_TRUE(inked(px, 50, 50));
    EXPECT_FALSE(inked(px, 50, 56));
}

TEST(SketchBrushes, AnArtBrushStretchesItsArtworkAlongThePath) {
    std::shared_ptr<BrushDef> brush = rectangleBrush(BrushKind::Art, 100, 6);
    std::vector<std::uint32_t> px = render(*brushedLine(brush, 1.0), 100, 100);   // the 100 x 6 block squeezed onto 80 long
    EXPECT_TRUE(inked(px, 50, 50));
    EXPECT_TRUE(inked(px, 50, 52));
    EXPECT_FALSE(inked(px, 50, 56));
    EXPECT_TRUE(inked(px, 12, 50));
    EXPECT_FALSE(inked(px, 5, 50));    // it ends where the path ends
    px = render(*brushedLine(brush, 2.0), 100, 100);   // weight 2: twice as thick
    EXPECT_TRUE(inked(px, 50, 55));
    EXPECT_FALSE(inked(px, 50, 58));
    EXPECT_NEAR(brushedLine(brush, 2.0)->bounds().y1, 56.0, 1e-6);
}

TEST(SketchBrushes, AnArtBrushBendsWithACurve) {
    std::shared_ptr<BrushDef> brush = rectangleBrush(BrushKind::Art, 100, 6);
    std::unique_ptr<SketchObject> arc(SketchObject::makeLine(10, 90, 90, 90));
    BLPath path;
    path.move_to(10, 90);
    path.quad_to(50, 10, 90, 90);   // up and over: it peaks at y = 50
    arc->setGeometry(path);
    arc->setStroke(SketchPaint::solid(SketchColor::gray(0.0f)));
    arc->setStrokeWidth(1.0);
    StrokeOptions options;
    options.brush = brush;
    arc->setStrokeOptions(options);
    std::vector<std::uint32_t> px = render(*arc, 100, 100);
    EXPECT_TRUE(inked(px, 50, 50));
    EXPECT_FALSE(inked(px, 50, 70));   // a straight block would have been drawn across the middle
    EXPECT_TRUE(inked(px, 20, 70));    // the start of the curve, still low down
}

TEST(SketchBrushes, AScatterBrushStandsCopiesAlongThePathAndStaysPut) {
    std::shared_ptr<BrushDef> brush = rectangleBrush(BrushKind::Scatter, 4, 4);
    brush->spacing = 250.0;   // 10 apart
    brush->followPath = false;
    BLPath path;
    path.move_to(10, 50);
    path.line_to(90, 50);
    std::vector<BLMatrix2D> first = brush->placements(path, 1.0);
    EXPECT_EQ(first.size(), 9u);
    std::vector<BLMatrix2D> again = brush->placements(path, 1.0);
    ASSERT_EQ(again.size(), first.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        EXPECT_DOUBLE_EQ(first[i].m20, again[i].m20);   // the same places every time
    }
    std::vector<std::uint32_t> px = render(*brushedLine(brush, 1.0), 100, 100);
    EXPECT_TRUE(inked(px, 10, 50));    // a copy centred on the start
    EXPECT_TRUE(inked(px, 20, 50));
    EXPECT_FALSE(inked(px, 15, 50));   // and gaps between
    EXPECT_FALSE(inked(px, 50, 60));
    brush->scatter = 100.0;   // strays up to the artwork height from the path
    brush->sizeVariation = 50.0;
    std::vector<BLMatrix2D> strewn = brush->placements(path, 1.0);
    bool moved = false;
    for (const BLMatrix2D& m : strewn) {
        moved = moved || std::fabs(m.m21 - 48.0) > 0.01;   // the centre of a copy that stayed on the line would sit at y = 50 (m21 = 50 - 2)
    }
    EXPECT_TRUE(moved);
}

TEST(SketchBrushes, TheNumbersAreKeptInRange) {
    BrushDef brush;
    brush.setParams({1000.0, -4.0, 0.0, 9999.0, 150.0, 400.0, 0.0});
    EXPECT_DOUBLE_EQ(brush.angle, 180.0);
    EXPECT_DOUBLE_EQ(brush.roundness, 1.0);
    EXPECT_DOUBLE_EQ(brush.spacing, 5.0);
    EXPECT_DOUBLE_EQ(brush.scatter, 500.0);
    EXPECT_DOUBLE_EQ(brush.sizeVariation, 100.0);
    EXPECT_DOUBLE_EQ(brush.rotation, 180.0);
    EXPECT_FALSE(brush.followPath);
}

TEST(SketchBrushes, TheLibraryMakesAppliesAndEditsBrushesAsUndoSteps) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t id = doc.add(SketchObject::makeLine(0, 0, 100, 0)).id();
    doc.setSelection({id});
    std::size_t brush = doc.makeBrush(BrushKind::Calligraphic, "");
    ASSERT_NE(brush, 0u);
    EXPECT_EQ(doc.brushes().size(), 1u);
    EXPECT_EQ(doc.activeBrush(), brush);
    EXPECT_TRUE(doc.applyBrush(brush));
    ASSERT_TRUE(doc.findById(id)->strokeOptions().brush != nullptr);
    EXPECT_EQ(doc.findById(id)->strokeOptions().brush->id, brush);
    EXPECT_EQ(doc.brushUseCount(brush), 1u);
    EXPECT_FALSE(doc.deleteBrush(brush));   // in use
    EXPECT_FALSE(doc.applyBrush(brush));    // nothing changes
    BrushDef edited = *doc.findBrush(brush);
    edited.name = "Chisel";
    edited.angle = 10.0;
    EXPECT_TRUE(doc.changeBrush(brush, edited));
    EXPECT_EQ(doc.findById(id)->strokeOptions().brush->name, "Chisel");   // the stroke follows the edit
    EXPECT_DOUBLE_EQ(doc.findById(id)->strokeOptions().brush->angle, 10.0);
    doc.undoStack().undo();
    EXPECT_EQ(doc.findById(id)->strokeOptions().brush->name, "Calligraphic Brush 1");
    EXPECT_TRUE(doc.applyBrush(0));   // back to the plain stroke
    EXPECT_TRUE(doc.findById(id)->strokeOptions().brush == nullptr);
    EXPECT_TRUE(doc.deleteBrush(brush));
    EXPECT_TRUE(doc.brushes().empty());
    doc.undoStack().undo();
    EXPECT_EQ(doc.brushes().size(), 1u);
}

TEST(SketchBrushes, AnArtBrushTakesTheSelectionAsItsArtwork) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_EQ(doc.makeBrush(BrushKind::Art, ""), 0u);   // nothing selected
    std::size_t id = doc.add(SketchObject::makeRect(0, 0, 60, 10)).id();
    doc.setSelection({id});
    std::size_t brush = doc.makeBrush(BrushKind::Art, "Bar");
    ASSERT_NE(brush, 0u);
    std::shared_ptr<const BrushDef> def = doc.findBrush(brush);
    ASSERT_TRUE(def && def->art && def->art->content);
    EXPECT_EQ(def->art->content->objectCount(), 1u);
    EXPECT_NEAR(def->art->box.x1 - def->art->box.x0, 60.0, 2.0);   // the box of the artwork (its stroke counts too)
    EXPECT_EQ(doc.objectCount(), 1u);                              // the selection stays
}

TEST(SketchBrushes, PresetsAreAddedOnceByName) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_EQ(doc.addBrushPresets(), 6u);
    EXPECT_EQ(doc.brushes().size(), 6u);
    EXPECT_EQ(doc.addBrushPresets(), 0u);
    bool art = false, scatter = false, nib = false;
    for (const std::shared_ptr<const BrushDef>& brush : doc.brushes()) {
        art = art || (brush->kind == BrushKind::Art && brush->art != nullptr);
        scatter = scatter || (brush->kind == BrushKind::Scatter && brush->art != nullptr);
        nib = nib || brush->kind == BrushKind::Calligraphic;
    }
    EXPECT_TRUE(art && scatter && nib);
    doc.undoStack().undo();
    EXPECT_TRUE(doc.brushes().empty());
}

TEST(SketchBrushes, SurviveSvgBinaryAndClipboardRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t bar = doc.add(SketchObject::makeRect(0, 0, 60, 10)).id();
    std::size_t line = doc.add(SketchObject::makeLine(0, 50, 100, 50)).id();
    doc.setSelection({bar});
    std::size_t art = doc.makeBrush(BrushKind::Scatter, "Bars");
    doc.setSelection({line});
    std::size_t nib = doc.makeBrush(BrushKind::Calligraphic, "Nib");
    BrushDef edited = *doc.findBrush(nib);
    edited.angle = 30.0;
    edited.roundness = 40.0;
    ASSERT_TRUE(doc.changeBrush(nib, edited));
    ASSERT_TRUE(doc.applyBrush(nib));
    ASSERT_NE(art, 0u);

    auto check = [&](const SketchDocument& d, const char* how) {
        SCOPED_TRACE(how);
        ASSERT_EQ(d.brushes().size(), 2u);
        const SketchObject* stroked = nullptr;
        for (std::size_t i = 0; i < d.objectCount(); ++i) {
            if (d.object(i).strokeOptions().brush) {
                stroked = &d.object(i);
            }
        }
        ASSERT_NE(stroked, nullptr);
        EXPECT_EQ(stroked->strokeOptions().brush->name, "Nib");
        EXPECT_DOUBLE_EQ(stroked->strokeOptions().brush->angle, 30.0);
        EXPECT_DOUBLE_EQ(stroked->strokeOptions().brush->roundness, 40.0);
        std::shared_ptr<const BrushDef> bars;
        for (const std::shared_ptr<const BrushDef>& brush : d.brushes()) {
            if (brush->kind == BrushKind::Scatter) {
                bars = brush;
            }
        }
        ASSERT_TRUE(bars && bars->art && bars->art->content);
        EXPECT_EQ(bars->name, "Bars");
        EXPECT_EQ(bars->art->content->objectCount(), 1u);
        EXPECT_DOUBLE_EQ(bars->spacing, 150.0);
    };
    auto& fromSvg = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), fromSvg));
    check(fromSvg, "svg");
    auto& fromBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc, true), fromBin));
    check(fromBin, "binary");

    // Copy and paste: the brush comes along, once however often it is pasted.
    doc.setSelection({line});
    std::string clip = doc.selectionToSvg();
    auto& other = *owner.make<SketchDocument>();
    ASSERT_TRUE(other.pasteSvg(clip, 5, 5));
    ASSERT_TRUE(other.pasteSvg(clip, 10, 10));
    EXPECT_EQ(other.brushes().size(), 1u);
    EXPECT_EQ(other.brushUseCount(other.brushes().front()->id), 2u);
}

TEST(SketchBrushes, ABrushedStrokeOfAnArtBrushCanBePartOfBrushArtwork) {
    // The artwork of a brush that holds brushed strokes must carry those brushes with it, or saving it would name brushes it does not have.
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t line = doc.add(SketchObject::makeLine(0, 0, 100, 0)).id();
    doc.setSelection({line});
    ASSERT_NE(doc.makeBrush(BrushKind::Calligraphic, ""), 0u);
    ASSERT_TRUE(doc.applyBrush(doc.activeBrush()));
    ASSERT_NE(doc.makeBrush(BrushKind::Scatter, "Nested"), 0u);
    auto& back = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), back));
    ASSERT_EQ(back.brushes().size(), 2u);
    for (const std::shared_ptr<const BrushDef>& brush : back.brushes()) {
        if (brush->kind == BrushKind::Scatter) {
            ASSERT_TRUE(brush->art && brush->art->content);
            ASSERT_EQ(brush->art->content->objectCount(), 1u);
            EXPECT_TRUE(brush->art->content->object(0).strokeOptions().brush != nullptr);
        }
    }
}

// ---- Layers: colour, duplicate, merge, flatten, objects in the tree ------------------------------------

TEST(SketchLayers, ColourIsAutomaticUntilSetAndSurvivesSaving) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    const std::size_t first = doc.activeLayer();
    const std::size_t second = doc.addLayer(0);
    EXPECT_NE(layerColor(*doc.findLayer(first)), layerColor(*doc.findLayer(second)));   // each layer gets one of the nine in turn
    EXPECT_EQ(doc.findLayer(first)->color, 0u);
    EXPECT_TRUE(doc.setLayerColor(second, 0x112233));
    EXPECT_FALSE(doc.setLayerColor(second, 0x112233));
    EXPECT_EQ(layerColor(*doc.findLayer(second)), 0x112233u);
    doc.undoStack().undo();
    EXPECT_EQ(doc.findLayer(second)->color, 0u);
    doc.undoStack().redo();
    auto& fromSvg = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), fromSvg));
    ASSERT_EQ(fromSvg.layers().size(), 2u);
    EXPECT_EQ(fromSvg.layers()[1].color, 0x112233u);
    EXPECT_EQ(fromSvg.layers()[0].color, 0u);
    auto& fromBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc, true), fromBin));
    ASSERT_EQ(fromBin.layers().size(), 2u);
    EXPECT_EQ(fromBin.layers()[1].color, 0x112233u);
    EXPECT_EQ(fromBin.layers()[0].color, 0u);
}

TEST(SketchLayers, DuplicateCopiesTheLayerItsSublayersAndObjectsWithGroupsOfTheirOwn) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    const std::size_t base = doc.activeLayer();
    const std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    const std::size_t b = doc.add(SketchObject::makeRect(20, 0, 10, 10)).id();
    doc.setSelection({a, b});
    ASSERT_TRUE(doc.groupSelection());
    const std::size_t sub = doc.addLayer(base, "Sub");
    const std::size_t dot = doc.add(SketchObject::makeEllipse(5, 5, 3, 3)).id();
    ASSERT_EQ(doc.findById(dot)->layer(), sub);
    const std::size_t copy = doc.duplicateLayer(base);
    ASSERT_NE(copy, 0u);
    EXPECT_EQ(doc.layers().size(), 4u);
    EXPECT_EQ(doc.findLayer(copy)->name, "Layer 1 copy");
    EXPECT_EQ(doc.activeLayer(), copy);
    EXPECT_EQ(doc.layerObjectCount(copy, true), 3u);
    EXPECT_EQ(doc.layerObjectCount(base, true), 3u);
    EXPECT_EQ(doc.layerChildren(copy).size(), 1u);   // the sublayer came along
    // The copy's group is not the original's.
    std::size_t original = doc.findById(a)->groups().front(), copied = 0;
    for (std::size_t i = 0; i < doc.objectCount(); ++i) {
        if (doc.object(i).layer() == copy && !doc.object(i).groups().empty()) { copied = doc.object(i).groups().front(); }
    }
    EXPECT_NE(copied, 0u);
    EXPECT_NE(copied, original);
    EXPECT_EQ(doc.groupMembers(original).size(), 2u);
    doc.undoStack().undo();
    EXPECT_EQ(doc.layers().size(), 2u);
    EXPECT_EQ(doc.objectCount(), 3u);
}

TEST(SketchLayers, MergeFlattenAndTheShowHideEditsAreUndoSteps) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    const std::size_t one = doc.activeLayer();
    doc.add(SketchObject::makeRect(0, 0, 10, 10));
    const std::size_t two = doc.addLayer(0);
    doc.add(SketchObject::makeRect(20, 0, 10, 10));
    const std::size_t three = doc.addLayer(0);
    doc.add(SketchObject::makeRect(40, 0, 10, 10));
    EXPECT_FALSE(doc.mergeLayerDown(one));   // nothing behind it
    EXPECT_TRUE(doc.hideOtherLayers(three));
    EXPECT_TRUE(!doc.findLayer(one)->visible && !doc.findLayer(two)->visible && doc.findLayer(three)->visible);
    EXPECT_TRUE(doc.showAllLayers());
    EXPECT_FALSE(doc.showAllLayers());
    EXPECT_TRUE(doc.lockOtherLayers(two));
    EXPECT_TRUE(doc.findLayer(one)->locked && doc.findLayer(three)->locked && !doc.findLayer(two)->locked);
    EXPECT_TRUE(doc.unlockAllLayers());
    EXPECT_TRUE(doc.mergeLayerDown(three));
    EXPECT_EQ(doc.layers().size(), 2u);
    EXPECT_EQ(doc.layerObjectCount(two, false), 2u);
    EXPECT_EQ(doc.activeLayer(), two);
    doc.undoStack().undo();
    EXPECT_EQ(doc.layers().size(), 3u);
    EXPECT_EQ(doc.layerObjectCount(three, false), 1u);
    EXPECT_TRUE(doc.flattenArtwork());
    EXPECT_EQ(doc.layers().size(), 1u);
    EXPECT_EQ(doc.layerObjectCount(one, false), 3u);
    EXPECT_FALSE(doc.flattenArtwork());
    doc.undoStack().undo();
    EXPECT_EQ(doc.layers().size(), 3u);
}

TEST(SketchLayers, LayersMoveOneStepAmongTheirSiblings) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    const std::size_t one = doc.activeLayer();
    const std::size_t two = doc.addLayer(0);
    const std::size_t three = doc.addLayer(0);
    EXPECT_EQ(doc.layerChildren(0), (std::vector<std::size_t>{one, two, three}));
    EXPECT_FALSE(doc.moveLayerStep(three, true));
    EXPECT_TRUE(doc.moveLayerStep(one, true));
    EXPECT_EQ(doc.layerChildren(0), (std::vector<std::size_t>{two, one, three}));
    EXPECT_TRUE(doc.moveLayerStep(three, false));
    EXPECT_EQ(doc.layerChildren(0), (std::vector<std::size_t>{two, three, one}));
    EXPECT_FALSE(doc.moveLayerStep(two, false));
}

TEST(SketchLayers, ObjectsMoveBetweenLayersAndNextToOthersAndLeaveTheirGroups) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    const std::size_t one = doc.activeLayer();
    const std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    const std::size_t b = doc.add(SketchObject::makeRect(20, 0, 10, 10)).id();
    const std::size_t c = doc.add(SketchObject::makeRect(40, 0, 10, 10)).id();
    const std::size_t two = doc.addLayer(0);
    auto order = [&]() {
        std::vector<std::size_t> ids;
        for (std::size_t i = 0; i < doc.objectCount(); ++i) { ids.push_back(doc.object(i).id()); }
        return ids;
    };
    // Behind `c`: a goes after b ... in front of c and behind nothing: a lands on top of its layer.
    EXPECT_TRUE(doc.moveObjects({a}, 0, {c}, true));
    EXPECT_EQ(order(), (std::vector<std::size_t>{b, c, a}));
    EXPECT_FALSE(doc.moveObjects({a}, 0, {a}, true));   // onto itself
    EXPECT_TRUE(doc.moveObjects({a}, 0, {b}, false));
    EXPECT_EQ(order(), (std::vector<std::size_t>{a, b, c}));
    // Into another layer: on top of it, and the order follows the layers.
    EXPECT_TRUE(doc.moveObjects({b}, two, {}, false));
    EXPECT_EQ(doc.findById(b)->layer(), two);
    EXPECT_EQ(order().back(), b);
    doc.undoStack().undo();
    EXPECT_EQ(doc.findById(b)->layer(), one);
    EXPECT_EQ(order(), (std::vector<std::size_t>{a, b, c}));
    // Taking a member out of its group.
    doc.setSelection({a, b});
    ASSERT_TRUE(doc.groupSelection());
    EXPECT_FALSE(doc.findById(a)->groups().empty());
    EXPECT_TRUE(doc.moveObjects({a}, two, {}, false, std::vector<std::size_t>{}, std::numeric_limits<std::size_t>::max()));
    EXPECT_TRUE(doc.findById(a)->groups().empty());
    EXPECT_FALSE(doc.findById(b)->groups().empty());
    doc.undoStack().undo();
    EXPECT_FALSE(doc.findById(a)->groups().empty());
    EXPECT_EQ(doc.findById(a)->layer(), one);
}

TEST(SketchLayers, ObjectsHaveTheirOwnEyeLockAndName) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    const std::size_t a = doc.add(SketchObject::makeRect(0, 0, 10, 10)).id();
    doc.setSelection({a});
    EXPECT_TRUE(doc.setObjectsVisible({a}, false));
    EXPECT_FALSE(doc.findById(a)->ownVisible());
    EXPECT_TRUE(doc.selection().empty());   // a hidden object leaves the selection
    EXPECT_FALSE(doc.setObjectsVisible({a}, false));
    doc.undoStack().undo();
    EXPECT_TRUE(doc.findById(a)->ownVisible());
    EXPECT_TRUE(doc.setObjectsLocked({a}, true));
    EXPECT_TRUE(doc.findById(a)->ownLocked());
    EXPECT_TRUE(doc.renameObject(a, "Sun"));
    EXPECT_EQ(doc.findById(a)->name(), "Sun");
    EXPECT_FALSE(doc.renameObject(a, "Sun"));
    doc.undoStack().undo();
    EXPECT_NE(doc.findById(a)->name(), "Sun");
}

TEST(SketchBinary, OutlinesAreStoredAsFloatStepsInHalfTheSpaceAndOldFilesStillRead) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    BLPath wobble;
    wobble.move_to(10.123456789, 20.987654321);
    for (int i = 1; i < 200; ++i) {
        wobble.cubic_to(10.0 + i * 3.1, 20.0 + std::sin(i) * 40.0, 12.0 + i * 3.1, 80.0 + std::cos(i) * 40.0, 14.0 + i * 3.1, 50.0 + std::sin(i * 0.3) * 30.0);
    }
    wobble.close();
    doc.add(SketchObject::makePath(wobble));
    doc.add(SketchObject::makeRect(0.25, 0.5, 100.0, 50.0));   // values a float holds exactly come back exactly
    doc.add(SketchObject::makeEllipse(300, 300, 40, 25));
    std::string v1 = binaryFromDocument(doc, false, 1), v2 = binaryFromDocument(doc, false, 2);
    EXPECT_LT(v2.size(), v1.size() * 6 / 10) << "the vertices take half";
    SketchDocument fromV1, fromV2;
    ASSERT_TRUE(documentFromBinary(v1, fromV1));
    ASSERT_TRUE(documentFromBinary(v2, fromV2));
    ASSERT_EQ(fromV1.objectCount(), 3u);
    ASSERT_EQ(fromV2.objectCount(), 3u);
    for (std::size_t i = 0; i < 3; ++i) {
        BLPathView original = doc.object(i).geometry().view(), old = fromV1.object(i).geometry().view(), now = fromV2.object(i).geometry().view();
        ASSERT_EQ(old.size, original.size);
        ASSERT_EQ(now.size, original.size);
        for (std::size_t k = 0; k < original.size; ++k) {
            ASSERT_EQ(now.command_data[k], original.command_data[k]);
            if (original.command_data[k] == BL_PATH_CMD_CLOSE) { continue; }
            EXPECT_EQ(old.vertex_data[k].x, original.vertex_data[k].x) << "version 1 is exact";
            EXPECT_NEAR(now.vertex_data[k].x, original.vertex_data[k].x, 2e-5);
            EXPECT_NEAR(now.vertex_data[k].y, original.vertex_data[k].y, 2e-5);
        }
    }
    BLBox box = fromV2.object(1).geometryBounds();   // the rectangle
    EXPECT_EQ(box.x0, 0.25);
    EXPECT_EQ(box.y1, 50.5);
}

// ---- SVG import: <use>, <symbol>, nested <svg>, clip-path, filter ----------------------------------------

namespace {
    const char* kForeignSvg = R"SVG(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="200" height="200" viewBox="0 0 200 200">
<defs>
<rect id="box" width="20" height="10" fill="#ff0000"/>
<symbol id="sym" viewBox="0 0 10 10"><rect width="10" height="10" fill="#00ff00"/></symbol>
<clipPath id="c"><circle cx="150" cy="50" r="20"/></clipPath>
<filter id="b"><feGaussianBlur stdDeviation="3"/></filter>
<filter id="s"><feDropShadow dx="4" dy="5" stdDeviation="2" flood-color="#000000" flood-opacity="0.5"/></filter>
</defs>
<use xlink:href="#box" x="10" y="20"/>
<use xlink:href="#sym" x="100" y="100" width="40" height="20"/>
<svg x="50" y="150" width="40" height="40" viewBox="0 0 10 10"><rect width="5" height="5" fill="#0000ff"/></svg>
<rect x="120" y="30" width="60" height="40" fill="#ff00ff" clip-path="url(#c)"/>
<rect x="10" y="100" width="20" height="20" filter="url(#b)"/>
<rect x="60" y="100" width="20" height="20" style="filter:url(#s)"/>
</svg>)SVG";

    const SketchObject* objectAtX(const SketchDocument& doc, double x0) {
        for (std::size_t i = 0; i < doc.objectCount(); ++i) {
            if (std::fabs(doc.object(i).geometryBounds().x0 - x0) < 1e-6 && doc.object(i).name() != "Clipping Path") {
                return &doc.object(i);
            }
        }
        return nullptr;
    }
}

TEST(SketchSvgImport, UseSymbolsAndNestedViewportsAreDrawnWhereTheyBelong) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(kForeignSvg, doc));
    EXPECT_EQ(doc.objectCount(), 7u);   // the shapes, one clip mask
    const SketchObject* used = objectAtX(doc, 10.0);   // <use> of a rect, moved by x / y
    ASSERT_NE(used, nullptr);
    EXPECT_NEAR(used->geometryBounds().y0, 20.0, 1e-6);
    EXPECT_NEAR(used->geometryBounds().x1, 30.0, 1e-6);
    const SketchObject* symbol = objectAtX(doc, 110.0);   // a 10 x 10 viewBox in 40 x 20 is scaled by 2 and centred
    ASSERT_NE(symbol, nullptr);
    EXPECT_NEAR(symbol->geometryBounds().x1, 130.0, 1e-6);
    EXPECT_NEAR(symbol->geometryBounds().y0, 100.0, 1e-6);
    EXPECT_NEAR(symbol->geometryBounds().y1, 120.0, 1e-6);
    const SketchObject* nested = objectAtX(doc, 50.0);   // a nested <svg> scales its content by 4
    ASSERT_NE(nested, nullptr);
    EXPECT_NEAR(nested->geometryBounds().x1, 70.0, 1e-6);
    EXPECT_NEAR(nested->geometryBounds().y1, 170.0, 1e-6);
}

TEST(SketchSvgImport, ClipPathBecomesAClippingGroup) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(kForeignSvg, doc));
    const SketchObject* clipped = objectAtX(doc, 120.0);
    ASSERT_NE(clipped, nullptr);
    ASSERT_FALSE(clipped->groups().empty());
    EXPECT_TRUE(doc.groupProps(clipped->groups().back()).clip);
    const SketchObject* mask = doc.clipMaskOf(clipped->groups().back());
    ASSERT_NE(mask, nullptr);
    EXPECT_NEAR(mask->geometryBounds().x0, 130.0, 1e-6);   // the circle
    auto isMagenta = [](std::uint32_t argb) { return ((argb >> 16) & 255u) > 200u && ((argb >> 8) & 255u) < 60u && (argb & 255u) > 200u; };
    EXPECT_TRUE(isMagenta(pixelAt(doc, 150, 50)));    // inside the circle
    EXPECT_FALSE(isMagenta(pixelAt(doc, 125, 35)));   // in the rectangle but outside the circle
}

TEST(SketchSvgImport, SimpleFiltersBecomeEffects) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(kForeignSvg, doc));
    auto effectOf = [](const SketchObject* object, EffectKind kind) -> const AppearanceItem* {
        if (object == nullptr) { return nullptr; }
        for (const AppearanceItem& item : object->appearance()) {
            if (item.kind == AppearanceKind::Effect && item.effect == kind) { return &item; }
        }
        return nullptr;
    };
    const AppearanceItem* blur = nullptr;   // the blurred rectangle is the one at (10, 100); the <use> is at (10, 20)
    for (std::size_t i = 0; i < doc.objectCount(); ++i) {
        if (std::fabs(doc.object(i).geometryBounds().y0 - 100.0) < 1e-6 && std::fabs(doc.object(i).geometryBounds().x0 - 10.0) < 1e-6) {
            blur = effectOf(&doc.object(i), EffectKind::GaussianBlur);
        }
    }
    ASSERT_NE(blur, nullptr);
    EXPECT_NEAR(blur->softness, 3.0, 1e-6);
    const AppearanceItem* shadow = effectOf(objectAtX(doc, 60.0), EffectKind::DropShadow);
    ASSERT_NE(shadow, nullptr);
    EXPECT_NEAR(shadow->offsetX, 4.0, 1e-6);
    EXPECT_NEAR(shadow->offsetY, 5.0, 1e-6);
    EXPECT_NEAR(shadow->softness, 2.0, 1e-6);
    EXPECT_NEAR(shadow->opacity, 0.5, 1e-6);
}

TEST(SketchSvgImport, AReferenceThatLeadsBackToItselfDoesNotLoopForever) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    const char* loop = R"SVG(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="50" height="50">
<defs><g id="a"><rect width="5" height="5"/><use xlink:href="#a"/></g></defs><use xlink:href="#a"/></svg>)SVG";
    ASSERT_TRUE(documentFromSvg(loop, doc));
    EXPECT_GE(doc.objectCount(), 1u);
}

TEST(SketchSvgImport, TheBigExampleFileLoadsInReasonableTime) {
    std::ifstream in("D:/code/newui-demos/examples/peacockspider.svg", std::ios::binary);
    if (!in) {
        GTEST_SKIP() << "example file not here";
    }
    std::ostringstream text;
    text << in.rdbuf();
    auto start = std::chrono::steady_clock::now();
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(text.str(), doc));
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("peacockspider: %zu objects in %.2f s\n", doc.objectCount(), seconds);
    EXPECT_LT(seconds, 20.0);
    start = std::chrono::steady_clock::now();
    BLImage image;
    ASSERT_TRUE(renderPageImage(doc, 0.5, image));
    std::printf("peacockspider: drawn in %.2f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
}

// ---- Image Trace options -------------------------------------------------------------------------

namespace {
    // A 60 x 60 white picture with a black disc.
    std::vector<std::uint32_t> blackDiscOnWhite() {
        std::vector<std::uint32_t> pixels(60 * 60, 0xFFFFFFFFu);
        for (int y = 0; y < 60; ++y) {
            for (int x = 0; x < 60; ++x) {
                if (std::hypot(x - 30.0, y - 30.0) < 18.0) { pixels[std::size_t(y * 60 + x)] = 0xFF000000u; }
            }
        }
        return pixels;
    }

    std::size_t verticesOf(const TraceResult& trace) {
        std::size_t n = 0;
        for (const TracedShape& shape : trace.shapes) { n += shape.path.size(); }
        return n;
    }
}

TEST(SketchTrace, TheWhiteBackgroundCanBeLeftOut) {
    TraceOptions options;
    options.colors = 2;
    TraceResult with = traceRgba(blackDiscOnWhite(), 60, 60, options);
    options.ignoreWhite = true;
    TraceResult without = traceRgba(blackDiscOnWhite(), 60, 60, options);
    EXPECT_EQ(with.shapes.size(), 2u);        // the white layer and the black one
    ASSERT_EQ(without.shapes.size(), 1u);     // only the disc
    EXPECT_EQ(without.shapes[0].rgb, 0x000000u);
}

TEST(SketchTrace, ATighterFitFollowsTheOutlineWithMorePoints) {
    TraceOptions tight, smooth;
    tight.colors = smooth.colors = 2;
    tight.ignoreWhite = smooth.ignoreWhite = true;
    tight.fitTolerance = 0.2;
    smooth.fitTolerance = 2.0;
    const std::size_t many = verticesOf(traceRgba(blackDiscOnWhite(), 60, 60, tight));
    const std::size_t few = verticesOf(traceRgba(blackDiscOnWhite(), 60, 60, smooth));
    EXPECT_GT(many, 0u);
    EXPECT_GT(few, 0u);
    EXPECT_GE(many, few);
}

// ---- Text on a path / between two paths ------------------------------------------------------------

namespace {
    // A text and a straight path (0, y) .. (length, y) in a document; returns the text id, selects both.
    std::size_t textAndLine(SketchDocument& doc, double y, double length, std::size_t& lineId, const char* words = "Hello") {
        std::size_t text = doc.add(SketchObject::makeText(words, "", 24.0, BLPoint(10, 300))).id();
        lineId = doc.add(SketchObject::makeLine(0, y, length, y)).id();
        doc.setSelection({text, lineId});
        return text;
    }
}

TEST(SketchTextPath, TextFollowsAStraightPathAndStartsWhereAsked) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t line = 0;
    const std::size_t text = textAndLine(doc, 100, 400, line);
    EXPECT_TRUE(doc.canMakeTextOnPath());
    EXPECT_FALSE(doc.canMakeTextBetweenPaths());
    ASSERT_TRUE(doc.makeTextOnPath());
    const SketchObject* t = doc.findById(text);
    ASSERT_TRUE(t->textWarp().kind == TextWarp::Kind::OnPath);
    BLBox box = t->geometryBounds();
    EXPECT_NEAR(box.x0, 0.0, 3.0);          // starts at the start of the path
    EXPECT_GT(box.x1, 40.0);
    EXPECT_LT(box.y0, 100.0);               // stands on the path ...
    EXPECT_NEAR(box.y1, 100.0, 8.0);        // ... with only descenders below it
    EXPECT_EQ(doc.objectCount(), 2u);       // the path itself is still there
    EXPECT_TRUE(doc.setTextPathOptions(50.0, false));
    EXPECT_NEAR(doc.findById(text)->geometryBounds().x0, 200.0, 3.0);
    EXPECT_TRUE(doc.setTextPathOptions(0.0, true));   // the other side: upside down below the path
    EXPECT_GT(doc.findById(text)->geometryBounds().y0, 99.0);
    doc.undoStack().undo();
    doc.undoStack().undo();
    doc.undoStack().undo();
    EXPECT_FALSE(doc.findById(text)->textWarp().active());
    EXPECT_NEAR(doc.findById(text)->geometryBounds().y1, 300.0, 10.0);   // back where it was typed
}

TEST(SketchTextPath, TextBendsAroundACurve) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t text = doc.add(SketchObject::makeText("Curved text on an arc", "", 24.0, BLPoint(0, 300))).id();
    BLPath arc;
    arc.move_to(0, 200);
    arc.quad_to(150, 0, 300, 200);   // peaks at y = 100
    SketchObject* curve = SketchObject::makePath(arc);
    std::size_t curveId = doc.add(curve).id();
    doc.setSelection({text, curveId});
    ASSERT_TRUE(doc.makeTextOnPath());
    BLBox box = doc.findById(text)->geometryBounds();
    EXPECT_GT(box.y1 - box.y0, 60.0);   // the text follows the rise and the fall, so it is taller than a line of 24-point text
    EXPECT_LT(box.y0, 150.0);
}

TEST(SketchTextPath, TextIsStretchedBetweenTwoPaths) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t text = doc.add(SketchObject::makeText("Banner", "", 24.0, BLPoint(10, 300))).id();
    std::size_t bottom = doc.add(SketchObject::makeLine(0, 150, 300, 150)).id();   // added first: the top is found by position, not order
    std::size_t top = doc.add(SketchObject::makeLine(0, 50, 300, 50)).id();
    doc.setSelection({text, bottom, top});
    EXPECT_TRUE(doc.canMakeTextBetweenPaths());
    ASSERT_TRUE(doc.makeTextBetweenPaths());
    BLBox box = doc.findById(text)->geometryBounds();
    EXPECT_NEAR(box.x0, 0.0, 1.0);
    EXPECT_NEAR(box.x1, 300.0, 1.0);        // the whole length
    EXPECT_LT(box.y0, 70.0);                // from near the top path ...
    EXPECT_GT(box.y1, 120.0);               // ... to the baseline, just above the bottom one
    EXPECT_LT(box.y1, 151.0);
    // Typing keeps the shape between the paths.
    doc.findById(text)->setText("Banner day");
    BLBox again = doc.findById(text)->geometryBounds();
    EXPECT_NEAR(again.x1, 300.0, 1.0);
    // Release: plain text again, starting about where the warped text started.
    doc.setSelection({text});
    EXPECT_TRUE(doc.canReleaseTextWarp());
    ASSERT_TRUE(doc.releaseTextWarp());
    EXPECT_FALSE(doc.findById(text)->textWarp().active());
    EXPECT_LT(doc.findById(text)->geometryBounds().x1 - doc.findById(text)->geometryBounds().x0, 200.0);
}

TEST(SketchTextPath, PathsRunningTheOtherWayAreTurned) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t text = doc.add(SketchObject::makeText("Backwards", "", 24.0, BLPoint(10, 300))).id();
    std::size_t top = doc.add(SketchObject::makeLine(300, 50, 0, 50)).id();   // right to left
    std::size_t bottom = doc.add(SketchObject::makeLine(0, 150, 300, 150)).id();
    doc.setSelection({text, top, bottom});
    ASSERT_TRUE(doc.makeTextBetweenPaths());
    const TextWarp& warp = doc.findById(text)->textWarp();
    auto firstX = [](const BLPath& p) { BLPathView v = p.view(); return v.vertex_data[0].x; };
    EXPECT_LT(firstX(warp.first), 1.0);
    EXPECT_LT(firstX(warp.second), 1.0);
}

TEST(SketchTextPath, TheWarpSurvivesSavingMovingAndCopying) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    std::size_t line = 0;
    const std::size_t text = textAndLine(doc, 100, 400, line);
    ASSERT_TRUE(doc.makeTextOnPath());
    ASSERT_TRUE(doc.setTextPathOptions(25.0, false));
    const BLBox box = doc.findById(text)->geometryBounds();
    auto& fromSvg = *owner.make<SketchDocument>();
    auto& fromBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), fromSvg));
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc, true), fromBin));
    for (const SketchDocument* copy : {&fromSvg, &fromBin}) {
        const SketchObject* t = nullptr;
        for (std::size_t i = 0; i < copy->objectCount(); ++i) {
            if (copy->object(i).isText()) { t = &copy->object(i); }
        }
        ASSERT_NE(t, nullptr);
        EXPECT_TRUE(t->textWarp().kind == TextWarp::Kind::OnPath);
        EXPECT_NEAR(t->textWarp().start, 25.0, 1e-6);
        EXPECT_NEAR(t->geometryBounds().x0, box.x0, 1e-3);
        EXPECT_NEAR(t->geometryBounds().y1, box.y1, 1e-3);
    }
    // Moving the text moves what it follows with it.
    doc.setSelection({text});
    doc.transformObjects({text}, BLMatrix2D::make_translation(50, 20), "Move");
    EXPECT_NEAR(doc.findById(text)->geometryBounds().x0, box.x0 + 50.0, 1e-6);
    doc.findById(text)->setText("Hi");   // typing afterwards: still on the (moved) path
    EXPECT_NEAR(doc.findById(text)->geometryBounds().x0, box.x0 + 50.0, 3.0);
    // A copy keeps it.
    doc.duplicateSelection(0, 0);
    EXPECT_TRUE(doc.findById(doc.selection().front())->textWarp().active());
}

// ---- Images ---------------------------------------------------------------------------------------

namespace {
    // A w x h PNG: red on the left half, blue on the right.
    std::string twoColorPng(int w, int h) {
        BLImage image(w, h, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.set_fill_style(BLRgba32(0xFFFF0000u));
        ctx.fill_rect(BLRect(0, 0, w / 2.0, h));
        ctx.set_fill_style(BLRgba32(0xFF0000FFu));
        ctx.fill_rect(BLRect(w / 2.0, 0, w / 2.0, h));
        ctx.end();
        BLImageCodec codec;
        codec.find_by_name("PNG");
        BLArray<uint8_t> buffer;
        image.write_to_data(buffer, codec);
        return std::string(reinterpret_cast<const char*>(buffer.data()), buffer.size());
    }
}

TEST(SketchImages, Base64AndDataUrisRoundTrip) {
    for (std::string text : {std::string(), std::string("a"), std::string("ab"), std::string("abc"), std::string("hello world, \x01\xff\x80 bytes")}) {
        std::string back;
        ASSERT_TRUE(base64Decode(base64Encode(text), back));
        EXPECT_EQ(back, text);
    }
    std::string bytes;
    ASSERT_TRUE(bytesFromDataUri("data:text/plain;base64,aGk=", bytes));
    EXPECT_EQ(bytes, "hi");
    ASSERT_TRUE(bytesFromDataUri("data:text/plain,a%20b", bytes));
    EXPECT_EQ(bytes, "a b");
    EXPECT_FALSE(bytesFromDataUri("file.png", bytes));
    std::string png = twoColorPng(8, 4);
    EXPECT_EQ(imageMimeType(png), "image/png");
    std::shared_ptr<const ImageData> image = decodeImage(png, "two.png");
    ASSERT_TRUE(image);
    EXPECT_EQ(image->width, 8);
    EXPECT_EQ(image->height, 4);
    EXPECT_EQ(decodeImage("not a picture", "x"), nullptr);
}

TEST(SketchImages, APlacedPictureIsDrawnMovedAndHitLikeAnyObject) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(200, 200);
    auto image = decodeImage(twoColorPng(40, 20), "two.png");
    ASSERT_TRUE(image);
    const std::size_t id = doc.placeImage(image, BLPoint(100, 100));
    ASSERT_NE(id, 0u);
    EXPECT_EQ(doc.selection(), (std::vector<std::size_t>{id}));
    const SketchObject* object = doc.findById(id);
    EXPECT_TRUE(object->isImage());
    BLBox box = object->geometryBounds();
    EXPECT_NEAR(box.x0, 80.0, 1e-6);   // centred, natural size (a point a pixel)
    EXPECT_NEAR(box.x1, 120.0, 1e-6);
    auto isRed = [](std::uint32_t p) { return ((p >> 16) & 255u) > 200u && (p & 255u) < 60u; };
    auto isBlue = [](std::uint32_t p) { return ((p >> 16) & 255u) < 60u && (p & 255u) > 200u; };
    EXPECT_TRUE(isRed(pixelAt(doc, 85, 100)));
    EXPECT_TRUE(isBlue(pixelAt(doc, 115, 100)));
    EXPECT_NE(doc.hitTest(BLPoint(100, 100), 2.0), nullptr);
    EXPECT_EQ(doc.hitTest(BLPoint(10, 10), 2.0), nullptr);
    doc.transformObjects({id}, BLMatrix2D::make_translation(30, 0), "Move");   // it moves like any object
    EXPECT_TRUE(isRed(pixelAt(doc, 115, 100)));
    BLMatrix2D scale = BLMatrix2D::make_scaling(2.0, 2.0);
    doc.transformObjects({id}, scale, "Scale");
    EXPECT_NEAR(doc.findById(id)->geometryBounds().x1 - doc.findById(id)->geometryBounds().x0, 80.0, 1e-6);
    doc.findById(id)->setOpacity(0.5);   // opacity works
    const std::uint32_t half = pixelAt(doc, 190, 100);
    EXPECT_GT(((half >> 8) & 255u), 100u);   // red over white at half strength is pinkish
    doc.undoStack().undo();
}

TEST(SketchImages, ABigPictureIsScaledToFitTheArtboard) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(200, 200);
    auto image = decodeImage(twoColorPng(800, 400), "big.png");
    ASSERT_TRUE(image);
    const std::size_t id = doc.placeImage(image, BLPoint(100, 100));
    BLBox box = doc.findById(id)->geometryBounds();
    EXPECT_LE(box.x1 - box.x0, 160.0 + 1e-6);
    EXPECT_NEAR((box.x1 - box.x0) / (box.y1 - box.y0), 2.0, 1e-6);   // proportions kept
}

TEST(SketchImages, PicturesSurviveSvgBinaryAndClipboardRoundTrips) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    auto image = decodeImage(twoColorPng(40, 20), "two.png");
    const std::size_t a = doc.placeImage(image, BLPoint(100, 100));
    const std::size_t b = doc.placeImage(image, BLPoint(300, 100));   // the same picture twice
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    doc.findById(b)->setOpacity(0.5);
    doc.findById(b)->setName("Second");
    doc.transformObjects({b}, BLMatrix2D::make_rotation(0.3), "Rotate");
    const std::string svg = svgFromDocument(doc);
    EXPECT_NE(svg.find("<image"), std::string::npos);   // a real <image> that other viewers show
    EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
    const std::string bin = binaryFromDocument(doc, false);
    EXPECT_LT(bin.size(), image->bytes.size() * 3 / 2 + 2000) << "the picture is stored once however often it is used";
    auto& fromSvg = *owner.make<SketchDocument>();
    auto& fromBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, fromSvg));
    ASSERT_TRUE(documentFromBinary(bin, fromBin));
    for (const SketchDocument* copy : {&fromSvg, &fromBin}) {
        ASSERT_EQ(copy->objectCount(), 2u);
        for (std::size_t i = 0; i < 2; ++i) {
            ASSERT_TRUE(copy->object(i).isImage());
            ASSERT_TRUE(copy->object(i).image());
            EXPECT_EQ(copy->object(i).image()->width, 40);
        }
        EXPECT_NEAR(copy->object(0).geometryBounds().x0, doc.object(0).geometryBounds().x0, 1e-3);
        EXPECT_NEAR(copy->object(1).geometryBounds().y1, doc.object(1).geometryBounds().y1, 1e-3);
        EXPECT_NEAR(copy->object(1).opacity(), 0.5, 1e-9);
        EXPECT_EQ(copy->object(1).name(), "Second");
    }
    doc.setSelection({a});
    auto& other = *owner.make<SketchDocument>();
    ASSERT_TRUE(other.pasteSvg(doc.selectionToSvg(), 10, 10));
    ASSERT_EQ(other.objectCount(), 1u);
    EXPECT_TRUE(other.object(0).isImage());
}

TEST(SketchImages, ForeignSvgImagesKeepTheirProportionsInTheirBox) {
    const std::string png = twoColorPng(40, 20);
    const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"200\"><image x=\"10\" y=\"20\" width=\"100\" height=\"100\" href=\"data:image/png;base64," +
        base64Encode(png) + "\"/><image x=\"0\" y=\"150\" width=\"50\" height=\"50\" preserveAspectRatio=\"none\" href=\"data:image/png;base64," + base64Encode(png) + "\"/></svg>";
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svg, doc));
    ASSERT_EQ(doc.objectCount(), 2u);
    BLBox meet = doc.object(0).geometryBounds();   // 2:1 picture in a square: fitted and centred
    EXPECT_NEAR(meet.x0, 10.0, 1e-6);
    EXPECT_NEAR(meet.x1, 110.0, 1e-6);
    EXPECT_NEAR(meet.y1 - meet.y0, 50.0, 1e-6);
    EXPECT_NEAR((meet.y0 + meet.y1) * 0.5, 70.0, 1e-6);
    BLBox stretched = doc.object(1).geometryBounds();
    EXPECT_NEAR(stretched.y1 - stretched.y0, 50.0, 1e-6);
}

TEST(SketchImages, APhotoThatCrashedBlend2dLoadsAndABrokenFileJustFails) {
    EXPECT_EQ(loadImageFile("D:/does/not/exist.jpg"), nullptr);
    EXPECT_EQ(decodeImage(std::string("\xFF\xD8\xFF\xE0 truncated jpeg"), "bad.jpg"), nullptr);   // no crash, no assertion
    auto photo = loadImageFile("C:/Users/jim/Downloads/IMG_3476 (1).jpeg");
    if (!photo) {
        GTEST_SKIP() << "the sample photo is not here";
    }
    EXPECT_GT(photo->width, 1000);
    double extra = 1.0;
    const BLImage& thumb = photo->levelFor(0.1, extra);
    EXPECT_LT(thumb.width(), photo->width / 2);
    EXPECT_GT(extra, 2.0);
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_NE(doc.placeImage(photo, BLPoint(100, 100)), 0u);
    std::printf("photo %dx%d, level %d wide (x%.0f)\n", photo->width, photo->height, thumb.width(), extra);
}

TEST(SketchImages, ThePhotoLoadsAndDrawsInReasonableTime) {
    auto t0 = std::chrono::steady_clock::now();
    auto lap = [&t0](const char* what) {
        auto now = std::chrono::steady_clock::now();
        std::printf("photo: %s %.2f s\n", what, std::chrono::duration<double>(now - t0).count());
        t0 = now;
    };
    auto photo = loadImageFile("C:/Users/jim/Downloads/IMG_3476 (1).jpeg");
    if (!photo) {
        GTEST_SKIP() << "the sample photo is not here";
    }
    lap("decode");
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.placeImage(photo, BLPoint(306, 396));
    lap("place");
    BLImage image;
    ASSERT_TRUE(renderPageImage(doc, 1.0, image));
    lap("first draw");
    ASSERT_TRUE(renderPageImage(doc, 1.0, image));
    lap("second draw");
    const std::string svg = svgFromDocument(doc);
    lap("svg");
    const std::string bin = binaryFromDocument(doc, true);
    lap("skb");
}

// ---- Expand Appearance -----------------------------------------------------------------------------

TEST(SketchExpand, AFillAndAStrokeBecomeTwoObjectsInAGroup) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& rect = doc.add(SketchObject::makeRect(10, 10, 100, 50));
    rect.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    rect.setStroke(SketchPaint::solid(SketchColor::fromHex("#0000ff")));
    rect.setStrokeWidth(4.0);
    doc.setSelection({rect.id()});
    ASSERT_TRUE(doc.expandAppearance());
    ASSERT_EQ(doc.objectCount(), 2u);
    const SketchObject& fill = doc.object(0);
    const SketchObject& ring = doc.object(1);
    EXPECT_NEAR(fill.geometryBounds().x0, 10.0, 1e-6);          // the fill keeps the outline
    EXPECT_FALSE(fill.fill().isNone());
    EXPECT_TRUE(fill.stroke().isNone());
    EXPECT_NEAR(ring.geometryBounds().x0, 8.0, 1e-3);           // the stroke is an outline 2 either side
    EXPECT_NEAR(ring.geometryBounds().x1, 112.0, 1e-3);
    EXPECT_TRUE(ring.stroke().isNone());
    EXPECT_FALSE(ring.fill().isNone());                          // wearing the stroke's paint
    EXPECT_EQ(ring.fill().color().toRgba32().value, SketchColor::fromHex("#0000ff").toRgba32().value);
    EXPECT_FALSE(fill.groups().empty());
    EXPECT_EQ(fill.groups(), ring.groups());
    doc.undoStack().undo();
    EXPECT_EQ(doc.objectCount(), 1u);
    EXPECT_FALSE(doc.object(0).stroke().isNone());
}

TEST(SketchExpand, EveryFillAndStrokeIsKeptAndWholeObjectOpacityGoesToTheGroup) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& rect = doc.add(SketchObject::makeRect(0, 0, 60, 40));
    std::vector<AppearanceItem> items = rect.appearance();
    items.push_back(AppearanceItem::makeFill(SketchPaint::solid(SketchColor::fromHex("#00ff00"))));
    items.push_back(AppearanceItem::makeStroke(SketchPaint::solid(SketchColor::fromHex("#222222")), 2.0));
    items[1].strokeWidth = 6.0;
    rect.setAppearance(items);
    rect.setOpacity(0.5);
    doc.setSelection({rect.id()});
    ASSERT_TRUE(doc.expandAppearance());
    EXPECT_EQ(doc.objectCount(), 4u);   // two fills, two strokes
    ASSERT_FALSE(doc.object(0).groups().empty());
    EXPECT_NEAR(doc.groupProps(doc.object(0).groups().back()).opacity, 0.5, 1e-9);
    EXPECT_NEAR(doc.object(0).opacity(), 1.0, 1e-9);
}

TEST(SketchExpand, GeometryEffectsAreBakedIntoTheOutline) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& rect = doc.add(SketchObject::makeRect(0, 0, 100, 60));
    rect.setStroke(SketchPaint::none());
    std::vector<AppearanceItem> items = rect.appearance();
    AppearanceItem round = AppearanceItem::makeEffect(EffectKind::RoundCorners);
    round.radius = 20.0;
    items.push_back(round);
    rect.setAppearance(items);
    doc.setSelection({rect.id()});
    const std::size_t before = rect.geometry().size();
    ASSERT_TRUE(doc.expandAppearance());
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_GT(doc.object(0).geometry().size(), before);   // curves where the corners were
    for (const AppearanceItem& item : doc.object(0).appearance()) {
        EXPECT_NE(item.kind, AppearanceKind::Effect);
    }
    // the corner point itself is no longer on the outline
    EXPECT_NE(doc.object(0).geometry().hit_test(BLPoint(0.5, 0.5), BL_FILL_RULE_NON_ZERO), BL_HIT_TEST_IN);
}

TEST(SketchExpand, APixelEffectBecomesAPicture) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(200, 200);
    SketchObject& rect = doc.add(SketchObject::makeRect(50, 50, 60, 40));
    rect.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    std::vector<AppearanceItem> items = rect.appearance();
    items.push_back(AppearanceItem::makeEffect(EffectKind::DropShadow));
    rect.setAppearance(items);
    doc.setSelection({rect.id()});
    ASSERT_TRUE(doc.expandAppearance());
    ASSERT_EQ(doc.objectCount(), 1u);
    ASSERT_TRUE(doc.object(0).isImage());
    EXPECT_LT(doc.object(0).geometryBounds().x0, 50.0);    // the shadow makes the picture larger than the shape
    EXPECT_GT(doc.object(0).geometryBounds().x1, 110.0);
    auto isRed = [](std::uint32_t p) { return ((p >> 16) & 255u) > 200u && ((p >> 8) & 255u) < 60u && (p & 255u) < 60u; };
    EXPECT_TRUE(isRed(pixelAt(doc, 70, 60)));              // it still looks the same
}

TEST(SketchExpand, BrushStrokesBecomeTheirArtwork) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& line = doc.add(SketchObject::makeLine(10, 50, 190, 50));
    line.setFill(SketchPaint::none());
    doc.setSelection({line.id()});
    ASSERT_NE(doc.makeBrush(BrushKind::Calligraphic, ""), 0u);
    ASSERT_TRUE(doc.applyBrush(doc.activeBrush()));
    line.setStrokeWidth(10.0);
    ASSERT_TRUE(doc.expandAppearance());
    ASSERT_EQ(doc.objectCount(), 1u);
    EXPECT_TRUE(doc.object(0).stroke().isNone());
    EXPECT_TRUE(doc.object(0).strokeOptions().brush == nullptr);
    EXPECT_GT(doc.object(0).geometryBounds().y1 - doc.object(0).geometryBounds().y0, 3.0);   // a nib-wide band, not a line
    // a scatter brush: one object per copy
    auto& other = *owner.make<SketchDocument>();
    SketchObject& dot = other.add(SketchObject::makeEllipse(0, 0, 4, 4));
    other.setSelection({dot.id()});
    ASSERT_NE(other.makeBrush(BrushKind::Scatter, ""), 0u);
    SketchObject& path = other.add(SketchObject::makeLine(0, 100, 200, 100));
    other.setSelection({path.id()});
    ASSERT_TRUE(other.applyBrush(other.activeBrush()));
    path.setStrokeWidth(1.0);
    const std::size_t before = other.objectCount();
    ASSERT_TRUE(other.expandAppearance());
    EXPECT_GT(other.objectCount(), before + 3);
}

TEST(SketchExpand, NothingToExpandForTextSymbolsAndEmptySelections) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    EXPECT_FALSE(doc.expandAppearance());
    SketchObject& text = doc.add(SketchObject::makeText("Hi", "", 24.0, BLPoint(10, 40)));
    doc.setSelection({text.id()});
    EXPECT_FALSE(doc.expandAppearance());
}

// ---- PDF export -------------------------------------------------------------------------------------

namespace {
    // The text of every content stream of the PDF (inflated), in file order, and the whole file as is.
    struct PdfView {
        std::string file;
        std::vector<std::string> streams;
        int pages = 0;
        bool structureOk = false;
    };

    PdfView inspectPdf(const std::string& pdf) {
        PdfView view;
        view.file = pdf;
        if (pdf.compare(0, 8, "%PDF-1.4") != 0 || pdf.find("%%EOF") == std::string::npos) {
            return view;
        }
        // startxref -> the xref table -> every offset must be the start of "N 0 obj"
        const std::size_t sx = pdf.rfind("startxref");
        const std::size_t xref = std::size_t(std::strtoull(pdf.c_str() + sx + 9, nullptr, 10));
        if (pdf.compare(xref, 4, "xref") != 0) {
            return view;
        }
        std::size_t count = std::size_t(std::strtoull(pdf.c_str() + xref + 7, nullptr, 10));   // "xref\n0 N"
        std::size_t entry = pdf.find('\n', pdf.find('\n', xref) + 1) + 1;                      // after "0 N"
        bool ok = true;
        for (std::size_t i = 0; i < count; ++i, entry += 20) {
            if (i == 0) { continue; }   // the free entry
            const std::size_t offset = std::size_t(std::strtoull(pdf.c_str() + entry, nullptr, 10));
            const std::string expect = std::to_string(i) + " 0 obj";
            ok = ok && pdf.compare(offset, expect.size(), expect) == 0;
        }
        view.structureOk = ok;
        for (std::size_t at = 0; (at = pdf.find("/Type /Page ", at)) != std::string::npos; at += 12) { ++view.pages; }
        // every stream, flate-decoded when it says so
        for (std::size_t at = 0; (at = pdf.find("stream\n", at)) != std::string::npos;) {
            if (at >= 3 && pdf.compare(at - 3, 3, "end") == 0) { at += 7; continue; }
            const std::size_t begin = at + 7, end = pdf.find("\nendstream", begin);
            const std::size_t dict = pdf.rfind("<<", at);
            const bool flate = pdf.find("/FlateDecode", dict) < at;
            std::string data = pdf.substr(begin, end - begin), text;
            if (flate && gzipDecompress(data, text)) { data = text; }
            view.streams.push_back(data);
            at = end + 10;
        }
        return view;
    }

    bool anyStreamHas(const PdfView& v, const std::string& needle) {
        for (const std::string& s : v.streams) {
            if (s.find(needle) != std::string::npos) { return true; }
        }
        return false;
    }
}

TEST(SketchPdf, ADocumentBecomesAWellFormedFileWithAPagePerArtboard) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(200, 100);
    Artboard second;
    second.name = "Two";
    second.x = 300;
    second.width = 50;
    second.height = 50;
    doc.addArtboard(second);
    SketchObject& rect = doc.add(SketchObject::makeRect(10, 10, 80, 40));
    rect.setFill(SketchPaint::solid(SketchColor::fromHex("#ff0000")));
    rect.setStroke(SketchPaint::solid(SketchColor::fromHex("#0000ff")));
    rect.setStrokeWidth(3.0);
    PdfView pdf = inspectPdf(pdfFromDocument(doc));
    EXPECT_TRUE(pdf.structureOk);
    EXPECT_EQ(pdf.pages, 2);
    EXPECT_NE(pdf.file.find("/MediaBox [0 0 200 100]"), std::string::npos);
    EXPECT_NE(pdf.file.find("/MediaBox [0 0 50 50]"), std::string::npos);
    EXPECT_TRUE(anyStreamHas(pdf, "1 0 0 rg"));      // the fill color
    EXPECT_TRUE(anyStreamHas(pdf, "0 0 1 RG"));      // the stroke color
    EXPECT_TRUE(anyStreamHas(pdf, "3 w"));           // its weight
    EXPECT_TRUE(anyStreamHas(pdf, "10 10 m"));       // the outline
    EXPECT_TRUE(anyStreamHas(pdf, "1 0 0 -1 0 100 cm"));   // the y flip of the first page (document y runs down)
    const std::string path = (std::filesystem::temp_directory_path() / "sketch_test.pdf").string();
    EXPECT_TRUE(writePdf(doc, path));
    EXPECT_GT(std::filesystem::file_size(path), 200u);
    std::filesystem::remove(path);
}

TEST(SketchPdf, GradientsDashesCmykOpacityAndClippingStayVector) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(200, 200);
    SketchObject& a = doc.add(SketchObject::makeRect(10, 10, 80, 40));
    SketchGradient g = SketchGradient::fromColor(SketchColor::fromHex("#ff0000"));
    GradientStop middle;
    middle.offset = 0.5;
    middle.color = SketchColor::fromHex("#00ff00");
    g.stops.push_back(middle);
    g.sortStops();
    a.setFill(SketchPaint::linear(g));
    SketchObject& b = doc.add(SketchObject::makeLine(10, 100, 190, 100));
    b.setStroke(SketchPaint::solid(SketchColor::cmyk(0.1f, 0.2f, 0.3f, 0.4f, 1.0f)));
    StrokeOptions dashed;
    dashed.dashes = {6.0, 3.0};
    dashed.cap = StrokeCap::Round;
    b.setStrokeOptions(dashed);
    b.setStrokeWidth(5.0);
    SketchObject& c = doc.add(SketchObject::makeEllipse(150, 150, 30, 30));
    c.setOpacity(0.4);
    c.setBlendMode(BlendMode::Multiply);
    SketchObject& d = doc.add(SketchObject::makeRect(20, 130, 60, 60));
    SketchObject& mask = doc.add(SketchObject::makeEllipse(50, 160, 25, 25));
    doc.setSelection({d.id(), mask.id()});
    ASSERT_TRUE(doc.makeClippingMask());
    PdfView pdf = inspectPdf(pdfFromDocument(doc));
    EXPECT_TRUE(pdf.structureOk);
    EXPECT_NE(pdf.file.find("/ShadingType 2"), std::string::npos);                 // the gradient is a shading
    EXPECT_NE(pdf.file.find("/FunctionType 3"), std::string::npos);                // three stops: stitched
    EXPECT_TRUE(anyStreamHas(pdf, "/Pattern cs"));
    EXPECT_TRUE(anyStreamHas(pdf, "[6 3 ] 0 d"));                                   // the dashes
    EXPECT_TRUE(anyStreamHas(pdf, "1 J"));                                          // round caps
    EXPECT_TRUE(anyStreamHas(pdf, "0.1 0.2 0.3 0.4 K"));                            // CMYK stays CMYK
    EXPECT_NE(pdf.file.find("/BM /Multiply"), std::string::npos);                   // blend mode
    EXPECT_NE(pdf.file.find("/ca 0.4"), std::string::npos);                         // opacity
    EXPECT_NE(pdf.file.find("/Subtype /Form"), std::string::npos);                  // in a transparency group
    EXPECT_TRUE(anyStreamHas(pdf, "W n"));                                          // the clipping mask
}

TEST(SketchPdf, PicturesPatternsSymbolsAndPixelEffectsAreEmbedded) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(300, 300);
    doc.placeImage(decodeImage(twoColorPng(20, 10), "p.png"), BLPoint(60, 40));
    SketchObject& tile = doc.add(SketchObject::makeRect(0, 0, 10, 10));
    tile.setFill(SketchPaint::solid(SketchColor::fromHex("#00aa00")));
    doc.setSelection({tile.id()});
    ASSERT_NE(doc.makePattern(""), 0u);
    SketchObject& filled = doc.add(SketchObject::makeRect(100, 100, 80, 60));
    doc.setSelection({filled.id()});
    ASSERT_TRUE(doc.applyPattern(doc.activePattern(), false));
    SketchObject& star = doc.add(SketchObject::makeRect(200, 20, 30, 30));
    doc.setSelection({star.id()});
    ASSERT_NE(doc.makeSymbol(""), 0u);
    SketchObject& shadowed = doc.add(SketchObject::makeRect(200, 200, 40, 40));
    std::vector<AppearanceItem> items = shadowed.appearance();
    items.push_back(AppearanceItem::makeEffect(EffectKind::DropShadow));
    shadowed.setAppearance(items);
    PdfView pdf = inspectPdf(pdfFromDocument(doc));
    EXPECT_TRUE(pdf.structureOk);
    EXPECT_NE(pdf.file.find("/Subtype /Image"), std::string::npos);
    EXPECT_NE(pdf.file.find("/PatternType 1"), std::string::npos);                  // the tile
    EXPECT_NE(pdf.file.find("/SMask"), std::string::npos);                          // the shadow picture has transparency
    EXPECT_TRUE(anyStreamHas(pdf, " Do"));
}

TEST(SketchPdf, BrushStrokesAndTextAreWrittenAsOutlines) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    doc.setPageSize(300, 200);
    SketchObject& line = doc.add(SketchObject::makeLine(10, 50, 250, 50));
    doc.setSelection({line.id()});
    ASSERT_NE(doc.makeBrush(BrushKind::Calligraphic, ""), 0u);
    ASSERT_TRUE(doc.applyBrush(doc.activeBrush()));
    line.setStrokeWidth(12.0);
    doc.add(SketchObject::makeText("PDF", "", 40.0, BLPoint(20, 150)));
    PdfView pdf = inspectPdf(pdfFromDocument(doc));
    EXPECT_TRUE(pdf.structureOk);
    EXPECT_FALSE(anyStreamHas(pdf, " Tf"));    // no fonts: the letters are paths
    EXPECT_GT(pdf.streams.front().size(), 400u);
    EXPECT_TRUE(anyStreamHas(pdf, " c\n"));    // curves in the glyph outlines
}

TEST(SketchPdf, TheShowcaseExportsWithoutTrouble) {
    std::ifstream in("D:/code/newui-demos/demos/sketch/docs/examples/showcase.svg", std::ios::binary);
    if (!in) {
        GTEST_SKIP() << "the showcase file is not here";
    }
    std::ostringstream text;
    text << in.rdbuf();
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(text.str(), doc));
    const std::string pdf = pdfFromDocument(doc);
    EXPECT_GT(pdf.size(), 2000u);
    if (const char* out = std::getenv("SKETCH_PDF_OUT")) {
        std::ofstream file(out, std::ios::binary);
        file.write(pdf.data(), std::streamsize(pdf.size()));
    }
}

// ---- Stroke align and arrows ------------------------------------------------------------------------

namespace {
    BLBox strokeBounds(const SketchObject& object) {
        BLPath outline;
        BLBox box(0, 0, 0, 0);
        for (std::size_t i = 0; i < object.appearance().size(); ++i) {
            if (object.appearance()[i].kind == AppearanceKind::Stroke && object.strokeOutline(i, outline)) {
                outline.get_bounding_box(&box);
            }
        }
        return box;
    }
}

TEST(SketchStrokeDecor, InsideAndOutsideKeepOneSideOfAClosedOutline) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& rect = doc.add(SketchObject::makeRect(10, 10, 80, 40));
    rect.setStroke(SketchPaint::solid(SketchColor::fromHex("#000000")));
    rect.setStrokeWidth(10.0);
    StrokeOptions options;
    options.align = StrokeAlign::Inside;
    rect.setStrokeOptions(options);
    BLBox inside = strokeBounds(rect);
    EXPECT_NEAR(inside.x0, 10.0, 0.1);
    EXPECT_NEAR(inside.x1, 90.0, 0.1);
    options.align = StrokeAlign::Outside;
    rect.setStrokeOptions(options);
    BLBox outside = strokeBounds(rect);
    EXPECT_NEAR(outside.x0, 0.0, 0.1);
    EXPECT_NEAR(outside.x1, 100.0, 0.1);
    EXPECT_NEAR(rect.bounds().x0, 0.0, 0.1);   // the object's bounds take the outside half in
}

TEST(SketchStrokeDecor, ArrowheadsGrowTheEndsOfAnOpenPath) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& line = doc.add(SketchObject::makeLine(10, 50, 110, 50));
    line.setStroke(SketchPaint::solid(SketchColor::fromHex("#000000")));
    line.setStrokeWidth(2.0);
    StrokeOptions options;
    options.arrowEnd = ArrowStyle::Filled;
    line.setStrokeOptions(options);
    BLBox box = strokeBounds(line);
    EXPECT_NEAR(box.x1, 110.0, 0.1);              // the tip is on the end
    EXPECT_NEAR(box.y1 - box.y0, 9.6, 0.2);       // a head 8 long and 0.6 * 8 either side
    options.arrowEnd = ArrowStyle::Dot;
    options.arrowScale = 200.0;
    line.setStrokeOptions(options);
    EXPECT_GT(strokeBounds(line).y1 - strokeBounds(line).y0, 10.0);
    options.arrowStart = ArrowStyle::Simple;
    line.setStrokeOptions(options);
    EXPECT_LT(strokeBounds(line).x0, 10.0 + 0.1);
}

TEST(SketchStrokeDecor, AlignAndArrowsSurviveSavingAndOpening) {
    TestOwner owner;
    auto& doc = *owner.make<SketchDocument>();
    SketchObject& a = doc.add(SketchObject::makeRect(10, 10, 80, 40));
    a.setStroke(SketchPaint::solid(SketchColor::fromHex("#000000")));
    StrokeOptions options;
    options.align = StrokeAlign::Outside;
    a.setStrokeOptions(options);
    SketchObject& b = doc.add(SketchObject::makeLine(10, 100, 110, 100));
    b.setStroke(SketchPaint::solid(SketchColor::fromHex("#000000")));
    StrokeOptions arrows;
    arrows.arrowStart = ArrowStyle::Dot;
    arrows.arrowEnd = ArrowStyle::Simple;
    arrows.arrowScale = 150.0;
    b.setStrokeOptions(arrows);
    auto& viaSvg = *owner.make<SketchDocument>();
    auto& viaBin = *owner.make<SketchDocument>();
    ASSERT_TRUE(documentFromSvg(svgFromDocument(doc), viaSvg));
    ASSERT_TRUE(documentFromBinary(binaryFromDocument(doc), viaBin));
    for (const SketchDocument* loaded : {&viaSvg, &viaBin}) {
        ASSERT_EQ(loaded->objectCount(), 2u);
        EXPECT_EQ(loaded->object(0).strokeOptions().align, StrokeAlign::Outside);
        EXPECT_EQ(loaded->object(1).strokeOptions().arrowStart, ArrowStyle::Dot);
        EXPECT_EQ(loaded->object(1).strokeOptions().arrowEnd, ArrowStyle::Simple);
        EXPECT_DOUBLE_EQ(loaded->object(1).strokeOptions().arrowScale, 150.0);
    }
    EXPECT_EQ(pdfFromDocument(doc).compare(0, 8, "%PDF-1.4"), 0);
}

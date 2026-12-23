// Drag and drop on the Mac: a stand-in NSDraggingInfo over a private pasteboard drives a RootView's view as AppKit would.
#import <AppKit/AppKit.h>

#include "newui/dragndrop.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "newui/subview.h"
#include "newui/utils.h"
#include "../src/macos/dragndrop.h"

#include <gtest/gtest.h>

@interface NUIFakeDrag : NSObject
@property (nonatomic, strong) NSPasteboard* draggingPasteboard;
@property (nonatomic, assign) NSPoint draggingLocation;
@property (nonatomic, assign) NSDragOperation draggingSourceOperationMask;
@end

@implementation NUIFakeDrag
@end

namespace {

    struct Fixture {
        newui::Frame frame;
        newui::SubView* outer = nullptr;
        newui::SubView* inner = nullptr;
        NUIFakeDrag* drag = nil;
        float scale = 1;

        Fixture() {
            [NSApplication sharedApplication];
            frame.setBounds(newui::Rect(100, 100, 400, 300));
            EXPECT_TRUE(frame.initialize());
            outer = new newui::SubView();
            outer->setVisible(true);
            frame.rootView().addChild(outer);
            outer->setBounds(newui::Rect(20, 40, 200, 100));
            inner = new newui::SubView();
            inner->setVisible(true);
            outer->addChild(inner);
            inner->setBounds(newui::Rect(10, 10, 50, 50));
            scale = float(window().backingScaleFactor);

            drag = [NUIFakeDrag new];
            drag.draggingPasteboard = [NSPasteboard pasteboardWithUniqueName];
            drag.draggingSourceOperationMask = NSDragOperationCopy;
            moveTo(40, 60);
        }

        ~Fixture() {
            [drag.draggingPasteboard releaseGlobally];
            [window() close];
        }

        NSWindow* window() { return (__bridge NSWindow*)frame.frameHandle(); }
        NSView* view() { return window().contentView; }
        id<NSDraggingInfo> info() { return (id<NSDraggingInfo>)drag; }

        // x and y in the RootView's own coordinates (pixels).
        void moveTo(float x, float y) { drag.draggingLocation = [view() convertPoint:NSMakePoint(x / scale, y / scale) toView:nil]; }

        void offer(NSArray<id<NSPasteboardWriting>>* objects) {
            [drag.draggingPasteboard clearContents];
            [drag.draggingPasteboard writeObjects:objects];
        }

        NSDragOperation enter() { return [view() draggingEntered:info()]; }
        bool drop() { return [view() performDragOperation:info()]; }

        newui::DropTarget& target(newui::View* v) {
            v->setDropTarget(std::make_unique<newui::DropTarget>());
            return *v->dropTarget();
        }
    };

}

TEST(MacDragDrop, TextGoesToAnAncestorThatAcceptsAtItsOwnCoordinates) {
    Fixture f;
    std::u16string dropped;
    newui::Point at;
    f.target(f.outer).onTextDroppedAt.add([&](newui::DropTarget&, const std::u16string& text, const newui::Point& pt) {
        dropped = text;
        at = pt;
        return newui::SyncReturn::Handled;
    });
    f.offer(@[ @"h\u00e9llo" ]);
    EXPECT_EQ(f.enter(), NSDragOperationCopy);
    EXPECT_TRUE(f.drop());
    EXPECT_EQ(dropped, u"h\u00e9llo");
    EXPECT_EQ(at.x, 20.0f);
    EXPECT_EQ(at.y, 20.0f);
}

TEST(MacDragDrop, RefusesWithoutATargetOrWithoutCopy) {
    Fixture f;
    f.offer(@[ @"x" ]);
    EXPECT_EQ(f.enter(), NSDragOperationNone);
    EXPECT_FALSE(f.drop());

    int drops = 0;
    f.target(f.outer).onTextDropped.add([&](newui::DropTarget&, const std::u16string&) {
        ++drops;
        return newui::SyncReturn::Handled;
    });
    f.drag.draggingSourceOperationMask = NSDragOperationMove;
    EXPECT_EQ(f.enter(), NSDragOperationNone);
    EXPECT_FALSE(f.drop());
    EXPECT_EQ(drops, 0);
}

TEST(MacDragDrop, HoverCanRefuseAndLeavingIsReportedOnce) {
    Fixture f;
    int leaves = 0;
    newui::DropTarget& target = f.target(f.outer);
    target.onTextDropped.add([](newui::DropTarget&, const std::u16string&) { return newui::SyncReturn::Handled; });
    target.onTextDragOver.add([](newui::DropTarget&, const std::u16string&, const newui::Point& pt, newui::DropEffect& effect) {
        if (pt.x > 100) effect = newui::DropEffect::None;
        return newui::SyncReturn::Handled;
    });
    target.onDragLeave.add([&](newui::DropTarget&) {
        ++leaves;
        return newui::SyncReturn::Handled;
    });
    f.offer(@[ @"x" ]);
    EXPECT_EQ(f.enter(), NSDragOperationCopy);
    f.moveTo(200, 60);
    EXPECT_EQ([f.view() draggingUpdated:f.info()], NSDragOperationNone);
    f.moveTo(300, 250);
    EXPECT_EQ([f.view() draggingUpdated:f.info()], NSDragOperationNone);
    [f.view() draggingExited:f.info()];
    [f.view() draggingEnded:f.info()];
    EXPECT_EQ(leaves, 1);
}

TEST(MacDragDrop, FilesWinOverTheNameTheyAlsoOfferAsText) {
    Fixture f;
    std::vector<std::wstring> paths;
    int texts = 0;
    newui::DropTarget& target = f.target(f.outer);
    target.onTextDropped.add([&](newui::DropTarget&, const std::u16string&) {
        ++texts;
        return newui::SyncReturn::Handled;
    });
    f.offer(@[ [NSURL fileURLWithPath:@"/tmp/a b.txt"] ]);
    EXPECT_EQ(f.enter(), NSDragOperationNone);  // a file is not text

    target.onFilesDropped.add([&](newui::DropTarget&, const std::vector<std::wstring>& dropped) {
        paths = dropped;
        return newui::SyncReturn::Handled;
    });
    EXPECT_EQ(f.enter(), NSDragOperationCopy);
    EXPECT_TRUE(f.drop());
    ASSERT_EQ(paths.size(), 1u);
    EXPECT_EQ(paths[0], L"/tmp/a b.txt");
    EXPECT_EQ(texts, 0);
}

TEST(MacDragDrop, ImagesArriveFromTiffAsOtherAppsOfferThem) {
    Fixture f;
    int width = 0;
    f.target(f.outer).onImageDropped.add([&](newui::DropTarget&, const BLImage& image) {
        width = image.width();
        return newui::SyncReturn::Handled;
    });
    NSBitmapImageRep* bitmap = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:3 pixelsHigh:2
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    [f.drag.draggingPasteboard clearContents];
    [f.drag.draggingPasteboard setData:bitmap.TIFFRepresentation forType:NSPasteboardTypeTIFF];
    EXPECT_EQ(f.enter(), NSDragOperationCopy);
    EXPECT_TRUE(f.drop());
    EXPECT_EQ(width, 3);
}

TEST(MacDragDrop, VirtualFilesArePromisesThatWriteTheirBytesUnderAPlainName) {
    [NSApplication sharedApplication];
    std::vector<newui::VirtualFile> files(1);
    files[0].fileName = L"../../note.txt";
    files[0].contents = { 'h', 'i' };
    NSArray<NSDraggingItem*>* items = newui::detail::draggingItems(files, u"", true, NSZeroPoint);
    ASSERT_EQ(items.count, 1u);
    NSFilePromiseProvider* provider = (NSFilePromiseProvider*)items[0].item;
    EXPECT_TRUE([[provider.delegate filePromiseProvider:provider fileNameForType:provider.fileType] isEqualToString:@"note.txt"]);

    NSURL* url = [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString]];
    __block bool failed = true;
    [provider.delegate filePromiseProvider:provider writePromiseToURL:url completionHandler:^(NSError* error) { failed = error != nil; }];
    EXPECT_FALSE(failed);
    EXPECT_TRUE([[NSData dataWithContentsOfURL:url] isEqualToData:[NSData dataWithBytes:"hi" length:2]]);
    [NSFileManager.defaultManager removeItemAtURL:url error:nil];
}

TEST(MacDragDrop, ADragThatCannotStartReportsNoneAndADestroyedSourceIsLeftAlone) {
    Fixture f;
    f.inner->setDragSource(std::make_unique<newui::DropSource>());
    newui::DropSource& source = *f.inner->dragSource();
    std::weak_ptr<const void> alive = source.lifetime();
    int completions = 0;
    newui::DropEffect effect = newui::DropEffect::Copy;
    source.onProvideText.add([](newui::DropSource&, std::u16string& text) {
        text = u"x";
        return newui::SyncReturn::Handled;
    });
    source.onDragComplete.add([&](newui::DropSource&, newui::DropEffect result) {
        ++completions;
        effect = result;
        return newui::SyncReturn::Handled;
    });
    // No mouse event is being processed, so AppKit has nothing to start a session from.
    auto mouse = [&](NSEventType type, float x, float y) {
        NSPoint at = [f.view() convertPoint:NSMakePoint(x / f.scale, y / f.scale) toView:nil];
        [f.window() sendEvent:[NSEvent mouseEventWithType:type location:at modifierFlags:0 timestamp:0
                                             windowNumber:f.window().windowNumber context:nil eventNumber:0 clickCount:1 pressure:1]];
    };
    mouse(NSEventTypeLeftMouseDown, 40, 60);
    mouse(NSEventTypeLeftMouseDragged, 60, 60);
    mouse(NSEventTypeLeftMouseUp, 60, 60);
    EXPECT_EQ(completions, 1);
    EXPECT_EQ(effect, newui::DropEffect::None);

    f.inner->setDragSource(nullptr);
    EXPECT_TRUE(alive.expired());
}

TEST(MacDragDrop, DroppedPathsConvertToUtf8AndBack) {
    const std::string utf8 = "/tmp/h\xC3\xA9 \xF0\x9F\x98\x80.txt";
    const std::wstring wide = newui::utf8ToWide(utf8);
    EXPECT_EQ(wide.size(), std::string("/tmp/he x.txt").size());
    EXPECT_EQ(newui::wideToUtf8(wide), utf8);
}

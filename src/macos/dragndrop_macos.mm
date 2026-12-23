// Incoming drags are read off the drag's NSPasteboard and handed to the shared routing (drop_routing.h). Outgoing virtual
// files are NSFilePromiseProviders: the destination (Finder, Mail, ...) asks for each to be written where it wants it.
// TODO(macport): accepting other apps' file promises (NSFilePromiseReceiver: Photos, Mail).
#include "dragndrop.h"
#include "../drop_routing.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

@interface NUIFilePromise : NSObject <NSFilePromiseProviderDelegate>
@property (nonatomic, copy) NSString* fileName;
@property (nonatomic, strong) NSData* contents;
@end

@implementation NUIFilePromise

- (NSString*)filePromiseProvider:(NSFilePromiseProvider*)provider fileNameForType:(NSString*)type {
    return self.fileName;
}

- (void)filePromiseProvider:(NSFilePromiseProvider*)provider
          writePromiseToURL:(NSURL*)url
          completionHandler:(void (^)(NSError*))completion {
    NSError* error = nil;
    [self.contents writeToURL:url options:NSDataWritingAtomic error:&error];
    completion(error);
}

@end

namespace newui {

    namespace detail {

        namespace {

            NSDictionary* fileUrlsOnly() { return @{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }; }

            NSArray<NSURL*>* fileUrls(NSPasteboard* board) {
                return [board readObjectsForClasses:@[ NSURL.class ] options:fileUrlsOnly()];
            }

            bool readFiles(NSPasteboard* board, std::vector<std::wstring>& paths) {
                for (NSURL* url in fileUrls(board)) {
                    NSData* utf32 = [url.path dataUsingEncoding:NSUTF32LittleEndianStringEncoding];
                    paths.emplace_back(static_cast<const wchar_t*>(utf32.bytes), utf32.length / sizeof(wchar_t));
                }
                return !paths.empty();
            }

            bool readImage(NSPasteboard* board, BLImage& image) {
                NSData* png = [board dataForType:NSPasteboardTypePNG];
                if (png == nil) {
                    NSData* tiff = [board dataForType:NSPasteboardTypeTIFF];  // what many apps offer
                    png = tiff == nil ? nil
                        : [[NSBitmapImageRep imageRepWithData:tiff] representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
                }
                return png != nil && image.read_from_data(png.bytes, png.length) == BL_SUCCESS;
            }

            // A dragged file also offers its name as text and possibly its icon as a picture; on Windows it offers neither.
            DropOffer offerOf(NSPasteboard* board, std::u16string& text) {
                DropOffer offer;
                offer.files = [board canReadObjectForClasses:@[ NSURL.class ] options:fileUrlsOnly()];
                if (offer.files) {
                    return offer;
                }
                offer.image = [board availableTypeFromArray:@[ NSPasteboardTypePNG, NSPasteboardTypeTIFF ]] != nil;
                if (NSString* string = [board stringForType:NSPasteboardTypeString]) {
                    text.assign(string.length, u'\0');
                    [string getCharacters:reinterpret_cast<unichar*>(text.data()) range:NSMakeRange(0, string.length)];
                    offer.text = &text;
                }
                return offer;
            }

            bool allowsCopy(id<NSDraggingInfo> drag) {
                return (drag.draggingSourceOperationMask & NSDragOperationCopy) != 0;
            }

            // The name is the app's, but it must stay a name: no directories.
            NSString* safeFileName(const std::wstring& name) {
                NSString* string = [[NSString alloc] initWithBytes:name.data() length:name.size() * sizeof(wchar_t)
                                                          encoding:NSUTF32LittleEndianStringEncoding];
                NSString* last = string.lastPathComponent;
                if (last.length == 0 || [last isEqualToString:@"/"] || [last isEqualToString:@"."] || [last isEqualToString:@".."]) {
                    return @"untitled";
                }
                return last;
            }

            NSDraggingItem* itemFor(id<NSPasteboardWriting> writer, NSImage* image, NSPoint at) {
                NSDraggingItem* item = [[NSDraggingItem alloc] initWithPasteboardWriter:writer];
                [item setDraggingFrame:NSMakeRect(at.x, at.y, image.size.width, image.size.height) contents:image];
                return item;
            }

            NSImage* textImage(NSString* text) {
                NSString* line = [[text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]
                    componentsJoinedByString:@" "];
                if (line.length > 40) {
                    line = [[line substringToIndex:[line rangeOfComposedCharacterSequenceAtIndex:40].location]
                        stringByAppendingString:@"\u2026"];
                }
                NSDictionary* attributes = @{ NSFontAttributeName : [NSFont systemFontOfSize:NSFont.systemFontSize],
                                              NSForegroundColorAttributeName : NSColor.labelColor };
                const NSSize size = [line sizeWithAttributes:attributes];
                return [NSImage imageWithSize:NSMakeSize(ceil(size.width) + 8, ceil(size.height) + 4) flipped:YES
                              drawingHandler:^BOOL(NSRect bounds) {
                    [[NSColor.windowBackgroundColor colorWithAlphaComponent:0.85] setFill];
                    [[NSBezierPath bezierPathWithRoundedRect:bounds xRadius:4 yRadius:4] fill];
                    [line drawAtPoint:NSMakePoint(4, 2) withAttributes:attributes];
                    return YES;
                }];
            }

        }

        NSArray<NSPasteboardType>* draggedTypes() {
            return @[ NSPasteboardTypeFileURL, NSPasteboardTypePNG, NSPasteboardTypeTIFF, NSPasteboardTypeString ];
        }

        NSDragOperation updateIncomingDrag(RootView& rootView, id<NSDraggingInfo> drag, const Point& clientPt, View*& hoverView) {
            std::u16string text;
            const DropOffer offer = offerOf(drag.draggingPasteboard, text);
            const bool accepted = updateDropHover(rootView, clientPt, offer, hoverView);
            return accepted && allowsCopy(drag) ? NSDragOperationCopy : NSDragOperationNone;
        }

        bool performIncomingDrop(RootView& rootView, id<NSDraggingInfo> drag, const Point& clientPt, View*& hoverView) {
            NSPasteboard* board = drag.draggingPasteboard;
            std::u16string text;
            const DropOffer offer = offerOf(board, text);
            DropPayload payload;
            payload.files = [board](std::vector<std::wstring>& paths) { return readFiles(board, paths); };
            payload.image = [board](BLImage& image) { return readImage(board, image); };
            return performDrop(rootView, clientPt, offer, payload, allowsCopy(drag), hoverView);
        }

        NSArray<NSDraggingItem*>* draggingItems(const std::vector<VirtualFile>& files, const std::u16string& text,
                                                bool providingFiles, NSPoint at) {
            NSMutableArray<NSDraggingItem*>* items = [NSMutableArray array];
            if (!providingFiles) {
                NSString* string = [NSString stringWithCharacters:reinterpret_cast<const unichar*>(text.data()) length:text.size()];
                if (string.length > 0) {
                    [items addObject:itemFor(string, textImage(string), at)];
                }
                return items;
            }
            for (const VirtualFile& file : files) {
                NUIFilePromise* promise = [NUIFilePromise new];
                promise.fileName = safeFileName(file.fileName);
                promise.contents = [NSData dataWithBytes:file.contents.data() length:file.contents.size()];
                UTType* type = [UTType typeWithFilenameExtension:promise.fileName.pathExtension] ?: UTTypeData;
                // Promises are for bytes: a type that claims to be a folder (".app", ...) is refused.
                if (![type conformsToType:UTTypeData]) {
                    type = UTTypeData;
                }
                NSFilePromiseProvider* provider = [[NSFilePromiseProvider alloc] initWithFileType:type.identifier delegate:promise];
                provider.userInfo = promise;  // the delegate property is weak
                [items addObject:itemFor(provider, [NSWorkspace.sharedWorkspace iconForContentType:type], at)];
            }
            return items;
        }

    }

}

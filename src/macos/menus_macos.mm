// The macOS half of the menus. ContextMenu builds an NSMenu from a MenuItem's children, and a MenuBar - hidden in its window -
// is published to the global menu bar, following whichever window is active. Menus are rebuilt from the model as they open, so
// checks and enabled states are current, as they are on Windows. An item's "Ctrl+X" shortcut text becomes its Command-X key
// equivalent, which AppKit then handles.
// TODO(macport): item icons (MenuItem::bitmap()) and owner-drawn items show as plain titles.
#import <AppKit/AppKit.h>

#include "newui/menus.h"
#include "newui/rootview.h"
#include "../menus_platform.h"
#include "coordinates.h"
#include "mainmenu.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace newui {

    namespace {

        NSString* toNSString(const std::string& s) {
            return [NSString stringWithUTF8String:s.c_str()] ?: @"";
        }

        // MenuItem::ownerMenu_ can outlive the menu it names (Win32 ignores a dead HMENU; a dead NSMenu* would crash), so
        // it holds a number that is looked up here instead.
        NSMapTable<NSNumber*, NSMenu*>* liveMenus() {
            static NSMapTable<NSNumber*, NSMenu*>* table = [NSMapTable strongToWeakObjectsMapTable];
            return table;
        }

        NativeMenuHandle registerMenu(NSMenu* menu) {
            static std::uintptr_t next = 0;
            [liveMenus() setObject:menu forKey:@(++next)];
            return reinterpret_cast<NativeMenuHandle>(next);
        }

        NSMenuItem* itemWithCommand(NativeMenuHandle handle, std::uint32_t commandId) {
            NSMenu* menu = [liveMenus() objectForKey:@(reinterpret_cast<std::uintptr_t>(handle))];
            return commandId == 0 ? nil : [menu itemWithTag:commandId];
        }

        // "Ctrl+Shift+S" -> Command-Shift-S.
        void applyShortcut(NSMenuItem* item, const std::string& shortcut) {
            if (shortcut.empty()) {
                return;
            }
            NSString* text = toNSString(shortcut);
            NSEventModifierFlags modifiers = 0;
            NSString* key = nil;
            for (NSString* part in [text componentsSeparatedByString:@"+"]) {
                NSString* name = part.lowercaseString;
                if ([name isEqualToString:@"ctrl"] || [name isEqualToString:@"cmd"]) {
                    modifiers |= NSEventModifierFlagCommand;
                } else if ([name isEqualToString:@"shift"]) {
                    modifiers |= NSEventModifierFlagShift;
                } else if ([name isEqualToString:@"alt"] || [name isEqualToString:@"option"]) {
                    modifiers |= NSEventModifierFlagOption;
                } else if (name.length > 0) {
                    key = name;
                }
            }
            if (key == nil && [text hasSuffix:@"++"]) {
                key = @"+";
            }

            unichar special = 0;
            if ([key isEqualToString:@"del"] || [key isEqualToString:@"delete"]) special = NSDeleteFunctionKey;
            else if ([key isEqualToString:@"backspace"]) special = NSBackspaceCharacter;
            else if ([key isEqualToString:@"enter"]) special = NSCarriageReturnCharacter;
            else if ([key isEqualToString:@"tab"]) special = NSTabCharacter;
            else if ([key isEqualToString:@"esc"] || [key isEqualToString:@"escape"]) special = 0x1B;
            else if (key.length > 1 && [key hasPrefix:@"f"]) {
                const int number = [key substringFromIndex:1].intValue;
                if (number >= 1 && number <= 12) special = static_cast<unichar>(NSF1FunctionKey + number - 1);
            }

            if (special != 0) {
                key = [NSString stringWithCharacters:&special length:1];
            }
            if (key.length == 1) {
                item.keyEquivalent = key;
                item.keyEquivalentModifierMask = modifiers;
            }
        }

        // Exposes the protected build half of ContextMenu.
        struct NativeMenu : ContextMenu {
            using ContextMenu::buildNativeMenu;
            NSMenu* menu() const { return (__bridge NSMenu*)handle(); }
        };

    }

}

// Receives the chosen item of every menu built here.
@interface NUIMenuTarget : NSObject
@property (nonatomic, assign) std::uint32_t chosen;  // of the popup being tracked
- (void)popupItem:(NSMenuItem*)item;
- (void)barItem:(NSMenuItem*)item;
@end

// Refills one top-level menu from the model just before it opens (or before its key equivalents are searched).
@interface NUIMenuFiller : NSObject <NSMenuDelegate>
@end

namespace newui {

    namespace {

        NUIMenuTarget* menuTarget() {
            static NUIMenuTarget* target = [NUIMenuTarget new];
            return target;
        }

        // The ContextMenus behind the global bar, one per top-level menu: they hold the command ids of what is shown.
        std::vector<std::unique_ptr<NativeMenu>>& barMenus() {
            static std::vector<std::unique_ptr<NativeMenu>> menus;
            return menus;
        }

        NSString* applicationName = @"";
        NUIMenuFiller* menuFiller = nil;
        bool refreshPending = false;

        MenuBar* findMenuBar(View& view) {
            for (SubView* child : view.childViews()) {
                if (auto* bar = dynamic_cast<MenuBar*>(child)) {
                    return bar;
                }
                if (MenuBar* bar = findMenuBar(*child)) {
                    return bar;
                }
            }
            return nullptr;
        }

        // The MenuBar of the active window - looked up every time, so nothing here can point at a destroyed one.
        MenuBar* activeMenuBar() {
            NSMutableArray<NSWindow*>* candidates = [NSMutableArray array];
            if (NSApp.keyWindow != nil) [candidates addObject:NSApp.keyWindow];
            if (NSApp.mainWindow != nil) [candidates addObject:NSApp.mainWindow];
            for (NSWindow* window in NSApp.orderedWindows) {
                if (window.visible) [candidates addObject:window];
            }
            for (NSWindow* window in candidates) {
                if (window.contentView == nil) continue;
                if (RootView* root = RootView::fromWindow((__bridge void*)window.contentView)) {
                    if (MenuBar* bar = findMenuBar(*root)) {
                        return bar;
                    }
                }
            }
            return nullptr;
        }

        NSString* const kModelItem = @"org.newui.menu";  // marks what came from a MenuItem

        // Builds the model's menu afresh and moves its items into the NSMenu that is on the bar, leaving alone whatever
        // AppKit added there itself (dictation, the emoji palette, ...).
        void fill(NSMenu* shown, NativeMenu& builder, MenuItem& top) {
            builder.buildNativeMenu(top);
            NSMenu* built = builder.menu();
            for (NSInteger i = shown.numberOfItems - 1; i >= 0; --i) {
                if ([[shown itemAtIndex:i].identifier isEqualToString:kModelItem]) {
                    [shown removeItemAtIndex:i];
                }
            }
            NSInteger at = 0;
            while (built.numberOfItems > 0) {
                NSMenuItem* item = [built itemAtIndex:0];
                [built removeItemAtIndex:0];
                if (item.action == @selector(popupItem:)) {
                    item.action = @selector(barItem:);
                    item.representedObject = [NSValue valueWithPointer:&builder];
                } else if (item.submenu != nil) {
                    NSMutableArray<NSMenu*>* pending = [NSMutableArray arrayWithObject:item.submenu];
                    while (pending.count > 0) {
                        NSMenu* menu = pending.lastObject;
                        [pending removeLastObject];
                        for (NSMenuItem* nested in menu.itemArray) {
                            if (nested.submenu != nil) {
                                [pending addObject:nested.submenu];
                            } else if (nested.action == @selector(popupItem:)) {
                                nested.action = @selector(barItem:);
                                nested.representedObject = [NSValue valueWithPointer:&builder];
                            }
                        }
                    }
                }
                item.identifier = kModelItem;
                [shown insertItem:item atIndex:at++];
            }
        }

        NSMenuItem* addSubmenu(NSMenu* bar, NSMenu* menu) {
            NSMenuItem* item = [bar addItemWithTitle:menu.title action:nil keyEquivalent:@""];
            item.submenu = menu;
            return item;
        }

        NSMenu* applicationMenu() {
            NSMenu* menu = [[NSMenu alloc] init];
            [menu addItemWithTitle:[@"About " stringByAppendingString:applicationName]
                            action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
            [menu addItem:NSMenuItem.separatorItem];
            NSMenu* services = [[NSMenu alloc] initWithTitle:@"Services"];
            addSubmenu(menu, services);
            NSApp.servicesMenu = services;
            [menu addItem:NSMenuItem.separatorItem];
            [menu addItemWithTitle:[@"Hide " stringByAppendingString:applicationName] action:@selector(hide:) keyEquivalent:@"h"];
            NSMenuItem* others = [menu addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
            others.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
            [menu addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
            [menu addItem:NSMenuItem.separatorItem];
            [menu addItemWithTitle:[@"Quit " stringByAppendingString:applicationName] action:@selector(terminate:) keyEquivalent:@"q"];
            return menu;
        }

        NSMenu* windowMenu() {
            NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Window"];
            [menu addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
            [menu addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
            [menu addItem:NSMenuItem.separatorItem];
            [menu addItemWithTitle:@"Bring All to Front" action:@selector(arrangeInFront:) keyEquivalent:@""];
            return menu;
        }

        void scheduleRefresh() {
            if (menuFiller == nil || refreshPending) {
                return;
            }
            refreshPending = true;
            dispatch_async(dispatch_get_main_queue(), ^{ detail::refreshMainMenu(); });
        }

    }

    namespace detail {

        void installMainMenu(const std::string& appName) {
            applicationName = appName.empty() ? NSProcessInfo.processInfo.processName : toNSString(appName);
            if (menuFiller == nil) {
                menuFiller = [NUIMenuFiller new];
                for (NSNotificationName name in @[ NSWindowDidBecomeKeyNotification, NSWindowDidBecomeMainNotification ]) {
                    [NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:nil
                                                                usingBlock:^(NSNotification*) { scheduleRefresh(); }];
                }
            }
            refreshMainMenu();
        }

        // Order, by convention: the application menu, the app's own menus, Window, Help.
        void refreshMainMenu() {
            refreshPending = false;
            if (NSApp == nil) {
                return;
            }
            @autoreleasepool {
                NSMenu* bar = [[NSMenu alloc] init];
                addSubmenu(bar, applicationMenu());

                barMenus().clear();
                NSMenuItem* help = nil;  // added last
                bool ownWindowMenu = false;
                if (MenuBar* menuBar = activeMenuBar()) {
                    NSInteger index = 0;
                    for (MenuItem* top : menuBar->menus()) {
                        barMenus().push_back(std::make_unique<NativeMenu>());
                        NSMenu* menu = [[NSMenu alloc] initWithTitle:toNSString(stripMnemonics(top->text()))];
                        menu.autoenablesItems = NO;
                        fill(menu, *barMenus().back(), *top);
                        menu.delegate = menuFiller;
                        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:menu.title action:nil keyEquivalent:@""];
                        item.submenu = menu;
                        item.tag = index++;  // which of the model's menus, for menuNeedsUpdate:
                        if ([menu.title isEqualToString:@"Help"]) {
                            help = item;
                        } else {
                            ownWindowMenu = ownWindowMenu || [menu.title isEqualToString:@"Window"];
                            [bar addItem:item];
                        }
                    }
                }
                if (!ownWindowMenu) {
                    NSMenu* window = windowMenu();
                    addSubmenu(bar, window);
                    NSApp.windowsMenu = window;
                }
                if (help != nil) {
                    [bar addItem:help];
                }
                NSApp.helpMenu = help.submenu;
                NSApp.mainMenu = bar;
            }
        }

        bool menuBarIsNative() { return true; }

        // The bar may be half-built or half-destroyed here, so only note that the menus need another look.
        void menuBarChanged(MenuBar&) { scheduleRefresh(); }

        std::unique_ptr<ViewStyle> createMenuBarBackgroundStyle() { return std::make_unique<ViewStyle>(); }
        std::unique_ptr<ViewStyle> createMenuBarItemStyle() { return std::make_unique<ViewStyle>(); }

        void checkNativeMenuItem(NativeMenuHandle menu, std::uint32_t commandId, bool checked) {
            itemWithCommand(menu, commandId).state = checked ? NSControlStateValueOn : NSControlStateValueOff;
        }

        void enableNativeMenuItem(NativeMenuHandle menu, std::uint32_t commandId, bool enabled) {
            itemWithCommand(menu, commandId).enabled = enabled;
        }

    }

    ContextMenu::~ContextMenu() {
        if (hmenu_ != nullptr) {
            CFRelease(hmenu_);
        }
    }

    void ContextMenu::buildMenuLevel(NativeMenuHandle hmenu, MenuItem& parentItem) {
        NSMenu* menu = (__bridge NSMenu*)hmenu;
        const NativeMenuHandle key = registerMenu(menu);
        for (MenuItem* childPtr : parentItem.children_) {
            MenuItem& item = *childPtr;
            item.ownerMenu_ = key;
            item.onBeforeShow.syncCall(item);
            if (item.action() != nullptr) {
                item.action()->update();
                item.state().setEnabled(item.action()->enabled());
            }
            if (item.isSeparator()) {
                [menu addItem:NSMenuItem.separatorItem];
                continue;
            }

            NSMenuItem* native = [[NSMenuItem alloc] initWithTitle:toNSString(stripMnemonics(item.text()))
                                                           action:nil keyEquivalent:@""];
            native.enabled = item.state().isEnabled();
            native.state = item.isChecked() ? NSControlStateValueOn : NSControlStateValueOff;
            if (item.hasChildren()) {
                NSMenu* submenu = [[NSMenu alloc] initWithTitle:native.title];
                submenu.autoenablesItems = NO;
                native.submenu = submenu;
                buildMenuLevel((__bridge void*)submenu, item);
            } else {
                item.commandId_ = nextCommandId_++;
                commandMap_[item.commandId_] = &item;
                native.tag = item.commandId_;
                native.target = menuTarget();
                native.action = @selector(popupItem:);
                applyShortcut(native, item.shortcutText());
            }
            [menu addItem:native];
        }
    }

    void ContextMenu::buildNativeMenu(MenuItem& parentItem) {
        if (hmenu_ != nullptr) {
            CFRelease(hmenu_);
            hmenu_ = nullptr;
        }
        commandMap_.clear();
        nextCommandId_ = 1000;

        parentItem.onBeforeShow.syncCall(parentItem);
        NSMenu* menu = [[NSMenu alloc] init];
        menu.autoenablesItems = NO;
        hmenu_ = (void*)CFBridgingRetain(menu);
        buildMenuLevel(hmenu_, parentItem);
    }

    // screenX/screenY are device pixels from the top left of the primary screen.
    bool ContextMenu::show(NativeWindowHandle, MenuItem& parentItem, int screenX, int screenY) {
        if (NSApp == nil) {
            return false;
        }
        @autoreleasepool {
            buildNativeMenu(parentItem);
            const CGFloat scale = detail::scaleOf(NSApp.keyWindow);
            const NSPoint at = NSMakePoint(screenX / scale, detail::primaryScreenHeight() - screenY / scale);

            menuTarget().chosen = 0;
            [(__bridge NSMenu*)hmenu_ popUpMenuPositioningItem:nil atLocation:at inView:nil];  // blocks while open
            const std::uint32_t id = menuTarget().chosen;
            const bool clicked = id != 0 && dispatchCommand(id);

            CFRelease(hmenu_);
            hmenu_ = nullptr;
            return clicked;
        }
    }

}

@implementation NUIMenuTarget
- (void)popupItem:(NSMenuItem*)item {
    _chosen = static_cast<std::uint32_t>(item.tag);
}
- (void)barItem:(NSMenuItem*)item {
    auto* menu = static_cast<newui::ContextMenu*>([item.representedObject pointerValue]);
    const auto& menus = newui::barMenus();
    const bool alive = std::any_of(menus.begin(), menus.end(), [menu](const auto& m) { return m.get() == menu; });
    if (alive) {
        menu->dispatchCommand(static_cast<std::uint32_t>(item.tag));
    }
}
@end

@implementation NUIMenuFiller
- (void)menuNeedsUpdate:(NSMenu*)shown {
    const NSInteger item = [NSApp.mainMenu indexOfItemWithSubmenu:shown];
    newui::MenuBar* bar = newui::activeMenuBar();
    if (item < 0 || bar == nullptr) {
        return;
    }
    const auto index = static_cast<std::size_t>([NSApp.mainMenu itemAtIndex:item].tag);
    if (index < bar->menus().size() && index < newui::barMenus().size()) {
        newui::fill(shown, *newui::barMenus()[index], *bar->menus()[index]);
    }
}
@end

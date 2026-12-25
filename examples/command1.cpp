// Demonstrates the CommandId/Action/CommandTable responder-chain command
// dispatch added to View/RootView (see command.h, action.h) - a UIKit-
// responder-chain-inspired mechanism, deliberately narrower than UIKit's
// full event-bubbling chain: just validated focus transfer
// (canResignFocus()/canBecomeFocused()) plus a chain-walked "does whatever
// is focused answer this command" query (RootView::canPerformCommand()/
// performCommand()).
//
// Two NoteField "documents" sit side by side, each with its own Lock
// toggle. A single File/Edit MenuBar at the top has one Copy and one
// Paste item, wired generically against RootView - not against either
// NoteField by name - via commands::copy/commands::paste. Click into
// either NoteField, then use Edit > Copy/Paste (or Ctrl+C/Ctrl+V, wired as
// real hotkeys on the same Action objects): the *same* menu items work
// correctly no matter which NoteField is currently focused, because the
// menu never has to know which concrete control that is - it just asks
// RootView. Checking a NoteField's Lock toggle makes that NoteField
// refuse to give up focus (canResignFocus() returns false) until
// unlocked - try clicking the other NoteField while locked.
//
// Right-click a NoteField for its context menu (ContextMenu, menus.h): the
// same Copy/Paste Actions, a Lock check item, and an Insert submenu.

#include "newui/newui.h"
#ifdef _WIN32
#include "newui/win32/winheaders.h"
#include "newui/win32/nativehandles.h"
#endif
#include "newui/action.h"
#include "newui/application.h"
#include "newui/color.h"
#include "newui/command.h"
#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/keyboard_constants.h"
#include "newui/layout.h"
#include "newui/menus.h"
#include "newui/mouse_constants.h"
#include "newui/rootview.h"
#include "newui/runloop.h"
#include "newui/subview.h"
#include "newui/uicolormanager.h"
#include "newui/uiinputmanager.h"
#include "newui/view.h"
#include "newui/viewstyle.h"

#ifdef NEWUI_EXAMPLE_AUTOMATION
#include "newui/automation.h"
#endif

#include <cstdio>
#include <functional>
#include <iostream>
#include <memory>
#include <string>

namespace {

newui::Frame* g_demoFrame = nullptr;

newui::SyncReturn FrameClosed(newui::Frame& frame) {
    printf("Frame (%p) closed, exiting application.\n", &frame);
    return newui::SyncReturn::Handled;
}

// A focusable "document" - just enough of one to make Copy/Paste mean
// something (a plain std::string caption, no real text editing). Draws
// itself via a LabelStyle it owns directly (same approach controls1.cpp's
// MakeLabel() uses for a static caption; NoteField's own text changes
// after construction, unlike MakeLabel's, so it keeps the LabelStyle
// pointer around to mutate later instead of just setting it once).
//
// Registers its own Copy/Paste Actions into a CommandTable (command.h) -
// this is the only place that knows NoteField exists at all. RootView's
// chain walk (canPerformCommand()/performCommand(), rootview.h) and the
// Edit menu built in main() both go through CommandId alone.
class NoteField : public newui::SubView {
public:
    explicit NoteField(std::string* clipboard, std::string label)
        : clipboard_(clipboard), label_(std::move(label)),
          copyAction_(newui::commands::copy, "Copy"),
          pasteAction_(newui::commands::paste, "Paste") {
        auto style = std::make_unique<newui::LabelStyle>();
        labelStyle_ = style.get();
        labelStyle_->setTextColor(newui::UIColorManager::colorFor(newui::UIColorRole::WindowText));
        setStyle(std::move(style));
        setVisible(true);
        setAcceptsFocus(true);  // a plain SubView doesn't: without it no click focuses a note, and Copy/Paste stay disabled
        setDesiredSize(newui::Size(0.0f, 60.0f));
        setLayoutParams(std::make_unique<newui::FlexLayoutParams>(1.0f));

        copyAction_.onActionUpdated.add([this](newui::Action&, bool& enabled) {
            enabled = !text_.empty();
            return newui::SyncReturn::Handled;
        });
        copyAction_.onActionPerformed.add([this](newui::Action&) {
            *clipboard_ = text_;
            printf("Copy: \"%s\" <- %s\n", clipboard_->c_str(), label_.c_str());
            fflush(stdout);
            return newui::SyncReturn::Handled;
        });

        pasteAction_.onActionUpdated.add([this](newui::Action&, bool& enabled) {
            enabled = !clipboard_->empty();
            return newui::SyncReturn::Handled;
        });
        pasteAction_.onActionPerformed.add([this](newui::Action&) {
            setText(*clipboard_);
            printf("Paste: %s <- \"%s\"\n", label_.c_str(), text_.c_str());
            fflush(stdout);
            return newui::SyncReturn::Handled;
        });

        commands_.add(copyAction_);
        commands_.add(pasteAction_);

        onGotFocus.add(this, &NoteField::handleGotFocus);
        onLostFocus.add(this, &NoteField::handleLostFocus);
        buildContextMenu();

        // Sets labelStyle_'s background for the very first paint, not
        // just on a later focus/lock change - an opaque fill is needed
        // unconditionally (see controls1.cpp's MakeLabel() comment on
        // why), and this is the only place besides
        // handleGotFocus()/handleLostFocus()/setLocked() that never ran
        // updateBackground() at all before the first repaint.
        updateBackground();
        setText("");
    }

    void setText(std::string text) {
        text_ = std::move(text);
        labelStyle_->setText(label_ + ": " + (text_.empty() ? "(empty)" : text_));
        style().markDirty();
    }

    void setLocked(bool locked) {
        locked_ = locked;
        updateBackground();
    }

    bool canPerformCommand(const newui::CommandId& cmd) const override {
        return commands_.canPerform(cmd);
    }
    void performCommand(const newui::CommandId& cmd) override {
        commands_.perform(cmd);
    }

    bool canResignFocus() const override {
        return !locked_;
    }

    // The context menu's Lock item asks for this; main() keeps the Lock checkbox in step.
    std::function<void(bool)> onLockRequested;

private:
    // Built once, owned by the note; a ContextMenu shows it on each right-click. Its Copy/Paste items share this
    // note's own Actions, so they are enabled exactly when the commands would do something.
    void buildContextMenu() {
        contextMenu_ = createOwned<newui::MenuItem>();
        newui::MenuItem* copy = contextMenu_->addChild(new newui::MenuItem("&Copy"));
        copy->setShortcutText("Ctrl+C");
        copy->setAction(&copyAction_);
        copy->onClick.add([this](newui::MenuItem&) {
            commands_.perform(newui::commands::copy);
            return newui::SyncReturn::Handled;
        });
        newui::MenuItem* paste = contextMenu_->addChild(new newui::MenuItem("&Paste"));
        paste->setShortcutText("Ctrl+V");
        paste->setAction(&pasteAction_);
        paste->onClick.add([this](newui::MenuItem&) {
            commands_.perform(newui::commands::paste);
            return newui::SyncReturn::Handled;
        });
        contextMenu_->addChild(newui::MenuItem::Separator());
        lockItem_ = contextMenu_->addChild(new newui::MenuItem("&Lock"));
        lockItem_->onClick.add([this](newui::MenuItem&) {
            if (onLockRequested) {
                onLockRequested(!locked_);
            } else {
                setLocked(!locked_);
            }
            return newui::SyncReturn::Handled;
        });
        newui::MenuItem* insert = contextMenu_->addChild(new newui::MenuItem("&Insert"));
        for (const char* phrase : { "Hello", "Goodbye" }) {
            insert->addChild(new newui::MenuItem(phrase))->onClick.add([this, phrase](newui::MenuItem&) {
                setText(phrase);
                return newui::SyncReturn::Handled;
            });
        }
        onMouseDown.add([this](newui::View&, const newui::Point& at, std::uint32_t buttons, std::uint32_t) {
            if ((buttons & newui::mbmRightButton) == 0) {
                return newui::SyncReturn::Ignored;
            }
            showContextMenu(at);
            return newui::SyncReturn::Handled;
        });
    }

    void showContextMenu(const newui::Point& at) {
        newui::RootView* root = rootView();
        newui::Frame* frame = root != nullptr ? root->getFrame() : nullptr;
        if (frame == nullptr || frame->frameHandle() == nullptr) {
            return;
        }
        lockItem_->setChecked(locked_);
        // On the frame's window, as MenuBar does (menus.cpp): Windows' TrackPopupMenu needs the top-level window.
        const newui::Point screen = root->localToScreen(root->accumulatedOffset(this) + at);
        newui::ContextMenu menu;
        menu.show(frame->frameHandle(), *contextMenu_, int(screen.x), int(screen.y));
    }

    void updateBackground() {
        newui::UIColorRole role = locked_ ? newui::UIColorRole::ControlBorder
                                           : (isFocused_ ? newui::UIColorRole::HighlightBackground
                                                          : newui::UIColorRole::WindowBackground);
        labelStyle_->setBackgroundColor(newui::UIColorManager::colorFor(role));
        style().markDirty();
    }

    newui::SyncReturn handleGotFocus(newui::View&) {
        isFocused_ = true;
        updateBackground();
        return newui::SyncReturn::Handled;
    }

    newui::SyncReturn handleLostFocus(newui::View&) {
        isFocused_ = false;
        updateBackground();
        return newui::SyncReturn::Handled;
    }

    std::string* clipboard_;
    std::string label_;
    std::string text_;
    bool locked_ = false;
    bool isFocused_ = false;
    newui::LabelStyle* labelStyle_ = nullptr;
    newui::Action copyAction_;
    newui::Action pasteAction_;
    newui::CommandTable commands_;
    newui::MenuItem* contextMenu_ = nullptr;
    newui::MenuItem* lockItem_ = nullptr;
};

}  // namespace

int main(int argc, char** argv) {
    std::cout << "newui " << newui::version() << " - command dispatch example\n";
    std::cout << "Click a note, then Edit > Copy/Paste (or Ctrl+C/Ctrl+V) - works on\n";
    std::cout << "whichever note is focused without the menu knowing which one that is.\n";
    std::cout << "Check a note's Lock box to see canResignFocus() veto a focus change.\n";

    newui::Frame frame;
    g_demoFrame = &frame;

    newui::Application& app = newui::Application::instance();
    app.setName("command1");
    app.setFrame(&frame);

    frame.setTitle("Command Dispatch Example");
    frame.setBounds(newui::Rect(10, 10, 640, 320));
    frame.onClosed += FrameClosed;

    newui::RootView& root = frame.rootView();
    root.style().setBackgroundColor(newui::UIColorManager::colorFor(newui::UIColorRole::WindowBackground));

    auto rootLayout = std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical);
    rootLayout->setSpacing(10.0f);
    rootLayout->setPadding(16.0f);
    root.setLayout(std::move(rootLayout));

    // One Action per command, shared by both entry points below (the
    // menu item and the Ctrl+C/Ctrl+V hotkey) - onActionUpdated re-runs
    // canPerformCommand() fresh, both right before the Edit menu opens
    // (MenuItem::setAction() below, plus the ContextMenu::buildMenuLevel()
    // call in menus.cpp that fires it) and whenever anything else asks
    // enabled(), so grayed-out-or-not always matches whatever's actually
    // focused right now. onActionPerformed drives the exact same
    // RootView::performCommand() call either way.
    newui::Action copyAction(newui::commands::copy, "Copy");
    copyAction.setHotkey(newui::vkLetterC, newui::kmCtrl);
    copyAction.onActionUpdated.add([&root](newui::Action&, bool& enabled) {
        enabled = root.canPerformCommand(newui::commands::copy);
        return newui::SyncReturn::Handled;
    });
    copyAction.onActionPerformed.add([&root](newui::Action&) {
        root.performCommand(newui::commands::copy);
        return newui::SyncReturn::Handled;
    });
    newui::UIInputManager::instance().registerAction(&copyAction);

    newui::Action pasteAction(newui::commands::paste, "Paste");
    pasteAction.setHotkey(newui::vkLetterV, newui::kmCtrl);
    pasteAction.onActionUpdated.add([&root](newui::Action&, bool& enabled) {
        enabled = root.canPerformCommand(newui::commands::paste);
        return newui::SyncReturn::Handled;
    });
    pasteAction.onActionPerformed.add([&root](newui::Action&) {
        root.performCommand(newui::commands::paste);
        return newui::SyncReturn::Handled;
    });
    newui::UIInputManager::instance().registerAction(&pasteAction);

    // Menu bar - one File > Exit, one Edit > Copy/Paste. The Edit items
    // are wired only against RootView and CommandId (via copyAction/
    // pasteAction above), never against a NoteField directly.
    std::vector<newui::MenuItem*> menuItems;

    auto* fileMenu = new newui::MenuItem("File");
    fileMenu->addChild(new newui::MenuItem("Exit"))->onClick.add(
        [](newui::MenuItem&) {
#ifdef _WIN32
            if (g_demoFrame != nullptr && newui::win32::toHWND(g_demoFrame->frameHandle()) != nullptr) {
                ::SendMessageW(newui::win32::toHWND(g_demoFrame->frameHandle()), WM_CLOSE, 0, 0);
            }
#else
            newui::Application::instance().runLoop().quit();
#endif
            return newui::SyncReturn::Handled;
        });
    menuItems.push_back(fileMenu);

    auto* editMenu = new newui::MenuItem("Edit");
    newui::MenuItem* copyItem = editMenu->addChild(new newui::MenuItem("Copy"));
    copyItem->setShortcutText("Ctrl+C");
    // setAction() is what makes this item's enabled/grayed-out state
    // track copyAction.onActionUpdated automatically (see the
    // ContextMenu::buildMenuLevel() comment, menus.cpp) - onClick still
    // has to be wired separately, setAction() alone doesn't do that.
    copyItem->setAction(&copyAction);
    copyItem->onClick.add([&root](newui::MenuItem&) {
        root.performCommand(newui::commands::copy);
        return newui::SyncReturn::Handled;
    });
    newui::MenuItem* pasteItem = editMenu->addChild(new newui::MenuItem("Paste"));
    pasteItem->setShortcutText("Ctrl+V");
    pasteItem->setAction(&pasteAction);
    pasteItem->onClick.add([&root](newui::MenuItem&) {
        root.performCommand(newui::commands::paste);
        return newui::SyncReturn::Handled;
    });
    menuItems.push_back(editMenu);

    auto* menuBar = new newui::MenuBar();
    menuBar->setName("menuBar");
    menuBar->setMenuItems(menuItems);
    menuBar->setLayoutParams(std::make_unique<newui::FlexLayoutParams>(0.0f));
    root.addChild(menuBar);

    auto* instructions = new newui::SubView();
    instructions->setVisible(true);
    auto instructionsStyle = std::make_unique<newui::LabelStyle>();
    instructionsStyle->setText("Click a note below, then Edit > Copy/Paste (or Ctrl+C/Ctrl+V). Lock a note to veto focus leaving it.");
    instructionsStyle->setTextColor(newui::UIColorManager::colorFor(newui::UIColorRole::WindowText));
    instructionsStyle->setBackgroundColor(newui::UIColorManager::colorFor(newui::UIColorRole::WindowBackground));
    instructions->setStyle(std::move(instructionsStyle));
    instructions->setDesiredSize(newui::Size(0.0f, 20.0f));
    root.addChild(instructions);

    std::string clipboard;

    auto* notesRow = new newui::SubView();
    notesRow->setVisible(true);
    auto notesRowLayout = std::make_unique<newui::FlexLayout>(newui::Orientation::Horizontal);
    notesRowLayout->setSpacing(16.0f);
    notesRow->setLayout(std::move(notesRowLayout));
    notesRow->setLayoutParams(std::make_unique<newui::FlexLayoutParams>(1.0f));
    root.addChild(notesRow);

    const char* seedText[2] = {"First note's text", ""};
    NoteField* firstNote = nullptr;
    for (int i = 0; i < 2; ++i) {
        auto* column = new newui::SubView();
        column->setVisible(true);
        auto columnLayout = std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical);
        columnLayout->setSpacing(6.0f);
        column->setLayout(std::move(columnLayout));
        column->setLayoutParams(std::make_unique<newui::FlexLayoutParams>(1.0f));
        notesRow->addChild(column);

        auto* lockRow = new newui::SubView();
        lockRow->setVisible(true);
        lockRow->setDesiredSize(newui::Size(0.0f, 20.0f));
        auto lockRowLayout = std::make_unique<newui::FlexLayout>(newui::Orientation::Horizontal);
        lockRowLayout->setSpacing(6.0f);
        lockRow->setLayout(std::move(lockRowLayout));
        column->addChild(lockRow);

        auto* note = new NoteField(&clipboard, i == 0 ? "Note 1" : "Note 2");
        note->setName(i == 0 ? "note1" : "note2");
        note->setText(seedText[i]);
        if (i == 0) {
            firstNote = note;
        }

        auto* lockToggle = new newui::Toggle();
        lockToggle->setName(i == 0 ? "lock1" : "lock2");
        lockToggle->setDesiredSize(newui::Size(16.0f, 16.0f));
        lockToggle->onCheckedChanged.add([&root, note](newui::Toggle& sender) {
            note->setLocked(sender.isChecked());
            // Clicking the checkbox itself already moved focus onto it
            // (RootView::mouseDown() unconditionally focuses whatever it
            // hit, before this onCheckedChanged even fires) - re-focus
            // note now that it's actually locked, or canResignFocus()
            // would have nothing left to protect: the checkbox, not
            // note, would be focusedSubView_ by the time anything tried
            // to click away.
            root.setFocusedSubView(note);
            return newui::SyncReturn::Handled;
        });
        lockRow->addChild(lockToggle);
        note->onLockRequested = [lockToggle, note](bool locked) {
            lockToggle->setChecked(locked);
            note->setLocked(locked);
        };

        auto* lockLabel = new newui::Label();
        lockLabel->setText("Lock");
        lockLabel->setDesiredSize(newui::Size(60.0f, 20.0f));
        lockRow->addChild(lockLabel);

        column->addChild(note);
    }

    // Starts with something focused, both so the window is immediately
    // usable (no unexplained "nothing happens" first click) and so the
    // Edit menu's Copy/Paste enabled state has something real to
    // reflect the very first time it's opened.
    root.setFocusedSubView(firstNote);

#ifdef NEWUI_EXAMPLE_AUTOMATION
    // `command1 --automation <name>` serves the window to a GUI test driver (automation.md; examples/tests/gui).
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--automation") {
            newui::Automation::expose(root);
            newui::Automation::start(argv[i + 1], app.runLoop());
        }
    }
#else
    (void)argc;
    (void)argv;
#endif
    app.run();
#ifdef NEWUI_EXAMPLE_AUTOMATION
    newui::Automation::stop();
#endif

    return 0;
}

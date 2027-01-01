#include "newui/dialogs.h"
#include "newui/win32/winheaders.h"
#include "newui/reflectionio.h"
#include "newui/rootview.h"
#include "newui/subview.h"
#include "newui/win32/nativehandles.h"

#include "watched.h"

#include <json5/json5.hpp>
#include <json5/json5_input.hpp>

#include <gtest/gtest.h>

// Dialog composes a Frame (see dialogs.h's class comment). A Dialog that
// is never shown - like a Frame that is never initialize()'d - is safe to
// destroy normally (see Frame::~Frame() in frame.cpp): it only throws
// over a *live* window whose rootView_ was never torn down through
// WM_DESTROY, not over one that was simply never created. None of the
// tests below ever call show()/showModal() successfully (the only paths
// that create a live window - and showModal()'s blocking native message
// loop, plus every native common/message-box dialog in dialogs.h, isn't
// unit-testable at all: same reasoning ContextMenu::show() gets in
// test_menus.cpp), so every Dialog here is a plain stack value.

TEST(Dialog, TitleAndBoundsForwardToUnderlyingFrame) {
    newui::Dialog dialog;
    dialog.setTitle("Preferences");
    dialog.setBounds(newui::Rect(10, 20, 400, 300));

    EXPECT_EQ(dialog.getTitle(), "Preferences");
    EXPECT_EQ(dialog.getBounds(), newui::Rect(10, 20, 400, 300));
}

TEST(Dialog, StartsUnclosedWithNoResult) {
    newui::Dialog dialog;

    EXPECT_FALSE(dialog.isClosed());
    EXPECT_EQ(dialog.result(), newui::DialogResult::None);
    EXPECT_EQ(dialog.dialogHandle(), nullptr);
}

TEST(Dialog, EveryFileDialogIsAnnouncedAndAListenerCanKeepItClosed) {
    using Kind = newui::FileDialogRequest::Kind;
    std::vector<Kind> kinds;
    std::vector<std::string> titles;
    newui::Connection connection = newui::Dialog::onFileDialogOpening().add([&](newui::FileDialogRequest& request) {
        kinds.push_back(request.kind);
        titles.push_back(request.options.title);
        request.cancelled = true;
        return newui::SyncReturn(newui::SyncReturn::Ignored);
    });
    newui::FileDialogOptions options;
    options.title = "Pick";
    std::string path = "as it was";
    std::vector<std::string> paths;
    EXPECT_FALSE(newui::Dialog::showOpenFile(nullptr, options, path));
    EXPECT_FALSE(newui::Dialog::showOpenFileMulti(nullptr, options, paths));
    EXPECT_FALSE(newui::Dialog::showSaveFile(nullptr, options, path));
    EXPECT_FALSE(newui::Dialog::showBrowseForFolder(nullptr, options, path));
    EXPECT_EQ(kinds, (std::vector<Kind>{Kind::Open, Kind::OpenMulti, Kind::Save, Kind::Folder}));
    EXPECT_EQ(titles, std::vector<std::string>(4, "Pick"));
    EXPECT_EQ(path, "as it was");
    connection.disconnect();
}

TEST(Dialog, AListenerCanAnswerAFileDialogInstead) {
    newui::Connection connection = newui::Dialog::onFileDialogOpening().add([&](newui::FileDialogRequest& request) {
        request.answer = {"one", "two"};
        return newui::SyncReturn(newui::SyncReturn::Ignored);
    });
    newui::FileDialogOptions options;
    options.filters = {{"A", "*.a"}, {"B", "*.b"}};
    options.filter = 1;
    std::string opened;
    std::string saved;
    std::string folder;
    std::vector<std::string> several;
    std::size_t filter = 7;
    EXPECT_TRUE(newui::Dialog::showOpenFile(nullptr, options, opened));
    EXPECT_TRUE(newui::Dialog::showOpenFileMulti(nullptr, options, several));
    EXPECT_TRUE(newui::Dialog::showSaveFile(nullptr, options, saved, &filter));
    EXPECT_TRUE(newui::Dialog::showBrowseForFolder(nullptr, options, folder));
    EXPECT_EQ(opened, "one");
    EXPECT_EQ(several, (std::vector<std::string>{"one", "two"}));
    EXPECT_EQ(saved, "one");
    EXPECT_EQ(filter, 1u);
    EXPECT_EQ(folder, "one");
    connection.disconnect();
}

TEST(Dialog, CloseBeforeShowFinalizesImmediately) {
    newui::Dialog dialog;

    int closedCount = 0;
    newui::DialogResult seenResult = newui::DialogResult::None;
    dialog.onClosed.add([&](newui::Dialog& d) {
        ++closedCount;
        seenResult = d.result();
        return newui::SyncReturn::Handled;
    });

    dialog.close(newui::DialogResult::Ok);

    EXPECT_TRUE(dialog.isClosed());
    EXPECT_EQ(dialog.result(), newui::DialogResult::Ok);
    EXPECT_EQ(closedCount, 1);
    EXPECT_EQ(seenResult, newui::DialogResult::Ok);
}

TEST(Dialog, SecondCloseCallIsIgnored) {
    newui::Dialog dialog;

    dialog.close(newui::DialogResult::Yes);
    dialog.close(newui::DialogResult::No);  // ignored - first close() already won

    EXPECT_EQ(dialog.result(), newui::DialogResult::Yes);
}

TEST(Dialog, ShowModalReturnsCancelWithoutBlockingOnceClosed) {
    // showModal() bails out (Cancel, no window, no message loop) up front
    // whenever ensureInitialized() fails - exercised here via the
    // "already closed" case, so this needs no live Application/HWND
    // (initialize() itself needs Application::instance().instanceHandle(),
    // which none of these tests set up).
    newui::Dialog dialog;
    dialog.close();

    EXPECT_EQ(dialog.showModal(), newui::DialogResult::Cancel);
}

// Regression: closing a Dialog used to free its whole child SubView tree synchronously inside
// WM_DESTROY - before showModal() returned - so any read of a child widget's state afterward
// (the natural way to fetch a result) was a use-after-free. Needs a real (never-pumped) native
// window; WM_CLOSE is sent, not posted, so the whole close path runs synchronously.
TEST(Dialog, ChildTreeSurvivesWindowDestruction) {
    newui::Dialog dialog;
    auto* child = new newui::SubView();
    child->setBounds(newui::Rect(1, 2, 30, 40));
    dialog.rootView().addChild(child);

    ASSERT_TRUE(dialog.show());
    HWND hwnd = newui::win32::toHWND(dialog.dialogHandle());
    ASSERT_NE(hwnd, nullptr);

    ::SendMessageW(hwnd, WM_CLOSE, 0, 0);

    EXPECT_TRUE(dialog.isClosed());
    EXPECT_EQ(dialog.dialogHandle(), nullptr);
    EXPECT_EQ(newui::win32::toHWND(dialog.rootView().windowHandle()), nullptr);
    ASSERT_EQ(dialog.rootView().childViews().size(), 1u);
    EXPECT_EQ(dialog.rootView().childViews()[0], child);
    EXPECT_FLOAT_EQ(child->bounds().size().width, 30.0f);  // still live, readable memory
}

// A modal dialog may live on the stack of the function that shows it (docs: "Modal dialogs on the stack"): with no owner it
// does not free itself when its window goes, and leaving the scope takes its views down.
TEST(Dialog, AStackDialogKeepsItselfAfterClosingAndFreesItsViewsAtTheEndOfItsScope) {
    Watched<newui::SubView> child;
    Watched<newui::RootView> root;
    {
        newui::Dialog dialog;
        auto* made = new newui::SubView();
        dialog.rootView().addChild(made);
        child = made;
        root = &dialog.rootView();
        ASSERT_TRUE(dialog.show());

        ::SendMessageW(newui::win32::toHWND(dialog.dialogHandle()), WM_CLOSE, 0, 0);

        EXPECT_TRUE(dialog.isClosed());
        EXPECT_EQ(dialog.owner(), nullptr);
        EXPECT_TRUE(child);
        EXPECT_TRUE(root);
    }
    EXPECT_FALSE(child);
    EXPECT_FALSE(root);
}

TEST(Dialog, PositionDefaultsToCenteredOnTheRootView) {
    newui::Dialog dialog;
    EXPECT_EQ(dialog.position(), newui::DialogPosition::CenterOnRootView);
    dialog.setPosition(newui::DialogPosition::CenterOnMouse);
    EXPECT_EQ(dialog.position(), newui::DialogPosition::CenterOnMouse);
    dialog.setPosition(newui::DialogPosition::CenterOnFocus);
    EXPECT_EQ(dialog.position(), newui::DialogPosition::CenterOnFocus);
}

TEST(Dialog, PositionLoadsFromNewuiText) {
    newui::Dialog dialog;
    newui::reflection::ObjectReader reader;
    ASSERT_FALSE(json5::from_string("{ type: \"Dialog\", position: \"CenterOnMouse\" }", reader.doc));
    reader.read(&dialog);
    EXPECT_EQ(dialog.position(), newui::DialogPosition::CenterOnMouse);
}

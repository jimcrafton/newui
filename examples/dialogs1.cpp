// The native dialogs, one button each: a message box, the open/save/folder pickers, and a custom modal Dialog. The label
// shows what came back. Nothing here is platform-specific.

#include "newui/newui.h"
#include "newui/application.h"
#include "newui/controls.h"
#include "newui/dialogs.h"
#include "newui/frame.h"
#include "newui/layout.h"
#include "newui/rootview.h"
#include "newui/uicolormanager.h"

#include <cstdio>
#include <functional>
#include <memory>
#include <string>

extern void registerReflectionData();

namespace {

    void addButton(newui::View& parent, const char* caption, std::function<void()> action) {
        auto* button = new newui::Button();
        button->setVisible(true);
        button->setText(caption);
        button->setDesiredSize(newui::Size(0.0f, 28.0f));
        button->onClick.add(std::function<newui::SyncReturn(newui::Control&)>(
            [action](newui::Control&) {
                action();
                return newui::SyncReturn::Handled;
            }));
        parent.addChild(button);
    }

    const char* name(newui::DialogResult result) {
        switch (result) {
            case newui::DialogResult::Ok: return "Ok";
            case newui::DialogResult::Cancel: return "Cancel";
            case newui::DialogResult::Yes: return "Yes";
            case newui::DialogResult::No: return "No";
            default: return "something else";
        }
    }

    newui::DialogResult askInDialog(newui::Frame& owner, newui::DialogPosition position) {
        newui::Dialog dialog;
        dialog.setTitle("A custom dialog");
        dialog.setBounds(newui::Rect(0.0f, 0.0f, 360.0f, 180.0f));
        dialog.setPosition(position);

        newui::RootView& root = dialog.rootView();
        root.style().setBackgroundColor(newui::UIColorManager::colorFor(newui::UIColorRole::WindowBackground));
        auto layout = std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical);
        layout->setSpacing(10.0f);
        layout->setPadding(16.0f);
        root.setLayout(std::move(layout));

        auto* label = new newui::Label();
        label->setVisible(true);
        label->setText("Escape or the buttons close this.");
        label->setDesiredSize(newui::Size(0.0f, 24.0f));
        root.addChild(label);
        addButton(root, "OK", [&dialog]() { dialog.close(newui::DialogResult::Ok); });
        addButton(root, "Cancel", [&dialog]() { dialog.close(newui::DialogResult::Cancel); });

        return dialog.showModal(&owner);
    }

}

int main() {
    registerReflectionData();

    newui::Frame frame;
    newui::Application& app = newui::Application::instance();
    app.setName("dialogs1");
    app.setFrame(&frame);

    frame.setTitle("Dialogs Example");
    frame.setBounds(newui::Rect(100.0f, 100.0f, 560.0f, 420.0f));

    newui::RootView& root = frame.rootView();
    root.style().setBackgroundColor(newui::UIColorManager::colorFor(newui::UIColorRole::WindowBackground));
    auto layout = std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical);
    layout->setSpacing(10.0f);
    layout->setPadding(16.0f);
    root.setLayout(std::move(layout));

    auto* status = new newui::Label();
    status->setVisible(true);
    status->setText("(nothing yet)");
    status->setDesiredSize(newui::Size(0.0f, 24.0f));

    auto report = [status](const std::string& what) {
        status->setText(what);
        printf("%s\n", what.c_str());
    };

    newui::FileDialogOptions files;
    files.title = "Pick a text file";
    files.filters = { { "Text files", "*.txt;*.md" } };

    addButton(root, "Message box", [&frame, report]() {
        report(std::string("Message box: ") + name(newui::Dialog::showMessageBox(frame.frameHandle(), "Save the changes?",
            "Untitled", newui::MessageBoxButtons::YesNoCancel, newui::MessageBoxIcon::Question)));
    });
    addButton(root, "Open...", [&frame, report, files]() {
        std::string path;
        report(newui::Dialog::showOpenFile(frame.frameHandle(), files, path) ? "Open: " + path : "Open: cancelled");
    });
    addButton(root, "Save...", [&frame, report, files]() {
        newui::FileDialogOptions options = files;
        options.title = "Save the file";
        options.defaultFileName = "untitled";
        options.defaultExtension = "txt";
        std::string path;
        report(newui::Dialog::showSaveFile(frame.frameHandle(), options, path) ? "Save: " + path : "Save: cancelled");
    });
    addButton(root, "Choose folder...", [&frame, report]() {
        newui::FileDialogOptions options;
        options.title = "Choose a folder";
        std::string path;
        report(newui::Dialog::showBrowseForFolder(frame.frameHandle(), options, path) ? "Folder: " + path : "Folder: cancelled");
    });
    addButton(root, "Custom dialog", [&frame, report]() {
        report(std::string("Dialog: ") + name(askInDialog(frame, newui::DialogPosition::CenterOnRootView)));
    });
    addButton(root, "Custom dialog at the mouse", [&frame, report]() {
        report(std::string("Dialog: ") + name(askInDialog(frame, newui::DialogPosition::CenterOnMouse)));
    });
    root.addChild(status);

    app.run();

    return 0;
}

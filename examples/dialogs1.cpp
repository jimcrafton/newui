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
#ifdef NEWUI_EXAMPLE_AUTOMATION
#include "newui/automation.h"
#endif

#include <cstdio>
#include <functional>
#include <memory>
#include <string>

extern void registerReflectionData();

namespace {

    // name: what a GUI test finds it by (examples/tests/gui/test_dialogs1_gui.py).
    void addButton(newui::View& parent, const char* name, const char* caption, std::function<void()> action) {
        auto* button = new newui::Button();
        button->setName(name);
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
        root.setName("dialogRoot");
        root.style().setBackgroundColor(newui::UIColorManager::colorFor(newui::UIColorRole::WindowBackground));
        auto layout = std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical);
        layout->setSpacing(10.0f);
        layout->setPadding(16.0f);
        root.setLayout(std::move(layout));

        auto* label = new newui::Label();
        label->setVisible(true);
        label->setName("dialogLabel");
        label->setText("Escape or the buttons close this.");
        label->setDesiredSize(newui::Size(0.0f, 24.0f));
        root.addChild(label);
        addButton(root, "dialogOk", "OK", [&dialog]() { dialog.close(newui::DialogResult::Ok); });
        addButton(root, "dialogCancel", "Cancel", [&dialog]() { dialog.close(newui::DialogResult::Cancel); });
#ifdef NEWUI_EXAMPLE_AUTOMATION
        newui::Automation::expose(root);   // forgotten again when the dialog is freed
#endif

        return dialog.showModal(&owner);
    }

}

int main(int argc, char** argv) {
    registerReflectionData();

    newui::Frame frame;
    newui::Application& app = newui::Application::instance();
    app.setName("dialogs1");
    app.setFrame(&frame);

    frame.setTitle("Dialogs Example");
    frame.setBounds(newui::Rect(100.0f, 100.0f, 560.0f, 420.0f));

    newui::RootView& root = frame.rootView();
    root.setName("mainRoot");
    root.style().setBackgroundColor(newui::UIColorManager::colorFor(newui::UIColorRole::WindowBackground));
    auto layout = std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical);
    layout->setSpacing(10.0f);
    layout->setPadding(16.0f);
    root.setLayout(std::move(layout));

    auto* status = new newui::Label();
    status->setVisible(true);
    status->setName("status");
    status->setText("(nothing yet)");
    status->setDesiredSize(newui::Size(0.0f, 24.0f));

    auto report = [status](const std::string& what) {
        status->setText(what);
        printf("%s\n", what.c_str());
    };

    newui::FileDialogOptions files;
    files.title = "Pick a text file";
    files.filters = { { "Text files", "*.txt;*.md" } };

    addButton(root, "messageBoxButton", "Message box", [&frame, report]() {
        report(std::string("Message box: ") + name(newui::Dialog::showMessageBox(frame.frameHandle(), "Save the changes?",
            "Untitled", newui::MessageBoxButtons::YesNoCancel, newui::MessageBoxIcon::Question)));
    });
    addButton(root, "openButton", "Open...", [&frame, report, files]() {
        std::string path;
        report(newui::Dialog::showOpenFile(frame.frameHandle(), files, path) ? "Open: " + path : "Open: cancelled");
    });
    addButton(root, "saveButton", "Save...", [&frame, report, files]() {
        newui::FileDialogOptions options = files;
        options.title = "Save the file";
        options.defaultFileName = "untitled";
        options.defaultExtension = "txt";
        std::string path;
        report(newui::Dialog::showSaveFile(frame.frameHandle(), options, path) ? "Save: " + path : "Save: cancelled");
    });
    addButton(root, "folderButton", "Choose folder...", [&frame, report]() {
        newui::FileDialogOptions options;
        options.title = "Choose a folder";
        std::string path;
        report(newui::Dialog::showBrowseForFolder(frame.frameHandle(), options, path) ? "Folder: " + path : "Folder: cancelled");
    });
    addButton(root, "dialogButton", "Custom dialog", [&frame, report]() {
        report(std::string("Dialog: ") + name(askInDialog(frame, newui::DialogPosition::CenterOnRootView)));
    });
    addButton(root, "dialogAtMouseButton", "Custom dialog at the mouse", [&frame, report]() {
        report(std::string("Dialog: ") + name(askInDialog(frame, newui::DialogPosition::CenterOnMouse)));
    });
    root.addChild(status);

#ifdef NEWUI_EXAMPLE_AUTOMATION
    // `dialogs1 --automation <name>` serves the window to a GUI test driver (automation.md; examples/tests/gui).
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

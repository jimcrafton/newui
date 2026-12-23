// Renders a sheet of controls to a PNG, for looking at a platform's control styles: set NEWUI_GALLERY_DIR to a directory
// (it writes gallery_light.png / gallery_dark.png there); without it the test is skipped.
#include <gtest/gtest.h>

#include "newui/controls.h"
#include "newui/fontmanager.h"
#include "newui/models.h"
#include "newui/subview.h"
#include "newui/uicolormanager.h"

#include <cstdlib>
#include <string>

using namespace newui;

namespace {

    struct Placed {
        SubView* view;
    };

    template <class T>
    T* place(SubView& host, T* view, float x, float y, float w, float h) {
        view->setBounds(Rect(x, y, w, h));
        view->setVisible(true);
        host.addChild(view);
        return view;
    }

    void renderGallery(const std::string& path) {
        const float W = 560.0f, H = 400.0f;
        SubView host;
        host.setBounds(Rect(0, 0, W, H));
        host.setVisible(true);

        auto* b1 = place(host, new Button(), 20, 20, 90, 24);  b1->setText("Cancel");
        auto* b2 = place(host, new Button(), 120, 20, 90, 24); b2->setText("Save");  b2->setDefaultControl(true);
        auto* b3 = place(host, new Button(), 220, 20, 90, 24); b3->setText("Disabled"); b3->setEnabled(false);

        auto* c1 = place(host, new Toggle(), 20, 60, 18, 18);  c1->setChecked(true);
        place(host, new Label(), 44, 60, 100, 18)->setText("Checked");
        auto* c2 = place(host, new Toggle(), 20, 84, 18, 18);  (void)c2;
        place(host, new Label(), 44, 84, 100, 18)->setText("Unchecked");
        auto* r1 = place(host, new Toggle(), 170, 60, 18, 18); r1->setRadioStyle(true); r1->setChecked(true);
        place(host, new Label(), 194, 60, 100, 18)->setText("Selected");
        auto* r2 = place(host, new Toggle(), 170, 84, 18, 18); r2->setRadioStyle(true);
        place(host, new Label(), 194, 84, 100, 18)->setText("Other");

        auto* l1 = place(host, new Label(), 330, 20, 200, 20); l1->setText("A label in the window");
        auto* t1 = place(host, new TextField(), 330, 50, 200, 24); t1->setText(u"Text field");
        auto* t2 = place(host, new TextField(), 330, 84, 200, 24); t2->setText(u"Disabled"); t2->setEnabled(false);

        auto* g = place(host, new GroupBox(), 20, 120, 290, 90); g->setText("Group");
        auto* p1 = place(host, new Progress(), 330, 124, 200, 8); p1->setValue(0.6f);
        auto* s1 = place(host, new Slider(), 330, 150, 200, 24); s1->setRange(0.0f, 1.0f); s1->setValue(0.4f);
        auto* sp = place(host, new Stepper(), 330, 186, 20, 24);
        auto* sb = place(host, new ScrollBar(), 520, 220, 16, 150); sb->setRange(0.0f, 100.0f); sb->setValue(30.0f);
        (void)sp; (void)sb;

        // Tabs over a pane, a list with a selected row, a tree, a drop-down, and a toolbar.
        auto* tabs = place(host, new TabControl(), 20, 224, 200, 120);
        auto* pageA = new SubView(); pageA->setVisible(true);
        auto* pageB = new SubView(); pageB->setVisible(true);
        tabs->addTab("General", pageA);
        tabs->addTab("Advanced", pageB);

        auto* list = place(host, new ListView(), 236, 224, 130, 120);
        auto* model = new StringListModel();   // nobody owns it, so the list's controller takes it
        for (const char* t : { "Inbox", "Drafts", "Sent", "Archive", "Trash" }) { model->addItem(t); }
        list->setModel(model);
        list->setSelectedIndex(1);

        auto* tree = place(host, new TreeView(), 380, 224, 130, 120);
        auto* tm = new StringTreeModel();
        tm->rows() = { { 0, "Fruits" }, { 1, "Apple" }, { 1, "Banana" }, { 0, "Vegetables" } };
        tree->setModel(tm);

        auto* dd = place(host, new DropDownList(), 20, 356, 140, 24);
        (void)dd;
        auto* tb = place(host, new ToolbarButton(), 180, 356, 28, 24); tb->setText("A");
        auto* tb2 = place(host, new ToolbarButton(), 212, 356, 28, 24); tb2->setText("B"); tb2->setChecked(true);

        BLImage image(static_cast<int>(W), static_cast<int>(H), BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::WindowBackground).toBLRgba32());
        ctx.fill_all();
        host.paintChildren(ctx);
        ctx.end();
        image.write_to_file(path.c_str());
    }

}

TEST(StyleGallery, RendersLightAndDark) {
    const char* dir = std::getenv("NEWUI_GALLERY_DIR");
    if (dir == nullptr) {
        GTEST_SKIP() << "set NEWUI_GALLERY_DIR to write gallery_light.png / gallery_dark.png";
    }
    UIColorManager::setDarkModeOverride(false);
    renderGallery(std::string(dir) + "/gallery_light.png");
    UIColorManager::setDarkModeOverride(true);
    renderGallery(std::string(dir) + "/gallery_dark.png");
    UIColorManager::setDarkModeOverride(false);
}

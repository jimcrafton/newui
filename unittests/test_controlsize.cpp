#include "newui/controls.h"
#include "newui/font.h"
#include "newui/fontmanager.h"
#include "newui/reflectionio.h"
#include "newui/rootview.h"
#include "newui/segmentedcontrol.h"
#include "newui/subview.h"
#include "newui/viewstyle.h"

#include "testowner.h"

#include <algorithm>
#include <cmath>

#include <gtest/gtest.h>

using namespace newui;

namespace {

    // Restores the UI scale when a test that changed it ends, an ASSERT's early return included.
    class UiScaleGuard {
    public:
        UiScaleGuard() : scale_(FontManager::uiScale()) {}
        ~UiScaleGuard() { FontManager::setUiScale(scale_); }
        UiScaleGuard(const UiScaleGuard&) = delete;
        UiScaleGuard& operator=(const UiScaleGuard&) = delete;

    private:
        float scale_;
    };

    class FontChangeCounter : public SubView {
    public:
        FontChangeCounter() { setVisible(true); }
        void uiFontChanged() override {
            SubView::uiFontChanged();
            ++changes;
        }
        int changes = 0;
    };

    float systemSize() {
        return FontManager::getSystemFont(SystemUIFont::Message).size();
    }

}

TEST(UiFont, SizesAreTheSystemFontAndElevenAndTenTwelfthsOfIt) {
    const float base = systemSize();
    ASSERT_GT(base, 0.0f);
    EXPECT_FLOAT_EQ(FontManager::uiFontSize(ControlSize::Regular), std::round(base));
    EXPECT_FLOAT_EQ(FontManager::uiFontSize(ControlSize::Inherit), FontManager::uiFontSize(ControlSize::Regular));
    EXPECT_FLOAT_EQ(FontManager::uiFontSize(ControlSize::Small), std::max(FontManager::kMinimumUiTextSize, std::round(base * 11.0f / 12.0f)));
    EXPECT_FLOAT_EQ(FontManager::uiFontSize(ControlSize::Mini), std::max(FontManager::kMinimumUiTextSize, std::round(base * 10.0f / 12.0f)));
    if (base == 12.0f) {
        EXPECT_FLOAT_EQ(FontManager::uiFontSize(ControlSize::Small), 11.0f) << "100% scaling";
        EXPECT_FLOAT_EQ(FontManager::uiFontSize(ControlSize::Mini), 10.0f);
    }

    const Font mini = FontManager::uiFont(ControlSize::Mini, true);
    EXPECT_EQ(mini.name(), FontManager::getSystemFont(SystemUIFont::Message).name());
    EXPECT_FLOAT_EQ(mini.size(), FontManager::uiFontSize(ControlSize::Mini));
    EXPECT_TRUE(mini.bold());
    EXPECT_NE(mini.blFont(), nullptr);
}

TEST(UiFont, TheScaleMultipliesEverySizeIsClampedAndTellsTheWindows) {
    UiScaleGuard guard;
    FontManager::setUiScale(1.0f);
    TestOwner owner;
    auto& root = *owner.make<RootView>(nullptr, Rect(0, 0, 200, 100), "root");
    auto* watcher = new FontChangeCounter();
    root.addChild(watcher);

    int fired = 0;
    const Connection connection = FontManager::instance().onUiFontChanged.add([&fired](FontManager&) {
        ++fired;
        return SyncReturn::Ignored;
    });
    FontManager::setUiScale(1.5f);
    EXPECT_FLOAT_EQ(FontManager::uiScale(), 1.5f);
    EXPECT_FLOAT_EQ(FontManager::uiFontSize(ControlSize::Regular), std::round(systemSize() * 1.5f));
    EXPECT_EQ(fired, 1);
    EXPECT_EQ(watcher->changes, 1) << "the RootView passes it to every view";
    FontManager::setUiScale(1.5f);
    EXPECT_EQ(fired, 1) << "no change, no notice";

    FontManager::setUiScale(10.0f);
    EXPECT_FLOAT_EQ(FontManager::uiScale(), 3.0f);
    FontManager::setUiScale(0.1f);
    EXPECT_FLOAT_EQ(FontManager::uiScale(), 0.5f);
    EXPECT_GE(FontManager::uiFontSize(ControlSize::Mini), FontManager::kMinimumUiTextSize) << "never below the floor";
    FontManager::instance().onUiFontChanged.remove(connection);
}

TEST(UiFont, ControlHeightsTightenWithTheSize) {
    const Font font("Segoe UI", 12.0f);
    const float line = font.lineHeight();
    ASSERT_GT(line, 0.0f);
    EXPECT_FLOAT_EQ(font.controlHeight(), line + 8.0f);
    EXPECT_FLOAT_EQ(font.controlHeight(ControlSize::Regular), line + 8.0f);
    EXPECT_FLOAT_EQ(font.controlHeight(ControlSize::Small), line + 6.0f);
    EXPECT_FLOAT_EQ(font.controlHeight(ControlSize::Mini), line + 4.0f);
    EXPECT_TRUE(Font().isAutomatic());
    EXPECT_FALSE(font.isAutomatic());
}

TEST(ControlSize, IsInheritedFromTheNearestAncestorThatSetsOne) {
    TestOwner owner;
    auto& panel = *owner.make<SubView>();
    auto* group = new SubView();
    auto* leaf = new SubView();
    panel.addChild(group);
    group->addChild(leaf);

    EXPECT_EQ(leaf->controlSize(), ControlSize::Inherit);
    EXPECT_EQ(leaf->effectiveControlSize(), ControlSize::Regular) << "none set anywhere";
    panel.setControlSize(ControlSize::Small);
    EXPECT_EQ(group->effectiveControlSize(), ControlSize::Small);
    EXPECT_EQ(leaf->effectiveControlSize(), ControlSize::Small);
    group->setControlSize(ControlSize::Mini);
    EXPECT_EQ(leaf->effectiveControlSize(), ControlSize::Mini) << "the nearest one wins";
    EXPECT_EQ(panel.effectiveControlSize(), ControlSize::Small);
    group->setControlSize(ControlSize::Inherit);
    EXPECT_EQ(leaf->effectiveControlSize(), ControlSize::Small);
}

TEST(ControlSize, ChangingItTellsTheSubtreeOnlyWhenWhatItInheritsChanges) {
    TestOwner owner;
    auto& panel = *owner.make<SubView>();
    auto* inside = new FontChangeCounter();
    auto* pinned = new SubView();
    auto* underPinned = new FontChangeCounter();
    panel.addChild(inside);
    panel.addChild(pinned);
    pinned->addChild(underPinned);
    pinned->setControlSize(ControlSize::Regular);
    EXPECT_EQ(underPinned->changes, 0) << "Regular was already what it had";

    panel.setControlSize(ControlSize::Mini);
    EXPECT_EQ(inside->changes, 1);
    EXPECT_EQ(underPinned->changes, 0) << "its parent sets its own size";
    panel.setControlSize(ControlSize::Mini);
    EXPECT_EQ(inside->changes, 1);
}

TEST(ControlSize, AButtonWithAnAutomaticFontFollowsItAndAnExplicitFontStays) {
    TestOwner owner;
    auto& panel = *owner.make<SubView>();
    auto* automatic = new Button();
    auto* explicitFont = new Button();
    panel.addChild(automatic);
    panel.addChild(explicitFont);
    explicitFont->style().setFont(Font("Segoe UI", 14.0f));

    EXPECT_TRUE(automatic->style().font().isAutomatic()) << "a new control's style has no font of its own";
    EXPECT_FLOAT_EQ(automatic->style().resolvedFont().size(), FontManager::uiFontSize(ControlSize::Regular));
    const float regularHeight = automatic->desiredSize().height;
    EXPECT_FLOAT_EQ(regularHeight, FontManager::uiFont().controlHeight());

    panel.setControlSize(ControlSize::Mini);
    EXPECT_FLOAT_EQ(automatic->style().resolvedFont().size(), FontManager::uiFontSize(ControlSize::Mini));
    EXPECT_FLOAT_EQ(automatic->desiredSize().height, FontManager::uiFont(ControlSize::Mini).controlHeight(ControlSize::Mini));
    EXPECT_LT(automatic->desiredSize().height, regularHeight);
    EXPECT_FLOAT_EQ(explicitFont->style().resolvedFont().size(), 14.0f);
    EXPECT_FLOAT_EQ(explicitFont->desiredSize().height, Font("Segoe UI", 14.0f).controlHeight(ControlSize::Mini))
        << "a set font keeps its size; the padding still follows the control size";
}

TEST(ControlSize, AnAutomaticFontKeepsItsBoldAndItalic) {
    TestOwner owner;
    auto& label = *owner.make<Label>();
    Font bold;
    bold.setBold(true);
    bold.setItalic(true);
    label.style().setFont(bold);
    label.setControlSize(ControlSize::Small);
    const Font& resolved = label.style().resolvedFont();
    EXPECT_TRUE(resolved.bold());
    EXPECT_TRUE(resolved.italic());
    EXPECT_FLOAT_EQ(resolved.size(), FontManager::uiFontSize(ControlSize::Small));
    EXPECT_TRUE(label.style().font().isAutomatic());

    LabelStyle loose;
    EXPECT_FLOAT_EQ(loose.resolvedFont().size(), FontManager::uiFontSize(ControlSize::Regular)) << "a style with no view is Regular";
}

TEST(ControlSize, AnAutomaticFontsSizeIsRelativeToTwelveSoHeadingsScaleWithTheBase) {
    UiScaleGuard guard;
    FontManager::setUiScale(1.0f);
    TestOwner owner;
    auto& panel = *owner.make<SubView>();
    auto* heading = new Label();
    panel.addChild(heading);
    Font font;
    font.setSize(16.0f);
    font.setBold(true);
    heading->style().setFont(font);

    const float regular = FontManager::uiFontSize(ControlSize::Regular);
    EXPECT_FLOAT_EQ(heading->style().resolvedFont().size(), std::round(regular * 16.0f / 12.0f));
    EXPECT_TRUE(heading->style().resolvedFont().bold());
    panel.setControlSize(ControlSize::Mini);
    const float miniHeading = heading->style().resolvedFont().size();
    EXPECT_FLOAT_EQ(miniHeading, std::round(FontManager::uiFontSize(ControlSize::Mini) * 16.0f / 12.0f));
    FontManager::setUiScale(1.5f);
    EXPECT_FLOAT_EQ(heading->style().resolvedFont().size(), std::round(FontManager::uiFontSize(ControlSize::Mini) * 16.0f / 12.0f));
    EXPECT_GT(heading->style().resolvedFont().size(), miniHeading) << "a bigger text size scales headings too";

    Font tiny;
    tiny.setSize(1.0f);
    EXPECT_FLOAT_EQ(FontManager::resolveAutomatic(tiny, ControlSize::Regular).size(), FontManager::kMinimumUiTextSize);
}

TEST(ControlSize, TextFieldsDropDownsSlidersAndSegmentsTakeTheirHeightFromIt) {
    TestOwner owner;
    auto& panel = *owner.make<SubView>();
    auto* field = new TextField();
    auto* list = new DropDownList();
    auto* slider = new Slider();
    auto* segments = new SegmentedControl();
    for (SubView* view : std::initializer_list<SubView*>{field, list, slider, segments}) {
        panel.addChild(view);
    }
    segments->setSegments({"One", "Two"});
    const float regular = FontManager::uiFont(ControlSize::Regular).controlHeight(ControlSize::Regular);
    const float wideOne = segments->segmentBounds(0).width();
    for (View* view : std::initializer_list<View*>{field, list, slider, segments}) {
        EXPECT_FLOAT_EQ(view->desiredSize().height, regular);
    }

    panel.setControlSize(ControlSize::Mini);
    const float mini = FontManager::uiFont(ControlSize::Mini).controlHeight(ControlSize::Mini);
    for (View* view : std::initializer_list<View*>{field, list, slider, segments}) {
        EXPECT_FLOAT_EQ(view->desiredSize().height, mini);
    }
    EXPECT_FLOAT_EQ(field->resolvedFont().size(), FontManager::uiFontSize(ControlSize::Mini));
    EXPECT_TRUE(field->font().isAutomatic());
    EXPECT_FLOAT_EQ(segments->segmentBounds(0).height(), mini);
    EXPECT_LT(segments->segmentBounds(0).width(), wideOne) << "the labels are measured in the smaller font";
}

TEST(ControlSize, SurvivesSaveAndLoadAndAnAutomaticFontStaysAutomatic) {
    TestOwner owner;
    auto& button = *owner.make<Button>();
    button.setText("Go");
    button.setControlSize(ControlSize::Mini);

    reflection::ObjectWriter writer;
    writer.write(&button);
    const std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("Mini"), std::string::npos);

    reflection::ObjectReader reader;
    ASSERT_FALSE(json5::from_string(text, reader.doc));
    Button* loaded = reader.readNew<Button>();
    ASSERT_NE(loaded, nullptr);
    owner.component().addComponent(loaded);
    EXPECT_EQ(loaded->controlSize(), ControlSize::Mini);
    EXPECT_TRUE(loaded->style().font().isAutomatic()) << "saving does not pin the font it resolved to";
    EXPECT_FLOAT_EQ(loaded->style().resolvedFont().size(), FontManager::uiFontSize(ControlSize::Mini));
}

TEST(ControlSize, ListAndTreeRowsAreTheRowHeightOfTheirControlSizeUnlessSet) {
    TestOwner owner;
    auto& panel = *owner.make<SubView>();
    auto* list = new ListView();
    auto* tree = new TreeView();
    panel.addChild(list);
    panel.addChild(tree);
    int contentChanges = 0;
    list->onContentSizeChanged += [&contentChanges](View&) {
        ++contentChanges;
        return SyncReturn::Handled;
    };

    EXPECT_EQ(list->rowHeight(), 0.0f) << "automatic";
    EXPECT_FLOAT_EQ(list->resolvedRowHeight(), FontManager::uiFont().controlHeight());
    EXPECT_FLOAT_EQ(tree->resolvedRowHeight(), FontManager::uiFont().controlHeight());

    panel.setControlSize(ControlSize::Small);
    EXPECT_FLOAT_EQ(list->resolvedRowHeight(), FontManager::uiControlHeight(ControlSize::Small));
    EXPECT_FLOAT_EQ(tree->resolvedRowHeight(), FontManager::uiControlHeight(ControlSize::Small));
    EXPECT_LT(list->resolvedRowHeight(), FontManager::uiControlHeight(ControlSize::Regular));
    EXPECT_GE(contentChanges, 1) << "a hosting scroll view relays out";

    list->setRowHeight(30.0f);
    EXPECT_FLOAT_EQ(list->resolvedRowHeight(), 30.0f) << "a height that is set stays";
    list->setRowHeight(0.0f);
    EXPECT_FLOAT_EQ(list->resolvedRowHeight(), FontManager::uiControlHeight(ControlSize::Small)) << "0 is automatic again";
}

TEST(ControlSize, RowHeightsFollowTheTextSize) {
    UiScaleGuard guard;
    TestOwner owner;
    auto& list = *owner.make<ListView>();
    const float before = list.resolvedRowHeight();
    FontManager::setUiScale(1.5f);
    EXPECT_GT(list.resolvedRowHeight(), before) << "the cached heights are dropped when the scale changes";
    EXPECT_FLOAT_EQ(FontManager::uiControlHeight(ControlSize::Regular), FontManager::uiFont().controlHeight());
}

TEST(ControlSize, ADropDownsPopupRowsFollowTheDropDown) {
    TestOwner owner;
    auto& panel = *owner.make<SubView>();
    auto* dropDown = new DropDownList();
    panel.addChild(dropDown);
    panel.setControlSize(ControlSize::Mini);
    EXPECT_EQ(dropDown->controller().ownerControlSize(), ControlSize::Mini) << "the popup list shares this controller";
    EXPECT_FLOAT_EQ(dropDown->controller().resolvedItemHeight(), FontManager::uiControlHeight(ControlSize::Mini));
}

TEST(ControlSize, TableRowsAndHeadersScaleFromTwentyTwoAndTwentyFour) {
    TestOwner owner;
    auto& panel = *owner.make<SubView>();
    auto* table = new TableView();
    panel.addChild(table);
    const TableController& c = table->controller();
    const float scale = FontManager::uiFontSize(ControlSize::Regular) / FontManager::kUiReferenceSize;
    EXPECT_FLOAT_EQ(c.resolvedRowHeight(), std::round(22.0f * scale));
    EXPECT_FLOAT_EQ(c.resolvedHeaderHeight(), std::round(24.0f * scale));

    panel.setControlSize(ControlSize::Mini);
    const float mini = FontManager::uiFontSize(ControlSize::Mini) / FontManager::kUiReferenceSize;
    EXPECT_FLOAT_EQ(c.resolvedRowHeight(), std::round(22.0f * mini));
    EXPECT_FLOAT_EQ(c.resolvedHeaderHeight(), std::round(24.0f * mini));

    table->controller().setHeaderHeight(0.0f);
    EXPECT_EQ(c.resolvedHeaderHeight(), 0.0f) << "0 still hides the header";
    table->controller().setRowHeight(40.0f);
    EXPECT_FLOAT_EQ(c.resolvedRowHeight(), 40.0f);
}

TEST(ControlSize, AnAutomaticRowHeightIsSavedAsAutomatic) {
    TestOwner owner;
    auto& list = *owner.make<ListView>();
    list.setControlSize(ControlSize::Small);

    reflection::ObjectWriter writer;
    writer.write(&list);
    const std::string text = json5::to_string(writer.doc);

    reflection::ObjectReader reader;
    ASSERT_FALSE(json5::from_string(text, reader.doc));
    ListView* loaded = reader.readNew<ListView>();
    ASSERT_NE(loaded, nullptr);
    owner.component().addComponent(loaded);
    EXPECT_EQ(loaded->rowHeight(), 0.0f) << "the Small height it resolved to was not pinned";
    loaded->setControlSize(ControlSize::Mini);
    EXPECT_FLOAT_EQ(loaded->resolvedRowHeight(), FontManager::uiControlHeight(ControlSize::Mini));
}

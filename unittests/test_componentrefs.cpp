// Components in .newui documents: each is written in full once (its home), "@name" everywhere else; owned components
// nothing else reaches go in their owner's "components" list. See ObjectWriter::plan() (reflectionio.h).

#include "newui/newui.h"
#include "newui/bundle.h"
#include "newui/componentproxy.h"
#include "newui/controllers.h"
#include "newui/controls.h"
#include "newui/models.h"
#include "newui/reflection.h"
#include "newui/reflectionio.h"
#include "newui/rootcontroller.h"
#include "newui/rootview.h"

#include "testowner.h"

#include <gtest/gtest.h>

#include <string>

using namespace newui;
using namespace newui::reflection;

namespace {

std::size_t countOf(const std::string& text, const std::string& what) {
    std::size_t n = 0;
    for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) {
        ++n;
    }
    return n;
}

RootView* makeRoot(TestOwner& owner) {
    return owner.make<RootView>(nullptr, Rect(0, 0, 400, 300), "root");
}

ListView* addList(RootView& root, const std::string& name) {
    auto* list = new ListView();
    list->setName(name);
    root.addChild(list);
    return list;
}

StringListModel* makeModel(Component& owner, const std::string& name) {
    auto* model = owner.createOwned<StringListModel>();
    model->setName(name);
    model->addItem("a");
    model->addItem("b");
    return model;
}

std::string write(RootView& root, bool writeDefaults = false) {
    return Bundle::instance().writeRootViewToText(root, "{}", false, writeDefaults);
}

RootView* read(TestOwner& owner, const std::string& text) {
    RootView* root = makeRoot(owner);
    std::string error;
    EXPECT_TRUE(Bundle::instance().loadRootViewFromText(*root, text, false, &error)) << error;
    return root;
}

ListView* listAt(RootView& root, std::size_t index) {
    return index < root.childViews().size() ? dynamic_cast<ListView*>(root.childViews()[index]) : nullptr;
}

}  // namespace

// A ListView's model belongs to its controller: written once, under "controller", not again as the view's "model".
TEST(ComponentRefs, AModelIsWrittenOnceUnderItsController) {
    TestOwner owner;
    RootView& root = *makeRoot(owner);
    ListView* list = addList(root, "list1");
    list->setModel(new StringListModel());
    static_cast<StringListModel*>(list->model())->addItem("a");

    const std::string text = write(root);

    EXPECT_EQ(countOf(text, "StringListModel"), 1u) << text;
    EXPECT_EQ(countOf(text, "components"), 0u) << text;
    RootView& loaded = *read(owner, text);
    ListView* reloaded = listAt(loaded, 0);
    ASSERT_NE(reloaded, nullptr);
    ASSERT_NE(reloaded->model(), nullptr);
    EXPECT_EQ(reloaded->model()->size(), 1u);
    EXPECT_EQ(reloaded->model()->owner(), &reloaded->controller());
}

// A file from before: the model under the view as well as under its controller still reads as one model.
TEST(ComponentRefs, AnOldFileWithTheModelUnderTheViewStillReads) {
    const std::string text = R"({ rootView: { type: "RootView", childViews: [ {
        type: "ListView", name: "list1",
        controller: { type: "ListController", model: { type: "StringListModel", items: [ "a", "b" ] } },
        model: { type: "StringListModel", items: [ "a", "b" ] } } ] } })";
    TestOwner owner;
    RootView& loaded = *read(owner, text);
    ListView* list = listAt(loaded, 0);
    ASSERT_NE(list, nullptr);
    ASSERT_NE(list->model(), nullptr);
    EXPECT_EQ(list->model()->size(), 2u);
}

// A controller shared by two views is written in full under the view that owns it and as "@name" under the other;
// an unnamed one is given a document-local name, without renaming it.
TEST(ComponentRefs, ASharedControllerIsWrittenOnceAndSharedAgainOnRead) {
    TestOwner owner;
    RootView& root = *makeRoot(owner);
    ListView* first = addList(root, "list1");
    ListView* second = addList(root, "list2");
    first->setModel(new StringListModel());
    second->setController(&first->controller());
    ASSERT_EQ(second->controller().owner(), first);

    const std::string text = write(root);

    EXPECT_EQ(countOf(text, "type: \"ListController\""), 1u) << text;
    EXPECT_EQ(countOf(text, "controller: \"@listController1\""), 1u) << text;
    EXPECT_EQ(countOf(text, "name: \"listController1\""), 1u) << text;
    EXPECT_TRUE(first->controller().name().empty()) << "the writer doesn't rename what it writes";

    RootView& loaded = *read(owner, text);
    ListView* a = listAt(loaded, 0);
    ListView* b = listAt(loaded, 1);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(&b->controller(), &a->controller());
    EXPECT_EQ(a->controller().owner(), a);
    EXPECT_EQ(a->controller().name(), "listController1");
}

// With every default written the generated name replaces the empty one rather than adding a second "name".
TEST(ComponentRefs, AGeneratedNameIsWrittenOnceWhenDefaultsAreWritten) {
    TestOwner owner;
    RootView& root = *makeRoot(owner);
    ListView* first = addList(root, "list1");
    ListView* second = addList(root, "list2");
    second->setController(&first->controller());

    const std::string text = write(root, true);

    EXPECT_EQ(countOf(text, "name: \"listController1\""), 1u) << text;
    RootView& loaded = *read(owner, text);
    ASSERT_NE(listAt(loaded, 1), nullptr);
    EXPECT_EQ(&listAt(loaded, 1)->controller(), &listAt(loaded, 0)->controller());
}

// A component the root owns that nothing else reaches (a model on the designer's tray) is listed in the root's
// "components" and made again, owned by the root, on read.
TEST(ComponentRefs, AnOwnedComponentNothingReachesIsListedUnderItsOwner) {
    TestOwner owner;
    RootView& root = *makeRoot(owner);
    makeModel(root, "names");

    const std::string text = write(root);

    EXPECT_EQ(countOf(text, "components"), 1u) << text;
    RootView& loaded = *read(owner, text);
    auto* model = dynamic_cast<StringListModel*>(loaded.findComponent("names"));
    ASSERT_NE(model, nullptr);
    EXPECT_EQ(model->owner(), &loaded);
    EXPECT_EQ(model->size(), 2u);
}

// A model the root owns and a view's controller uses: in full in the root's list, "@names" where it is used; on
// read the controller uses it and the root keeps it.
TEST(ComponentRefs, AModelOwnedByTheRootAndUsedByAViewKeepsBoth) {
    TestOwner owner;
    RootView& root = *makeRoot(owner);
    StringListModel* model = makeModel(root, "names");
    ListView* list = addList(root, "list1");
    list->setModel(model);
    ASSERT_EQ(model->owner(), &root) << "setModel() uses an owned model, it doesn't take it";

    const std::string text = write(root);

    EXPECT_EQ(countOf(text, "type: \"StringListModel\""), 1u) << text;
    EXPECT_GE(countOf(text, "\"@names\""), 1u) << text;
    RootView& loaded = *read(owner, text);
    auto* reloaded = dynamic_cast<StringListModel*>(loaded.findComponent("names"));
    ASSERT_NE(reloaded, nullptr);
    EXPECT_EQ(reloaded->owner(), &loaded);
    ASSERT_NE(listAt(loaded, 0), nullptr);
    EXPECT_EQ(listAt(loaded, 0)->model(), reloaded);
}

// A reference to a name the document doesn't have is left unset, not a crash.
TEST(ComponentRefs, AReferenceToAMissingNameIsLeftAlone) {
    const std::string text = R"({ rootView: { type: "RootView", childViews: [
        { type: "ListView", name: "list1", controller: "@nowhere" } ] } })";
    TestOwner owner;
    RootView& loaded = *read(owner, text);
    ListView* list = listAt(loaded, 0);
    ASSERT_NE(list, nullptr);
    EXPECT_EQ(list->controller().owner(), list) << "its own controller stays";
}

// A known component stands in for a name the text refers to but doesn't hold (views pasted away from it).
TEST(ComponentRefs, AKnownComponentResolvesAReferenceTheTextDoesntHold) {
    TestOwner owner;
    auto* shared = owner.make<ListController>();
    reflection::ObjectReader reader;
    ASSERT_EQ(json5::from_string(R"({ type: "ListView", name: "list1", controller: "@shared1" })", reader.doc), json5::error::none);
    reader.addKnownComponent("shared1", shared);
    View* view = reader.readNew<View>();
    auto* list = dynamic_cast<ListView*>(view);
    ASSERT_NE(list, nullptr);
    EXPECT_EQ(&list->controller(), shared);
    EXPECT_EQ(shared->owner(), &owner.component()) << "used, not adopted: it was owned already";
    view->free();
}

// readExisting applies only the keys the text has, to an object known by its class.
TEST(ComponentRefs, ReadExistingAppliesOnlyTheGivenKeys) {
    TestOwner owner;
    auto* button = owner.make<Button>();
    button->setText("before");
    button->setName("keep");
    reflection::ObjectReader reader;
    ASSERT_EQ(json5::from_string(R"({ text: "after" })", reader.doc), json5::error::none);
    reader.readExisting(reflection::classinfo(typeid(*button)), dynamic_cast<void*>(button));
    EXPECT_EQ(button->text(), "after");
    EXPECT_EQ(button->name(), "keep");
}

// Every registered class, freshly made and planned as a document: no constructor-made part may come out as a
// "components" entry or an "@" reference - it would be made a second time on read. Mark such a part internal.
TEST(ComponentRefs, NoFreshInstanceListsComponentsOrReferences) {
    std::string offenders;
    for (const Class* c : ReflectionRegistry::allClasses()) {
        if (c->isAbstract() || c->isSingleton() || c->isStringValue()) {
            continue;
        }
        void* raw = nullptr;
        c->createInstance(&raw);
        if (raw == nullptr) {
            continue;
        }
        ObjectWriter w;
        w.setWriteDefaults(true);
        w.plan(c, raw);
        c->write(raw, &w, std::string());
        const std::string text = json5::to_string(w.doc);
        if (text.find("components") != std::string::npos || text.find("\"@") != std::string::npos) {
            offenders += c->name() + "\n";
        }
        if (const Method* m = c->method("destroy")) {
            m->invoke(raw, {});
        }
        c->deleteInstance(raw);
    }
    EXPECT_TRUE(offenders.empty()) << offenders;
}

// The designer reads a document's title without building a frame for it.
TEST(ComponentRefs, FrameTitleFromTextReadsOnlyTheTitle) {
    EXPECT_EQ(Bundle::frameTitleFromText(R"({ title: "Main", rootView: { type: "RootView" } })"), "Main");
    EXPECT_EQ(Bundle::frameTitleFromText(R"({ rootView: { type: "RootView" } })"), "");
    EXPECT_EQ(Bundle::frameTitleFromText("{ not json"), "");
}

// The designer writes the title it edits back into the document text, in place, keeping every other key.
TEST(ComponentRefs, WithFrameTitleSetsReplacesAndRemovesTheTitle) {
    const std::string doc = R"({ title: "Old", name: "main", rootView: { type: "RootView" } })";
    const std::string renamed = Bundle::withFrameTitle(doc, "New");
    EXPECT_EQ(Bundle::frameTitleFromText(renamed), "New");
    EXPECT_EQ(countOf(renamed, "title"), 1u) << renamed;
    EXPECT_NE(renamed.find("rootView"), std::string::npos);
    EXPECT_NE(renamed.find("\"main\""), std::string::npos);

    const std::string removed = Bundle::withFrameTitle(doc, "");
    EXPECT_EQ(removed.find("title"), std::string::npos) << removed;
    EXPECT_NE(removed.find("rootView"), std::string::npos);

    EXPECT_EQ(Bundle::frameTitleFromText(Bundle::withFrameTitle("", "Fresh")), "Fresh");
}

// ---------------------------------------------------------------------
// A controller is a component of the root view like any other
// ---------------------------------------------------------------------

// An application's controller, registered by hand as reflectgen would (a default constructor and a connect field).
// Outside the anonymous namespace: the file names it "LoadedFormController".
class LoadedFormController : public RootController {
public:
    LoadedFormController() = default;

    Button* okButton_ = nullptr;
    bool initCalled = false;
    Button* okSeenInInit = nullptr;

protected:
    bool internal_init() override {
        initCalled = true;
        okSeenInInit = okButton_;
        return Component::internal_init();
    }
};

void registerLoadedFormController() {
    static const bool registered = [] {
        ClassBuilder<LoadedFormController> builder;
        builder.clazz()
            .base<RootController>()
            .constructor<>()
            .field("okButton_", Scope::Public, &LoadedFormController::okButton_).connect();
        ReflectionRegistry::registerClass(builder);
        return true;
    }();
    (void)registered;
}

namespace {

const char* kFormText = R"({ rootView: { type: "RootView",
    components: [ { type: "LoadedFormController", name: "formController" } ],
    childViews: [ { type: "Button", name: "okButton", text: "OK" } ] } })";

}  // namespace

// The loader makes the controller the file names, the root view owns it and is its view.
TEST(ComponentRefs, AControllerInTheRootsComponentsIsMadeAndOwnedByTheRoot) {
    registerLoadedFormController();
    TestOwner owner;
    RootView& loaded = *read(owner, kFormText);
    auto* controller = dynamic_cast<LoadedFormController*>(loaded.findComponent("formController"));
    ASSERT_NE(controller, nullptr);
    EXPECT_EQ(controller->owner(), &loaded);
    EXPECT_EQ(controller->view(), &loaded);

    EXPECT_TRUE(controller->initialize());
    ASSERT_NE(controller->okButton_, nullptr);
    EXPECT_EQ(controller->okButton_->name(), "okButton");
    EXPECT_EQ(controller->okSeenInInit, controller->okButton_) << "bound before internal_init()";
}

// A view initializes the components it owns, after its children.
TEST(ComponentRefs, AViewInitializesTheComponentsItOwns) {
    registerLoadedFormController();
    TestOwner owner;
    auto* panel = owner.make<SubView>();
    auto* ok = new Button();
    ok->setName("okButton");
    panel->addChild(ok);
    auto* controller = panel->createOwned<LoadedFormController>();
    ASSERT_FALSE(controller->isInitialized());

    panel->initialize();

    EXPECT_TRUE(controller->isInitialized());
    EXPECT_TRUE(controller->initCalled);
}

// At design time a component whose class this program doesn't have is kept by a ComponentProxy and written back
// as read; "@name" references to it still resolve.
TEST(ComponentRefs, AComponentOfAnUnknownClassIsKeptAtDesignTime) {
    const std::string text = R"({ rootView: { type: "RootView",
        components: [ { type: "AppOnlyController", name: "appController", title: "T", limits: { low: 1, high: [2, 3] } } ],
        childViews: [ { type: "Button", name: "okButton" } ] } })";
    TestOwner owner;
    RootView& root = *makeRoot(owner);
    std::string error;
    ASSERT_TRUE(Bundle::instance().loadRootViewFromText(root, text, true, &error)) << error;
    auto* proxy = dynamic_cast<ComponentProxy*>(root.findComponent("appController"));
    ASSERT_NE(proxy, nullptr);
    EXPECT_EQ(proxy->typeName(), "AppOnlyController");
    EXPECT_EQ(proxy->owner(), &root);

    const std::string written = Bundle::instance().writeRootViewToText(root, "{}", true, false);
    EXPECT_EQ(countOf(written, "type: \"AppOnlyController\""), 1u) << written;
    EXPECT_EQ(countOf(written, "ComponentProxy"), 0u) << written;
    EXPECT_EQ(countOf(written, "name: \"appController\""), 1u) << written;
    EXPECT_EQ(countOf(written, "title: \"T\""), 1u) << written;
    EXPECT_EQ(countOf(written, "high: ["), 1u) << written;

    proxy->setName("renamed");
    const std::string renamed = Bundle::instance().writeRootViewToText(root, "{}", true, false);
    EXPECT_EQ(countOf(renamed, "name: \"renamed\""), 1u) << renamed;
}

// Outside design time an unknown class is still skipped.
TEST(ComponentRefs, AComponentOfAnUnknownClassIsSkippedAtRunTime) {
    TestOwner owner;
    RootView& loaded = *read(owner, R"({ rootView: { type: "RootView",
        components: [ { type: "AppOnlyController", name: "appController" } ] } })");
    EXPECT_EQ(loaded.findComponent("appController"), nullptr);
}

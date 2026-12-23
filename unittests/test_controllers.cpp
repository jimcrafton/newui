#include "newui/controllers.h"
#include "newui/win32/winheaders.h"
#include "newui/controls.h"
#include "newui/models.h"
#include "newui/rootcontroller.h"
#include "newui/rootview.h"
#include "newui/subview.h"

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "testowner.h"

// Covers the fully headless-testable surface of Model/Controller/Control/
// ViewController - no live HWND, RootView, or RunLoop needed, same as
// test_tabcontrol.cpp's simulated-click pattern. The one piece this
// deliberately doesn't cover: ViewController's animated present()/dismiss()
// path (appearingAnimation()/disappearingAnimation()) only actually defers
// anything once a live, pumped RunLoop is processing the idle task it
// posts to Application::instance().runLoop() - same "needs a real message
// pump, not covered headlessly" gap already documented for
// ThemedViewStyle::paint()/RootView elsewhere in this suite. The
// synchronous (no-animation) path exercised here is the default/common
// case and is fully covered.

using namespace newui;

namespace {

// ---------------------------------------------------------------------
// Model / Controller test fixtures
// ---------------------------------------------------------------------

class RecordingController : public Controller {
public:
    int modelChangedCount = 0;

    SyncReturn modelChanged(Model&) override {
        ++modelChangedCount;
        return SyncReturn::Handled;
    }
};

// ---------------------------------------------------------------------
// ViewController test fixture - loadView()/viewDidLoad() and every
// lifecycle hook increment a counter and append to a shared order log, so
// a test can assert both "did this fire" and "in what order".
// ---------------------------------------------------------------------

class RecordingViewController : public ViewController {
public:
    std::vector<std::string>* log = nullptr;
    int loadViewCallCount = 0;

protected:
    SubView* loadView() override {
        ++loadViewCallCount;
        if (log) log->push_back("loadView");
        auto* v = new SubView();
        v->setVisible(true);
        return v;
    }

    void viewDidLoad() override { if (log) log->push_back("viewDidLoad"); }
    void viewWillAppear() override { if (log) log->push_back("viewWillAppear"); }
    void viewDidAppear() override { if (log) log->push_back("viewDidAppear"); }
    void viewWillDisappear() override { if (log) log->push_back("viewWillDisappear"); }
    void viewDidDisappear() override { if (log) log->push_back("viewDidDisappear"); }
};

// ---------------------------------------------------------------------
// RootController test fixture - resolves a named child in internal_init(),
// same shape a generated delegate-wiring Controller subclass would use.
// ---------------------------------------------------------------------

class RecordingRootController : public RootController {
public:
    using RootController::RootController;

    SubView* resolvedChild = nullptr;
    bool internalInitCalled = false;

protected:
    bool internal_init() override {
        if (!Component::internal_init()) {
            return false;
        }
        internalInitCalled = true;
        resolvedChild = resolve<SubView>("child_");
        return true;
    }
};

// Reflected pointer fields for RootController's auto-binding. Registered by hand (what reflectgen
// emits for a real class), lazily, once.
class AutoBoundController : public RootController {
public:
    using RootController::RootController;

    SubView* child_ = nullptr;         // bound: a SubView named "child"
    Button* wrongType_ = nullptr;      // stays null: "wrongType" exists but is a plain SubView
    SubView* missing_ = nullptr;       // stays null: no view named "missing"
    int notAPointer_ = 0;
    SubView* unflagged_ = nullptr;     // stays null: matching view exists but no connect=true
    SubView* seenInInit = nullptr;     // child_ as observed inside internal_init()
    ListController* trayController_ = nullptr;  // bound: the root's own component "trayController"
    StringListModel* trayModel_ = nullptr;      // stays null: "trayModel" is a component of another class

protected:
    bool internal_init() override {
        seenInInit = child_;
        return Component::internal_init();
    }
};

void registerAutoBoundController() {
    static const bool registered = [] {
        using namespace newui::reflection;
        ClassBuilder<AutoBoundController> builder;
        builder.clazz()
            .field("child_", Scope::Public, &AutoBoundController::child_).connect()
            .field("wrongType_", Scope::Public, &AutoBoundController::wrongType_).connect()
            .field("missing_", Scope::Public, &AutoBoundController::missing_).connect()
            .field("notAPointer_", Scope::Public, &AutoBoundController::notAPointer_)
            .field("unflagged_", Scope::Public, &AutoBoundController::unflagged_)
            .field("trayController_", Scope::Public, &AutoBoundController::trayController_).connect()
            .field("trayModel_", Scope::Public, &AutoBoundController::trayModel_).connect();
        ReflectionRegistry::registerClass(builder);
        return true;
    }();
    (void)registered;
}

// A private connect field with no friend/macro, reached exactly the way reflectgen emits it
// (detail::AccessThief) - proves the whole private path binds at runtime.
class PrivateFieldController : public RootController {
public:
    using RootController::RootController;
    SubView* panel() const { return panel_; }

private:
    SubView* panel_ = nullptr;
};

}  // namespace

namespace newui::reflection::detail {
struct AccessThiefTag_PrivateFieldController_panel_ {
    friend constexpr auto accessThiefGet(AccessThiefTag_PrivateFieldController_panel_);
};
}
template struct newui::reflection::detail::AccessThief<
    newui::reflection::detail::AccessThiefTag_PrivateFieldController_panel_, &PrivateFieldController::panel_>;

namespace {

void registerPrivateFieldController() {
    static const bool registered = [] {
        using namespace newui::reflection;
        ClassBuilder<PrivateFieldController> builder;
        builder.clazz()
            .field("panel_", Scope::Private,
                   accessThiefGet(newui::reflection::detail::AccessThiefTag_PrivateFieldController_panel_{}))
            .connect();
        ReflectionRegistry::registerClass(builder);
        return true;
    }();
    (void)registered;
}

}  // namespace

// ---------------------------------------------------------------------
// Field::pointeeClass()
// ---------------------------------------------------------------------

TEST(FieldPointee, PointerFieldReportsItsPointeeClass) {
    registerAutoBoundController();
    const auto* clazz = newui::reflection::classinfo(std::type_index(typeid(AutoBoundController)));
    ASSERT_NE(clazz, nullptr);

    const auto* child = clazz->field("child_");
    ASSERT_NE(child, nullptr);
    EXPECT_TRUE(child->isPointer());
    EXPECT_TRUE(child->pointeeType() == std::type_index(typeid(SubView)));
    EXPECT_EQ(child->pointeeClass(), newui::reflection::classinfo(std::type_index(typeid(SubView))));
    // type() is still the pointer type itself
    EXPECT_TRUE(child->type() == std::type_index(typeid(SubView*)));
}

TEST(FieldPointee, NonPointerFieldHasNoPointee) {
    registerAutoBoundController();
    const auto* clazz = newui::reflection::classinfo(std::type_index(typeid(AutoBoundController)));
    const auto* plain = clazz->field("notAPointer_");
    ASSERT_NE(plain, nullptr);
    EXPECT_FALSE(plain->isPointer());
    EXPECT_EQ(plain->pointeeClass(), nullptr);
}

TEST(FieldPointee, ConnectFlagIsOnlySetWhereMarked) {
    registerAutoBoundController();
    const auto* clazz = newui::reflection::classinfo(std::type_index(typeid(AutoBoundController)));
    EXPECT_TRUE(clazz->field("child_")->needsConnection());
    EXPECT_FALSE(clazz->field("unflagged_")->needsConnection());
    EXPECT_FALSE(clazz->field("notAPointer_")->needsConnection());
}

// ---------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------

TEST(Model, AddViewIncreasesCount) {
    TestOwner owner;
    auto& model = *owner.make<Model>();
    auto* view = new SubView();

    EXPECT_EQ(model.viewCount(), 0u);
    model.addView(view);
    EXPECT_EQ(model.viewCount(), 1u);

    model.removeView(view);
    view->destroy();
    delete view;
}

TEST(Model, AddingSameViewTwiceIsNoOp) {
    TestOwner owner;
    auto& model = *owner.make<Model>();
    auto* view = new SubView();

    model.addView(view);
    model.addView(view);
    EXPECT_EQ(model.viewCount(), 1u);

    model.removeView(view);
    view->destroy();
    delete view;
}

TEST(Model, RemoveViewDecreasesCount) {
    TestOwner owner;
    auto& model = *owner.make<Model>();
    auto* view = new SubView();

    model.addView(view);
    model.removeView(view);
    EXPECT_EQ(model.viewCount(), 0u);

    view->destroy();
    delete view;
}

TEST(Model, RemovingAViewThatIsNotThereIsANoOp) {
    TestOwner owner;
    auto& model = *owner.make<Model>();
    auto* view = new SubView();
    auto* other = new SubView();

    model.addView(view);
    model.removeView(other);
    model.removeView(nullptr);
    EXPECT_EQ(model.viewCount(), 1u);
    model.addView(nullptr);
    EXPECT_EQ(model.viewCount(), 1u);

    model.removeView(view);
    view->destroy();
    delete view;
    other->destroy();
    delete other;
}

TEST(Model, UpdateAllViewsDoesNotCrashWithRegisteredViews) {
    TestOwner owner;
    auto& model = *owner.make<Model>();
    auto* a = new SubView();
    auto* b = new SubView();

    model.addView(a);
    model.addView(b);

    // Neither view has a live RootView here - markDirty() no-ops safely
    // in that case (see ViewStyle::markDirty()); this is really a
    // regression guard against a dangling views_ entry crashing this call.
    model.updateAllViews();

    model.removeView(a);
    model.removeView(b);
    a->destroy();
    delete a;
    b->destroy();
    delete b;
}

TEST(Model, SizeDefaultsToZero) {
    TestOwner owner;
    auto& model = *owner.make<Model>();
    EXPECT_EQ(model.size(), 0u);
}

namespace {

class FixedSizeModel : public Model {
public:
    std::size_t count = 0;
    std::size_t size() const override { return count; }
};

}  // namespace

TEST(Model, SizeIsOverridableByASubclass) {
    TestOwner owner;
    auto& model = *owner.make<FixedSizeModel>();
    EXPECT_EQ(model.size(), 0u);

    model.count = 42;
    EXPECT_EQ(model.size(), 42u);
}

TEST(TreeModel, ChildCountAndHasChildrenDefaultToZeroAndFalse) {
    TestOwner owner;
    auto& model = *owner.make<TreeModel>();
    EXPECT_EQ(model.childCount({}), 0u);
    EXPECT_FALSE(model.hasChildren({}));
    EXPECT_EQ(model.childCount({ 0u, 1u }), 0u);
}

namespace {

class FixedTreeModel : public TreeModel {
public:
    std::size_t rootChildren = 0;
    std::size_t childCount(const std::vector<std::size_t>& path) const override {
        return path.empty() ? rootChildren : 0u;
    }
};

}  // namespace

TEST(TreeModel, ChildCountAndHasChildrenAreOverridableByASubclass) {
    TestOwner owner;
    auto& model = *owner.make<FixedTreeModel>();
    EXPECT_FALSE(model.hasChildren({}));

    model.rootChildren = 3;
    EXPECT_EQ(model.childCount({}), 3u);
    EXPECT_TRUE(model.hasChildren({}));
}

// ---------------------------------------------------------------------
// Controller
// ---------------------------------------------------------------------

TEST(Controller, SetModelWiresModelChanged) {
    TestOwner owner;
    auto& controller = *owner.make<RecordingController>();
    Model& model = *new Model();

    controller.setModel(&model);
    EXPECT_EQ(controller.modelChangedCount, 0);

    model.setValue(std::any(42));
    EXPECT_EQ(controller.modelChangedCount, 1);

    model.setValue(std::any(43));
    EXPECT_EQ(controller.modelChangedCount, 2);
}

namespace {

// Reports its own destruction, to check who owns a Model.
class DestructionFlagModel : public Model {
public:
    explicit DestructionFlagModel(bool& destroyed) : destroyed_(destroyed) {}
    ~DestructionFlagModel() override { destroyed_ = true; }

private:
    bool& destroyed_;
};

}  // namespace

TEST(Controller, AModelNobodyOwnsBecomesTheControllers) {
    TestOwner owner;
    auto& controller = *owner.make<RecordingController>();
    Model* model = new Model();

    controller.setModel(model);

    EXPECT_EQ(model->owner(), &controller);
    EXPECT_EQ(controller.model(), model);
}

TEST(Controller, ReplacingModelFreesThePreviousAndOnlyTheNewOneNotifies) {
    TestOwner owner;
    auto& controller = *owner.make<RecordingController>();
    bool previousDestroyed = false;
    Model* previous = new DestructionFlagModel(previousDestroyed);
    controller.setModel(previous);
    previous->setValue(std::any(0));
    Model& replacement = *new Model();

    controller.setModel(&replacement);

    EXPECT_TRUE(previousDestroyed);
    EXPECT_EQ(controller.model(), &replacement);
    EXPECT_EQ(controller.componentCount(), 1u);
    replacement.setValue(std::any(1));
    EXPECT_EQ(controller.modelChangedCount, 2);
}

TEST(Controller, SettingNullDetachesAndFreesTheModel) {
    TestOwner owner;
    auto& controller = *owner.make<RecordingController>();
    bool destroyed = false;
    controller.setModel(new DestructionFlagModel(destroyed));

    controller.setModel(nullptr);

    EXPECT_TRUE(destroyed);
    EXPECT_EQ(controller.model(), nullptr);
    EXPECT_EQ(controller.componentCount(), 0u);
}

TEST(Controller, SettingTheSameModelAgainKeepsIt) {
    TestOwner owner;
    auto& controller = *owner.make<RecordingController>();
    bool destroyed = false;
    Model* model = new DestructionFlagModel(destroyed);
    controller.setModel(model);

    controller.setModel(model);

    EXPECT_FALSE(destroyed);
    model->setValue(std::any(1));
    EXPECT_EQ(controller.modelChangedCount, 1);
}

TEST(Controller, DeletingTheControllerDestroysItsModel) {
    bool destroyed = false;
    auto* controller = new RecordingController();
    controller->setModel(new DestructionFlagModel(destroyed));
    EXPECT_FALSE(destroyed);
    delete controller;   // the plain delete path, as opposed to free() below
    EXPECT_TRUE(destroyed);
}

TEST(Controller, FreeingTheControllerFreesItsModel) {
    bool destroyed = false;
    auto* controller = new RecordingController();
    controller->setModel(new DestructionFlagModel(destroyed));

    controller->free();

    EXPECT_TRUE(destroyed);
}

TEST(Controller, AModelOwnedElsewhereIsOnlyUsedAndOutlivesTheController) {
    TestOwner owner;
    bool destroyed = false;
    Model* model = owner.make<DestructionFlagModel>(destroyed);
    auto* controller = new RecordingController();

    controller->setModel(model);
    EXPECT_EQ(model->owner(), &owner.component());
    model->setValue(std::any(1));
    EXPECT_EQ(controller->modelChangedCount, 1);

    controller->free();
    EXPECT_FALSE(destroyed);
    model->setValue(std::any(2));   // the freed controller is no longer subscribed
}

TEST(Controller, ReplacingAModelOwnedElsewhereLeavesItAlone) {
    TestOwner owner;
    bool destroyed = false;
    Model* shared = owner.make<DestructionFlagModel>(destroyed);
    auto& controller = *owner.make<RecordingController>();
    controller.setModel(shared);

    controller.setModel(new Model());

    EXPECT_FALSE(destroyed);
    EXPECT_EQ(shared->owner(), &owner.component());
    shared->setValue(std::any(1));
    EXPECT_EQ(controller.modelChangedCount, 0);
}

TEST(Controller, FreeingItsOwnModelDirectlyClearsModel) {
    TestOwner owner;
    auto& controller = *owner.make<RecordingController>();
    Model* model = new Model();
    controller.setModel(model);

    model->free();

    EXPECT_EQ(controller.model(), nullptr);
}

TEST(Controller, OneModelCanBackTwoControllers) {
    TestOwner owner;
    Model* shared = owner.make<Model>();
    auto& first = *owner.make<RecordingController>();
    auto& second = *owner.make<RecordingController>();
    first.setModel(shared);
    second.setModel(shared);

    shared->setValue(std::any(1));

    EXPECT_EQ(first.modelChangedCount, 1);
    EXPECT_EQ(second.modelChangedCount, 1);
}

// ---------------------------------------------------------------------
// Control - click tracking (see controls.cpp)
// ---------------------------------------------------------------------

TEST(Control, ClickFiresWhenReleaseIsInsideBounds) {
    auto* button = new Button();
    button->setBounds(Rect(0, 0, 100, 30));

    int clickCount = 0;
    button->onClick.add([&clickCount](Control&) {
        ++clickCount;
        return SyncReturn::Handled;
    });

    button->onMouseDown(*button, Point(10, 10), 0, 0);
    button->onMouseUp(*button, Point(20, 20), 0, 0);

    EXPECT_EQ(clickCount, 1);

    button->destroy();
    delete button;
}

TEST(Control, ClickDoesNotFireWhenReleaseIsOutsideBounds) {
    auto* button = new Button();
    button->setBounds(Rect(0, 0, 100, 30));

    int clickCount = 0;
    button->onClick.add([&clickCount](Control&) {
        ++clickCount;
        return SyncReturn::Handled;
    });

    button->onMouseDown(*button, Point(10, 10), 0, 0);
    button->onMouseUp(*button, Point(500, 500), 0, 0);  // released well outside

    EXPECT_EQ(clickCount, 0);

    button->destroy();
    delete button;
}

TEST(Control, ClickDoesNotFireWithoutAPrecedingMouseDown) {
    auto* button = new Button();
    button->setBounds(Rect(0, 0, 100, 30));

    int clickCount = 0;
    button->onClick.add([&clickCount](Control&) {
        ++clickCount;
        return SyncReturn::Handled;
    });

    button->onMouseUp(*button, Point(10, 10), 0, 0);

    EXPECT_EQ(clickCount, 0);

    button->destroy();
    delete button;
}

TEST(Control, ClickDoesNotFireWhenDisabled) {
    auto* button = new Button();
    button->setBounds(Rect(0, 0, 100, 30));
    button->setEnabled(false);

    int clickCount = 0;
    button->onClick.add([&clickCount](Control&) {
        ++clickCount;
        return SyncReturn::Handled;
    });

    button->onMouseDown(*button, Point(10, 10), 0, 0);
    button->onMouseUp(*button, Point(10, 10), 0, 0);

    EXPECT_EQ(clickCount, 0);

    button->destroy();
    delete button;
}

TEST(Control, DisablingMidPressCancelsTracking) {
    auto* button = new Button();
    button->setBounds(Rect(0, 0, 100, 30));

    int clickCount = 0;
    button->onClick.add([&clickCount](Control&) {
        ++clickCount;
        return SyncReturn::Handled;
    });

    button->onMouseDown(*button, Point(10, 10), 0, 0);
    button->setEnabled(false);
    button->setEnabled(true);
    button->onMouseUp(*button, Point(10, 10), 0, 0);

    EXPECT_EQ(clickCount, 0);

    button->destroy();
    delete button;
}

// ---------------------------------------------------------------------
// ViewController - synchronous (no-animation) present()/dismiss() path
// ---------------------------------------------------------------------

TEST(ViewController, ViewIsLazilyBuiltOnFirstAccessOnly) {
    TestOwner owner;
    auto& vc = *owner.make<RecordingViewController>();

    EXPECT_FALSE(vc.isViewLoaded());
    EXPECT_EQ(vc.loadViewCallCount, 0);

    SubView* v1 = vc.view();
    EXPECT_TRUE(vc.isViewLoaded());
    EXPECT_EQ(vc.loadViewCallCount, 1);

    SubView* v2 = vc.view();
    EXPECT_EQ(v1, v2);
    EXPECT_EQ(vc.loadViewCallCount, 1);
}

TEST(ViewController, PresentAttachesViewAndFiresLifecycleInOrder) {
    std::vector<std::string> log;
    TestOwner owner;
    auto& vc = *owner.make<RecordingViewController>();
    vc.log = &log;

    auto* container = new SubView();
    vc.present(container);

    ASSERT_EQ(container->childViews().size(), 1u);
    EXPECT_EQ(container->childViews()[0], vc.view());

    EXPECT_EQ(log, (std::vector<std::string>{"loadView", "viewDidLoad", "viewWillAppear", "viewDidAppear"}));

    vc.dismiss();
    container->destroy();
    delete container;
}

TEST(ViewController, DismissDetachesViewAndFiresLifecycleInOrder) {
    std::vector<std::string> log;
    TestOwner owner;
    auto& vc = *owner.make<RecordingViewController>();
    vc.log = &log;

    auto* container = new SubView();
    vc.present(container);
    log.clear();

    vc.dismiss();

    EXPECT_EQ(container->childViews().size(), 0u);
    EXPECT_EQ(log, (std::vector<std::string>{"viewWillDisappear", "viewDidDisappear"}));

    container->destroy();
    delete container;
}

TEST(ViewController, DismissWithoutPresentIsNoOp) {
    std::vector<std::string> log;
    TestOwner owner;
    auto& vc = *owner.make<RecordingViewController>();
    vc.log = &log;

    vc.dismiss();

    EXPECT_TRUE(log.empty());
}

TEST(ViewController, AddChildControllerSetsContainmentAndAttachesIntoParentsView) {
    TestOwner owner;
    auto& parent = *owner.make<RecordingViewController>();
    auto* child = new RecordingViewController();

    parent.addChildController(child);

    EXPECT_EQ(child->parentController(), &parent);
    ASSERT_EQ(parent.childControllers().size(), 1u);
    EXPECT_EQ(parent.childControllers()[0], child);

    ASSERT_EQ(parent.view()->childViews().size(), 1u);
    EXPECT_EQ(parent.view()->childViews()[0], child->view());

    // Deleting a still-presented child directly (not via dismiss()/
    // removeFromParentController() first) must still unlink it from the
    // parent's childControllers_ - otherwise parent is left holding a
    // dangling pointer.
    delete child;
    EXPECT_TRUE(parent.childControllers().empty());
}

TEST(ViewController, RemoveFromParentControllerClearsContainment) {
    TestOwner owner;
    auto& parent = *owner.make<RecordingViewController>();
    auto& child = *owner.make<RecordingViewController>();

    parent.addChildController(&child);
    child.removeFromParentController();

    EXPECT_EQ(child.parentController(), nullptr);
    EXPECT_TRUE(parent.childControllers().empty());
    EXPECT_TRUE(parent.view()->childViews().empty());
}

// ---------------------------------------------------------------------
// RootController
// ---------------------------------------------------------------------

TEST(RootController, ViewReturnsTheConstructorArgument) {
    TestOwner owner;
    auto& root = *owner.make<RootView>(nullptr, nullptr, Rect(0, 0, 100, 100), "root");
    auto& controller = *owner.make<RootController>(&root);

    EXPECT_EQ(controller.view(), &root);
}

TEST(RootController, ViewIsNullWhenConstructedWithNullptr) {
    TestOwner owner;
    auto& controller = *owner.make<RootController>(nullptr);

    EXPECT_EQ(controller.view(), nullptr);
}

TEST(RootController, ResolveFindsANamedChildAndCastsIt) {
    TestOwner owner;
    auto& root = *owner.make<RootView>(nullptr, nullptr, Rect(0, 0, 100, 100), "root");
    auto* child = new SubView();
    child->setName("child_");
    root.addChild(child);

    auto& controller = *owner.make<RecordingRootController>(&root);
    EXPECT_TRUE(controller.initialize());

    EXPECT_TRUE(controller.internalInitCalled);
    EXPECT_EQ(controller.resolvedChild, child);
}

TEST(RootController, ResolveReturnsNullptrForAMissingName) {
    TestOwner owner;
    auto& root = *owner.make<RootView>(nullptr, nullptr, Rect(0, 0, 100, 100), "root");

    auto& controller = *owner.make<RecordingRootController>(&root);
    EXPECT_TRUE(controller.initialize());

    EXPECT_EQ(controller.resolvedChild, nullptr);
}

TEST(RootController, ResolveReturnsNullptrWithNoView) {
    TestOwner owner;
    auto& controller = *owner.make<RecordingRootController>(nullptr);

    EXPECT_TRUE(controller.initialize());

    EXPECT_EQ(controller.resolvedChild, nullptr);
}

TEST(RootController, InitializeAutoBindsReflectedViewFieldsByName) {
    registerAutoBoundController();
    TestOwner owner;
    auto& root = *owner.make<RootView>(nullptr, nullptr, Rect(0, 0, 100, 100), "root");
    auto* child = new SubView();
    child->setName("child");
    root.addChild(child);
    auto* other = new SubView();
    other->setName("wrongType");
    root.addChild(other);
    auto* third = new SubView();
    third->setName("unflagged");
    root.addChild(third);

    auto& controller = *owner.make<AutoBoundController>(&root);
    EXPECT_TRUE(controller.initialize());

    EXPECT_EQ(controller.unflagged_, nullptr);  // no connect=true, so never touched
    EXPECT_EQ(controller.child_, child);
    EXPECT_EQ(controller.wrongType_, nullptr);  // found view isn't a Button
    EXPECT_EQ(controller.missing_, nullptr);
    EXPECT_EQ(controller.seenInInit, child);    // bound before internal_init() ran
}

// A field of a non-view component type binds to the root view's own component of that name (a Designer tray
// controller/model), checked by class like a view.
TEST(RootController, InitializeAutoBindsAComponentFieldToTheRootsComponentOfThatName) {
    registerAutoBoundController();
    TestOwner owner;
    auto& root = *owner.make<RootView>(nullptr, nullptr, Rect(0, 0, 100, 100), "root");
    auto* controllerComponent = new ListController();
    controllerComponent->setName("trayController");
    root.addComponent(controllerComponent);
    auto* notAModel = new ListController();
    notAModel->setName("trayModel");
    root.addComponent(notAModel);

    auto& controller = *owner.make<AutoBoundController>(&root);
    EXPECT_TRUE(controller.initialize());

    EXPECT_EQ(controller.trayController_, controllerComponent);
    EXPECT_EQ(controller.trayModel_, nullptr);
}

TEST(RootController, AutoBindsAPrivateFieldWithoutAFriendMacro) {
    registerPrivateFieldController();
    TestOwner owner;
    auto& root = *owner.make<RootView>(nullptr, nullptr, Rect(0, 0, 100, 100), "root");
    auto* panel = new SubView();
    panel->setName("panel");
    root.addChild(panel);

    auto& controller = *owner.make<PrivateFieldController>(&root);
    EXPECT_TRUE(controller.initialize());

    EXPECT_EQ(controller.panel(), panel);
}

TEST(RootController, InitializeIsIdempotent) {
    TestOwner owner;
    auto& root = *owner.make<RootView>(nullptr, nullptr, Rect(0, 0, 100, 100), "root");
    auto* child = new SubView();
    child->setName("child_");
    root.addChild(child);

    auto& controller = *owner.make<RecordingRootController>(&root);
    EXPECT_TRUE(controller.initialize());
    controller.internalInitCalled = false;

    EXPECT_TRUE(controller.initialize());
    EXPECT_FALSE(controller.internalInitCalled);  // second call is a no-op, per Component::initialize()
}

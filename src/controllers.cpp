#include "newui/newui.h"
#include "newui/controllers.h"
#include "controllers_platform.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>

#include "newui/animation.h"
#include "newui/application.h"
#include "newui/dialogs.h"
#include "newui/frame.h"
#include "newui/items.h"
#include "newui/reflection.h"
#include "newui/runloop.h"
#include "newui/subview.h"
#include "newui/view.h"

namespace newui
{
    // ---------------------------------------------------------------------
    // Controller
    // ---------------------------------------------------------------------

    Controller::~Controller() {
        modelChangedConnection_.disconnect();
    }

    void Controller::setModel(Model* val) {
        if (val == model_) {
            return;
        }
        modelChangedConnection_.disconnect();
        Model* replaced = model_;
        model_ = val;
        if (model_ != nullptr) {
            if (model_->owner() == nullptr) {
                addComponent(model_);
            }
            modelChangedConnection_ = model_->onChanged.add(this, &Controller::modelChanged);
        }
        if (replaced != nullptr && replaced->owner() == this) {
            replaced->free();
        }
    }

    void Controller::notification(Component& component, Operation operation) {
        if (operation == Operation::Removing && &component == model_) {
            modelChangedConnection_.disconnect();
            model_ = nullptr;
        }
        Component::notification(component, operation);
    }

    // notification() is not called while this is being freed, and a subclass destructor still looks at model().
    void Controller::freeOwnedComponent(Component& component) {
        if (&component == model_) {
            modelChangedConnection_.disconnect();
            model_ = nullptr;
        }
        Component::freeOwnedComponent(component);
    }

    // ---------------------------------------------------------------------
    // FrameController
    // ---------------------------------------------------------------------

    FrameController::FrameController(Frame& frame) : frame_(frame) {
        createdConnection_ = frame_.onCreated.add(this, &FrameController::handleCreated);
        closingConnection_ = frame_.onClosing.add(this, &FrameController::handleClosing);
        sizedConnection_ = frame_.onSizeChanged.add(this, &FrameController::handleSized);
    }

    // The Frame may outlive this controller and keeps calling whatever it was given, so unsubscribe (as Controller does from its Model).
    FrameController::~FrameController() {
        frame_.onCreated.remove(createdConnection_);
        frame_.onClosing.remove(closingConnection_);
        frame_.onSizeChanged.remove(sizedConnection_);
    }

    void FrameController::load() {
        if (loaded_) {
            return;
        }
        // Checked here rather than in the constructor: the caller attaches the controller after making it.
        if (owner() != &frame_) {
            loadError_ = "a FrameController must be owned by its frame: frame->addComponent(new T(*frame))";
            assert(false && "newui::FrameController is not owned by its frame");
            return;
        }
        loadError_.clear();
        loaded_ = true;
        // Normally runs inside WM_CREATE, and an exception must not unwind through the window procedure.
        try {
            frameDidLoad();
        } catch (const std::exception& error) {
            loadError_ = error.what();
        }
    }

    SyncReturn FrameController::handleCreated(Frame&) {
        load();
        if (!loadError_.empty()) {
            std::fprintf(stderr, "newui: frameDidLoad failed: %s\n", loadError_.c_str());
            detail::postQuit(1);
        }
        return SyncReturn::Ignored;
    }

    SyncReturn FrameController::handleClosing(Frame&, bool& canClose) {
        frameShouldClose(canClose);
        if (canClose) {
            frameWillClose();
        }
        return SyncReturn::Ignored;
    }

    SyncReturn FrameController::handleSized(Frame&, const Size& size) {
        if (loaded_) {
            frameDidResize(size);
        }
        return SyncReturn::Ignored;
    }

    // ---------------------------------------------------------------------
    // ViewController
    // ---------------------------------------------------------------------

    ViewController::~ViewController() {
        // Unlink from a parent's childControllers_ if this is being
        // deleted directly (without dismiss()/removeFromParentController()
        // first) - otherwise the parent is left holding a dangling
        // pointer. Plain bookkeeping, not a virtual call, so it's safe to
        // do here unlike viewWillDisappear()/viewDidDisappear() (see this
        // destructor's own doc comment in controllers.h).
        if (parentController_ != nullptr) {
            auto& siblings = parentController_->childControllers_;
            siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
        }
        for (ViewController* child : childControllers_) {
            child->parentController_ = nullptr;
        }

        if (animationLoop_ != nullptr) {
            animationLoop_->cancelPosts(this);
            animationLoop_ = nullptr;
        }
        // view_ is cleared if the view has already been destroyed (by its parent or its owner): nothing is left to do.
        // Taken out first: destroying the view clears view_ through its onFreeing().
        SubView* const view = std::exchange(view_, nullptr);
        if (view != nullptr) {
            // The container is only touched while it still holds the view: it may itself be gone.
            if (container_ != nullptr && view->parent() == container_) {
                container_->removeChild(view);
            }
            // An owned view is its owner's to free.
            if (view->owner() == nullptr) {
                view->free();
            }
        }
    }

    SubView* ViewController::view() {
        if (view_ == nullptr && !viewGone_) {
            view_ = loadView();
            if (view_ != nullptr) {
                connect(view_->onFreeing(), [this](Component&) {
                    view_ = nullptr;
                    viewGone_ = true;
                    return SyncReturn(SyncReturn::Ignored);
                });
            }
            viewDidLoad();
        }
        return view_;
    }

    void ViewController::present(View* container, ViewController* parent) {
        if (container == nullptr) {
            return;
        }

        container_ = container;
        parentController_ = parent;
        if (parent != nullptr) {
            parent->childControllers_.push_back(this);
        }

        container_->addChild(view());

        viewWillAppear();
        waitForAnimationThen(appearingAnimation(), &ViewController::finishAppearing);
    }

    void ViewController::dismiss() {
        if (container_ == nullptr) {
            return;
        }

        viewWillDisappear();
        waitForAnimationThen(disappearingAnimation(), &ViewController::finishDisappearing);
    }

    void ViewController::addChildController(ViewController* child, ChildOwnership ownership) {
        if (child == nullptr) {
            return;
        }
        if (ownership == ChildOwnership::Parent) {
            addComponent(child);
            if (child->owner() != this) {
                return;
            }
        }
        child->present(view(), this);
    }

    void ViewController::finishAppearing() {
        viewDidAppear();
    }

    void ViewController::finishDisappearing() {
        // As in the destructor: the view, and with it the container, may have been destroyed meanwhile.
        if (container_ != nullptr && view_ != nullptr && view_->parent() == container_) {
            container_->removeChild(view_);
        }

        if (parentController_ != nullptr) {
            auto& siblings = parentController_->childControllers_;
            siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
            parentController_ = nullptr;
        }

        container_ = nullptr;
        viewDidDisappear();
    }

    void ViewController::waitForAnimationThen(Animation* animation, void (ViewController::* onComplete)()) {
        if (animation == nullptr) {
            (this->*onComplete)();
            return;
        }

        RunLoop& loop = RunLoop::current();
        if (loop) {
            animationLoop_ = &loop;
            loop.postIdle(this, [this, animation, onComplete]() {
                if (AnimationManager::currentFrame() < animation->endTime()) {
                    return false;
                }
                (this->*onComplete)();
                return true;
                });
        }
    }

    // ---------------------------------------------------------------------
    // DocumentController
    // ---------------------------------------------------------------------

    void DocumentController::notification(Component& component, Operation operation) {
        if (operation == Operation::Removing) {
            const auto it = std::find_if(documents_.begin(), documents_.end(),
                [&component](Document* document) { return static_cast<Component*>(document) == &component; });
            if (it != documents_.end()) {
                const bool wasActive = (activeDocument_ == *it);
                documents_.erase(it);
                if (wasActive) {
                    setActiveDocument(documents_.empty() ? nullptr : documents_.back());
                }
            }
        }
        Controller::notification(component, operation);
    }

    void DocumentController::setActiveDocument(Document* document) {
        if (document != nullptr
                && std::find(documents_.begin(), documents_.end(), document) == documents_.end()) {
            return;
        }
        if (activeDocument_ == document) {
            return;
        }
        activeDocument_ = document;
        onActiveDocumentChanged(*this);
    }

    void DocumentController::addDocument(Document* document) {
        if (document == nullptr) {
            return;
        }
        if (std::find(documents_.begin(), documents_.end(), document) != documents_.end()) {
            return;
        }
        addComponent(document);
        if (document->owner() != this) {
            return;
        }
        documents_.push_back(document);
        onDocumentAdded(*this, *document);
        setActiveDocument(document);
    }

    bool DocumentController::openDocument(Document* document, const std::string& path) {
        addDocument(document);
        return document != nullptr ? document->load(path) : false;
    }

    namespace {
        std::string displayNameFor(const Document& document) {
            if (!document.hasFilePath()) {
                return "Untitled";
            }
            const std::string& path = document.filePath();
            std::size_t slash = path.find_last_of("\\/");
            return slash == std::string::npos ? path : path.substr(slash + 1);
        }
    }

    bool DocumentController::confirmDiscardChanges(Document& document) {
        if (!document.isModified()) {
            return true;
        }

        UnsavedChangesChoice choice = askUnsavedChanges(document);

        switch (choice) {
            case UnsavedChangesChoice::Discard:
                return true;
            case UnsavedChangesChoice::Save:
                return saveDocument(document);
            case UnsavedChangesChoice::Cancel:
            default:
                return false;
        }
    }

    UnsavedChangesChoice DocumentController::askUnsavedChanges(Document& document) {
        if (unsavedChangesHandler_) {
            return unsavedChangesHandler_(document);
        }
        DialogResult result = Dialog::showMessageBox(detail::activeNativeWindow(),
            "Save changes to " + displayNameFor(document) + "?", "Unsaved changes",
            MessageBoxButtons::YesNoCancel, MessageBoxIcon::Warning);
        return result == DialogResult::Yes ? UnsavedChangesChoice::Save
            : result == DialogResult::No ? UnsavedChangesChoice::Discard
            : UnsavedChangesChoice::Cancel;
    }

    std::string DocumentController::chooseSavePath(Document& document) {
        if (savePathProvider_) {
            return savePathProvider_(document);
        }
        std::string path;
        FileDialogOptions options;
        options.title = "Save As";
        Dialog::showSaveFile(detail::activeNativeWindow(), options, path);
        return path;
    }

    std::string DocumentController::chooseOpenPath() {
        if (openPathProvider_) {
            return openPathProvider_();
        }
        std::string path;
        FileDialogOptions options;
        options.title = "Open";
        Dialog::showOpenFile(detail::activeNativeWindow(), options, path);
        return path;
    }

    void DocumentController::reportError(const std::string& message) {
        if (errorHandler_) {
            errorHandler_(message);
        } else {
            Dialog::showMessageBox(detail::activeNativeWindow(), message, "Error", MessageBoxButtons::Ok, MessageBoxIcon::Error);
        }
    }

    bool DocumentController::saveDocument(Document& document) {
        if (!document.hasFilePath()) {
            return saveDocumentAs(document);
        }
        if (!document.save()) {
            std::string message = "Could not save " + document.filePath();
            reportError(message);
            return false;
        }
        return true;
    }

    bool DocumentController::saveDocumentAs(Document& document) {
        std::string path = chooseSavePath(document);
        if (path.empty()) {
            return false;  // Save As cancelled
        }
        if (!document.save(path)) {
            std::string message = "Could not save " + path;
            reportError(message);
            return false;
        }
        return true;
    }

    bool DocumentController::openInto(Document& document, const std::string& path) {
        if (!confirmDiscardChanges(document)) {
            return false;
        }
        std::string target = path;
        if (target.empty()) {
            target = chooseOpenPath();
            if (target.empty()) {
                return false;
            }
        }
        if (!document.load(target)) {
            std::string message = "Could not open " + target;
            reportError(message);
            return false;
        }
        return true;
    }

    bool DocumentController::newInto(Document& document, const std::function<void()>& clearContent) {
        if (!confirmDiscardChanges(document)) {
            return false;
        }
        if (clearContent) {
            clearContent();
        }
        document.reset();
        return true;
    }

    bool DocumentController::closeDocumentWithPrompt(Document* document) {
        if (document == nullptr
                || std::find(documents_.begin(), documents_.end(), document) == documents_.end()) {
            return true;
        }
        if (!confirmDiscardChanges(*document)) {
            return false;
        }
        closeDocument(document);
        return true;
    }

    void DocumentController::closeDocument(Document* document) {
        if (document == nullptr) {
            return;
        }
        auto it = std::find(documents_.begin(), documents_.end(), document);
        if (it == documents_.end()) {
            return;
        }

        onDocumentWillClose(*this, *document);

        bool wasActive = (activeDocument_ == document);
        documents_.erase(it);
        document->free();

        if (wasActive) {
            setActiveDocument(documents_.empty() ? nullptr : documents_.back());
        }
    }

    // ---------------------------------------------------------------------
    // ItemController
    // ---------------------------------------------------------------------

    void ItemController::releaseItem(Item* item) {
        if (item == nullptr) {
            return;
        }
        pool_.push_back(std::unique_ptr<Item>(item));
    }

    Item* ItemController::instantiateItem(const std::string& className) const {
        const reflection::Class* cls = reflection::classinfo(className);
        if (cls == nullptr) {
            throw std::runtime_error(
                "ItemController::instantiateItem: unknown Item class \"" + className
                + "\" - not registered (did registerReflectionData() run before this?)");
        }
        void* raw = nullptr;
        cls->createInstance(&raw);
        if (raw == nullptr) {
            throw std::runtime_error(
                "ItemController::instantiateItem: Class::createInstance() failed for \"" + className
                + "\" (no registered default constructor, or an abstract class?)");
        }
        return static_cast<Item*>(raw);
    }

    Item* ItemController::takeFromPoolOrInstantiate(const std::string& className) {
        if (!pool_.empty()) {
            std::unique_ptr<Item> item = std::move(pool_.back());
            pool_.pop_back();
            return item.release();
        }
        return instantiateItem(className);
    }

    // ---------------------------------------------------------------------
    // ListController
    // ---------------------------------------------------------------------

    ListController::ListController() {
        setDefaultItemClassName("ListItem");
    }

    ListItem* ListController::createItem(std::size_t /*index*/) {
        return static_cast<ListItem*>(takeFromPoolOrInstantiate(defaultItemClassName()));
    }

    float ListController::totalHeight() const {
        float total = 0.0f;
        std::size_t count = itemCount();
        for (std::size_t i = 0; i < count; ++i) {
            total += itemHeight(i);
        }
        return total;
    }

    float ListController::itemOffset(std::size_t index) const {
        float offset = 0.0f;
        std::size_t count = itemCount();
        std::size_t last = index < count ? index : count;
        for (std::size_t i = 0; i < last; ++i) {
            offset += itemHeight(i);
        }
        return offset;
    }

    std::size_t ListController::indexAt(float contentY) const {
        std::size_t count = itemCount();
        float offset = 0.0f;
        for (std::size_t i = 0; i < count; ++i) {
            float height = itemHeight(i);
            if (contentY < offset + height) {
                return i;
            }
            offset += height;
        }
        return count;
    }

    // ---------------------------------------------------------------------
    // TreeController
    // ---------------------------------------------------------------------

    TreeController::TreeController() {
        setDefaultItemClassName("TreeItem");
    }

    TreeItem* TreeController::createItem(const std::vector<std::size_t>& /*path*/) {
        return static_cast<TreeItem*>(takeFromPoolOrInstantiate(defaultItemClassName()));
    }

    float TreeController::totalHeight() const {
        float total = 0.0f;
        std::size_t count = visibleCount();
        for (std::size_t i = 0; i < count; ++i) {
            total += itemHeight(i);
        }
        return total;
    }

    float TreeController::itemOffset(std::size_t visibleIndex) const {
        float offset = 0.0f;
        std::size_t count = visibleCount();
        std::size_t last = visibleIndex < count ? visibleIndex : count;
        for (std::size_t i = 0; i < last; ++i) {
            offset += itemHeight(i);
        }
        return offset;
    }

    std::size_t TreeController::indexAt(float contentY) const {
        std::size_t count = visibleCount();
        float offset = 0.0f;
        for (std::size_t i = 0; i < count; ++i) {
            float height = itemHeight(i);
            if (contentY < offset + height) {
                return i;
            }
            offset += height;
        }
        return count;
    }

    void TreeController::rebuildVisibleListIfNeeded() const {
        if (!visibleListDirty_) {
            return;
        }
        visiblePaths_.clear();
        appendVisibleChildren(std::vector<std::size_t>());
        visibleListDirty_ = false;
    }

    void TreeController::appendVisibleChildren(const std::vector<std::size_t>& parentPath) const {
        const TreeModel* treeModel = model();
        if (treeModel == nullptr) {
            return;
        }
        std::size_t count = treeModel->childCount(parentPath);
        for (std::size_t i = 0; i < count; ++i) {
            std::vector<std::size_t> childPath = parentPath;
            childPath.push_back(i);
            visiblePaths_.push_back(childPath);
            if (isExpanded(childPath)) {
                appendVisibleChildren(childPath);
            }
        }
    }

    // ---------------------------------------------------------------------
    // TableController
    // ---------------------------------------------------------------------

    TableController::TableController() {
        setDefaultItemClassName("TableItem");
    }

    TableItem* TableController::createItem(std::size_t /*row*/, std::size_t /*col*/) {
        return static_cast<TableItem*>(takeFromPoolOrInstantiate(defaultItemClassName()));
    }

    float TableController::columnWidth(std::size_t column) const {
        auto it = columnWidths_.find(column);
        return it != columnWidths_.end() ? it->second : defaultColumnWidth_;
    }

    void TableController::setColumnWidth(std::size_t column, float width) {
        if (width <= 0.0f) {
            throw std::runtime_error("TableController::setColumnWidth: width must be positive");
        }
        columnWidths_[column] = width;
        onDataChanged(*this);
    }

    // The column loops below are O(columnCount()) - a table's column count is small by nature
    // (rows are what scale), unlike ListController's O(itemCount()) row loops.
    float TableController::totalWidth() const {
        float total = 0.0f;
        std::size_t count = columnCount();
        for (std::size_t c = 0; c < count; ++c) {
            total += columnWidth(c);
        }
        return total;
    }

    float TableController::columnOffset(std::size_t column) const {
        float offset = 0.0f;
        std::size_t count = columnCount();
        std::size_t last = column < count ? column : count;
        for (std::size_t c = 0; c < last; ++c) {
            offset += columnWidth(c);
        }
        return offset;
    }

    std::size_t TableController::columnAt(float contentX) const {
        std::size_t count = columnCount();
        if (contentX < 0.0f) {
            return count;
        }
        float offset = 0.0f;
        for (std::size_t c = 0; c < count; ++c) {
            offset += columnWidth(c);
            if (contentX < offset) {
                return c;
            }
        }
        return count;
    }

    std::size_t TableController::rowAt(float contentY) const {
        std::size_t count = rowCount();
        const float rowHeight = resolvedRowHeight();
        if (contentY < 0.0f || rowHeight <= 0.0f) {
            return count;
        }
        double row = std::floor(double(contentY) / double(rowHeight));
        return row < double(count) ? std::size_t(row) : count;
    }

    ControlSize Controller::ownerControlSize() const {
        const auto* view = dynamic_cast<const View*>(owner());
        return view != nullptr ? view->effectiveControlSize() : ControlSize::Regular;
    }

    namespace {
        // A table's automatic heights: its Regular size at 100%, scaled with the UI text at the owner's control size.
        float scaledTableHeight(float regular, const Controller& controller) {
            return std::round(regular * FontManager::uiFontSize(controller.ownerControlSize()) / FontManager::kUiReferenceSize);
        }
    }

    float ListController::resolvedItemHeight() const {
        return defaultItemHeight_ > 0.0f ? defaultItemHeight_ : FontManager::uiControlHeight(ownerControlSize());
    }

    float TreeController::resolvedItemHeight() const {
        return defaultItemHeight_ > 0.0f ? defaultItemHeight_ : FontManager::uiControlHeight(ownerControlSize());
    }

    float TableController::resolvedRowHeight() const {
        return rowHeight_ > 0.0f ? rowHeight_ : scaledTableHeight(22.0f, *this);
    }

    float TableController::resolvedHeaderHeight() const {
        return headerHeight_ >= 0.0f ? headerHeight_ : scaledTableHeight(24.0f, *this);
    }

} // namespace newui

#include "newui/undostack.h"
#include "newui/win32/winheaders.h"

#include <gtest/gtest.h>

namespace {

// Delegate::Callback is a std::function, so a capturing lambda is fine here
// (unlike Delegate::FunctionPtr elsewhere in this codebase's tests).
newui::UndoableAction makeCounterAction(int& counter, std::string description) {
    newui::UndoableAction action;
    action.description = std::move(description);
    action.doIt = [&counter] { ++counter; };
    action.undoIt = [&counter] { --counter; };
    return action;
}

}  // namespace

TEST(UndoStack, PushPerformsDoItImmediately) {
    newui::UndoStack stack;
    int counter = 0;

    stack.push(makeCounterAction(counter, "increment"));

    EXPECT_EQ(counter, 1);
}

TEST(UndoStack, CanUndoCanRedoReflectStackState) {
    newui::UndoStack stack;
    int counter = 0;

    EXPECT_FALSE(stack.canUndo());
    EXPECT_FALSE(stack.canRedo());

    stack.push(makeCounterAction(counter, "increment"));
    EXPECT_TRUE(stack.canUndo());
    EXPECT_FALSE(stack.canRedo());

    stack.undo();
    EXPECT_FALSE(stack.canUndo());
    EXPECT_TRUE(stack.canRedo());
}

TEST(UndoStack, UndoCallsUndoItAndRedoCallsDoItAgain) {
    newui::UndoStack stack;
    int counter = 0;

    stack.push(makeCounterAction(counter, "increment"));
    EXPECT_EQ(counter, 1);

    stack.undo();
    EXPECT_EQ(counter, 0);

    stack.redo();
    EXPECT_EQ(counter, 1);
}

TEST(UndoStack, MultipleActionsUndoInReverseOrder) {
    newui::UndoStack stack;
    std::string log;

    newui::UndoableAction a;
    a.doIt = [&log] { log += "A"; };
    a.undoIt = [&log] { log += "a"; };
    newui::UndoableAction b;
    b.doIt = [&log] { log += "B"; };
    b.undoIt = [&log] { log += "b"; };

    stack.push(a);
    stack.push(b);
    EXPECT_EQ(log, "AB");

    stack.undo();
    stack.undo();
    EXPECT_EQ(log, "ABba");
}

TEST(UndoStack, PushingAfterUndoDiscardsTheRedoHistory) {
    newui::UndoStack stack;
    int counter = 0;

    stack.push(makeCounterAction(counter, "first"));
    stack.undo();
    EXPECT_TRUE(stack.canRedo());

    stack.push(makeCounterAction(counter, "second"));
    EXPECT_FALSE(stack.canRedo());
}

TEST(UndoStack, UndoRedoOnAnEmptyStackIsANoOp) {
    newui::UndoStack stack;
    stack.undo();
    stack.redo();
    // No crash, nothing to assert beyond that.
}

TEST(UndoStack, DescriptionsReflectTheTopOfEachStack) {
    newui::UndoStack stack;
    int counter = 0;

    EXPECT_EQ(stack.undoDescription(), "");
    EXPECT_EQ(stack.redoDescription(), "");

    stack.push(makeCounterAction(counter, "increment"));
    EXPECT_EQ(stack.undoDescription(), "increment");
    EXPECT_EQ(stack.redoDescription(), "");

    stack.undo();
    EXPECT_EQ(stack.undoDescription(), "");
    EXPECT_EQ(stack.redoDescription(), "increment");
}

TEST(UndoStack, ClearDropsBothStacks) {
    newui::UndoStack stack;
    int counter = 0;

    stack.push(makeCounterAction(counter, "increment"));
    stack.undo();
    ASSERT_TRUE(stack.canRedo());

    stack.clear();
    EXPECT_FALSE(stack.canUndo());
    EXPECT_FALSE(stack.canRedo());
}

TEST(UndoStack, OnActionPushedFiresWithTheJustPushedAction) {
    newui::UndoStack stack;
    int counter = 0;
    std::string seenDescription;

    stack.onActionPushed.add([&seenDescription](newui::UndoStack&, const newui::UndoableAction& action) {
        seenDescription = action.description;
        return newui::SyncReturn::Ignored;
    });

    stack.push(makeCounterAction(counter, "increment"));
    EXPECT_EQ(seenDescription, "increment");
}

namespace {

// A step that sets `value` and counts as 10 bytes to undo, 4 to redo.
newui::UndoableAction makeSizedAction(int& value, int from, int to, std::shared_ptr<int> held = nullptr) {
    newui::UndoableAction action;
    action.description = std::to_string(to);
    action.doIt = [&value, to, held] { value = to; };
    action.undoIt = [&value, from, held] { value = from; };
    action.undoBytes = 10;
    action.redoBytes = 4;
    return action;
}

}  // namespace

TEST(UndoStack, TrimDropsTheOldestStepsBeyondTheLimitAndFreesThem) {
    newui::UndoStack stack;
    int value = 0;
    const auto held = std::make_shared<int>(0);
    for (int i = 0; i < 10; ++i) {
        stack.push(makeSizedAction(value, i, i + 1, i == 0 ? held : nullptr));
    }
    EXPECT_EQ(stack.memoryBytes(), 100u);
    EXPECT_EQ(stack.trim(), 0u) << "no limit";
    stack.setMemoryLimit(45);
    EXPECT_GT(held.use_count(), 1);
    EXPECT_EQ(stack.trim(), 6u);
    EXPECT_EQ(held.use_count(), 1) << "what the first step held is gone";
    EXPECT_EQ(stack.undoCount(), 4u);
    EXPECT_EQ(stack.memoryBytes(), 40u);
    while (stack.canUndo()) {
        stack.undo();
    }
    EXPECT_EQ(value, 6) << "back to where the oldest step left began";
    EXPECT_EQ(stack.memoryBytes(), 16u) << "undone, they count what redo needs";
    while (stack.canRedo()) {
        stack.redo();
    }
    EXPECT_EQ(value, 10);
}

TEST(UndoStack, TrimKeepsTheLastStepAndTheStepsToRedo) {
    newui::UndoStack stack;
    int value = 0;
    for (int i = 0; i < 4; ++i) {
        stack.push(makeSizedAction(value, i, i + 1));
    }
    stack.undo();
    stack.undo();
    stack.setMemoryLimit(1);
    EXPECT_EQ(stack.trim(), 1u);
    EXPECT_EQ(stack.undoCount(), 1u);
    EXPECT_EQ(stack.redoCount(), 2u);
    stack.redo();
    stack.redo();
    EXPECT_EQ(value, 4);
}

TEST(UndoStack, MarksStayRightWhenOldStepsAreDropped) {
    newui::UndoStack stack;
    int value = 0;
    for (int i = 0; i < 5; ++i) {
        stack.push(makeSizedAction(value, i, i + 1));
    }
    const std::size_t mark = stack.depth();
    stack.push(makeSizedAction(value, 5, 6));
    stack.push(makeSizedAction(value, 6, 7));
    stack.setMemoryLimit(30);
    EXPECT_EQ(stack.trim(), 4u);
    EXPECT_EQ(stack.depth(), mark + 2);
    stack.mergeSince(mark, "both");
    EXPECT_EQ(stack.undoCount(), 2u);
    EXPECT_EQ(stack.memoryBytes(), 30u) << "a merged step counts its parts";
    stack.undo();
    EXPECT_EQ(value, 5);
    EXPECT_EQ(stack.depth(), mark);
    stack.push(makeSizedAction(value, 5, 9));
    stack.rollbackTo(mark);
    EXPECT_EQ(value, 5);
    EXPECT_EQ(stack.undoCount(), 1u);
    stack.clear();
    EXPECT_EQ(stack.depth(), 0u);
}

TEST(UndoStack, NothingIsDroppedWhileHeld) {
    newui::UndoStack stack;
    int value = 0;
    stack.setMemoryLimit(1);
    stack.hold();
    stack.hold();
    for (int i = 0; i < 3; ++i) {
        stack.push(makeSizedAction(value, i, i + 1));
    }
    stack.release();
    EXPECT_EQ(stack.trim(), 0u);
    stack.release();
    EXPECT_EQ(stack.trim(), 2u);
}

TEST(UndoStack, OnActionPushedDoesNotFireOnUndoOrRedo) {
    newui::UndoStack stack;
    int counter = 0;
    int pushCount = 0;

    stack.onActionPushed.add([&pushCount](newui::UndoStack&, const newui::UndoableAction&) {
        ++pushCount;
        return newui::SyncReturn::Ignored;
    });

    stack.push(makeCounterAction(counter, "increment"));
    stack.undo();
    stack.redo();

    EXPECT_EQ(pushCount, 1);
}

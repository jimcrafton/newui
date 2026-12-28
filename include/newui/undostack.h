#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include <newui/delegate.h>

namespace newui {

    // One undo/redo step - doIt() performs it (also used for redo), undoIt()
    // reverses it. See UndoStack below.
    struct UndoableAction
    {
        std::string description;
        std::function<void()> doIt;
        std::function<void()> undoIt;
        // About how many bytes the action keeps in memory only to be undone, and only to be redone once it is. 0 where nobody counts.
        std::size_t undoBytes = 0;
        std::size_t redoBytes = 0;
    };

    // Generic undo/redo stack - no VS/editor dependency, usable by any
    // newui app (including testharness.exe). See
    // bluesky/designer-plan.md (cpp_codetools) §4.4 for the VS-side
    // IOleUndoManager bridge this feeds (extension-side, not here).
    class UndoStack
    {
    public:
        typedef Delegate<UndoStack, const UndoableAction&> ActionPushedDelegate;

        // Calls action.doIt(), then records it. Discards any pending redo
        // history - same as any other undo/redo stack, pushing after an
        // undo invalidates the old future.
        void push(UndoableAction action);

        bool canUndo() const { return !undoStack_.empty(); }
        bool canRedo() const { return !redoStack_.empty(); }

        void undo();
        void redo();

        void clear();

        // How many steps are done, the dropped ones (trim) counted too, so that a mark stays right when old steps go. Take it before a group of
        // edits, then hand it to mergeSince() after them.
        std::size_t depth() const { return dropped_ + undoStack_.size(); }
        // How many steps can be undone.
        std::size_t undoCount() const { return undoStack_.size(); }
        std::size_t redoCount() const { return redoStack_.size(); }

        // What the steps to undo and to redo keep in memory (undoBytes and redoBytes).
        std::size_t memoryBytes() const;
        // How much that may be before trim() drops steps; 0 (the default) is no limit.
        void setMemoryLimit(std::size_t bytes) { memoryLimit_ = bytes; }
        std::size_t memoryLimit() const { return memoryLimit_; }
        // Drops the oldest steps until memoryBytes() is within the limit, and returns how many. The last step done and the steps to redo stay
        // whatever they take. Nothing trims by itself: call it when no group of edits is under way. Does nothing between hold() and release().
        std::size_t trim();
        // For a group of edits that goes on over turns of the run loop (a drag, a script): its steps stay until as many release() calls.
        void hold() { ++holds_; }
        void release() { holds_ -= holds_ > 0 ? 1 : 0; }

        // Makes the steps pushed since depth() was `mark` into one step named `description` (undo reverses them last to first, redo runs them
        // first to last). Does nothing when none were pushed; a single one is only renamed. A `mark` beyond the current depth (the stack was
        // cleared or undone in between) does nothing.
        void mergeSince(std::size_t mark, const std::string& description);

        // Undoes the steps pushed since depth() was `mark` and forgets them (they cannot be redone). A `mark` at or beyond the current
        // depth does nothing.
        void rollbackTo(std::size_t mark);

        // description() of the action undo()/redo() would act on next, or
        // empty if canUndo()/canRedo() is false.
        const std::string& undoDescription() const;
        const std::string& redoDescription() const;

        // Fired by push(), right after the action is recorded - the
        // IOleUndoManager bridge (extension) listens here to build a
        // matching NativeUndoUnit. Not fired by undo()/redo() themselves.
        ActionPushedDelegate onActionPushed;

    private:
        std::vector<UndoableAction> undoStack_;
        std::vector<UndoableAction> redoStack_;
        std::size_t dropped_ = 0;
        std::size_t memoryLimit_ = 0;
        std::size_t holds_ = 0;
    };

}

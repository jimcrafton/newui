#include "manyrowswindow.h"
#include "newui/win32/winheaders.h"

#include "menubinding.h"
#include "textformat.h"

#include <newui/dialogs.h>
#include <newui/keyboard_constants.h>
#include <newui/rootview.h>
#include <newui/runloop.h>

#include <stdexcept>

namespace manyrows {

    namespace {
        template <typename T>
        T* find(newui::Frame& frame, const char* name) {
            return dynamic_cast<T*>(frame.rootView().findView(name));
        }
    }

    ManyRowsWindow::ManyRowsWindow(newui::Frame& frame) : frame_(frame) {
        table_ = find<TimedTableView>(frame, "table");
        auto* status = find<newui::StatusBar>(frame, "statusBar");
        if (table_ == nullptr || status == nullptr) {
            throw std::runtime_error("ManyRowsWindow::ManyRowsWindow: manyrows.newui is missing the table or the status bar");
        }
        menuBar_ = find<newui::MenuBar>(frame, "menuBar");

        // Items are built by class name through reflection (CellItem - column-aware typography).
        table_->controller().setDefaultItemClassName("CellItem");
        model_ = new ManyRowsModel();
        table_->setModel(model_);

        // The cells.
        spreadsheet_ = createOwned<SpreadsheetController>(*table_, *model_);
        spreadsheet_->setStatusBar(status);
        spreadsheet_->setFormulaBar(find<newui::TextField>(frame, "nameBox"), find<newui::TextField>(frame, "formulaField"));
        spreadsheet_->setEditMenu(menuBar_);
        spreadsheet_->setViewMenu(menuBar_);
        spreadsheet_->setDataMenu(menuBar_);
        spreadsheet_->setContextMenu();
        filterStrip_ = std::make_unique<FilterStrip>(frame, *spreadsheet_, *model_);
        bindMenuItem(connections(), menuBar_, "Data", "Filter...", [this](newui::MenuItem&) { filterStrip_->show(); });
        toolbar_ = std::make_unique<ManyRowsToolbar>(frame, *spreadsheet_, [this]() { filterStrip_->show(); });

        // The file behind them, and how the two meet.
        document_ = createOwned<ManyRowsDocument>(*model_);
        files_ = createOwned<ManyRowsController>(*document_, frame);
        // Cells are not edited while a file is loading or saving.
        spreadsheet_->setEditGuard([this]() {
            return files_->isBusy() ? files_->busyVerb() + " " + files_->busyFileName() + " - editing resumes when it finishes" : std::string();
        });
        // Any change to the cells (typing, clearing, undo, redo) makes the file modified; undoing back to the
        // saved step makes it clean again.
        connect(spreadsheet_->onEdited, [this](SpreadsheetController& sheet) {
            if (sheet.editor().isAtSavedState() && !model_->isSorted()) {
                document_->markUnmodified();
            } else {
                document_->markModified();
            }
            return newui::SyncReturn::Handled;
        });
        // A save keeps the sort order, so sorting makes the document modified (a filter is only a view).
        connect(spreadsheet_->onViewChanged, [this](SpreadsheetController&) {
            if (model_->isSorted()) {
                document_->markModified();
            }
            return newui::SyncReturn::Handled;
        });
        // Whenever the document becomes clean (saved, loaded, undone back) the history's current step is the saved one.
        connect(document_->onModifiedChanged, [this](newui::Document&) {
            if (!document_->isModified()) {
                spreadsheet_->editor().markSaved();
            }
            return newui::SyncReturn::Handled;
        });
        // New content: the old undo history, selection and formula bar no longer apply.
        connect(files_->onDocumentReplaced, [this](ManyRowsController&) {
            spreadsheet_->documentReplaced();
            filterStrip_->refresh();   // the new file has other columns
            return newui::SyncReturn::Handled;
        });
        connect(files_->onStatus, [this](ManyRowsController&, std::string text) {
            spreadsheet_->say(text);
            return newui::SyncReturn::Handled;
        });

        bindTitle();
        bindFileMenu();
        bindHelpMenu();
        bindProgressStrip();
        bindSheetPicker();

        // File shortcuts (the editing ones are SpreadsheetController's).
        connect(table_->onKeyDown, [this](newui::View&, std::uint32_t keyMask, int, int, std::uint32_t vkey) {
            bool ctrl = (keyMask & newui::kmCtrl) != 0;
            bool shift = (keyMask & newui::kmShift) != 0;
            if (ctrl && vkey == newui::vkLetterL) { filterStrip_->show(); return newui::SyncReturn::Handled; }
            if (ctrl && vkey == newui::vkLetterN) { files_->newDocument(); return newui::SyncReturn::Handled; }
            if (ctrl && vkey == newui::vkLetterO) { files_->open(); return newui::SyncReturn::Handled; }
            if (ctrl && vkey == newui::vkLetterS) {
                if (shift) { files_->saveAs(); } else { files_->save(); }
                return newui::SyncReturn::Handled;
            }
            return newui::SyncReturn::Ignored;
        });
        connect(frame_.onClosing, [this](newui::Frame&, bool& canClose) {
            canClose = files_->canClose();
            return newui::SyncReturn::Handled;
        });

        spreadsheet_->say("Click a cell; F2, double-click or type to edit; Del clears; Ctrl+Z / Ctrl+Y undo / redo; Shift extends the selection");
    }

    void ManyRowsWindow::beforeDestruction() {
        newui::RunLoop::current().cancelPosts(this);
        toolbar_.reset();
        filterStrip_.reset();
        newui::Controller::beforeDestruction();
    }

    void ManyRowsWindow::openOnStart(const std::string& path) {
        newui::RunLoop::current().post(this, [this, path]() {
            files_->open(path);   // starts the worker and its progress timer, which need the running loop
        });
    }

    // The title bar follows the file name (a * while modified).
    void ManyRowsWindow::bindTitle() {
        connect(files_->onStateChanged, [this](ManyRowsController&) {
            frame_.setTitle("manyrows - " + files_->displayName());
            return newui::SyncReturn::Handled;
        });
        frame_.setTitle("manyrows - " + files_->displayName());
    }

    void ManyRowsWindow::bindFileMenu() {
        bindMenuItem(connections(), menuBar_, "File", "New", [this](newui::MenuItem&) { files_->newDocument(); });
        bindMenuItem(connections(), menuBar_, "File", "Open...", [this](newui::MenuItem&) { files_->open(); });
        bindMenuItem(connections(), menuBar_, "File", "Save", [this](newui::MenuItem&) { files_->save(); });
        bindMenuItem(connections(), menuBar_, "File", "Save As...", [this](newui::MenuItem&) { files_->saveAs(); });
        bindMenuItem(connections(), menuBar_, "File", "Sample Data (1M rows)", [this](newui::MenuItem&) { files_->sampleData(); });
        bindMenuItem(connections(), menuBar_, "File", "Exit", [this](newui::MenuItem&) {
            if (files_->canClose()) {
                newui::RunLoop::current().quit();
            }
        });
    }

    void ManyRowsWindow::bindHelpMenu() {
        bindMenuItem(connections(), menuBar_, "Help", "Keyboard Shortcuts", [this](newui::MenuItem&) {
            newui::Dialog::showMessageBox(frame_.frameHandle(),
                "Moving and selecting\n"
                "  Arrows, Tab, PgUp / PgDn, Home / End, Ctrl+arrows move; Shift extends the selection\n"
                "  Ctrl+A selects all; click a header to select a whole column or row\n"
                "  Ctrl+G (or the name box) goes to a cell like C4 or a row number\n\n"
                "Editing\n"
                "  F2, double-click or just typing edits a cell; Enter / Tab commit, Esc cancels\n"
                "  Delete clears; Ctrl+Z / Ctrl+Y undo / redo\n"
                "  Ctrl+X / C / V cut, copy, paste (tab-separated text, so it works with Excel)\n"
                "  Ctrl+D / Ctrl+R fill down / right\n\n"
                "Sort and filter\n"
                "  Click a column header to sort by it: ascending, then descending, then unsorted\n"
                "  Alt+Up / Alt+Down sort by the active cell's column; Alt+Backspace resets\n"
                "  Ctrl+L builds a filter; Ctrl+Shift+F filters to the active cell's value\n\n"
                "Files\n"
                "  Ctrl+N new, Ctrl+O open (CSV, TSV, XLS, XLSX), Ctrl+S save, Ctrl+Shift+S save as",
                "Keyboard shortcuts", newui::MessageBoxButtons::Ok, newui::MessageBoxIcon::Information);
        });
        bindMenuItem(connections(), menuBar_, "Help", "About manyrows", [this](newui::MenuItem&) {
            newui::Dialog::showMessageBox(frame_.frameHandle(),
                "manyrows - a million-row table demo built with newui.\n\n"
                "A virtualized table over 1,000,000 generated rows (or a CSV / XLS / XLSX file), with in-cell editing, undo / redo,\n"
                "clipboard, fill, sort and filter. The lite version shows just the table.",
                "About manyrows", newui::MessageBoxButtons::Ok, newui::MessageBoxIcon::Information);
        });
    }

    // Loading and saving run on a worker thread; the strip above the status bar shows how far it is and can cancel it.
    void ManyRowsWindow::bindProgressStrip() {
        loadStrip_ = frame_.rootView().findView("loadStrip");
        loadLabel_ = find<newui::Label>(frame_, "loadLabel");
        loadProgress_ = find<newui::Progress>(frame_, "loadProgress");
        connect(files_->onBusyStarted, [this](ManyRowsController&) {
            if (loadStrip_ != nullptr) {
                loadStrip_->setVisible(true);
            }
            showProgress();
            return newui::SyncReturn::Handled;
        });
        connect(files_->onBusyProgress, [this](ManyRowsController&) {
            showProgress();
            return newui::SyncReturn::Handled;
        });
        connect(files_->onBusyFinished, [this](ManyRowsController&) {
            if (sheetStrip_ != nullptr) {
                sheetStrip_->setVisible(false);
            }
            if (loadStrip_ != nullptr) {
                loadStrip_->setVisible(false);
            }
            spreadsheet_->showTotals();
            return newui::SyncReturn::Handled;
        });
        if (auto* cancel = find<newui::Button>(frame_, "loadCancel")) {
            connect(cancel->onClick, [this](newui::Control&) {
                files_->cancelBusy();
                return newui::SyncReturn::Handled;
            });
        }
    }

    void ManyRowsWindow::showProgress() {
        float fraction = files_->busyFraction();
        if (loadProgress_ != nullptr) {
            loadProgress_->setValue(fraction);
        }
        if (loadLabel_ != nullptr) {
            loadLabel_->setText(files_->busyVerb() + " " + files_->busyFileName() + " - " + std::to_string(int(fraction * 100.0f)) + "%  (" +
                                withCommas(files_->busyRows()) + " rows)");
        }
        spreadsheet_->setPaneText(SpreadsheetController::TotalPane, withCommas(files_->busyRows()) + " rows...");
    }

    // A workbook with several sheets: the strip swaps to a picker until the user chooses (or cancels).
    void ManyRowsWindow::bindSheetPicker() {
        sheetStrip_ = frame_.rootView().findView("sheetStrip");
        sheetLabel_ = find<newui::Label>(frame_, "sheetLabel");
        sheetCombo_ = find<newui::DropDownList>(frame_, "sheetCombo");
        connect(files_->onSheetNeeded, [this](ManyRowsController&) {
            if (sheetStrip_ == nullptr || sheetCombo_ == nullptr) {
                files_->chooseSheet(0);   // no picker in this layout: the first sheet
                return newui::SyncReturn::Handled;
            }
            auto* items = new newui::StringListModel();
            for (const std::string& name : files_->sheetNames()) {
                items->addItem(name);
            }
            sheetCombo_->setModel(items);
            sheetCombo_->setSelectedIndex(std::size_t(0));
            if (sheetLabel_ != nullptr) {
                sheetLabel_->setText(files_->busyFileName() + " has " + std::to_string(files_->sheetNames().size()) + " sheets - open:");
            }
            if (loadStrip_ != nullptr) {
                loadStrip_->setVisible(false);
            }
            sheetStrip_->setVisible(true);
            return newui::SyncReturn::Handled;
        });
        if (auto* open = find<newui::Button>(frame_, "sheetOpen")) {
            connect(open->onClick, [this](newui::Control&) {
                std::optional<std::size_t> picked = sheetCombo_ != nullptr ? sheetCombo_->selectedIndex() : std::nullopt;
                if (sheetStrip_ != nullptr) {
                    sheetStrip_->setVisible(false);
                }
                if (loadStrip_ != nullptr) {
                    loadStrip_->setVisible(true);
                }
                files_->chooseSheet(picked.has_value() ? *picked : 0);
                return newui::SyncReturn::Handled;
            });
        }
        if (auto* cancel = find<newui::Button>(frame_, "sheetCancel")) {
            connect(cancel->onClick, [this](newui::Control&) {
                files_->cancelBusy();   // also hides the picker (onBusyFinished)
                return newui::SyncReturn::Handled;
            });
        }
    }

}

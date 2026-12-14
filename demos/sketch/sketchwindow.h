#pragma once

#include "canvasview.h"
#include "sketchcommands.h"
#include "sketchcontroller.h"
#include "sketchdocument.h"
#include "stylepanel.h"
#include "layerspanel.h"
#include "artboardpanel.h"
#include "brushpanel.h"
#include "librarypanel.h"
#include "textpanel.h"
#include "transformpanel.h"

#include <newui/controllers.h>
#include "newui/win32/winheaders.h"
#include <newui/controls.h>
#include <newui/frame.h>
#include <newui/menus.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sketch {

    // The window controller: it connects the views that sketch.newui declares (the canvas, the menus, the toolbars, the tool
    // palette, the style panels, the status bar) to the model and to the other controllers. All the knowledge of "which widget does
    // what" lives here, as short bind methods and small tables - not in main(), and not in the widgets.
    //
    //   - a menu item or toolbar button only names a command id; SketchCommandController does the work (sketchcommands.h)
    //   - the views that show model state (the title, the Undo / Redo labels, the status bar, the check marks, the color mode) listen
    //     to the model's and the controllers' events and refresh themselves
    //
    // It is the frame's newui::FrameController, so the frame owns it (see main()): the constructor only stores what it is given,
    // and frameDidLoad() wires everything up once the window exists. The frame frees it after a closed window's views are gone,
    // so nothing here touches a view while being destroyed.
    //
    // It does not call Controller::setModel() (as SpreadsheetController in the manyrows demo): the document belongs to the
    // application, which must keep it alive for as long as the frame.
    // @reflect ignore=true
    class SketchWindowController : public newui::FrameController {
    public:
        // The window shows `document`. Attach with frame->addComponent(new SketchWindowController(*frame, document)).
        SketchWindowController(newui::Frame& frame, SketchDocument& document);
        ~SketchWindowController() override = default;

        // Opens the file at `path` (the one named on the command line), or - for an empty path - just titles the window "Untitled".
        // Nothing happens unless loading succeeded. The accessors below are valid only then.
        void start(const std::string& path);

        SketchDocument& document() { return document_; }
        CanvasView& canvas() { return *canvas_; }
        StylePanel& stylePanel() { return *stylePanel_; }
        SketchDocumentController& files() { return *files_; }
        SketchCommandController& commands() { return *commands_; }
        // The menu item at "File" / "Open..." or "View/Color Mode" / "RGB" (a slash path names a submenu); null when there is none.
        newui::MenuItem* menuItem(const std::string& menuPath, const std::string& text) const;

    protected:
        // Finds the views (sketch.newui must have a canvas; the rest are optional), makes the controllers and binds them.
        void frameDidLoad() override;
        // Closing the window (X, Alt+F4) asks the same question as File > Exit; Cancel keeps it open.
        void frameShouldClose(bool& canClose) override;

    private:
        // ---- Binding, one concern per method (frameDidLoad() calls them in this order) ----
        void bindFileEvents();       // title, status text, refit after New / Open, the Open Recent submenu
        void bindZoom();             // the zoom combo and the status bar's zoom pane follow the canvas
        void bindMenus();            // menu items -> commands (a table), About
        void bindToolbarButtons();   // toolbar buttons -> commands (a table), the Snap to Grid toggle
        void bindViewChecks();       // check marks of Show Grid / Show Rulers / Snap to Grid follow the canvas
        void bindEditState();        // Undo / Redo labels and enabled state follow the undo stack
        void bindColorMode();        // the document's color mode in the status bar and the Color Mode menu
        void bindStatusBar();        // selection count, size of the selection, pointer position, tool hints
        void bindToolPalette();      // the palette's radio buttons and the canvas tool follow each other
        void bindStylePanel();       // the Gradient tool and the Color panel share their target and selected stop
        void bindShortcuts();        // Ctrl+N / O / S inside the canvas

        // Binds `action` to a menu item / a toolbar button; quietly nothing when the view is not in the layout.
        void onMenuItem(const std::string& menuPath, const std::string& text, std::function<void(newui::MenuItem&)> action);
        void onButton(const char* name, std::function<void()> action);
        void rebuildRecentMenu();
        void syncViewChecks();

        SketchDocument& document_;
        CanvasView* canvas_ = nullptr;
        newui::StatusBar* status_ = nullptr;
        newui::MenuBar* menuBar_ = nullptr;
        newui::DropDownList* zoomCombo_ = nullptr;
        newui::ToolbarButton* snapButton_ = nullptr;

        // Owned by the root view, made in frameDidLoad() in this order (so freed in the reverse one), before the views go.
        SketchDocumentController* files_ = nullptr;
        SketchCommandController* commands_ = nullptr;
        StylePanel* stylePanel_ = nullptr;
        TextPanel* textPanel_ = nullptr;
        LayersPanel* layersPanel_ = nullptr;
        ArtboardPanel* artboardPanel_ = nullptr;
        LibraryPanel* libraryPanel_ = nullptr;
        BrushPanel* brushPanel_ = nullptr;
        TransformPanel* transformPanel_ = nullptr;
        // Menu items whose text or state changes ("View/Color Mode/RGB", "Edit/Undo"), found once.
        std::map<std::string, newui::MenuItem*> menuItems_;
        // Items replaced by a rebuild of Open Recent: the entry that was just clicked is still running when it asks for the rebuild,
        // so what it replaces is owned by this controller and only freed by the next one.
        std::vector<newui::MenuItem*> parkedMenuItems_;
    };

}

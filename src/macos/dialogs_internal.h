#pragma once
// The file panels' configuration, apart from showing them, so that tests can look at it.
#import <AppKit/AppKit.h>

#include "newui/dialogs.h"

namespace newui::detail {

    void configureOpenPanel(NSOpenPanel* panel, const FileDialogOptions& options);
    void configureSavePanel(NSSavePanel* panel, const FileDialogOptions& options);

}

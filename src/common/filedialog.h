#pragma once
// A file dialog newui draws itself (open one or more files, save, choose a folder), for a desktop with no file chooser
// of its own to ask (Linux without the portal, plan 7.14; NEWUI_FILE_DIALOG=newui asks for it anyway). Built from the
// library's controls, in the Fluent style they use: the folder's path (editable) with an Up button, a list of places
// (Home, Desktop, Documents, Downloads, the computer), the folder's contents (folders first, then the files the chosen
// filter lets through; hidden ones not shown; each with a drawn folder or page icon, and a file's size and when it was
// last changed), a name field, the filters and the buttons.
//
// It behaves as the Windows dialog does: a double click or Enter opens a folder and chooses a file; a name typed may be
// a path (relative to the folder shown, absolute, or ~/...), and a folder typed opens it; Save adds the default
// extension to a name without one and asks before replacing a file; Escape and the close button cancel. The platform
// half sizes the window around the client area this asks for and runs it modally (dialogs_wayland.cpp).
// Internal: not installed with the public headers.
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

#include "newui/dialogs.h"
#include "newui/geometry.h"

namespace newui {

    namespace detail {

        enum class FileDialogKind { Open, Save, Folder };

        // One thing in a folder as the dialog lists it.
        struct FileDialogEntry {
            std::string name;
            bool folder = false;
            std::uintmax_t size = 0;       // bytes; files only
            std::int64_t modified = -1;    // when it was last changed, in seconds since 1970 (UTC); -1: unknown
        };

        // A file's size as the list shows it: "1 byte", "999 bytes", then decimal units with three figures ("1.5 kB",
        // "12.3 MB", "234 MB"), as GNOME Files does.
        std::string fileDialogSizeText(std::uintmax_t bytes);

        // When a file was changed, as the list shows it in local time: the time ("14:05") if it was today (by now),
        // the day ("Dec 3") if this year, else the day and year ("Dec 3, 2024"). Empty for -1.
        std::string fileDialogDateText(std::int64_t modified, std::time_t now);

        // Whether name matches one of patterns ("*.txt;*.md": ';'-separated globs with '*' and '?', any case; empty, "*"
        // and "*.*" match everything).
        bool fileDialogMatches(const std::string& name, const std::string& patterns);

        // What the dialog lists in folder: its folders, then (unless foldersOnly) the files matching patterns, each
        // sorted by name without regard to case; names starting with '.' are left out. ok is false if the folder can't
        // be read.
        std::vector<FileDialogEntry> fileDialogEntries(const std::string& folder, const std::string& patterns,
                                                       bool foldersOnly, bool& ok);

        // The path typed names, from folder: "~" and "~/..." are in the home folder, an absolute path is itself, anything
        // else is relative to folder. Normalized ("a/../b" is "b"), with no '/' at the end (but "/").
        std::string fileDialogResolve(const std::string& folder, const std::string& typed);

        // The folder above folder ("/" for "/").
        std::string fileDialogParent(const std::string& folder);

        // path with ".extension" added if its name has no extension of its own (extension empty: path as it is).
        std::string fileDialogWithExtension(const std::string& path, const std::string& extension);

        // Fills dialog with a file dialog of kind (multiple: Open may choose several files). When the user chooses,
        // chosen gets the paths and the dialog closes with DialogResult::Ok; chosen must outlive the dialog's run. Returns
        // the client area the dialog needs, in device pixels. Named views: "fileDialogRoot", "fileDialogPath",
        // "fileDialogUp", "fileDialogPlaces", "fileDialogList", "fileDialogName", "fileDialogFilter" (with filters),
        // "fileDialogOk", "fileDialogCancel".
        Size buildFileDialog(Dialog& dialog, FileDialogKind kind, bool multiple, const FileDialogOptions& options,
                             std::vector<std::string>& chosen);

    }

}

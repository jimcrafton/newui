#pragma once
// The pieces of the Wayland clipboard (clipboard_wayland.cpp) that are plain text work, for the tests.
#include <string>
#include <vector>

namespace newui {
    namespace detail {

        // A path as a file: URI ("/tmp/a b" -> "file:///tmp/a%20b"): its bytes percent-encoded except unreserved
        // ones and '/'.
        std::string clipboardFileUri(const std::wstring& path);

        // The file paths in a text/uri-list (CRLF or LF lines; comments, blank lines and other URIs skipped).
        std::vector<std::wstring> clipboardPathsFromUriList(const std::string& list);

        // The wire types offered for the app's mime types (and files: a file list), in order: "text/plain" becomes
        // the UTF-8 text types, a file list text/uri-list and x-special/gnome-copied-files, image/png adds
        // image/bmp, any other type is itself.
        std::vector<std::string> clipboardWireTypes(const std::vector<std::wstring>& mimes, bool files);

        // A file list in GNOME's x-special/gnome-copied-files ("cut" or "copy", then one URI per line) and back:
        // the paths, and whether they were cut.
        std::string clipboardGnomeFileList(const std::vector<std::wstring>& paths, bool cut);
        std::vector<std::wstring> clipboardPathsFromGnomeFileList(const std::string& list, bool* cut);

    }
}

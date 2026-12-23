#pragma once
// The pieces of the Wayland clipboard (clipboard_wayland.cpp) that are plain text work, for the tests.
#include <cstdint>
#include <string>
#include <vector>

struct wl_data_device;
struct wl_data_offer;

namespace newui {
    namespace detail {

        // Shared with drag and drop (dragndrop_wayland.cpp), which uses the same data device.
        // The seat's data device; null without one (no compositor, or NEWUI_CLIPBOARD=private).
        wl_data_device* clipboardDataDevice();
        // An offer's types, the actions its source allows (wl_data_device_manager.dnd_action bits) and the one the
        // compositor chose (0: none yet).
        std::vector<std::string> dataOfferTypes(wl_data_offer* offer);
        std::uint32_t dataOfferSourceActions(wl_data_offer* offer);
        std::uint32_t dataOfferChosenAction(wl_data_offer* offer);
        // Reads an offer's data for type through a pipe, waiting at most 2 s. Never for an offer of our own: our data
        // source can't answer while this waits.
        bool readDataOffer(wl_data_offer* offer, const std::string& type, std::string& out);
        // Writes all of data to fd (a pipe a reader holds), without SIGPIPE if the reader gives up.
        void writeDataAll(int fd, const std::string& data);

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

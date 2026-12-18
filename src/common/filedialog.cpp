#include "filedialog.h"

#include "newui/controls.h"
#include "newui/font.h"
#include "newui/fontmanager.h"
#include "newui/keyboard_constants.h"
#include "newui/layout.h"
#include "newui/models.h"
#include "newui/rootview.h"
#include "newui/subview.h"
#include "newui/utils.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <system_error>

namespace newui {

    namespace {

        namespace fs = std::filesystem;

        constexpr float kClientWidth = 680.0f;
        constexpr float kClientHeight = 460.0f;
        constexpr float kPadding = 12.0f;
        constexpr float kGap = 8.0f;
        constexpr float kPlacesWidth = 150.0f;
        constexpr float kLabelWidth = 64.0f;
        constexpr float kFilterWidth = 220.0f;
        constexpr float kButtonMinWidth = 88.0f;
        constexpr float kButtonTextPadding = 16.0f;

        std::string lower(std::string text) {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            return text;
        }

        std::string trim(const std::string& text) {
            const auto first = text.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) {
                return std::string();
            }
            return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
        }

        // '*' any run, '?' any one character; both already lowered.
        bool glob(const char* pattern, const char* name) {
            const char* star = nullptr;
            const char* resume = nullptr;
            while (*name != '\0') {
                if (*pattern == '*') {
                    star = pattern++;
                    resume = name;
                } else if (*pattern == '?' || *pattern == *name) {
                    ++pattern;
                    ++name;
                } else if (star != nullptr) {
                    pattern = star + 1;
                    name = ++resume;
                } else {
                    return false;
                }
            }
            while (*pattern == '*') {
                ++pattern;
            }
            return *pattern == '\0';
        }

        bool isFolder(const std::string& path) {
            std::error_code ec;
            return fs::is_directory(path, ec);
        }

        bool exists(const std::string& path) {
            std::error_code ec;
            return fs::exists(path, ec);
        }

        std::string joinPath(const std::string& folder, const std::string& name) {
            return (fs::path(folder) / name).string();
        }

        std::string defaultTitle(detail::FileDialogKind kind) {
            switch (kind) {
            case detail::FileDialogKind::Save: return "Save As";
            case detail::FileDialogKind::Folder: return "Select Folder";
            default: return "Open";
            }
        }

        std::string okLabel(detail::FileDialogKind kind) {
            switch (kind) {
            case detail::FileDialogKind::Save: return "Save";
            case detail::FileDialogKind::Folder: return "Select Folder";
            default: return "Open";
            }
        }

        // Everything one dialog's handlers share.
        struct FileDialogState {
            Dialog* dialog = nullptr;
            detail::FileDialogKind kind = detail::FileDialogKind::Open;
            bool multiple = false;
            FileDialogOptions options;
            std::string title;
            std::vector<std::string>* chosen = nullptr;

            std::string folder;
            std::vector<detail::FileDialogEntry> entries;
            std::vector<std::string> places;   // the places list's folders, in its order
            std::string nameFromSelection;     // what the name field was last given from the list (untouched since: in use)

            TextField* path = nullptr;
            ListView* list = nullptr;
            StringListModel* listModel = nullptr;
            ListView* placesList = nullptr;
            TextField* name = nullptr;
            DropDownList* filter = nullptr;

            std::string patterns() const {
                if (filter == nullptr || !filter->selectedIndex() || *filter->selectedIndex() >= options.filters.size()) {
                    return std::string();
                }
                return options.filters[*filter->selectedIndex()].pattern;
            }

            void warn(const std::string& text) {
                Dialog::showMessageBox(dialog->frameHandle(), text, title, MessageBoxButtons::Ok, MessageBoxIcon::Warning);
            }

            std::string nameText() const { return trim(utf16ToUtf8(name->text())); }

            void setName(const std::string& text) {
                nameFromSelection = text;
                name->setText(utf8ToUtf16(text));
            }

            // Shows folder's contents; false (and says so) if it can't be read.
            bool open(const std::string& target) {
                bool ok = false;
                std::vector<detail::FileDialogEntry> listed =
                    detail::fileDialogEntries(target, patterns(), kind == detail::FileDialogKind::Folder, ok);
                if (!ok) {
                    warn("\u201C" + target + "\u201D can't be opened.");
                    return false;
                }
                folder = target;
                entries = std::move(listed);
                path->setText(utf8ToUtf16(folder));
                list->clearSelection();
                listModel->clear();
                for (const detail::FileDialogEntry& entry : entries) {
                    listModel->addItem(entry.folder ? entry.name + "/" : entry.name);
                }
                if (kind != detail::FileDialogKind::Save && nameText() == nameFromSelection) {
                    setName(std::string());   // what the old folder's selection put there
                }
                return true;
            }

            void refresh() { open(folder); }

            std::vector<const detail::FileDialogEntry*> selected() const {
                std::vector<const detail::FileDialogEntry*> out;
                for (std::size_t index : list->selectedIndices()) {
                    if (index < entries.size()) {
                        out.push_back(&entries[index]);
                    }
                }
                return out;
            }

            // The list's selection changed: the file (for Folder, the folder) picked goes into the name field; several
            // files picked for a multiple Open go in quoted.
            void selectionChanged() {
                const bool wantFolders = kind == detail::FileDialogKind::Folder;
                if (!multiple) {
                    std::optional<std::size_t> index = list->selectedIndex();
                    if (index && *index < entries.size() && entries[*index].folder == wantFolders) {
                        setName(entries[*index].name);
                    }
                    return;
                }
                std::vector<std::string> names;
                for (const detail::FileDialogEntry* entry : selected()) {
                    if (entry->folder == wantFolders) {
                        names.push_back(entry->name);
                    }
                }
                if (names.size() == 1) {
                    setName(names.front());
                } else if (names.size() > 1) {
                    std::string quoted;
                    for (const std::string& each : names) {
                        quoted += (quoted.empty() ? "\"" : " \"") + each + "\"";
                    }
                    setName(quoted);
                }
            }

            void finish(std::vector<std::string> paths) {
                *chosen = std::move(paths);
                dialog->close(DialogResult::Ok);
            }

            // The row double-clicked (or Enter on the list): a folder opens, a file is chosen.
            void activate() {
                std::optional<std::size_t> index = list->selectedIndex();
                if (!index || *index >= entries.size()) {
                    return;
                }
                const detail::FileDialogEntry& entry = entries[*index];
                if (entry.folder) {
                    open(joinPath(folder, entry.name));
                } else if (kind != detail::FileDialogKind::Folder) {
                    setName(entry.name);
                    accept();
                }
            }

            // The OK button (or Enter): choose what the name field (or the list) says, or open the folder it names.
            void accept() {
                const std::string typed = nameText();
                const std::vector<const detail::FileDialogEntry*> rows = selected();

                if (kind == detail::FileDialogKind::Folder) {
                    if (typed.empty()) {
                        finish({ folder });
                        return;
                    }
                    const std::string target = detail::fileDialogResolve(folder, typed);
                    if (!isFolder(target)) {
                        warn("The folder \u201C" + typed + "\u201D doesn't exist.");
                        return;
                    }
                    finish({ target });
                    return;
                }

                if (typed.empty()) {
                    if (rows.size() == 1 && rows.front()->folder) {
                        open(joinPath(folder, rows.front()->name));
                    }
                    return;
                }
                // Several files picked in the list (the field still shows them quoted).
                if (kind == detail::FileDialogKind::Open && multiple && typed == nameFromSelection && rows.size() > 1) {
                    std::vector<std::string> paths;
                    for (const detail::FileDialogEntry* row : rows) {
                        if (!row->folder) {
                            paths.push_back(joinPath(folder, row->name));
                        }
                    }
                    if (!paths.empty()) {
                        finish(std::move(paths));
                        return;
                    }
                }

                std::string target = detail::fileDialogResolve(folder, typed);
                if (isFolder(target)) {
                    setName(std::string());
                    open(target);
                    return;
                }
                if (kind == detail::FileDialogKind::Open) {
                    if (!exists(target)) {
                        warn("\u201C" + typed + "\u201D wasn't found. Check the name and try again.");
                        return;
                    }
                    finish({ target });
                    return;
                }

                // Save.
                target = detail::fileDialogWithExtension(target, options.defaultExtension);
                const std::string parent = fs::path(target).parent_path().string();
                if (!isFolder(parent)) {
                    warn("The folder \u201C" + parent + "\u201D doesn't exist.");
                    return;
                }
                if (exists(target)) {
                    const std::string shown = fs::path(target).filename().string();
                    const DialogResult answer = Dialog::showMessageBox(dialog->frameHandle(),
                        shown + " already exists.\nDo you want to replace it?", title, MessageBoxButtons::YesNo,
                        MessageBoxIcon::Warning);
                    if (answer != DialogResult::Yes) {
                        return;
                    }
                }
                finish({ target });
            }
        };

        Label* makeLabel(const std::string& text, float width) {
            auto* label = new Label();
            label->setVisible(true);
            label->setText(text);
            label->setTextAlignment(TextAlignment::Left);
            label->setDesiredSize(Size(width, 0.0f));
            label->setLayoutParams(std::make_unique<FlexLayoutParams>(0.0f));
            return label;
        }

        SubView* makeRow(float height, float weight) {
            auto* row = new SubView();
            row->setVisible(true);
            row->setDesiredSize(Size(0.0f, height));
            auto layout = std::make_unique<FlexLayout>(Orientation::Horizontal);
            layout->setSpacing(kGap);
            row->setLayout(std::move(layout));
            row->setLayoutParams(std::make_unique<FlexLayoutParams>(weight));
            return row;
        }

        Button* makeButton(const std::string& name, const std::string& text, const Font& font) {
            auto* button = new Button();
            button->setName(name);
            button->setVisible(true);
            button->setText(text);
            const float width = std::max(kButtonMinWidth, std::ceil(font.measureText(text).width) + 2.0f * kButtonTextPadding);
            button->setDesiredSize(Size(width, button->desiredSize().height));
            button->setLayoutParams(std::make_unique<FlexLayoutParams>(0.0f));
            return button;
        }

        // A ListView in the ScrollView that scrolls it.
        ListView* makeList(SubView* parent, const std::string& name, float width, float weight, StringListModel*& model) {
            auto* scroll = new ScrollView();
            scroll->setVisible(true);
            scroll->setDesiredSize(Size(width, 0.0f));
            scroll->setLayoutParams(std::make_unique<FlexLayoutParams>(weight));
            parent->addChild(scroll);
            auto* list = new ListView();
            list->setName(name);
            list->setVisible(true);
            model = new StringListModel();
            list->setModel(model);
            scroll->addChild(list);
            return list;
        }

    }

    namespace detail {

        bool fileDialogMatches(const std::string& name, const std::string& patterns) {
            const std::string lowered = lower(name);
            bool any = false;
            std::size_t start = 0;
            while (start <= patterns.size()) {
                const std::size_t end = std::min(patterns.find(';', start), patterns.size());
                const std::string pattern = lower(trim(patterns.substr(start, end - start)));
                start = end + 1;
                if (pattern.empty()) {
                    continue;
                }
                any = true;
                if (pattern == "*" || pattern == "*.*" || glob(pattern.c_str(), lowered.c_str())) {
                    return true;
                }
            }
            return !any;
        }

        std::vector<FileDialogEntry> fileDialogEntries(const std::string& folder, const std::string& patterns,
                                                       bool foldersOnly, bool& ok) {
            std::vector<FileDialogEntry> folders, files;
            std::error_code ec;
            fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
            ok = !ec;
            if (!ok) {
                return {};
            }
            for (const fs::directory_iterator end; it != end; it.increment(ec)) {
                if (ec) {
                    break;
                }
                const std::string name = it->path().filename().string();
                if (name.empty() || name[0] == '.') {
                    continue;
                }
                std::error_code typeError;
                if (it->is_directory(typeError)) {   // follows links: a link to a folder is a folder
                    folders.push_back({ name, true });
                } else if (!foldersOnly && fileDialogMatches(name, patterns)) {
                    files.push_back({ name, false });
                }
            }
            const auto byName = [](const FileDialogEntry& a, const FileDialogEntry& b) {
                const std::string la = lower(a.name), lb = lower(b.name);
                return la != lb ? la < lb : a.name < b.name;
            };
            std::sort(folders.begin(), folders.end(), byName);
            std::sort(files.begin(), files.end(), byName);
            folders.insert(folders.end(), files.begin(), files.end());
            return folders;
        }

        std::string fileDialogResolve(const std::string& folder, const std::string& typed) {
            std::string text = trim(typed);
            fs::path path;
            if (text == "~" || text.rfind("~/", 0) == 0) {
                path = fs::path(SpecialFolders::home()) / (text.size() > 2 ? text.substr(2) : std::string());
            } else if (!text.empty() && text[0] == '/') {
                path = text;
            } else {
                path = fs::path(folder) / text;
            }
            std::string out = path.lexically_normal().string();
            while (out.size() > 1 && out.back() == '/') {
                out.pop_back();
            }
            return out.empty() ? std::string("/") : out;
        }

        std::string fileDialogParent(const std::string& folder) {
            const std::string normal = fileDialogResolve("/", folder);
            const std::string parent = fs::path(normal).parent_path().string();
            return parent.empty() ? std::string("/") : parent;
        }

        std::string fileDialogWithExtension(const std::string& path, const std::string& extension) {
            if (extension.empty() || fs::path(path).has_extension()) {
                return path;
            }
            return path + "." + extension;
        }

        Size buildFileDialog(Dialog& dialog, FileDialogKind kind, bool multiple, const FileDialogOptions& options,
                             std::vector<std::string>& chosen) {
            auto state = std::make_shared<FileDialogState>();
            state->dialog = &dialog;
            state->kind = kind;
            state->multiple = multiple && kind == FileDialogKind::Open;
            state->options = options;
            state->chosen = &chosen;

            state->title = options.title.empty() ? defaultTitle(kind) : options.title;
            dialog.setTitle(state->title);
            const Font font = FontManager::uiFont(ControlSize::Regular);

            RootView& root = dialog.rootView();
            root.setName("fileDialogRoot");
            auto rootLayout = std::make_unique<FlexLayout>(Orientation::Vertical);
            rootLayout->setPadding(kPadding);
            rootLayout->setSpacing(kGap);
            root.setLayout(std::move(rootLayout));

            Button* ok = makeButton("fileDialogOk", okLabel(kind), font);
            const float rowHeight = ok->desiredSize().height;   // the standard control height, as everywhere

            // The folder: Up, and its path (type one and press Enter to go there).
            SubView* pathRow = makeRow(rowHeight, 0.0f);
            root.addChild(pathRow);
            Button* up = makeButton("fileDialogUp", "Up", font);
            pathRow->addChild(up);
            state->path = new TextField();
            state->path->setName("fileDialogPath");
            state->path->setVisible(true);
            state->path->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
            pathRow->addChild(state->path);

            // Places, and the folder's contents.
            SubView* listRow = makeRow(0.0f, 1.0f);
            root.addChild(listRow);
            StringListModel* placesModel = nullptr;
            state->placesList = makeList(listRow, "fileDialogPlaces", kPlacesWidth, 0.0f, placesModel);
            const std::pair<const char*, std::string> places[] = {
                { "Home", SpecialFolders::home() },         { "Desktop", SpecialFolders::desktop() },
                { "Documents", SpecialFolders::documents() }, { "Downloads", SpecialFolders::downloads() },
                { "Computer", "/" },
            };
            for (const auto& place : places) {
                // A desktop without the folder (or with it set to the home folder itself) doesn't list it.
                if (!place.second.empty() && isFolder(place.second) &&
                    std::find(state->places.begin(), state->places.end(), place.second) == state->places.end()) {
                    placesModel->addItem(place.first);
                    state->places.push_back(place.second);
                }
            }
            state->list = makeList(listRow, "fileDialogList", 0.0f, 1.0f, state->listModel);

            // The name (a file's; for Folder, a folder's), which may also be a path.
            SubView* nameRow = makeRow(rowHeight, 0.0f);
            root.addChild(nameRow);
            nameRow->addChild(makeLabel(kind == FileDialogKind::Folder ? "Folder:" : "Name:", kLabelWidth));
            state->name = new TextField();
            state->name->setName("fileDialogName");
            state->name->setVisible(true);
            state->name->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
            nameRow->addChild(state->name);

            // Filters, and the buttons.
            SubView* buttonRow = makeRow(rowHeight, 0.0f);
            root.addChild(buttonRow);
            if (kind != FileDialogKind::Folder && !options.filters.empty()) {
                state->filter = new DropDownList();
                state->filter->setName("fileDialogFilter");
                state->filter->setVisible(true);
                state->filter->setDesiredSize(Size(kFilterWidth, rowHeight));
                state->filter->setLayoutParams(std::make_unique<FlexLayoutParams>(0.0f));
                auto* filterModel = new StringListModel();
                for (const FileDialogFilter& filter : options.filters) {
                    filterModel->addItem(filter.name.empty() ? filter.pattern : filter.name + " (" + filter.pattern + ")");
                }
                state->filter->setModel(filterModel);
                state->filter->setSelectedIndex(0);
                buttonRow->addChild(state->filter);
            }
            auto* spacer = new SubView();
            spacer->setVisible(true);
            spacer->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
            buttonRow->addChild(spacer);
            Button* cancel = makeButton("fileDialogCancel", "Cancel", font);
            cancel->setCancelControl(true);
            buttonRow->addChild(cancel);
            ok->setDefaultControl(true);
            buttonRow->addChild(ok);

            // Handlers. They share the state; the views hold it as long as they last.
            ok->onClick.add(std::function<SyncReturn(Control&)>([state](Control&) {
                state->accept();
                return SyncReturn::Handled;
            }));
            cancel->onClick.add(std::function<SyncReturn(Control&)>([state](Control&) {
                state->dialog->close(DialogResult::Cancel);
                return SyncReturn::Handled;
            }));
            up->onClick.add(std::function<SyncReturn(Control&)>([state](Control&) {
                state->open(fileDialogParent(state->folder));
                return SyncReturn::Handled;
            }));
            // Enter in the path field goes to the folder typed, instead of choosing.
            state->path->onKeyDown.add([state](View&, std::uint32_t, int, int, std::uint32_t vk) {
                if (vk != vkReturn) {
                    return SyncReturn::Ignored;
                }
                const std::string target = fileDialogResolve(state->folder, utf16ToUtf8(state->path->text()));
                if (isFolder(target)) {
                    state->open(target);
                } else {
                    state->warn("The folder \u201C" + target + "\u201D doesn't exist.");
                    state->path->setText(utf8ToUtf16(state->folder));
                }
                return SyncReturn::Handled;
            });
            state->list->onSelectionChanged.add([state](ListView&) {
                state->selectionChanged();
                return SyncReturn::Handled;
            });
            state->list->onMouseDblClick.add([state](View&, const Point&, std::uint32_t, std::uint32_t) {
                state->activate();
                return SyncReturn::Handled;
            });
            // Enter on the list: a folder selected opens, else the default button chooses.
            state->list->onKeyDown.add([state](View&, std::uint32_t, int, int, std::uint32_t vk) {
                std::optional<std::size_t> index = state->list->selectedIndex();
                if (vk == vkReturn && index && *index < state->entries.size() && state->entries[*index].folder &&
                    state->list->selectedIndices().size() == 1) {
                    state->activate();
                    return SyncReturn::Handled;
                }
                return SyncReturn::Ignored;
            });
            state->placesList->onSelectionChanged.add([state](ListView& sender) {
                std::optional<std::size_t> index = sender.selectedIndex();
                if (index && *index < state->places.size() && state->places[*index] != state->folder) {
                    state->open(state->places[*index]);
                }
                return SyncReturn::Handled;
            });
            if (state->filter != nullptr) {
                state->filter->onSelectionChanged.add([state](DropDownList&) {
                    state->refresh();
                    return SyncReturn::Handled;
                });
            }

            // Where it starts: the folder asked for, else the home folder (else the root).
            std::string start = options.initialDirectory;
            if (start.empty() || !isFolder(start)) {
                start = isFolder(SpecialFolders::home()) ? SpecialFolders::home() : std::string("/");
            }
            if (!state->open(fileDialogResolve("/", start))) {
                state->open("/");
            }
            if (kind == FileDialogKind::Save && !options.defaultFileName.empty()) {
                state->name->setText(utf8ToUtf16(options.defaultFileName));
            }
            root.setFocusedSubView(kind == FileDialogKind::Save ? static_cast<SubView*>(state->name)
                                                                : static_cast<SubView*>(state->list));
            if (kind == FileDialogKind::Save) {
                state->name->selectAll();
            }
            return Size(kClientWidth, kClientHeight);
        }

    }

}

#include "newui/themedata.h"
#include "newui/uicolormanager.h"
#include "newui/automation.h"
#include "newui/controls.h"
#include "newui/dialogs.h"
#include "automation_platform.h"
#include "newui/keyboard_constants.h"
#include "newui/menus.h"
#include "newui/reflection.h"
#include "newui/reflectionio.h"
#include "newui/rootview.h"
#include "newui/runloop.h"
#include "newui/segmentedcontrol.h"
#include "newui/subview.h"
#include "newui/textfolding.h"
#include "newui/uiinputmanager.h"
#include "newui/utils.h"

#include <json5/json5.hpp>
#include <json5/json5_input.hpp>
#include <json5/json5_output.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <future>
#include <mutex>
#include <any>
#include <sstream>
#include <thread>
#include <typeindex>
#include <typeinfo>

// The transport and the other OS-specific parts are in src/win32, src/macos, src/linux/wayland and
// src/common/automation_unixsocket.cpp (automation_platform.h).
//
// Protocol v1: one JSON object per line in, one per line out.
//   {"id":1,"cmd":"hello"}                        -> {"id":1,"ok":true,"protocol":1}
//   {"cmd":"findView","name":"filterEdit"}        -> {"ok":true,"x":..,"y":..,"w":..,"h":..,"visible":true,"enabled":true}
//       enabled is false for a disabled Control. x/y/w/h are screen pixels of the view's whole bounds, ready for SendInput.
//       Replies with rectangles also carry
//       "scale": screen pixels per input-event unit (1 on Windows; the backing scale on macOS).
//   {"cmd":"focused"}                             -> {"ok":true,"name":"..","type":".."}
//   {"cmd":"getText","name":"editor"}             -> {"ok":true,"text":".."}   (TextControl, TextField, or a DropDownList's selected item)
//   {"cmd":"scrollInfo","name":"tree scroll"}     -> v/h + Value,Min,Max,Page,x,y,w,h,Visible (bar state and thumb screen rect)
//   {"cmd":"menuBar","name":"bar"}              -> menus:[{text,x,y,w,h}] (a MenuBar's top-level buttons)
//   {"cmd":"popupMenu"}                         -> items:[{text,separator,enabled,checked,hasSubmenu,x,y,w,h}] of the native menu open now
//   {"cmd":"caret","name":"editor"}              -> line, column (1-based), offset (a TextControl's caret)
//   {"cmd":"textPoint","name":"editor","offset":12} -> x, y, h: screen pixels of the caret slot before that character
//   {"cmd":"describe","name":"v"}                -> type, properties:{name:value,..} (every reflected property with a plain value)
//   {"cmd":"get","name":"v","property":"text"}  -> value (one reflected property)
//   {"cmd":"tree","name":"tree","limit":50}      -> count (visible rows), rows:[{depth,text,expanded,hasChildren,selected,x,y,w,h}] (a TreeView)
//   {"cmd":"table","name":"problems","limit":50}  -> rowCount, columnCount, activeRow (-1: none), rows:[{text,cells,x,y,w,h}] (a TableView)
//   {"cmd":"segment","name":"modes","index":1}   -> count, selected, label, x/y/w/h of that segment (a SegmentedControl)
//   {"cmd":"screenshot","name":"root","path":"C:\\x.bmp"}  -> {"ok":true,"path":".."}  (name = a RootView, or a view for the whole window it is in)
//   {"cmd":"answerFileDialog","path":"C:\\a.png"} -> the next native file dialog is not shown: the app goes on as if this was chosen
//   {"cmd":"fileDialogAnswers"}                   -> waiting: how many of those have not been used yet
//   {"cmd":"darkMode","mode":"dark"}              -> the app looks as if the system had switched ("light"; "system" goes back)
//   {"cmd":"idle"}                                -> replies once the loop has nothing pending; inputMark: the number of the
//                                                    driver's last marker key (Windows), so input still on its way is noticed
//   {"cmd":"pointer"}                             -> hidden (UIInputManager::hidePointer is in force), x, y (screen pixels)
//   {"cmd":"input","events":[...]}               -> the app delivers the events to itself, in order (Linux/Wayland, where
//       a driver cannot send input to another program; elsewhere fails, as real input is used). Events:
//       {"type":"move","x":..,"y":..} (screen pixels), {"type":"down"|"up","button":"left"|"right"|"middle"},
//       {"type":"wheel","notches":n} (positive up), {"type":"keyDown"|"keyUp","vk":<Windows virtual-key code>},
//       {"type":"text","text":".."} (characters, layout-independent).
// Failure: {"id":..,"ok":false,"error":".."}. "id" is echoed when given.

namespace newui {

namespace detail {

std::string jsonQuote(const std::string& text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
                out += buffer;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    return out + "\"";
}

}

namespace {

std::string quote(const std::string& text) {
    return detail::jsonQuote(text);
}

struct Request {
    json5::document doc;
    bool valid = false;

    explicit Request(const std::string& text) {
        valid = !json5::from_string(text, doc) && doc.is_object();
    }

    const json5::value* find(const char* key) const {
        for (const auto& [k, v] : json5::object_view(doc)) {
            if (std::string(k) == key) {
                lastValue_ = v;
                return &lastValue_;
            }
        }
        return nullptr;
    }

    std::string text(const char* key) const {
        const json5::value* value = find(key);
        return value != nullptr && value->is_string() ? value->get_c_str() : std::string();
    }

    bool hasNumber(const char* key) const {
        const json5::value* value = find(key);
        return value != nullptr && value->is_number();
    }

    double number(const char* key) const {
        const json5::value* value = find(key);
        return value != nullptr ? value->get<double>() : 0.0;
    }

private:
    mutable json5::value lastValue_;
};

std::string number(double value) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.2f", value);
    return buffer;
}

std::string reply(const Request& request, bool ok, const std::string& fields) {
    std::string out = "{";
    if (request.hasNumber("id")) {
        out += "\"id\":" + std::to_string(static_cast<long long>(request.number("id"))) + ",";
    }
    out += ok ? "\"ok\":true" : "\"ok\":false";
    if (!fields.empty()) {
        out += "," + fields;
    }
    return out + "}";
}

std::string failure(const Request& request, const std::string& message) {
    return reply(request, false, "\"error\":" + quote(message));
}

// Only windows the app exposed are visible to a driver. Each entry takes itself out as its root view goes.
struct ExposedRoot {
    RootView* root = nullptr;
    Connection going;
};
std::mutex exposedMutex;
std::vector<ExposedRoot> exposed;

// The exposed windows, then every open Dialog and showing PopupFrame of the UI thread: a modal dialog blocks the exposed
// window, so a driver must be able to answer it, and a popup (a completion list) is part of the window it belongs to.
std::vector<RootView*> exposedRoots() {
    std::vector<RootView*> roots;
    {
        std::lock_guard<std::mutex> lock(exposedMutex);
        for (const ExposedRoot& entry : exposed) {
            roots.push_back(entry.root);
        }
    }
    detail::addOpenDialogsAndPopups(roots);
    return roots;
}

// Takes root off the list. Unless it is going (and its listener is the caller), stops listening for it too.
void forget(RootView* root, bool going) {
    std::lock_guard<std::mutex> lock(exposedMutex);
    for (auto it = exposed.begin(); it != exposed.end(); ++it) {
        if (it->root == root) {
            if (!going) {
                root->onFreeing().remove(it->going);
            }
            exposed.erase(it);
            return;
        }
    }
}

// The first view with that name, preferring a window that is showing: two documents in tabs have the same names inside.
View* findNamed(const std::string& name) {
    View* hidden = nullptr;
    for (RootView* root : exposedRoots()) {
        View* view = root->name() == name ? root : root->findView(name);
        if (view == nullptr) {
            continue;
        }
        if (detail::isShowing(*root)) {
            return view;
        }
        hidden = hidden != nullptr ? hidden : view;
    }
    return hidden;
}

std::string typeName(const View& view) {
    return demangleTypeName(typeid(view));   // "TextControl"
}

// For replies that carry screen rectangles (see inputScale()).
std::string scaleField(const View& view) {
    const RootView* root = view.rootView();
    return ",\"scale\":" + number(root != nullptr ? detail::inputScale(*root) : 1.0);
}

std::string findViewReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    if (view == nullptr) {
        return failure(request, "no view named '" + request.text("name") + "'");
    }
    Rect bounds = view->screenBounds();
    const auto* control = dynamic_cast<const Control*>(view);
    return reply(request, true,
        "\"x\":" + number(bounds.left()) + ",\"y\":" + number(bounds.top()) +
        ",\"w\":" + number(bounds.width()) + ",\"h\":" + number(bounds.height()) +
        ",\"visible\":" + (view->isVisible() ? "true" : "false") +
        ",\"enabled\":" + (control == nullptr || control->isEnabled() ? "true" : "false") + scaleField(*view));
}

std::string focusedReply(const Request& request) {
    // The window the user is in wins; otherwise any window with a focused view.
    SubView* found = nullptr;
    for (RootView* root : exposedRoots()) {
        SubView* focused = root->focusedSubView();
        if (focused == nullptr) {
            continue;
        }
        const bool inFront = detail::isInFront(*root);
        if (found == nullptr || inFront) {
            found = focused;
        }
        if (inFront) {
            break;
        }
    }
    if (found == nullptr) {
        return reply(request, true, "\"name\":\"\",\"type\":\"\"");
    }
    return reply(request, true, "\"name\":" + quote(found->name()) + ",\"type\":" + quote(typeName(*found)));
}

std::string getTextReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    if (view == nullptr) {
        return failure(request, "no view named '" + request.text("name") + "'");
    }
    if (auto* edit = dynamic_cast<TextControl*>(view)) {
        return reply(request, true, "\"text\":" + quote(utf16ToUtf8(edit->text())));
    }
    if (auto* field = dynamic_cast<TextField*>(view)) {
        // A password only by its length.
        const bool secure = field->inputTraits().isSecureTextEntry();
        return reply(request, true, "\"text\":" + quote(secure ? std::string(field->text().size(), '*') : utf16ToUtf8(field->text())));
    }
    if (auto* list = dynamic_cast<DropDownList*>(view)) {
        // What it shows: the selected item's text ("" with nothing selected).
        std::string text;
        if (list->selectedIndex().has_value() && list->model() != nullptr) {
            std::any value = list->model()->value(std::any(*list->selectedIndex()));
            if (const std::string* shown = std::any_cast<std::string>(&value)) {
                text = *shown;
            }
        }
        return reply(request, true, "\"text\":" + quote(text));
    }
    return failure(request, "'" + request.text("name") + "' (" + typeName(*view) + ") has no text to read");
}

// A ScrollView's bars as flat fields: <prefix>Value/Min/Max/Page and the thumb's screen rect.
std::string barFields(const char* prefix, const ScrollBar& bar) {
    Rect thumb = bar.localToScreen(bar.thumbBounds());
    std::string p = prefix;
    return "\"" + p + "Value\":" + number(bar.value()) + ",\"" + p + "Min\":" + number(bar.minValue()) +
        ",\"" + p + "Max\":" + number(bar.maxValue()) + ",\"" + p + "Page\":" + number(bar.pageSize()) +
        ",\"" + p + "x\":" + number(thumb.left()) + ",\"" + p + "y\":" + number(thumb.top()) +
        ",\"" + p + "w\":" + number(thumb.width()) + ",\"" + p + "h\":" + number(thumb.height()) +
        ",\"" + p + "Visible\":" + (bar.isVisible() ? "true" : "false");
}

std::string scrollInfoReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    auto* scroll = dynamic_cast<ScrollView*>(view);
    if (scroll == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not a ScrollView");
    }
    std::string fields;
    if (scroll->vBar() != nullptr) {
        fields += barFields("v", *scroll->vBar());
    }
    if (scroll->hBar() != nullptr) {
        fields += (fields.empty() ? "" : ",") + barFields("h", *scroll->hBar());
    }
    return reply(request, true, fields + scaleField(*view).substr(fields.empty() ? 1 : 0));
}

// A reflected property value as a JSON literal; empty when its type has no plain form (collections,
// objects, enums), which callers skip.
std::string valueToJson(const std::any& value) {
    if (const bool* v = std::any_cast<bool>(&value)) return *v ? "true" : "false";
    if (const int* v = std::any_cast<int>(&value)) return std::to_string(*v);
    if (const unsigned* v = std::any_cast<unsigned>(&value)) return std::to_string(*v);
    if (const long long* v = std::any_cast<long long>(&value)) return std::to_string(*v);
    if (const unsigned long long* v = std::any_cast<unsigned long long>(&value)) return std::to_string(*v);
    if (const std::size_t* v = std::any_cast<std::size_t>(&value)) return std::to_string(*v);
    if (const float* v = std::any_cast<float>(&value)) return number(*v);
    if (const double* v = std::any_cast<double>(&value)) return number(*v);
    if (const std::string* v = std::any_cast<std::string>(&value)) return quote(*v);
    if (const std::u16string* v = std::any_cast<std::u16string>(&value)) return quote(utf16ToUtf8(*v));
    return std::string();
}

// A property whose value is an object (a Size, a Rect, ...) as compact JSON, every field written; "" when it can't be.
std::string objectValueToJson(const reflection::Property& property, void* instance) {
    reflection::ObjectWriter writer;
    writer.setWriteDefaults(true);
    writer.beginObject(std::string(), nullptr);
    property.write(instance, &writer);
    writer.endObject(std::string(), nullptr);
    const json5::object_view root(writer.doc);
    const auto it = root.find(property.name());
    if (it == root.end() || !(*it).second.is_object()) {
        return std::string();
    }
    json5::writer_params params;
    params.compact = true;
    params.json_compatible = true;
    std::ostringstream out;
    json5::to_stream(out, (*it).second, params, 0);
    return out.str();
}

// The reflected class of a view's real (most derived) type, and the pointer its properties read from.
const reflection::Class* classOf(View& view, void*& instance) {
    instance = dynamic_cast<void*>(&view);
    return reflection::classinfo(std::type_index(typeid(view)));
}

// Every reflected property of a view that has a plain value, and its class name. Reflection is
// whatever newui registers for the class, so this needs no per-control code.
std::string describeReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    if (view == nullptr) {
        return failure(request, "no view named '" + request.text("name") + "'");
    }
    void* instance = nullptr;
    const reflection::Class* clazz = classOf(*view, instance);
    if (clazz == nullptr) {
        return failure(request, typeName(*view) + " has no reflection info");
    }
    std::vector<const reflection::Property*> properties;
    clazz->allProperties(properties);
    std::string fields;
    for (const reflection::Property* property : properties) {
        try {
            std::string json = valueToJson(property->get(instance));
            if (!json.empty()) {
                fields += (fields.empty() ? "" : ",") + quote(property->name()) + ":" + json;
            }
        } catch (const std::exception&) {
            // a property that can't be read just isn't listed
        }
    }
    return reply(request, true, "\"type\":" + quote(typeName(*view)) + ",\"properties\":{" + fields + "}");
}

// One reflected property by name: {"cmd":"get","name":"filterInput","property":"text"}
std::string getReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    if (view == nullptr) {
        return failure(request, "no view named '" + request.text("name") + "'");
    }
    void* instance = nullptr;
    const reflection::Class* clazz = classOf(*view, instance);
    if (clazz == nullptr) {
        return failure(request, typeName(*view) + " has no reflection info");
    }
    std::vector<const reflection::Property*> properties;
    clazz->allProperties(properties);
    for (const reflection::Property* property : properties) {
        if (property->name() != request.text("property")) {
            continue;
        }
        std::string json;
        try {
            json = valueToJson(property->get(instance));
            if (json.empty()) {
                json = objectValueToJson(*property, instance);
            }
        } catch (const std::exception& error) {
            return failure(request, std::string("reading it failed: ") + error.what());
        }
        if (json.empty()) {
            return failure(request, "'" + property->name() + "' has no plain value to report");
        }
        return reply(request, true, "\"value\":" + json);
    }
    return failure(request, typeName(*view) + " has no reflected property '" + request.text("property") + "'");
}

// A TreeView's visible rows, top to bottom: total count and the first `limit` rows' depth and text
// (the model's value() for the row's path, when it answers with a string).
std::string treeReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    auto* tree = dynamic_cast<TreeView*>(view);
    if (tree == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not a TreeView");
    }
    TreeController& controller = tree->controller();
    TreeModel* model = controller.model();
    size_t count = controller.visibleCount();
    size_t limit = request.hasNumber("limit") ? static_cast<size_t>(request.number("limit")) : 50;
    std::string rows;
    const std::optional<std::vector<std::size_t>> selected = tree->selectedPath();
    for (size_t i = 0; i < count && i < limit; ++i) {
        const std::vector<std::size_t>& path = controller.pathAt(i);
        std::string text;
        if (model != nullptr) {
            std::any value = model->value(std::any(path));
            if (const std::string* shown = std::any_cast<std::string>(&value)) {
                text = *shown;
            }
        }
        // Where the row is drawn: rectForPath takes the tree's scroll into account (a ScrollView scrolls it that way).
        const std::optional<Rect> drawn = tree->rectForPath(path);
        Rect rowBox = tree->localToScreen(drawn.has_value() ? *drawn
                                                            : Rect(0, controller.itemOffset(i), tree->screenBounds().width(), controller.itemHeight(i)));
        rows += (rows.empty() ? "" : ",") + std::string("{\"depth\":") + std::to_string(path.size()) + ",\"text\":" + quote(text) +
            ",\"expanded\":" + (controller.isExpanded(path) ? "true" : "false") +
            ",\"hasChildren\":" + (model != nullptr && model->hasChildren(path) ? "true" : "false") +
            ",\"selected\":" + (selected.has_value() && *selected == path ? "true" : "false") +
            ",\"x\":" + number(rowBox.left()) + ",\"y\":" + number(rowBox.top()) +
            ",\"w\":" + number(rowBox.width()) + ",\"h\":" + number(rowBox.height()) + "}";
    }
    return reply(request, true, "\"count\":" + std::to_string(count) + ",\"rows\":[" + rows + "]" + scaleField(*view));
}

// What a custom-painted view draws (View::automationItems), with screen rects.
std::string itemsReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    if (view == nullptr) {
        return failure(request, "no view named '" + request.text("name") + "'");
    }
    std::vector<AutomationItem> items;
    view->automationItems(items);
    std::string out;
    for (const AutomationItem& item : items) {
        const Rect box = view->localToScreen(item.bounds);
        out += (out.empty() ? "" : ",") + std::string("{\"kind\":") + quote(item.kind) + ",\"text\":" + quote(item.text) +
            ",\"detail\":" + quote(item.detail) + ",\"parent\":" + quote(item.parent) +
            ",\"selected\":" + (item.selected ? "true" : "false") + ",\"folded\":" + (item.folded ? "true" : "false") +
            ",\"muted\":" + (item.muted ? "true" : "false") +
            ",\"x\":" + number(box.left()) + ",\"y\":" + number(box.top()) +
            ",\"w\":" + number(box.width()) + ",\"h\":" + number(box.height()) + "}";
    }
    return reply(request, true, "\"count\":" + std::to_string(items.size()) + ",\"items\":[" + out + "]");
}

// A TableView's rows: each row's cell texts (the model's string values; "" otherwise), joined by tabs in `text`, and the
// row's screen rect across the visible columns.
std::string tableReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    auto* table = dynamic_cast<TableView*>(view);
    if (table == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not a TableView");
    }
    TableModel* model = table->model();
    const size_t rowCount = model != nullptr ? model->rowCount() : 0;
    const size_t columnCount = model != nullptr ? model->columnCount() : 0;
    const size_t limit = request.hasNumber("limit") ? static_cast<size_t>(request.number("limit")) : 50;
    const Rect client = table->getClientBounds();
    std::string rows;
    for (size_t r = 0; r < rowCount && r < limit; ++r) {
        std::string cells;
        std::string text;
        for (size_t c = 0; c < columnCount; ++c) {
            std::any value = model->valueAt(r, c);
            const std::string* shown = std::any_cast<std::string>(&value);
            const std::string cell = shown != nullptr ? *shown : std::string();
            cells += (c == 0 ? "" : ",") + quote(cell);
            text += (c == 0 ? "" : "\t") + cell;
        }
        const Rect cell = table->cellBounds(r, 0);
        const float left = (std::max)(cell.left(), client.left());
        Rect rowBox = table->localToScreen(Rect(left, cell.top(), client.right() - left, cell.height()));
        rows += (rows.empty() ? "" : ",") + std::string("{\"text\":") + quote(text) + ",\"cells\":[" + cells + "]" +
            ",\"x\":" + number(rowBox.left()) + ",\"y\":" + number(rowBox.top()) +
            ",\"w\":" + number(rowBox.width()) + ",\"h\":" + number(rowBox.height()) + "}";
    }
    const long long active = table->hasActiveCell() ? static_cast<long long>(table->activeRow()) : -1;
    return reply(request, true, "\"rowCount\":" + std::to_string(rowCount) + ",\"columnCount\":" + std::to_string(columnCount) +
        ",\"activeRow\":" + std::to_string(active) + ",\"rows\":[" + rows + "]");
}

// A MenuBar's top-level menus, left to right: the text and screen rect of each button.
std::string menuBarReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    auto* bar = dynamic_cast<MenuBar*>(view);
    if (bar == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not a MenuBar");
    }
    const std::vector<MenuItem*>& menus = bar->menus();
    const std::vector<SubView*>& buttons = bar->childViews();
    std::string out;
    for (size_t i = 0; i < menus.size() && i < buttons.size(); ++i) {
        Rect box = buttons[i]->screenBounds();
        out += (out.empty() ? "" : ",") + std::string("{\"text\":") + quote(stripMnemonics(menus[i]->text())) +
            ",\"x\":" + number(box.left()) + ",\"y\":" + number(box.top()) +
            ",\"w\":" + number(box.width()) + ",\"h\":" + number(box.height()) + "}";
    }
    return reply(request, true, "\"menus\":[" + out + "]" + scaleField(*view));
}

std::string popupMenuReply(const Request& request) {
    std::string items, error;
    if (!detail::openPopupMenuItems(items, error)) {
        return failure(request, error);
    }
    return reply(request, true, "\"items\":[" + items + "]");
}

// A TextControl's caret: 1-based line and column, and the offset it is at.
std::string caretReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    auto* edit = dynamic_cast<TextControl*>(view);
    if (edit == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not a TextControl");
    }
    const size_t offset = edit->caret().position().offset();
    const size_t line = edit->model().storage().lineOfOffset(offset);
    const size_t column = offset - edit->model().storage().lineStart(line);
    return reply(request, true, "\"line\":" + std::to_string(line + 1) + ",\"column\":" + std::to_string(column + 1) +
                                ",\"offset\":" + std::to_string(offset));
}

// Where a character of a TextControl is on screen: the top of the caret slot before it, and the line's height.
std::string textPointReply(const Request& request) {
    auto* edit = dynamic_cast<TextControl*>(findNamed(request.text("name")));
    if (edit == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not a TextControl");
    }
    const size_t offset = static_cast<size_t>(request.number("offset"));
    if (offset > edit->model().length()) {
        return failure(request, "offset " + std::to_string(offset) + " is past the end");
    }
    TextController& controller = edit->controller();
    controller.ensureLayoutUpToDate();
    Point topLeft;
    float height = 0.0f;
    controller.layoutEngine().hitTestPosition(text::TextPosition(offset), topLeft, height);
    const Rect area = controller.textArea();
    const Rect local(area.left() + topLeft.x - controller.scrollOffsetX(), area.top() + topLeft.y - controller.scrollOffsetY(), 1.0f, height);
    const Rect screen = edit->localToScreen(local);
    return reply(request, true, "\"x\":" + number(screen.left()) + ",\"y\":" + number(screen.top()) +
                                ",\"h\":" + number(screen.height()));
}

// A TextControl's styled ranges (every layer: start, length, style name) and, for a TextFoldingControl, its folds.
std::string textStylesReply(const Request& request) {
    auto* edit = dynamic_cast<TextControl*>(findNamed(request.text("name")));
    if (edit == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not a TextControl");
    }
    std::string ranges;
    std::vector<text::TextStyleRange> all;
    for (std::size_t set = 0; set < TextControl::kTokenSets; ++set) {   // under the layers
        for (const text::TextToken& token : edit->tokens(set).all()) {
            const std::string style = edit->tokenStyleAt(token.start, set);
            if (set == TextControl::kLexerTokens || !style.empty()) {
                all.push_back({ token.start, token.length, style });
            }
        }
    }
    const std::vector<text::TextStyleRange> layers = edit->styledRanges();
    all.insert(all.end(), layers.begin(), layers.end());
    for (const text::TextStyleRange& range : all) {
        ranges += (ranges.empty() ? "" : ",") + std::string("{\"start\":") + std::to_string(range.start) +
                  ",\"length\":" + std::to_string(range.length) + ",\"style\":" + quote(range.style) + "}";
    }
    std::string folds;
    if (auto* folding = dynamic_cast<TextFoldingControl*>(edit)) {
        for (const text::TextFold& fold : folding->folds()) {
            folds += (folds.empty() ? "" : ",") + std::string("{\"start\":") + std::to_string(fold.start) +
                     ",\"length\":" + std::to_string(fold.length) + ",\"collapsed\":" + (fold.collapsed ? "true" : "false") + "}";
        }
    }
    return reply(request, true, "\"ranges\":[" + ranges + "],\"folds\":[" + folds + "]");
}

// One segment of a SegmentedControl: the control's count/selected plus the segment's label and screen rect.
std::string segmentReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    auto* control = dynamic_cast<SegmentedControl*>(view);
    if (control == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not a SegmentedControl");
    }
    size_t index = static_cast<size_t>(request.number("index"));
    if (index >= control->segments().size()) {
        return failure(request, "segment " + std::to_string(index) + " is out of range");
    }
    Rect bounds = control->localToScreen(control->segmentBounds(index));
    return reply(request, true,
        "\"count\":" + std::to_string(control->segments().size()) +
        ",\"selected\":" + std::to_string(control->selectedIndex()) +
        ",\"label\":" + quote(control->segments()[index]) +
        ",\"x\":" + number(bounds.left()) + ",\"y\":" + number(bounds.top()) +
        ",\"w\":" + number(bounds.width()) + ",\"h\":" + number(bounds.height()) + scaleField(*view));
}

std::string screenshotReply(const Request& request) {
    View* view = findNamed(request.text("name"));
    auto* root = dynamic_cast<RootView*>(view);
    if (auto* inside = dynamic_cast<SubView*>(view)) {
        root = inside->rootView();
    }
    if (root == nullptr) {
        return failure(request, "'" + request.text("name") + "' is not in a window");
    }
    std::string path = request.text("path");
    if (path.empty()) {
        return failure(request, "screenshot needs a path");
    }
    BLResult result = root->getImageBuffer().write_to_file(path.c_str());
    if (result != BL_SUCCESS) {
        return failure(request, "could not write " + path + " (Blend2D error " + std::to_string(result) + ")");
    }
    return reply(request, true, "\"path\":" + quote(path));
}

// The driver speaks Windows virtual-key codes (tools/guitest/newui_guitest/keys.py); newui's own differ.
std::uint32_t keyForWindowsVk(int vk) {
    if (vk >= 'A' && vk <= 'Z') return vkLetterA + std::uint32_t(vk - 'A');
    if (vk >= '0' && vk <= '9') return vkNumber0 + std::uint32_t(vk - '0');
    if (vk >= 0x70 && vk <= 0x7B) return vkF1 + std::uint32_t(vk - 0x70);
    switch (vk) {
    case 0x08: return vkBackSpace;
    case 0x09: return vkTab;
    case 0x0D: return vkReturn;
    case 0x10: return vkShift;
    case 0x11: return vkCtrl;
    case 0x12: return vkAlt;
    case 0x13: return vkPause;
    case 0x14: return vkCapsLock;
    case 0x1B: return vkEscape;
    case 0x20: return vkSpaceBar;
    case 0x21: return vkPgUp;
    case 0x22: return vkPgDown;
    case 0x23: return vkEnd;
    case 0x24: return vkHome;
    case 0x25: return vkLeftArrow;
    case 0x26: return vkUpArrow;
    case 0x27: return vkRightArrow;
    case 0x28: return vkDownArrow;
    case 0x2D: return vkInsert;
    case 0x2E: return vkDelete;
    default: return vkUndefined;
    }
}

std::string inputReply(const Request& request) {
    const json5::value* events = request.find("events");
    if (events == nullptr || !events->is_array()) {
        return failure(request, "input needs an events array");
    }
    std::vector<detail::AutomationInput> inputs;
    for (const json5::value& event : json5::array_view(*events)) {
        if (!event.is_object()) {
            return failure(request, "an input event is not an object");
        }
        std::string type, button, text;
        double x = 0, y = 0, notches = 0, vk = -1;
        for (const auto& [key, value] : json5::object_view(event)) {
            const std::string k = key;
            if (k == "type") type = value.get_c_str();
            else if (k == "button") button = value.get_c_str();
            else if (k == "text") text = value.get_c_str();
            else if (k == "x") x = value.get<double>();
            else if (k == "y") y = value.get<double>();
            else if (k == "notches") notches = value.get<double>();
            else if (k == "vk") vk = value.get<double>();
        }
        detail::AutomationInput input;
        using Kind = detail::AutomationInput::Kind;
        if (type == "move") {
            input.kind = Kind::Move;
            input.x = x;
            input.y = y;
        } else if (type == "down" || type == "up") {
            input.kind = type == "down" ? Kind::ButtonDown : Kind::ButtonUp;
            input.button = button == "right" ? 1 : button == "middle" ? 2 : 0;
            if (!button.empty() && button != "left" && input.button == 0) {
                return failure(request, "unknown mouse button '" + button + "'");
            }
        } else if (type == "wheel") {
            input.kind = Kind::Wheel;
            input.notches = int(notches);
        } else if (type == "keyDown" || type == "keyUp") {
            input.kind = type == "keyDown" ? Kind::KeyDown : Kind::KeyUp;
            input.vk = keyForWindowsVk(int(vk));
            if (input.vk == vkUndefined) {
                return failure(request, "no key for virtual-key code " + std::to_string(int(vk)));
            }
        } else if (type == "text") {
            input.kind = Kind::Text;
            input.text = text;
        } else {
            return failure(request, "unknown input event type '" + type + "'");
        }
        inputs.push_back(std::move(input));
    }
    std::string error;
    if (!detail::injectInput(inputs, error)) {
        return failure(request, error);
    }
    return reply(request, true, "");
}

// Paths for the file dialogs to come, in order (UI thread only).
std::deque<std::string>& fileDialogAnswers() {
    static std::deque<std::string> answers;
    return answers;
}

std::atomic<std::size_t> fileDialogAnswersWaiting{0};   // how many, for the thread that serves the pipe

std::string answerFileDialogReply(const Request& request) {
    const std::string path = request.text("path");
    if (path.empty()) {
        return failure(request, "answerFileDialog needs a path");
    }
    static bool listening = false;
    if (!listening) {
        listening = true;
        Dialog::onFileDialogOpening().add([&answers = fileDialogAnswers()](FileDialogRequest& dialog) {
            if (!dialog.cancelled && dialog.answer.empty() && !answers.empty()) {
                dialog.answer.push_back(answers.front());
                answers.pop_front();
                fileDialogAnswersWaiting = answers.size();
            }
            return SyncReturn(SyncReturn::Ignored);
        });
    }
    fileDialogAnswers().push_back(path);
    fileDialogAnswersWaiting = fileDialogAnswers().size();
    return reply(request, true, "");
}

std::atomic<int> lastInputMark{0};
std::atomic<bool> stopping{false};

std::string runOnLoop(RunLoop& loop, const std::string& line) {
    auto promise = std::make_shared<std::promise<std::string>>();
    std::future<std::string> future = promise->get_future();
    Request request(line);
    if (request.valid && (request.text("cmd") == "popupMenu" || request.text("cmd") == "hello" || request.text("cmd") == "fileDialogAnswers")) {
        // A native menu runs its own modal loop on the UI thread, which never picks up posted work, so this one
        // is answered right here (a sent message to the menu window is still dispatched by that loop). "hello"
        // reads nothing of the app, so it is answered here too: an app that asks a question at start (a native
        // message box, whose loop runs no idle work either) can still be connected to while the question is up. And
        // "fileDialogAnswers", which only reads a counter: a file that was given may make the app ask such a question.
        return Automation::handle(line);
    }
    // Idle tasks, not post(): a modal loop (a Dialog's) runs idle work but drops posted thread messages, so a
    // posted request would never be answered while a dialog is open. "idle" also needs this to mean "queue empty".
    loop.postIdle([promise, line]() {
        promise->set_value(Automation::handle(line));
        return true;
    });
    while (future.wait_for(std::chrono::milliseconds(50)) != std::future_status::ready) {
        if (stopping) {
            return "{\"ok\":false,\"error\":\"the app is stopping\"}";
        }
    }
    return future.get();
}

}

void detail::inputMarkSeen(int mark) {
    lastInputMark = mark;
}

std::string Automation::handle(const std::string& requestJson) {
    Request request(requestJson);
    if (!request.valid) {
        return "{\"ok\":false,\"error\":\"the request is not a JSON object\"}";
    }
    std::string cmd = request.text("cmd");
    if (cmd == "hello") {
        return reply(request, true, "\"protocol\":" + std::to_string(kProtocolVersion));
    }
    if (cmd == "findView") {
        return findViewReply(request);
    }
    if (cmd == "focused") {
        return focusedReply(request);
    }
    if (cmd == "getText") {
        return getTextReply(request);
    }
    if (cmd == "scrollInfo") {
        return scrollInfoReply(request);
    }
    if (cmd == "menuBar") {
        return menuBarReply(request);
    }
    if (cmd == "popupMenu") {
        return popupMenuReply(request);
    }
    if (cmd == "caret") {
        return caretReply(request);
    }
    if (cmd == "textPoint") {
        return textPointReply(request);
    }
    if (cmd == "textStyles") {
        return textStylesReply(request);
    }
    if (cmd == "describe") {
        return describeReply(request);
    }
    if (cmd == "get") {
        return getReply(request);
    }
    if (cmd == "tree") {
        return treeReply(request);
    }
    if (cmd == "table") {
        return tableReply(request);
    }
    if (cmd == "items") {
        return itemsReply(request);
    }
    if (cmd == "segment") {
        return segmentReply(request);
    }
    if (cmd == "answerFileDialog") {
        return answerFileDialogReply(request);
    }
    if (cmd == "fileDialogAnswers") {
        return reply(request, true, "\"waiting\":" + std::to_string(fileDialogAnswersWaiting.load()));
    }
    if (cmd == "darkMode") {
        const std::string mode = request.text("mode");
        if (mode != "dark" && mode != "light" && mode != "system") {
            return failure(request, "darkMode takes dark, light or system");
        }
        UIColorManager::setDarkModeOverride(mode == "system" ? std::nullopt : std::optional<bool>(mode == "dark"));
        ThemeData::instance().reloadForCurrentMode();
        UIColorManager::instance().notifyThemeChanged();
        return reply(request, true, "");
    }
    if (cmd == "screenshot") {
        return screenshotReply(request);
    }
    if (cmd == "input") {
        return inputReply(request);
    }
    if (cmd == "idle") {
        return reply(request, true, "\"inputMark\":" + std::to_string(lastInputMark.load()));
    }
    if (cmd == "pointer") {
        const UIInputManager& input = UIInputManager::instance();
        const Point at = input.pointerScreenPosition();
        return reply(request, true, std::string("\"hidden\":") + (input.pointerHidden() ? "true" : "false") + ",\"x\":" + number(at.x) +
                                        ",\"y\":" + number(at.y));
    }
    return failure(request, "unknown command '" + cmd + "'");
}

void Automation::expose(RootView& root) {
    std::lock_guard<std::mutex> lock(exposedMutex);
    for (const ExposedRoot& entry : exposed) {
        if (entry.root == &root) {
            return;
        }
    }
    RootView* const target = &root;
    Connection going = root.onFreeing().add([target](Component&) {
        forget(target, true);
        return SyncReturn(SyncReturn::Ignored);
    });
    exposed.push_back(ExposedRoot{ target, std::move(going) });
}

void Automation::unexpose(RootView& root) {
    forget(&root, false);
}

bool Automation::start(const std::string& pipeName, RunLoop& loop) {
    stopping = false;
    return detail::startAutomationServer(pipeName, loop.threadId(), [&loop](const std::string& line) { return runOnLoop(loop, line); });
}

void Automation::stop() {
    stopping = true;
    detail::stopAutomationServer();
}

}

#pragma once

#include "newui/component.h"
#include "newui/reflection.h"

#include <json5/json5.hpp>
#include <json5/json5_builder.hpp>

#include <string>

namespace newui {

    // Design time only: stands in for a component whose class this program doesn't have (an application's own
    // controller, opened in a designer). The design-mode reader makes one for such an entry in a "components" list;
    // the design-mode writer writes it back as read: typeName() as its "type", then the values it kept.
    class ComponentProxy : public Component {
    public:
        ComponentProxy() = default;

        // The class the file names.
        //@reflect ignore=true
        const std::string& typeName() const { return typeName_; }
        //@reflect ignore=true
        void setTypeName(const std::string& typeName) { typeName_ = typeName; }

        // The entry's keys other than "type" and "name", as an object.
        //@reflect ignore=true
        const json5::document& values() const { return values_; }
        //@reflect ignore=true
        void setValues(const json5::document& values) { values_ = values; }

        // The class component is of, as a .newui file names it: typeName() for a stand-in, else its reflected
        // class's name; empty for a class reflection doesn't know.
        //@reflect ignore=true
        static std::string classNameOf(const Component& component) {
            if (const auto* proxy = dynamic_cast<const ComponentProxy*>(&component)) {
                return proxy->typeName();
            }
            const reflection::Class* clazz = reflection::classinfo(typeid(component));
            return clazz != nullptr ? clazz->name() : std::string();
        }

        // A copy of from made in to's document.
        //@reflect ignore=true
        static json5::value copyValue(json5::builder& to, const json5::value& from) {
            if (from.is_string()) {
                return to.new_string(from.get_c_str(""));
            }
            if (from.is_object()) {
                to.push_object();
                for (auto [key, node] : json5::object_view(from)) {
                    const json5::value copied = copyValue(to, node);
                    to[key] = copied;
                }
                return to.pop();
            }
            if (from.is_array()) {
                to.push_array();
                for (json5::value node : json5::array_view(from)) {
                    to += copyValue(to, node);
                }
                return to.pop();
            }
            return from;
        }

    private:
        std::string typeName_;
        json5::document values_;
    };
}

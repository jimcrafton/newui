#pragma once
// Pens and other tablet tools (tablet-v2, plan Phase 3). Once a client binds the tablet manager the compositor stops
// turning a tool into pointer events for it, so this does: a tool's proximity, tip and stylus buttons become the
// pointer's enter, moves and left/right/middle buttons (WaylandConnection::penFrame()), with RootView::penState() set
// just before each, as Windows sets it before the mouse messages it makes from a pen. Pads (the tablet's own buttons
// and rings) aren't used: they are let go as they come.
#include "wayland.h"

#include <cstdint>
#include <memory>
#include <vector>

struct zwp_tablet_manager_v2;
struct zwp_tablet_seat_v2;
struct zwp_tablet_tool_v2;

namespace newui {
    namespace detail {

        class WaylandTablet {
        public:
            WaylandTablet(WaylandConnection& connection, zwp_tablet_manager_v2* manager);
            ~WaylandTablet();
            WaylandTablet(const WaylandTablet&) = delete;
            WaylandTablet& operator=(const WaylandTablet&) = delete;

            // A window going away: a tool over it is no longer over anything of ours.
            void forgetWindow(WaylandWindow* window);

            struct Tool;   // tablet_wayland.cpp
            struct Events;

        private:
            WaylandConnection& connection_;
            zwp_tablet_seat_v2* seat_ = nullptr;
            std::vector<std::unique_ptr<Tool>> tools_;
        };

    }
}

#pragma once
// The application's own event pump, when there is one: RunLoop::run() on the main thread hands over to it (see
// runloop_apple.cpp). Registered by the Application's platform startup. Internal: not installed with the public headers.

namespace newui {

    namespace detail {

        struct MainEventLoop {
            void (*run)();   // pumps until stop()
            void (*stop)();  // makes run() return
        };

        void setMainEventLoop(const MainEventLoop* loop);
        const MainEventLoop* mainEventLoop();

    }

}

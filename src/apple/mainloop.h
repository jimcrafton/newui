#pragma once
// The application's own event pump, when there is one: RunLoop::run() on the main thread hands over to it (see
// runloop_apple.cpp). Registered by the Application's platform startup. Internal: not installed with the public headers.

namespace newui {

    namespace detail {

        struct MainEventLoop {
            void (*run)();   // pumps until stop()
            void (*stop)();  // makes run() return
            // RunLoop::runModal(): put a window up modally, deliver its events a few at a time, take it down.
            void* (*beginModal)(void* modalWindow, void* ownerWindow);
            void (*pumpModal)(void* session, bool idlePending);
            void (*endModal)(void* session);
        };

        void setMainEventLoop(const MainEventLoop* loop);
        const MainEventLoop* mainEventLoop();

    }

}

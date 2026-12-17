#pragma once
// How a display-server connection joins the Linux RunLoop's poll() without runloop_linux.cpp depending on it: the
// Wayland backend (src/linux/wayland) installs a DisplaySource, and the loop of the thread that installed it waits on its
// fd too. Internal: not installed with the public headers.
#include <cstddef>

namespace newui {

    namespace detail {

        class DisplaySource {
        public:
            virtual ~DisplaySource() = default;

            // Called before each poll(): dispatch whatever is already queued, prepare to read and flush outgoing requests.
            // Returns the fd to poll for input, or -1 to leave it out this time; wantWrite asks for POLLOUT as well (the
            // flush could not send everything). Every call that returns an fd is followed by exactly one finish().
            virtual int prepare(bool& wantWrite) = 0;

            // After poll(): readable says the fd had input. Reads it (or cancels the read) and dispatches the events.
            virtual void finish(bool readable) = 0;

            // After the loop's tasks and timers ran: sends what they asked for now, rather than at the next prepare(),
            // so idle work that follows (an answer to a GUI test driver, say) never runs ahead of it.
            virtual void flush() = 0;

            // RunLoop::runModal() starting and ending on this source's thread (calls nest): the display puts modal up
            // over owner and stops owner taking input, then undoes it. Either handle may be null.
            virtual void beginModal(void* modal, void* owner) { (void)modal; (void)owner; }
            virtual void endModal() {}
        };

        // Installs source for the loop on the calling thread (null removes it). One source at a time.
        void setDisplaySource(DisplaySource* source);

    }

}

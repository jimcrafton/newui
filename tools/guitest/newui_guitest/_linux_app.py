"""App on Linux (Wayland): the same driver and tests, with the app delivering the input to itself.

A Wayland client cannot send input to another program or place windows, so the driver doesn't: it sends the events over
the app's automation socket ("input" command, automation.md), and the app feeds them through its own Wayland input code,
as if the compositor had sent them. Consequences:

* No permission is needed, and the person at the machine can keep working: the real mouse and keyboard are not touched,
  so there is no input guard and no foreground to take. Tests also run on a desktop where the app's window is covered.
* Coordinates are the app's screen coordinates: device pixels from the top left of its window (the main window, or the
  newest one, a dialog say). Popups of that window are in the same coordinates.
* What needs a real input serial (a popup's grab, copying to the clipboard, starting a drag) is not exercised. A popup
  the test opens has no grab, and the app dismisses it itself on a click elsewhere.
* Native menus and dialogs: there are none on Linux (menus are drawn in the window).
* The app is killed when the driver ends, even if the driver is killed outright.
"""
import atexit
import ctypes
import os
import signal
import select
import socket
import subprocess
import tempfile
import time
import uuid
import weakref

from .app import LEFT_DOWN, LEFT_UP, RIGHT_DOWN, RIGHT_UP, WHEEL, WHEEL_DELTA, App, GuiTestError

_BUTTONS = {LEFT_DOWN: ("down", "left"), LEFT_UP: ("up", "left"), RIGHT_DOWN: ("down", "right"),
            RIGHT_UP: ("up", "right")}

_live = weakref.WeakSet()


@atexit.register
def _close_all():
    for app in list(_live):
        app.close()


def _die_with_parent():
    """In the child, before exec: killed when the driver goes, however it goes (macOS and Windows have their own ways)."""
    try:
        ctypes.CDLL(None, use_errno=True).prctl(1, signal.SIGKILL)     # PR_SET_PDEATHSIG
    except (OSError, AttributeError):
        pass


def _socket_folder() -> str:
    return os.environ.get("XDG_RUNTIME_DIR") or tempfile.gettempdir()


class LinuxApp(App):
    def __init__(self, exe: str, args=(), cwd=None):
        exe = os.path.abspath(exe)
        if not os.path.isfile(exe):
            raise GuiTestError("no such executable: %s" % exe)
        self.exe = exe
        # A full path: the app uses it as it is.
        self.pipe_name = os.path.join(_socket_folder(), "ng_%d_%s.sock" % (os.getpid(), uuid.uuid4().hex[:8]))
        self._socket = None
        self._process = None
        self.pid = 0
        self._buffer = b""
        self._has_window = False

        command = [exe] + [str(a) for a in args] + ["--automation", self.pipe_name]
        try:
            self._process = subprocess.Popen(command, cwd=cwd, preexec_fn=_die_with_parent)
        except OSError as error:
            raise GuiTestError("could not start %s (%s)" % (exe, error))
        self.pid = self._process.pid
        _live.add(self)
        try:
            self._connect()
            hello = self.ask("hello")
            if hello.get("protocol") != 1:
                raise GuiTestError("unexpected automation protocol: %r" % (hello,))
        except BaseException:
            self.close()
            raise

    # ---- lifetime and transport --------------------------------------------------------------------------------

    def close(self):
        """Closes the app's popups and menus, then the socket, and kills the app. Safe to call twice."""
        if getattr(self, "_socket", None) is not None:
            # A popup still open when its app dies can take GNOME 46's compositor down with it (mutter frees the parent
            # surface first, then touches it in meta_wayland_xdg_popup_unmap): a press beyond every window ends them all.
            try:
                self.ask("input", check=False, events=[{"type": "move", "x": -100000, "y": -100000},
                                                        {"type": "down", "button": "left"}, {"type": "up", "button": "left"}])
                self.ask("idle", check=False)
            except Exception:       # the app may be gone or stuck already: it is killed either way
                pass
            self._socket.close()
            self._socket = None
        process = getattr(self, "_process", None)
        if process is not None:
            process.kill()
            try:
                process.wait(5)
            except subprocess.TimeoutExpired:
                pass
            self._process = None
            try:
                os.remove(self.pipe_name)          # a killed app leaves its socket file
            except OSError:
                pass

    @property
    def running(self) -> bool:
        return self._process is not None and self._process.poll() is None

    def _connect(self):
        deadline = time.monotonic() + self.CONNECT_TIMEOUT
        while True:
            connection = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                connection.connect(self.pipe_name)
                self._socket = connection
                return
            except OSError:
                connection.close()
            if not self.running:
                raise GuiTestError("%s exited before opening its automation socket (is it a newui app with the automation "
                                   "server built in? Is WAYLAND_DISPLAY set?)" % self.exe)
            if time.monotonic() > deadline:
                raise GuiTestError("%s: timed out waiting for its automation socket. This driver only works with apps built on the newui "
                                   "framework that start newui's automation server (--automation <name>)" % self.exe)
            time.sleep(0.05)

    def _write_line(self, line: bytes):
        try:
            self._socket.sendall(line)
        except (OSError, AttributeError):
            raise GuiTestError("the app's automation socket is closed")

    def _read_available(self, cmd: str) -> bytes:
        if not select.select([self._socket], [], [], 0)[0]:
            return b""
        try:
            data = self._socket.recv(65536)
        except OSError:
            data = b""
        if not data:
            raise GuiTestError("the app's automation socket closed while waiting for a reply to %s" % cmd)
        return data

    # ---- the person at the keyboard: untouched, so nothing to guard -----------------------------------------------

    def _wait_quiet(self):
        pass

    def _require_no_interruption(self):
        pass

    # ---- window handling ---------------------------------------------------------------------------------------

    def bring_to_front(self):
        """Nothing to bring forward (input goes to the app directly); waits until it shows a window."""
        if self._has_window:
            return
        for _ in range(200):            # the socket opens before the window is shown
            reply = self.ask("input", check=False, events=[])
            if reply.get("ok"):
                self._has_window = True
                self.wait_idle()        # laid out and drawn at the size the compositor gave it
                return
            time.sleep(0.05)
        raise GuiTestError("the app has no window (%s)" % reply.get("error", reply))

    def _require_ours_at(self, point):
        pass                            # injected input can't land on another program's window

    def foreground_class(self):
        """There are no window classes on Linux: ("", True)."""
        return "", True

    def wait_for_dialog(self, timeout: float = 6.0) -> str:
        raise GuiTestError("there are no native dialogs on Linux")

    # ---- raw input: events for the app's "input" command ------------------------------------------------------

    @staticmethod
    def _mouse(flags, data=0, dx=0, dy=0):
        if flags == WHEEL:
            return {"type": "wheel", "notches": int(data / WHEEL_DELTA)}
        if flags not in _BUTTONS:
            raise GuiTestError("unsupported mouse event %#x" % flags)
        kind, button = _BUTTONS[flags]
        return {"type": kind, "button": button}

    @staticmethod
    def _key(vk, up=False, unicode_char=None):
        if unicode_char in ("\n", "\r"):
            vk, unicode_char = 0x0D, None
        elif unicode_char == "\t":
            vk, unicode_char = 0x09, None
        if unicode_char is not None:
            # a character is typed on the way down; its "up" has nothing to do
            return None if up else {"type": "text", "text": unicode_char}
        if vk > 0xFF:
            raise GuiTestError("that key exists only on macOS")
        return {"type": "keyUp" if up else "keyDown", "vk": vk}

    def _move_to(self, point):
        self._send([{"type": "move", "x": point[0], "y": point[1]}])

    def _send(self, events):
        events = [e for e in events if e is not None]
        if events:
            self.ask("input", events=events)

    def _release_left(self):
        self.ask("input", check=False, events=[self._mouse(LEFT_UP)])

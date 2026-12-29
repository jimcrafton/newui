"""App on macOS: the same driver, with CGEvent for input, Accessibility for windows and a Unix socket to the app.

Everything a test sees is in device pixels, as the app reports it (and as its screenshots are); they become points only
when an event is posted. The terminal (or IDE) running the tests needs the Accessibility permission to send input;
starting an app and asking it questions does not.
"""
import atexit
import os
import plistlib
import select
import socket
import subprocess
import tempfile
import time
import uuid
import weakref

from . import _mac as m
from .app import (LEFT_DOWN, LEFT_UP, RIGHT_DOWN, RIGHT_UP, WHEEL, WHEEL_DELTA, App, GuiTestError, MenuEntry, Rect,
                  UserBusyError)

# parse_key_combination() gives Windows virtual-key codes; these are the same keys as macOS key codes (ANSI layout).
_LETTERS = dict(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ",
                    (0, 11, 8, 2, 14, 3, 5, 4, 34, 38, 40, 37, 46, 45, 31, 35, 12, 15, 1, 17, 32, 9, 13, 7, 16, 6)))
_DIGITS = (29, 18, 19, 20, 21, 23, 22, 26, 28, 25)
_FUNCTION = (122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111)

KEYCODES = {
    0x08: 51, 0x09: 48, 0x0D: 36, 0x10: 56, 0x13: 113, 0x11: 55, 0x12: 58, 0x1B: 53, 0x20: 49, 0x21: 116, 0x22: 121, 0x23: 119,
    0x24: 115, 0x25: 123, 0x26: 126, 0x27: 124, 0x28: 125, 0x2D: 114, 0x2E: 117, 0x100: 59,
}
KEYCODES.update({ord(c): code for c, code in _LETTERS.items()})
KEYCODES.update({ord("0") + i: code for i, code in enumerate(_DIGITS)})
KEYCODES.update({0x70 + i: code for i, code in enumerate(_FUNCTION)})

# "ctrl" is the shortcut key, Command (see keys.py)
MODIFIERS = {0x10: m.FLAG_SHIFT, 0x11: m.FLAG_COMMAND, 0x12: m.FLAG_OPTION, 0x100: m.FLAG_CONTROL}


def executable_in(path: str) -> str:
    """The program of an .app bundle; any other path unchanged."""
    path = os.path.abspath(path)
    if not (path.endswith(".app") and os.path.isdir(path)):
        return path
    name = os.path.splitext(os.path.basename(path))[0]
    try:
        with open(os.path.join(path, "Contents", "Info.plist"), "rb") as f:
            name = plistlib.load(f).get("CFBundleExecutable", name)
    except OSError:
        pass
    return os.path.join(path, "Contents", "MacOS", name)


_live = weakref.WeakSet()


@atexit.register
def _close_all():
    for app in list(_live):
        app.close()


class MacApp(App):
    SLACK = 0.05          # how late the system's "last input" time may be for an event of ours
    DELIVERY = 0.05       # events reach the app through the window server: wait this long before asking it to be idle

    def __init__(self, exe: str, args=(), cwd=None):
        exe = executable_in(exe)
        if not os.path.isfile(exe):
            raise GuiTestError("no such executable: %s" % exe)
        self.exe = exe
        self.pipe_name = os.path.join(tempfile.gettempdir(), "ng_%d_%s.sock" % (os.getpid(), uuid.uuid4().hex[:8]))
        self._socket = None
        self._process = None
        self.pid = 0
        self.scale = m.main_display_scale()     # replaced by what the app reports for its window
        self._own_at = None                     # time.monotonic() of our last injection (or the baseline)
        self._buffer = b""
        self._position = (0.0, 0.0)             # points
        self._held = None                       # the mouse button that is down
        self._flags = 0

        command = [exe] + [str(a) for a in args] + ["--automation", self.pipe_name]
        try:
            self._process = subprocess.Popen(command, cwd=cwd)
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
        """Closes the socket and kills the app. Safe to call twice."""
        if getattr(self, "_socket", None) is not None:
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
                raise GuiTestError("%s exited before opening its automation socket (is it a newui app with the automation server built in?)" % self.exe)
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

    def ask(self, cmd, check=True, timeout=None, **fields) -> dict:
        reply = super().ask(cmd, check, timeout, **fields)
        if reply.get("scale"):
            self.scale = float(reply["scale"])
        return reply

    # ---- the person at the keyboard ----------------------------------------------------------------------------

    @staticmethod
    def _require_permission():
        if not m.permitted():
            raise GuiTestError("no permission to send input: allow the app running this (Terminal, your IDE ...) under "
                               "System Settings > Privacy & Security > Accessibility, then restart it")

    def _someone_else(self) -> bool:
        """Input newer than our last injection."""
        return time.monotonic() - m.seconds_since_input() > self._own_at + self.SLACK

    def _wait_quiet(self):
        if not self.user_input_guard:
            return
        deadline = time.monotonic() + self.QUIET_TIMEOUT
        while True:
            ours = self._own_at is not None and not self._someone_else()
            if ours or m.seconds_since_input() >= self.QUIET_PERIOD:
                break
            if time.monotonic() > deadline:
                raise UserBusyError("someone is using the mouse or keyboard; the GUI test will not inject input over them")
            time.sleep(0.1)
        self._own_at = time.monotonic()

    def _require_no_interruption(self):
        if self.user_input_guard and self._own_at is not None and self._someone_else():
            raise UserBusyError("mouse or keyboard input from outside the test was detected; stopping")

    # ---- window handling ---------------------------------------------------------------------------------------

    def bring_to_front(self):
        self._require_permission()
        self._wait_quiet()
        for _ in range(100):            # the socket opens before the window is shown
            if m.activate(self.pid):
                break
            time.sleep(0.05)
        else:
            raise GuiTestError("the app has no window")
        for attempt in range(60):
            if m.is_frontmost(self.pid):
                return
            if attempt % 20 == 19:
                m.activate(self.pid)
            time.sleep(0.025)
        # Another app (a remote-control tool such as AnyDesk) can refuse the Accessibility request: ask System Events.
        subprocess.run(["osascript", "-e", 'tell application "System Events" to set frontmost of (first process whose '
                        'unix id is %d) to true' % self.pid], capture_output=True, timeout=10)
        for _ in range(60):
            if m.is_frontmost(self.pid):
                return
            time.sleep(0.025)
        raise GuiTestError("window not in front: could not bring the app to the foreground")

    def _to_points(self, point):
        return (point[0] / self.scale, point[1] / self.scale)

    def _require_ours_at(self, point):
        deadline = time.monotonic() + 0.6           # a menu that is still opening is not hit-testable yet
        while m.pid_at(*self._to_points(point)) != self.pid:
            if time.monotonic() > deadline:
                raise GuiTestError("another window covers (%d,%d)" % (point[0], point[1]))
            time.sleep(0.05)

    def foreground_class(self):
        """There are no window classes on macOS: ("", whether the app is in front)."""
        return "", m.is_frontmost(self.pid)

    # ---- menus and dialogs (through the Accessibility tree: the menus are in the global menu bar) --------------------

    def _box(self, element):
        """The element's rectangle in the device pixels of the replies, or None when it has no size (a closed menu)."""
        f = m.frame(element)
        if f is None or f[2] <= 0 or f[3] <= 0:
            return None
        s = self.scale
        return Rect(f[0] * s, f[1] * s, f[2] * s, f[3] * s, True)

    def _open_menu_element(self, application):
        """The deepest menu that is showing (a menu bar menu, a submenu or a context menu), retained, or None."""
        menu = None
        bar = m.attribute(application, "AXMenuBar")
        if bar:
            for item in m.children(bar):
                if menu is None and m.flag(item, "AXSelected"):
                    for child in m.children(item):
                        if menu is None and m.role(child) == "AXMenu" and self._box(child):
                            menu = child
                        else:
                            m.release(child)
                m.release(item)
            m.release(bar)
        if menu is None:
            menu = self._context_menu_near_pointer()
        while menu is not None:                             # follow the selected items into open submenus
            deeper = None
            for item in m.children(menu):
                if deeper is None and m.flag(item, "AXSelected"):
                    for child in m.children(item):
                        if deeper is None and m.role(child) == "AXMenu" and self._box(child):
                            deeper = child
                        else:
                            m.release(child)
                m.release(item)
            if deeper is None:
                break
            m.release(menu)
            menu = deeper
        return menu

    def _context_menu_near_pointer(self):
        """A context menu is not listed among the application's children, but it is hit-testable: look just right of and
        below the pointer (where the menu opens) and climb to the AXMenu. Retained, or None."""
        x, y = self._position
        for dx, dy in ((10, 10), (10, 30), (10, -10), (-10, 10), (0, 0)):
            element = m.element_at(x + dx, y + dy)
            while element:
                if m.role(element) == "AXMenu" and self._box(element):
                    return element
                parent = m.attribute(element, "AXParent")
                m.release(element)
                element = parent
                if element and m.role(element) in ("AXWindow", "AXApplication", "AXMenuBar"):
                    m.release(element)
                    element = None
        return None

    def _popup_entries(self):
        application = m.application(self.pid)
        try:
            menu = self._open_menu_element(application)
            if menu is None:
                return None
            entries, last = [], None
            for item in m.children(menu):
                box = self._box(item)
                title = m.text(item, "AXTitle")
                key = None if box is None else (box.x, box.y, box.w, box.h)
                if box is not None and key != last:         # the hidden "alternate" items sit on top of their primary
                    submenu = any(m.role(c) == "AXMenu" for c in m.children(item))
                    entries.append(MenuEntry(title, title == "", m.flag(item, "AXEnabled", True) and title != "",
                                             m.text(item, "AXMenuItemMarkChar") != "", submenu, box))
                    last = key
                m.release(item)
            m.release(menu)
            return entries
        finally:
            m.release(application)

    def open_context_menu(self, target):
        """Right-clicks a view name or a screen point (device pixels) and returns the context menu's items. The menu stays
        open for choose_context_item(), click_at(entry.box.center, False, False) or close_menu()."""
        point = self._point(target)
        self.bring_to_front()
        self._require_ours_at(point)
        self._move_to(point)
        self._send([self._mouse(RIGHT_DOWN)])
        try:                                                # the menu is up while the button is down (the app is modal)
            return self.wait_until(self._popup_entries, "the context menu to open", timeout=5.0, interval=0.05)
        finally:
            self._send([self._mouse(RIGHT_UP)])

    def choose_context_item(self, target, *path: str):
        """open_context_menu(target), then clicks the item (through submenus when path has more than one label)."""
        entries = self.open_context_menu(target)
        for level, label in enumerate(path):
            entry = next((e for e in entries if not e.separator and e.text == label), None)
            if entry is None or not entry.enabled:
                self.close_menu()
                raise GuiTestError("no enabled item %r in the context menu (%r)" % (label, [e.text for e in entries]))
            self.click_at(entry.box.center, False, False)
            if level < len(path) - 1:
                entries = self.wait_until(lambda: self._offered(path[level + 1]), "the submenu of %r" % label, timeout=5.0, interval=0.05)
        self.wait_idle()

    def open_menu(self, bar: str, menu: str):
        """Opens a top-level menu of the global menu bar (bar is ignored: there is one) and returns its items."""
        self.bring_to_front()
        application = m.application(self.pid)
        try:
            menu_bar = m.attribute(application, "AXMenuBar")
            if not menu_bar:
                raise GuiTestError("the app has no menu bar")
            target = None
            for item in m.children(menu_bar):
                if target is None and m.text(item, "AXTitle").replace("&", "") == menu:
                    target = item
                else:
                    m.release(item)
            m.release(menu_bar)
            if target is None:
                raise GuiTestError("no menu named %r in the menu bar" % menu)
            f = m.frame(target)
            m.release(target)
        finally:
            m.release(application)
        s = self.scale
        point = (int((f[0] + f[2] / 2) * s), int((f[1] + f[3] / 2) * s))
        for attempt in range(3):            # a click while the last menu is still fading out is swallowed: try again
            self.click_at(point, False, False)
            try:
                return self.wait_until(self._popup_entries, "the %r menu to open" % menu, timeout=1.5, interval=0.05)
            except GuiTestError:
                if attempt == 2:
                    raise

    def close_menu(self):
        super().close_menu()
        time.sleep(0.3)                     # the menu fades out; a click on the menu bar meanwhile does nothing

    def _sheet_buttons(self, application):
        """Every button in the app's dialogs and sheets, retained."""
        found, pending = [], []
        for window in m.children(application, "AXWindows"):
            pending.append(window)
            pending.extend(c for c in m.children(window) if m.role(c) == "AXSheet")
        while pending:
            element = pending.pop()
            for child in m.children(element):
                (found if m.role(child) == "AXButton" else pending).append(child)
            if m.role(element) != "AXWindow":
                pass
        return found

    def _dialog_elements(self, application, role_name):
        """Every element of this role inside the app's dialogs and sheets, retained."""
        found, pending = [], []
        for window in m.children(application, "AXWindows"):
            pending.extend(c for c in m.children(window) if m.role(c) == "AXSheet")
            if m.text(window, "AXSubrole") in ("AXDialog", "AXSystemDialog", "AXFloatingWindow"):
                pending.append(window)
            else:
                m.release(window)
        while pending:
            element = pending.pop()
            for child in m.children(element):
                (found if m.role(child) == role_name else pending).append(child)
            m.release(element)
        return found

    def dialog_text_fields(self):
        """The values of the text fields of the open dialog or sheet, in tree order (a save panel: the name, then Tags)."""
        application = m.application(self.pid)
        try:
            fields = self._dialog_elements(application, "AXTextField")
            values = [m.text(f, "AXValue") for f in fields]
            m.release_all(fields)
            return values
        finally:
            m.release(application)

    def set_dialog_text(self, text: str, field: int = 0):
        """Replaces the text of a field in the open dialog or sheet. In a save panel field 0 is the name, and a full path
        there saves to that folder."""
        application = m.application(self.pid)
        try:
            fields = self._dialog_elements(application, "AXTextField")
            ok = field < len(fields) and m.set_text(fields[field], text)
            count = len(fields)
            m.release_all(fields)
        finally:
            m.release(application)
        if not ok:
            raise GuiTestError("could not set text field %d of the dialog (it has %d)" % (field, count))

    def dialog_go_to_folder(self, folder: str):
        """In an open or save panel: Go to Folder (Command-Shift-G), type the path, Return. The name field takes a file name
        only (a path typed there is part of the name), so choose the folder first."""
        self.key_raw("ctrl+shift+g")
        time.sleep(0.6)
        self.type_raw(folder)
        time.sleep(0.3)
        self.key_raw("return")
        time.sleep(0.6)

    def press_dialog_button(self, title: str):
        """Presses the button with this title in the app's open dialog or sheet (Cancel, Open, Save ...)."""
        application = m.application(self.pid)
        try:
            buttons = self._sheet_buttons(application)
            hit = next((b for b in buttons if m.text(b, "AXTitle") == title), None)
            titles = [m.text(b, "AXTitle") for b in buttons]
            ok = hit is not None and m.perform(hit, "AXPress")
            m.release_all(buttons)
        finally:
            m.release(application)
        if not ok:
            raise GuiTestError("no dialog button %r (buttons: %r)" % (title, titles))
        self.wait_idle()

    def _dialog_windows(self):
        """(subrole, title) of each window of the app that is a dialog or has a sheet."""
        found = []
        application = m.application(self.pid)
        try:
            for window in m.children(application, "AXWindows"):
                subrole = m.text(window, "AXSubrole")
                if subrole in ("AXDialog", "AXSystemDialog", "AXFloatingWindow"):
                    found.append((subrole, m.text(window, "AXTitle")))
                for child in m.children(window):
                    if m.role(child) == "AXSheet":
                        found.append(("AXSheet", m.text(child, "AXTitle")))
                    m.release(child)
                m.release(window)
        finally:
            m.release(application)
        return found

    def wait_for_dialog(self, timeout: float = 6.0) -> str:
        """Waits until the app shows a dialog or a sheet (a save/open panel is one); returns its subrole, e.g. "AXDialog"."""
        def dialog():
            found = self._dialog_windows()
            return found[0][0] if found else None
        kind = self.wait_until(dialog, "a dialog to appear", timeout=timeout, interval=0.1)
        time.sleep(1.0)                     # an open/save panel is a remote view: it ignores keys until it has loaded
        return kind

    # ---- raw input ---------------------------------------------------------------------------------------------

    # An "event" is a tuple for _send(): ("mouse", flags, data), ("key", vk, up, char) or ("move", (x, y) in pixels).

    @staticmethod
    def _mouse(flags, data=0, dx=0, dy=0):
        return ("mouse", flags, data)

    @staticmethod
    def _key(vk, up=False, unicode_char=None):
        if unicode_char in ("\n", "\r"):
            return ("key", 0x0D, up, None)
        if unicode_char == "\t":
            return ("key", 0x09, up, None)
        if unicode_char is None and vk not in KEYCODES:
            raise GuiTestError("no macOS key for virtual-key code %#x" % vk)
        return ("key", vk, up, unicode_char)

    def _move_to(self, point):
        self._send([("move", point)])

    def _send(self, events):
        self._require_permission()
        self._require_no_interruption()
        clicks = 0                                      # presses in this batch: two make a double click
        for event in events:
            if event[0] == "move":
                self._position = self._to_points(event[1])
                kind = {None: m.MOUSE_MOVED, m.BUTTON_LEFT: m.LEFT_MOUSE_DRAGGED,
                        m.BUTTON_RIGHT: m.RIGHT_MOUSE_DRAGGED}[self._held]
                m.post_mouse(kind, self._position, self._held or m.BUTTON_LEFT, self._flags)
            elif event[0] == "mouse":
                _, flags, data = event
                if flags == WHEEL:
                    m.post_scroll(self._position, int(data / WHEEL_DELTA), self._flags)
                    continue
                kind, button, down = {
                    LEFT_DOWN: (m.LEFT_MOUSE_DOWN, m.BUTTON_LEFT, True), LEFT_UP: (m.LEFT_MOUSE_UP, m.BUTTON_LEFT, False),
                    RIGHT_DOWN: (m.RIGHT_MOUSE_DOWN, m.BUTTON_RIGHT, True),
                    RIGHT_UP: (m.RIGHT_MOUSE_UP, m.BUTTON_RIGHT, False)}[flags]
                if down:
                    clicks += 1
                self._held = button if down else None
                m.post_mouse(kind, self._position, button, self._flags, max(clicks, 1))
            else:
                _, vk, up, char = event
                flag = MODIFIERS.get(vk, 0) if char is None else 0
                self._flags = self._flags & ~flag if up else self._flags | flag
                m.post_key(0 if char is not None else KEYCODES[vk], not up, self._flags, char)
            time.sleep(0.005)
        self._own_at = time.monotonic()

    def _release_left(self):
        self._held = None
        m.post_mouse(m.LEFT_MOUSE_UP, self._position, m.BUTTON_LEFT, self._flags, 1)

    def wait_idle(self):
        # an answer to "idle" means nothing unless the events have arrived
        time.sleep(self.DELIVERY)
        super().wait_idle()

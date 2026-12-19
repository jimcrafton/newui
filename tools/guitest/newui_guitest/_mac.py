"""The macOS calls the driver needs, through ctypes (standard library only): CGEvent for input, the Accessibility API
for the foreground and for "whose window is at this point".

Coordinates here are points from the top left of the primary display, which is what CGEvent and Accessibility use.
"""
import ctypes
from ctypes import c_bool, c_double, c_float, c_int32, c_size_t, c_uint16, c_uint32, c_uint64, c_void_p

_FRAMEWORKS = "/System/Library/Frameworks/%s.framework/%s"
_app = ctypes.CDLL(_FRAMEWORKS % ("ApplicationServices", "ApplicationServices"))
_cf = ctypes.CDLL(_FRAMEWORKS % ("CoreFoundation", "CoreFoundation"))


class CGPoint(ctypes.Structure):
    _fields_ = [("x", c_double), ("y", c_double)]


def _sig(library, name, restype, *argtypes):
    function = getattr(library, name)
    function.restype = restype
    function.argtypes = list(argtypes)
    return function


# ---- constants -----------------------------------------------------------------------------------------------

LEFT_MOUSE_DOWN, LEFT_MOUSE_UP, RIGHT_MOUSE_DOWN, RIGHT_MOUSE_UP = 1, 2, 3, 4
MOUSE_MOVED, LEFT_MOUSE_DRAGGED, RIGHT_MOUSE_DRAGGED = 5, 6, 7
BUTTON_LEFT, BUTTON_RIGHT = 0, 1
FIELD_CLICK_STATE = 1              # kCGMouseEventClickState
HID_TAP = 0                        # kCGHIDEventTap
SCROLL_UNIT_LINE = 1
HID_SYSTEM_STATE = 1
ANY_INPUT_EVENT = 0xFFFFFFFF

FLAG_SHIFT, FLAG_CONTROL, FLAG_OPTION, FLAG_COMMAND = 0x20000, 0x40000, 0x80000, 0x100000

# ---- CoreFoundation ------------------------------------------------------------------------------------------

CFRelease = _sig(_cf, "CFRelease", None, c_void_p)
CFStringCreateWithCString = _sig(_cf, "CFStringCreateWithCString", c_void_p, c_void_p, ctypes.c_char_p, c_uint32)
CFBooleanGetValue = _sig(_cf, "CFBooleanGetValue", c_bool, c_void_p)
CFArrayGetCount = _sig(_cf, "CFArrayGetCount", ctypes.c_long, c_void_p)
CFArrayGetValueAtIndex = _sig(_cf, "CFArrayGetValueAtIndex", c_void_p, c_void_p, ctypes.c_long)
kCFBooleanTrue = c_void_p.in_dll(_cf, "kCFBooleanTrue")
kCFBooleanFalse = c_void_p.in_dll(_cf, "kCFBooleanFalse")

# ---- CoreGraphics --------------------------------------------------------------------------------------------

CGPreflightPostEventAccess = _sig(_app, "CGPreflightPostEventAccess", c_bool)
CGEventCreateMouseEvent = _sig(_app, "CGEventCreateMouseEvent", c_void_p, c_void_p, c_uint32, CGPoint, c_uint32)
CGEventCreateKeyboardEvent = _sig(_app, "CGEventCreateKeyboardEvent", c_void_p, c_void_p, c_uint16, c_bool)
# the "2" form: the older one is variadic, which ctypes cannot call reliably on Apple Silicon
CGEventCreateScrollWheelEvent2 = _sig(_app, "CGEventCreateScrollWheelEvent2", c_void_p, c_void_p, c_uint32, c_uint32,
                                      c_int32, c_int32, c_int32)
CGEventKeyboardSetUnicodeString = _sig(_app, "CGEventKeyboardSetUnicodeString", None, c_void_p, c_size_t,
                                       ctypes.POINTER(c_uint16))
CGEventSetFlags = _sig(_app, "CGEventSetFlags", None, c_void_p, c_uint64)
CGEventSetLocation = _sig(_app, "CGEventSetLocation", None, c_void_p, CGPoint)
CGEventSetIntegerValueField = _sig(_app, "CGEventSetIntegerValueField", None, c_void_p, c_uint32, ctypes.c_int64)
CGEventPost = _sig(_app, "CGEventPost", None, c_uint32, c_void_p)
CGEventSourceSecondsSinceLastEventType = _sig(_app, "CGEventSourceSecondsSinceLastEventType", c_double, c_int32, c_uint32)
CGMainDisplayID = _sig(_app, "CGMainDisplayID", c_uint32)
CGDisplayCopyDisplayMode = _sig(_app, "CGDisplayCopyDisplayMode", c_void_p, c_uint32)
CGDisplayModeGetWidth = _sig(_app, "CGDisplayModeGetWidth", c_size_t, c_void_p)
CGDisplayModeGetPixelWidth = _sig(_app, "CGDisplayModeGetPixelWidth", c_size_t, c_void_p)
CGDisplayModeRelease = _sig(_app, "CGDisplayModeRelease", None, c_void_p)

# ---- Accessibility -------------------------------------------------------------------------------------------

AXIsProcessTrusted = _sig(_app, "AXIsProcessTrusted", c_bool)
AXUIElementCreateApplication = _sig(_app, "AXUIElementCreateApplication", c_void_p, c_int32)
AXUIElementCreateSystemWide = _sig(_app, "AXUIElementCreateSystemWide", c_void_p)
AXUIElementCopyAttributeValue = _sig(_app, "AXUIElementCopyAttributeValue", c_int32, c_void_p, c_void_p,
                                     ctypes.POINTER(c_void_p))
AXUIElementSetAttributeValue = _sig(_app, "AXUIElementSetAttributeValue", c_int32, c_void_p, c_void_p, c_void_p)
AXUIElementPerformAction = _sig(_app, "AXUIElementPerformAction", c_int32, c_void_p, c_void_p)
AXUIElementCopyElementAtPosition = _sig(_app, "AXUIElementCopyElementAtPosition", c_int32, c_void_p, c_float, c_float,
                                        ctypes.POINTER(c_void_p))
AXUIElementGetPid = _sig(_app, "AXUIElementGetPid", c_int32, c_void_p, ctypes.POINTER(c_int32))
AXValueGetValue = _sig(_app, "AXValueGetValue", c_bool, c_void_p, c_uint32, c_void_p)
CFGetTypeID = _sig(_cf, "CFGetTypeID", ctypes.c_ulong, c_void_p)
CFStringGetTypeID = _sig(_cf, "CFStringGetTypeID", ctypes.c_ulong)
CFBooleanGetTypeID = _sig(_cf, "CFBooleanGetTypeID", ctypes.c_ulong)
CFStringGetCString = _sig(_cf, "CFStringGetCString", c_bool, c_void_p, ctypes.c_char_p, ctypes.c_long, c_uint32)
CFRetain = _sig(_cf, "CFRetain", c_void_p, c_void_p)
AX_VALUE_CGPOINT, AX_VALUE_CGSIZE = 1, 2


def _string(text):
    return CFStringCreateWithCString(None, text.encode("utf-8"), 0x08000100)   # UTF-8


def permitted():
    """Whether this process may send input and use Accessibility (System Settings > Privacy & Security > Accessibility)."""
    return bool(AXIsProcessTrusted()) and bool(CGPreflightPostEventAccess())


def seconds_since_input():
    return CGEventSourceSecondsSinceLastEventType(HID_SYSTEM_STATE, ANY_INPUT_EVENT)


def main_display_scale():
    mode = CGDisplayCopyDisplayMode(CGMainDisplayID())
    if not mode:
        return 1.0
    try:
        return CGDisplayModeGetPixelWidth(mode) / float(CGDisplayModeGetWidth(mode) or 1)
    finally:
        CGDisplayModeRelease(mode)


def _copy(element, attribute):
    """The attribute's value (the caller releases it), or None."""
    name = _string(attribute)
    value = c_void_p()
    try:
        if AXUIElementCopyAttributeValue(element, name, ctypes.byref(value)) != 0:
            return None
        return value.value
    finally:
        CFRelease(name)


def _set(element, attribute, value):
    name = _string(attribute)
    try:
        return AXUIElementSetAttributeValue(element, name, value) == 0
    finally:
        CFRelease(name)


def activate(pid):
    """Brings the application forward and raises its main window. False when it has no window yet."""
    application = AXUIElementCreateApplication(pid)
    try:
        windows = _copy(application, "AXWindows")
        if not windows:
            return False
        try:
            if CFArrayGetCount(windows) == 0:
                return False
            main = _copy(application, "AXMainWindow")
            window = main or CFArrayGetValueAtIndex(windows, 0)
            _set(window, "AXMinimized", kCFBooleanFalse)
            _set(application, "AXFrontmost", kCFBooleanTrue)
            action = _string("AXRaise")
            AXUIElementPerformAction(window, action)
            CFRelease(action)
            if main:
                CFRelease(main)
            return True
        finally:
            CFRelease(windows)
    finally:
        CFRelease(application)


def is_frontmost(pid):
    application = AXUIElementCreateApplication(pid)
    try:
        value = _copy(application, "AXFrontmost")
        if not value:
            return False
        try:
            return bool(CFBooleanGetValue(value))
        finally:
            CFRelease(value)
    finally:
        CFRelease(application)


def element_at(x, y):
    """The accessibility element on screen at this point (points), retained, or None."""
    system = AXUIElementCreateSystemWide()
    element = c_void_p()
    try:
        if AXUIElementCopyElementAtPosition(system, x, y, ctypes.byref(element)) != 0 or not element.value:
            return None
        return element.value
    finally:
        CFRelease(system)


def pid_at(x, y):
    """The process that owns what is on screen at this point, or 0."""
    system = AXUIElementCreateSystemWide()
    element = c_void_p()
    try:
        if AXUIElementCopyElementAtPosition(system, x, y, ctypes.byref(element)) != 0 or not element.value:
            return 0
        pid = c_int32(0)
        AXUIElementGetPid(element, ctypes.byref(pid))
        CFRelease(element)
        return pid.value
    finally:
        CFRelease(system)


# ---- events --------------------------------------------------------------------------------------------------


def _post(event):
    CGEventPost(HID_TAP, event)
    CFRelease(event)


def post_mouse(kind, point, button, flags, click_state=0):
    event = CGEventCreateMouseEvent(None, kind, CGPoint(*point), button)
    CGEventSetFlags(event, flags)
    if click_state:
        CGEventSetIntegerValueField(event, FIELD_CLICK_STATE, click_state)
    _post(event)


def post_scroll(point, lines, flags):
    event = CGEventCreateScrollWheelEvent2(None, SCROLL_UNIT_LINE, 1, lines, 0, 0)
    CGEventSetLocation(event, CGPoint(*point))
    CGEventSetFlags(event, flags)
    _post(event)


def utf16_units(text):
    data = text.encode("utf-16-le")
    return (c_uint16 * (len(data) // 2)).from_buffer_copy(data)


def post_key(keycode, down, flags, char=None):
    event = CGEventCreateKeyboardEvent(None, keycode, down)
    CGEventSetFlags(event, flags)
    if char is not None:
        units = utf16_units(char)
        CGEventKeyboardSetUnicodeString(event, len(units), units)
    _post(event)


# ---- the Accessibility tree (menus, dialogs) ----------------------------------------------------------------
# An element is an opaque pointer. The ones returned here are retained: pass them to release() (or release_all()).


def application(pid):
    return AXUIElementCreateApplication(pid)


def release(element):
    if element:
        CFRelease(element)


def release_all(elements):
    for element in elements:
        release(element)


def attribute(element, name):
    """The attribute as a retained element (or None); strings, booleans and lists come from the helpers below."""
    return _copy(element, name)


def children(element, name="AXChildren"):
    """The elements in an array attribute, each retained."""
    array = _copy(element, name)
    if not array:
        return []
    try:
        return [CFRetain(CFArrayGetValueAtIndex(array, i)) for i in range(CFArrayGetCount(array))]
    finally:
        CFRelease(array)


def text(element, name):
    """A string attribute ("" when absent)."""
    value = _copy(element, name)
    if not value:
        return ""
    try:
        if CFGetTypeID(value) != CFStringGetTypeID():
            return ""
        buffer = ctypes.create_string_buffer(1024)
        return buffer.value.decode("utf-8") if CFStringGetCString(value, buffer, 1024, 0x08000100) else ""
    finally:
        CFRelease(value)


def flag(element, name, default=False):
    value = _copy(element, name)
    if not value:
        return default
    try:
        return bool(CFBooleanGetValue(value)) if CFGetTypeID(value) == CFBooleanGetTypeID() else default
    finally:
        CFRelease(value)


def frame(element):
    """(x, y, w, h) in points, or None."""
    out = []
    for name, kind, structure in (("AXPosition", AX_VALUE_CGPOINT, CGPoint), ("AXSize", AX_VALUE_CGSIZE, CGPoint)):
        value = _copy(element, name)
        if not value:
            return None
        try:
            pair = structure()
            if not AXValueGetValue(value, kind, ctypes.byref(pair)):
                return None
            out += [pair.x, pair.y]
        finally:
            CFRelease(value)
    return tuple(out)


def perform(element, action):
    name = _string(action)
    try:
        return AXUIElementPerformAction(element, name) == 0
    finally:
        CFRelease(name)


def role(element):
    return text(element, "AXRole")


def set_text(element, value):
    """Sets a text field's AXValue (the field must be editable). False when the field refuses."""
    string = _string(value)
    try:
        return _set(element, "AXValue", string)
    finally:
        CFRelease(string)

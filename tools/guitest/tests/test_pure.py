"""Tests of the parts of newui_guitest that need no app and no desktop: key combinations, the BMP reader, rectangles and the
Win32 structure layouts. Safe to run anywhere (no input is sent, nothing is started):

    python -m unittest discover -s D:\\code\\newui-demos\\tools\\guitest\\tests -v
"""
import ctypes
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

if sys.platform == "win32":
    from newui_guitest import _win32 as w                   # noqa: E402
from newui_guitest.app import Rect                          # noqa: E402
from newui_guitest.keys import VK, parse_key_combination    # noqa: E402
from newui_guitest.screenshot import ScreenShot, dark, differs  # noqa: E402


def make_bmp(width, height, pixels, bpp=32, bottom_up=True):
    """pixels[y][x] = (r, g, b); y = 0 is the TOP row of the picture."""
    stride = ((width * bpp + 31) // 32) * 4
    rows = []
    for y in range(height):
        row = bytearray(stride)
        for x in range(width):
            r, g, b = pixels[y][x]
            i = x * (bpp // 8)
            row[i:i + 3] = bytes((b, g, r))
        rows.append(bytes(row))
    if bottom_up:
        rows.reverse()
    data = b"".join(rows)
    header = b"BM" + struct.pack("<IHHI", 54 + len(data), 0, 0, 54)
    info = struct.pack("<IiiHHIIiiII", 40, width, height if bottom_up else -height, 1, bpp, 0, len(data), 0, 0, 0, 0)
    return header + info + data


@unittest.skipUnless(sys.platform == "win32", "the Windows driver")
class FrontWindow(unittest.TestCase):
    """What _send checks before it injects: nothing is sent here."""

    def setUp(self):
        from newui_guitest.app import App
        self.app = App.__new__(App)                 # no process
        self.app.pid, self.app.FOREGROUND_TIMEOUT = -1, 0.0
        self.app._pointer = (10, 10)
        self.app._pipe, self.app._job, self.app._process = w.INVALID_HANDLE_VALUE, None, None

    def check(self, *inputs):
        self.app._require_front_for(inputs)

    def test_a_key_or_a_press_for_another_programs_window_is_refused(self):
        from newui_guitest.app import GuiTestError
        for event in (self.app._key(VK["a"]), self.app._mouse(0x0002), self.app._mouse(0x0008), self.app._mouse(0x0800, 120)):
            with self.assertRaisesRegex(GuiTestError, "window not in front"):
                self.check(event)

    def test_a_second_press_in_one_place_waits_out_the_double_click_time(self):
        import time
        from unittest import mock
        self.app._last_press = None
        press, wait = (self.app._mouse(0x0002), self.app._mouse(0x0004)), w.GetDoubleClickTime() / 1000.0
        with mock.patch.object(time, "sleep") as sleep:
            self.app._keep_presses_apart(press)
            sleep.assert_not_called()
            self.app._keep_presses_apart(press)
            self.assertGreater(sleep.call_args[0][0], wait * 0.5)
            sleep.reset_mock()
            self.app._keep_presses_apart((self.app._mouse(0x0008),))    # the other button
            self.app._pointer = (100, 10)
            self.app._keep_presses_apart(press)                         # another place
            self.app._keep_presses_apart((self.app._mouse(0x0004), self.app._key(VK["a"])))
            sleep.assert_not_called()

    def test_a_screen_that_changes_during_a_test_is_named_as_the_cause(self):
        from newui_guitest.app import GuiTestError
        self.app._screen_area = lambda: (0, 0, 2560, 1440)
        self.app._require_same_screen()
        self.app._require_same_screen()
        self.app._screen_area = lambda: (0, 0, 1920, 1080)
        with self.assertRaisesRegex(GuiTestError, "the screen changed during the test: from 2560x1440 to 1920x1080"):
            self.app._require_same_screen()
        with self.assertRaisesRegex(GuiTestError, "the screen changed"):
            self.app.wait_until(lambda: False, "a field", timeout=0.0)

    def test_releases_and_moves_always_go(self):
        self.check(self.app._key(VK["a"], up=True))
        self.check(self.app._mouse(0x0004))
        self.check(self.app._mouse(0x0001))

    def test_our_own_window_is_let_through(self):
        self.app._is_ours = lambda window: True
        self.app.foreground_class = lambda: ("", True)
        self.check(self.app._key(VK["a"]), self.app._mouse(0x0002))
        self.check(self.app._mouse(0x0002))


class KeyCombinations(unittest.TestCase):
    def test_a_bare_key(self):
        self.assertEqual(([], VK["enter"]), parse_key_combination("enter"))

    def test_modifiers_are_held_and_the_last_part_is_the_key(self):
        self.assertEqual(([VK["ctrl"], VK["shift"]], ord("Z")), parse_key_combination("ctrl+shift+z"))

    def test_case_and_spaces_do_not_matter(self):
        self.assertEqual(parse_key_combination("ctrl+z"), parse_key_combination(" Ctrl + Z "))

    def test_a_modifier_can_be_the_pressed_key(self):
        self.assertEqual(([], VK["shift"]), parse_key_combination("shift"))

    def test_bracket_keys(self):
        self.assertEqual(([VK["ctrl"]], 0xDD), parse_key_combination("ctrl+]"))
        self.assertEqual(([VK["ctrl"], VK["shift"]], 0xDB), parse_key_combination("ctrl+shift+["))

    def test_an_integer_is_a_virtual_key_code(self):
        self.assertEqual(([], 0x1B), parse_key_combination(0x1B))

    def test_function_and_digit_keys(self):
        self.assertEqual(0x74, VK["f5"])
        self.assertEqual(ord("7"), VK["7"])

    def test_unknown_names_are_rejected(self):
        with self.assertRaises(ValueError):
            parse_key_combination("ctrl+banana")
        with self.assertRaises(ValueError):
            parse_key_combination("")


class Pictures(unittest.TestCase):
    PIXELS = [[(255, 0, 0), (0, 255, 0)],
              [(0, 0, 255), (10, 20, 30)]]

    def test_a_bottom_up_32_bit_bmp(self):
        shot = ScreenShot(make_bmp(2, 2, self.PIXELS))
        self.assertEqual((255, 0, 0), shot.pixel(0, 0))
        self.assertEqual((0, 255, 0), shot.pixel(1, 0))
        self.assertEqual((0, 0, 255), shot.pixel(0, 1))
        self.assertEqual((10, 20, 30), shot.pixel(1, 1))

    def test_a_top_down_24_bit_bmp_with_row_padding(self):
        shot = ScreenShot(make_bmp(2, 2, self.PIXELS, bpp=24, bottom_up=False))
        self.assertEqual((255, 0, 0), shot.pixel(0, 0))
        self.assertEqual((10, 20, 30), shot.pixel(1, 1))

    def test_pixels_are_addressed_in_screen_coordinates(self):
        shot = ScreenShot(make_bmp(2, 2, self.PIXELS), origin=(100, 50))
        self.assertEqual((10, 20, 30), shot.pixel(101, 51))
        self.assertEqual(ScreenShot.WHITE, shot.pixel(0, 0))          # outside the picture
        self.assertEqual(ScreenShot.WHITE, shot.pixel(102, 50))

    def test_count_and_changed(self):
        a = ScreenShot(make_bmp(2, 2, self.PIXELS))
        b = ScreenShot(make_bmp(2, 2, [[(255, 0, 0), (0, 255, 0)], [(0, 0, 255), (255, 255, 255)]]))
        self.assertEqual(1, a.count(0, 0, 2, 2, lambda p: p == (255, 0, 0), step=1))
        self.assertEqual(1, a.changed(b, 0, 0, 2, 2, step=1))

    def test_not_a_bmp_is_an_error(self):
        with self.assertRaises(ValueError):
            ScreenShot(b"definitely not a picture, but long enough to pass the size check............")

    def test_pixel_comparisons(self):
        self.assertTrue(differs((0, 0, 0), (255, 255, 255)))
        self.assertFalse(differs((100, 100, 100), (101, 100, 100)))
        self.assertTrue(dark((0, 0, 0)))
        self.assertFalse(dark((47, 95, 179)))     # a mid blue is not "dark": count the colour the app really uses


class Rectangles(unittest.TestCase):
    def test_center(self):
        self.assertEqual((15, 25), Rect(10, 20, 10, 10).center)

    def test_fully_inside(self):
        outer = Rect(0, 0, 100, 100)
        self.assertTrue(Rect(10, 10, 20, 20).inside(outer))
        self.assertFalse(Rect(10, 90, 20, 20).inside(outer))     # half clipped: a click on its centre would miss
        self.assertFalse(Rect(-5, 10, 20, 20).inside(outer))


@unittest.skipUnless(sys.platform == "win32" and ctypes.sizeof(ctypes.c_void_p) == 8, "x64 Windows layouts")
class Win32Layouts(unittest.TestCase):
    """SendInput rejects an INPUT of the wrong size, and CreateProcess / SetInformationJobObject read these structs
    blindly: a wrong field is a silent failure, so the sizes are pinned here."""

    def test_input_is_40_bytes(self):
        self.assertEqual(40, ctypes.sizeof(w.INPUT))

    def test_mouse_and_keyboard_input(self):
        self.assertEqual(32, ctypes.sizeof(w.MOUSEINPUT))
        self.assertEqual(24, ctypes.sizeof(w.KEYBDINPUT))

    def test_process_structures(self):
        self.assertEqual(104, ctypes.sizeof(w.STARTUPINFOW))
        self.assertEqual(24, ctypes.sizeof(w.PROCESS_INFORMATION))

    def test_job_limit_structures(self):
        self.assertEqual(64, ctypes.sizeof(w.JOBOBJECT_BASIC_LIMIT_INFORMATION))
        self.assertEqual(144, ctypes.sizeof(w.JOBOBJECT_EXTENDED_LIMIT_INFORMATION))

    def test_last_input_info(self):
        self.assertEqual(8, ctypes.sizeof(w.LASTINPUTINFO))

    def test_the_real_machine_has_a_virtual_desktop(self):
        self.assertGreater(w.GetSystemMetrics(w.SM_CXVIRTUALSCREEN), 0)


@unittest.skipUnless(sys.platform == "darwin", "the macOS backend")
class MacEvents(unittest.TestCase):
    """What the macOS backend would post, with the posting itself replaced: nothing reaches the desktop."""

    def setUp(self):
        from unittest import mock
        from newui_guitest import _mac, _mac_app
        self.m, self.mac = _mac, _mac_app
        self.posted = []
        for name in ("post_mouse", "post_key", "post_scroll"):
            patch = mock.patch.object(_mac, name, lambda *a, _n=name: self.posted.append((_n,) + a))
            patch.start()
            self.addCleanup(patch.stop)
        patch = mock.patch.object(_mac, "permitted", lambda: True)
        patch.start()
        self.addCleanup(patch.stop)
        self.app = _mac_app.MacApp.__new__(_mac_app.MacApp)       # no process: only the input side
        self.app.user_input_guard = False
        self.app.scale, self.app._position, self.app._held, self.app._flags = 2.0, (0.0, 0.0), None, 0
        self.app._own_at = None

    def test_every_key_name_has_a_mac_key(self):
        for name, vk in VK.items():
            self.assertIn(vk, self.mac.KEYCODES, name)

    def test_pixels_become_points_and_a_double_click_counts(self):
        a = self.app
        a._move_to((200, 100))
        a._send([a._mouse(0x0002), a._mouse(0x0004), a._mouse(0x0002), a._mouse(0x0004)])
        self.assertEqual((100.0, 50.0), self.posted[0][2])
        self.assertEqual([1, 1, 2, 2], [e[-1] for e in self.posted[1:]])

    def test_moving_with_the_button_down_is_a_drag(self):
        a = self.app
        a._send([a._mouse(0x0002)])
        a._move_to((20, 20))
        a._send([a._mouse(0x0004)])
        self.assertEqual(self.m.LEFT_MOUSE_DRAGGED, self.posted[1][1])
        a._move_to((40, 40))
        self.assertEqual(self.m.MOUSE_MOVED, self.posted[-1][1])

    def test_ctrl_is_command_and_is_released(self):
        a = self.app
        a._send([a._key(VK["ctrl"]), a._key(VK["z"]), a._key(VK["z"], up=True), a._key(VK["ctrl"], up=True)])
        flags = [e[3] for e in self.posted]
        self.assertEqual([self.m.FLAG_COMMAND] * 3 + [0], flags)
        self.assertEqual([55, 6, 6, 55], [e[1] for e in self.posted])

    def test_typed_characters_and_line_breaks(self):
        a = self.app
        a._send([a._key(0, unicode_char="x"), a._key(0, unicode_char="\n")])
        self.assertEqual("x", self.posted[0][4])
        self.assertEqual((36, None), (self.posted[1][1], self.posted[1][4]))
        self.assertEqual(2, len(self.m.utf16_units("\U0001F600")))

    def test_an_app_bundle_stands_for_its_program(self):
        import tempfile
        with tempfile.TemporaryDirectory() as folder:
            bundle = os.path.join(folder, "demo.app")
            os.mkdir(bundle)
            self.assertEqual(os.path.join(bundle, "Contents", "MacOS", "demo"), self.mac.executable_in(bundle))
        self.assertEqual(os.path.abspath("x"), self.mac.executable_in("x"))


if __name__ == "__main__":
    unittest.main()

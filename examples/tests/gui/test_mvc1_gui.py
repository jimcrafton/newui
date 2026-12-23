r"""GUI tests for the mvc1 example: its ListView, and the DropDownList with its popup, driven through newui's automation
server (driver: tools/guitest; protocol: automation.md). mvc1 has the server built in where CMake turns it on (Linux).

    python test_mvc1_gui.py --exe ~/build/newui-gcc/mvc1
    python test_mvc1_gui.py --exe ~/build/newui-gcc/mvc1 -k DropDown
    python test_mvc1_gui.py --list

On Linux (Wayland) the app delivers the input to itself, so these run while you keep working, even with the window covered.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "guitest"))

from newui_guitest import AppTestCase, main      # noqa: E402

COLORS = ["Red", "Orange", "Yellow", "Green", "Blue", "Indigo", "Violet"]


class DropDownTests(AppTestCase):
    """The drop-down's list opens in a popup below the control, rows as tall as the control."""

    def drop_down(self):
        return self.app.find("colorDropDown")

    def is_open(self):
        return bool(self.app.describe("colorDropDown")["properties"].get("open"))

    def open_popup(self):
        r = self.drop_down()
        self.app.click((int(r.x + r.w - 8), int(r.center[1])))      # the arrow button at the right end
        self.app.wait_until(self.is_open, "the popup to open", timeout=5)

    def row_point(self, index):
        r = self.drop_down()
        return (int(r.x + r.w / 3), int(r.y + r.h + 4 + r.h * index + r.h / 2))

    def selection(self):
        return self.app.prop("colorSelection", "text")

    def test_clicking_a_row_selects_it_and_closes_the_popup(self):
        self.assertEqual("(nothing selected)", self.selection())
        self.open_popup()
        self.app.click(self.row_point(2))
        self.assertEqual("Selected: Yellow", self.selection())
        self.assertFalse(self.is_open())

    def test_a_click_elsewhere_closes_it_without_choosing(self):
        self.open_popup()
        self.app.click("label2")        # above the control: the popup covers what is below it
        self.app.wait_until(lambda: not self.is_open(), "the popup to close", timeout=5)
        self.assertEqual("(nothing selected)", self.selection())

    def test_the_arrow_button_closes_it_again(self):
        self.open_popup()
        r = self.drop_down()
        self.app.click((int(r.x + r.w - 8), int(r.center[1])))
        self.app.wait_until(lambda: not self.is_open(), "the popup to close", timeout=5)

    def test_the_keyboard_moves_the_highlight_and_enter_chooses(self):
        self.open_popup()
        self.app.key("down")
        self.app.key("down")
        self.app.key("enter")
        self.assertEqual("Selected: Orange", self.selection())
        self.assertFalse(self.is_open())

    def test_escape_closes_it_without_choosing(self):
        self.open_popup()
        self.app.key("down")
        self.app.key("escape")
        self.assertFalse(self.is_open())
        self.assertEqual("(nothing selected)", self.selection())

    def test_it_opens_again_after_choosing(self):
        self.open_popup()
        self.app.click(self.row_point(4))
        self.assertEqual("Selected: Blue", self.selection())
        self.open_popup()
        self.app.click(self.row_point(6))
        self.assertEqual("Selected: Violet", self.selection())


class ListTests(AppTestCase):
    def test_clicking_a_row_selects_it(self):
        r = self.app.find("scrollView1")
        self.app.click((int(r.x + 40), int(r.y + 23 * 3 + 12)))
        self.assertIn("Row 3", self.app.prop("label1", "text"))

    def test_the_wheel_scrolls_the_list(self):
        before = self.app.scroll_info("scrollView1")["vValue"]
        self.app.wheel("scrollView1", -3)
        self.assertGreater(self.app.scroll_info("scrollView1")["vValue"], before)


if __name__ == "__main__":
    main()

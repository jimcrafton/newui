r"""GUI tests for the popuptool1 example: a PopupTool (SVG card) and a CalloutTool (shape), each a transparent popup window
of its own that takes the keyboard. Driver: tools/guitest; protocol: automation.md. The popup's own views are exposed too,
so they can be found by name while it is open.

    python test_popuptool1_gui.py --exe ~/build/newui-gcc/popuptool1
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "guitest"))

from newui_guitest import AppTestCase, AutomationError, main      # noqa: E402


class PopupToolTests(AppTestCase):
    def is_open(self):
        try:
            self.app.find("popupClose")
            return True
        except AutomationError:
            return False

    def open(self, button):
        self.app.click(button)
        self.app.wait_until(self.is_open, "the popup to open", timeout=5)

    def wait_closed(self):
        self.app.wait_until(lambda: not self.is_open(), "the popup to close", timeout=5)

    def test_the_svg_popup_shows_its_controls(self):
        self.open("svgButton")
        self.assertIn("composited over the Underlay", self.app.prop("popupLabel", "text"))
        close = self.app.find("popupClose")
        self.assertGreater(close.w, 0)

    def test_its_close_button_dismisses_it(self):
        self.open("svgButton")
        self.app.click("popupClose")
        self.wait_closed()

    def test_escape_dismisses_it(self):
        self.open("shapeButton")
        self.app.key("escape")
        self.wait_closed()

    def test_a_click_outside_dismisses_it(self):
        self.open("shapeButton")
        # The popup covers the whole (small) main window: a point beyond both, as a click on another app.
        self.app.click((900, 700))
        self.wait_closed()

    def test_each_kind_opens_again_after_closing(self):
        for button in ("svgButton", "shapeButton", "svgButton"):
            self.open(button)
            self.app.key("escape")
            self.wait_closed()



class ToolWindowTests(AppTestCase):
    """The "Tool Window" button shows and hides a ToolFrame: a framed window of its own that belongs to the main one."""

    def state(self):
        return self.app.prop("toolState", "text")

    def toggle(self, shown):
        # Two clicks on the same button within the double-click time are a double click, which a Button doesn't act on.
        time.sleep(0.6)
        self.app.click("toolWindowButton")
        want = "Tool window: shown" if shown else "Tool window: hidden"
        self.app.wait_until(lambda: self.state() == want, want, timeout=5)

    def test_it_starts_hidden_and_shows_beside_the_main_window(self):
        self.assertEqual(self.state(), "Tool window: hidden")
        self.toggle(True)
        main = self.app.find("toolWindowButton")
        count = self.app.find("toolButton")
        self.assertGreater(count.w, 0)
        self.assertGreaterEqual(count.x, main.x + main.w)

    def test_its_controls_take_clicks(self):
        self.toggle(True)
        self.assertEqual(self.app.prop("toolLabel", "text"), "No clicks yet")
        self.app.click("toolButton")
        self.app.wait_until(lambda: self.app.prop("toolLabel", "text") == "Clicked 1", "the click to count", timeout=5)

    def test_it_takes_the_keyboard_when_clicked(self):
        self.toggle(True)
        self.app.click("toolField")
        self.app.type("hello")
        self.app.wait_until(lambda: self.app.text_of("toolField") == "hello", "the text to arrive", timeout=5)
        self.assertEqual(self.app.focused_name(), "toolField")

    def test_hiding_and_showing_again_keeps_its_state(self):
        self.toggle(True)
        self.app.click("toolButton")
        self.app.wait_until(lambda: self.app.prop("toolLabel", "text") == "Clicked 1", "the click to count", timeout=5)
        self.toggle(False)
        self.toggle(True)
        self.assertEqual(self.app.prop("toolLabel", "text"), "Clicked 1")
        self.app.click("toolButton")
        self.app.wait_until(lambda: self.app.prop("toolLabel", "text") == "Clicked 2", "the click to count", timeout=5)

    def test_the_main_window_still_works_with_it_shown(self):
        self.toggle(True)
        self.toggle(False)          # the main window's button, clicked with the tool window up


if __name__ == "__main__":
    main()

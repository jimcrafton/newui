r"""GUI tests for the popuptool1 example: a PopupTool (SVG card) and a CalloutTool (shape), each a transparent popup window
of its own that takes the keyboard. Driver: tools/guitest; protocol: automation.md. The popup's own views are exposed too,
so they can be found by name while it is open.

    python test_popuptool1_gui.py --exe ~/build/newui-gcc/popuptool1
"""
import os
import sys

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


if __name__ == "__main__":
    main()

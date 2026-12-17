r"""GUI tests for the dialogs1 example's custom Dialog, shown modally over the main window: its buttons, Escape and its
close button end it with a result, and while it is up the main window refuses input. Driver: tools/guitest; protocol:
automation.md. The dialog's views are exposed while it is open, so they can be found by name; the main window's
"status" label shows what came back.

MessageBoxTests: the message box (Linux: one newui draws, src/common/messagebox.h, whose views GUI automation exposes
as it comes up). The file pickers are not tested here (Linux: still to come in Phase 2a).

    python test_dialogs1_gui.py --exe ~/build/newui-gcc/dialogs1
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "guitest"))

from newui_guitest import AppTestCase, AutomationError, main      # noqa: E402

# The decorations newui draws (src/linux/wayland/window_wayland.cpp), in logical units: title bar height and caption
# button width. Where the compositor draws them (WSLg) there is no title bar of ours, and the close-button tests skip.
TITLE_BAR = 32
CAPTION_BUTTON = 46


class DialogTests(AppTestCase):
    def is_open(self):
        try:
            self.app.find("dialogRoot")
            return True
        except AutomationError:
            return False

    def status(self):
        return self.app.prop("status", "text")

    def open(self, button="dialogButton"):
        # Two clicks on a button within the double-click time count once: keep them apart.
        time.sleep(0.6)
        self.app.click(button, settle=False)
        self.app.wait_until(self.is_open, "the dialog to open", timeout=5)

    def wait_result(self, result):
        want = "Dialog: " + result
        self.app.wait_until(lambda: not self.is_open() and self.status() == want, want, timeout=5)

    def own_title_bar(self):
        return self.app.find("mainRoot").y > 0

    def close_button_of(self, root):
        """The centre of the close button above a window's client area (root: its root view's screen rectangle)."""
        return (int(root.x + root.w - CAPTION_BUTTON / 2), int(root.y - TITLE_BAR / 2))

    def test_ok_closes_it_with_ok(self):
        self.open()
        self.assertEqual(self.app.prop("dialogLabel", "text"), "Escape or the buttons close this.")
        self.app.click("dialogOk", settle=False)
        self.wait_result("Ok")

    def test_cancel_closes_it_with_cancel(self):
        self.open()
        self.app.click("dialogCancel", settle=False)
        self.wait_result("Cancel")

    def test_escape_closes_it_with_cancel(self):
        self.open()
        self.app.key("escape")
        self.wait_result("Cancel")

    def test_it_opens_beside_the_main_window_with_its_own_size(self):
        self.open()
        main_root = self.app.find("mainRoot")
        dialog = self.app.find("dialogRoot")
        self.assertGreaterEqual(dialog.x, main_root.x + main_root.w)
        self.assertGreater(dialog.w, 300)
        self.app.key("escape")
        self.wait_result("Cancel")

    def test_the_main_window_ignores_clicks_while_it_is_up(self):
        self.open()
        before = self.status()
        time.sleep(0.6)
        self.app.click("dialogButton", settle=False)       # under the dialog's modality: nothing happens
        time.sleep(0.5)
        self.assertTrue(self.is_open())
        self.assertEqual(self.status(), before)
        self.app.click("dialogOk", settle=False)
        self.wait_result("Ok")
        # Enabled again once the dialog is gone.
        self.open()
        self.app.click("dialogCancel", settle=False)
        self.wait_result("Cancel")

    def test_its_close_button_closes_it_with_cancel(self):
        if not self.own_title_bar():
            self.skipTest("the compositor draws the title bars")
        self.open()
        self.app.click(self.close_button_of(self.app.find("dialogRoot")), settle=False)
        self.wait_result("Cancel")

    def test_the_main_windows_close_button_does_nothing_while_it_is_up(self):
        if not self.own_title_bar():
            self.skipTest("the compositor draws the title bars")
        self.open()
        self.app.click(self.close_button_of(self.app.find("mainRoot")), settle=False)
        time.sleep(0.5)
        self.assertTrue(self.app.running)
        self.assertTrue(self.is_open())
        self.app.key("escape")
        self.wait_result("Cancel")
        self.assertTrue(self.app.running)

    def test_the_dialog_at_the_mouse_works_too(self):
        # The compositor places toplevels on Wayland: the position is not used, the dialog is the same.
        self.open("dialogAtMouseButton")
        self.app.click("dialogOk", settle=False)
        self.wait_result("Ok")

    def test_it_opens_again_after_closing(self):
        for _ in range(3):
            self.open()
            self.app.key("escape")
            self.wait_result("Cancel")



class MessageBoxTests(AppTestCase):
    """dialogs1's "Message box" asks "Save the changes?" with Yes, No and Cancel and a question icon."""

    def is_open(self):
        try:
            self.app.find("messageBoxRoot")
            return True
        except AutomationError:
            return False

    def open(self):
        time.sleep(0.6)
        self.app.click("messageBoxButton", settle=False)
        self.app.wait_until(self.is_open, "the message box to open", timeout=5)

    def wait_result(self, result):
        want = "Message box: " + result
        self.app.wait_until(lambda: not self.is_open() and self.app.prop("status", "text") == want, want, timeout=5)

    def test_it_shows_the_text_icon_and_buttons(self):
        self.open()
        self.assertEqual(self.app.prop("messageBoxLine0", "text"), "Save the changes?")
        self.assertGreater(self.app.find("messageBoxIcon").w, 0)
        yes, no, cancel = (self.app.find(n) for n in ("messageBoxYes", "messageBoxNo", "messageBoxCancel"))
        self.assertLess(yes.x, no.x)
        self.assertLess(no.x, cancel.x)
        self.assertEqual(yes.y, cancel.y)
        self.app.key("escape")
        self.wait_result("Cancel")

    def test_each_button_gives_its_result(self):
        for name, result in (("messageBoxYes", "Yes"), ("messageBoxNo", "No"), ("messageBoxCancel", "Cancel")):
            self.open()
            self.app.click(name, settle=False)
            self.wait_result(result)

    def test_enter_chooses_the_first_button(self):
        self.open()
        self.app.key("enter")
        self.wait_result("Yes")

    def test_escape_chooses_cancel(self):
        self.open()
        self.app.key("escape")
        self.wait_result("Cancel")

    def test_the_main_window_ignores_clicks_while_it_is_up(self):
        self.open()
        time.sleep(0.6)
        self.app.click("dialogButton", settle=False)
        time.sleep(0.5)
        self.assertTrue(self.is_open())
        self.assertEqual(self.app.prop("status", "text"), "(nothing yet)")
        self.app.click("messageBoxNo", settle=False)
        self.wait_result("No")


if __name__ == "__main__":
    main()

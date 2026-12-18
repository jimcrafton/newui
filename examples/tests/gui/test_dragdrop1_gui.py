r"""GUI tests for the dragdrop1 example: drags inside the app, from its two sources to its drop target. Injected input
has no serial the compositor would start a drag with, so on Linux these drags run in the app (dragndrop_wayland.cpp)
through the same drop routing as a real one; dragging to and from other programs is a hand test. Driver: tools/guitest;
protocol: automation.md.

    python test_dragdrop1_gui.py --exe ~/build/newui-gcc/dragdrop1
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "guitest"))

from newui_guitest import AppTestCase, main      # noqa: E402


class DragDropTests(AppTestCase):
    def status(self):
        return self.app.prop("status", "text")

    def wait_status(self, want):
        self.app.wait_until(lambda: self.status() == want, repr(want), timeout=5)

    def test_text_drags_onto_the_target(self):
        self.app.drag("dragSource", "dropTarget")
        self.wait_status("Drag ended (Copy).")
        self.assertEqual(self.app.text_of("droppedText"), "Hello from newui drag!")

    def test_the_text_is_what_the_field_holds_when_the_drag_starts(self):
        self.app.click("dragText")
        self.app.key("ctrl+a")
        self.app.type("Second drag")
        self.app.drag("dragSource", "dropTarget")
        self.wait_status("Drag ended (Copy).")
        self.assertEqual(self.app.text_of("droppedText"), "Second drag")

    def test_a_virtual_file_arrives_as_a_real_file(self):
        self.app.drag("dragFileSource", "dropTarget")
        self.wait_status("Virtual file drag ended (Copy).")
        path = self.app.text_of("droppedFiles")
        self.assertEqual(os.path.basename(path), "newui-drag.txt")
        with open(path, encoding="utf-8") as f:
            self.assertEqual(f.read(), "Hello from newui drag!")

    def test_only_the_target_takes_a_drop(self):
        # Back onto its own box, and onto the text field: neither has a drop target.
        self.app.drag("dragSource", "dragFileSource")
        self.wait_status("Drag ended (None).")
        self.app.drag("dragSource", "dragText")
        self.wait_status("Drag ended (None).")
        self.assertEqual(self.app.text_of("droppedText"), "")

    def test_the_app_still_clicks_after_a_drag(self):
        self.app.drag("dragSource", "dropTarget")
        self.wait_status("Drag ended (Copy).")
        self.app.click("droppedText")
        self.app.type("!")
        self.app.wait_until(lambda: self.app.text_of("droppedText").endswith("!"), "typing after the drag",
                            timeout=5)


if __name__ == "__main__":
    main()

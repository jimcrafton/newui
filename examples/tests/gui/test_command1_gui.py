r"""GUI tests for the command1 example's menus: the MenuBar's menus and each note's context menu (ContextMenu), with a
separator, a check item (Lock) and a submenu (Insert). Driver: tools/guitest; protocol: automation.md. While a menu is
open the app is in the menu's modal loop: popupMenu lists the innermost open level.

A note's text isn't a reflected property, so the tests read it through the menu: Copy is enabled when the note has
text, Paste when something was copied.

    python test_command1_gui.py --exe ~/build/newui-gcc/command1
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "guitest"))

from newui_guitest import AppTestCase, main      # noqa: E402


class MenuTests(AppTestCase):
    def open_context_menu(self, note):
        box = self.app.find(note)
        self.app.click_at((int(box.x + 30), int(box.y + 20)), button="right", settle=False)
        return self.app.wait_until(self.app._popup_entries, "%s's context menu to open" % note, timeout=5, interval=0.05)

    def entry(self, entries, text):
        found = [e for e in entries if not e.separator and e.text == text]
        self.assertTrue(found, "no %r among %r" % (text, [e.text for e in entries]))
        return found[0]

    def choose(self, entries, text):
        self.app.click_at(self.entry(entries, text).box.center, False, False)

    def wait_closed(self):
        self.app.wait_until(lambda: self.app._popup_entries() is None, "the menu to close", timeout=5, interval=0.05)
        self.app.wait_idle()

    def enabled(self, note, text):
        """Whether the item is enabled in the note's context menu, which is closed again."""
        state = self.entry(self.open_context_menu(note), text).enabled
        self.app.close_menu()
        return state

    def test_the_edit_menu_lists_copy_and_paste(self):
        entries = self.app.open_menu("menuBar", "Edit")
        self.assertEqual([e.text for e in entries], ["Copy", "Paste"])
        self.app.close_menu()
        self.assertIsNone(self.app._popup_entries())

    def test_the_context_menu_shows_the_notes_commands(self):
        entries = self.open_context_menu("note1")
        self.assertEqual([e.text for e in entries], ["Copy", "Paste", "", "Lock", "Insert"])
        self.assertTrue(entries[2].separator)
        self.assertTrue(self.entry(entries, "Copy").enabled)          # note 1 has text
        self.assertFalse(self.entry(entries, "Paste").enabled)        # nothing copied yet
        self.assertFalse(self.entry(entries, "Lock").checked)
        self.assertTrue(self.entry(entries, "Insert").has_submenu)
        self.app.close_menu()

    def test_copy_then_paste(self):
        self.assertFalse(self.enabled("note2", "Copy"))
        self.choose(self.open_context_menu("note1"), "Copy")
        self.wait_closed()
        entries = self.open_context_menu("note2")
        self.assertTrue(self.entry(entries, "Paste").enabled)
        self.choose(entries, "Paste")
        self.wait_closed()
        self.assertTrue(self.enabled("note2", "Copy"))

    def test_a_submenu_item(self):
        self.assertFalse(self.enabled("note2", "Copy"))
        self.choose(self.open_context_menu("note2"), "Insert")
        submenu = self.app.wait_until(lambda: self.app._offered("Goodbye"), "the Insert submenu", timeout=5, interval=0.05)
        self.assertEqual([e.text for e in submenu], ["Hello", "Goodbye"])
        self.choose(submenu, "Goodbye")
        self.wait_closed()
        self.assertTrue(self.enabled("note2", "Copy"))

    def checked(self, note, text):
        state = self.entry(self.open_context_menu(note), text).checked
        self.app.close_menu()
        return state

    def test_lock_is_a_check_item(self):
        self.choose(self.open_context_menu("note1"), "Lock")
        self.wait_closed()
        self.assertTrue(self.checked("note1", "Lock"))
        self.assertFalse(self.checked("note2", "Lock"))
        self.choose(self.open_context_menu("note1"), "Lock")
        self.wait_closed()
        self.assertFalse(self.checked("note1", "Lock"))

    def test_the_lock_checkbox_and_the_lock_item_agree(self):
        self.app.click("lock2")
        self.assertTrue(self.checked("note2", "Lock"))

    def test_escape_closes_one_level_at_a_time(self):
        self.choose(self.open_context_menu("note1"), "Insert")
        self.app.wait_until(lambda: self.app._offered("Hello"), "the Insert submenu", timeout=5, interval=0.05)
        self.app.key("escape")
        self.app.wait_until(lambda: self.app._offered("Copy"), "the context menu again", timeout=5, interval=0.05)
        self.app.key("escape")
        self.wait_closed()

    def test_the_keyboard_chooses(self):
        self.open_context_menu("note1")
        self.app.key("down")            # Copy
        self.app.key("enter")
        self.wait_closed()
        self.assertTrue(self.enabled("note2", "Paste"))

    def test_mnemonics_reach_into_submenus(self):
        self.open_context_menu("note2")
        self.app.type("i")              # &Insert: opens it
        self.app.wait_until(lambda: self.app._offered("Goodbye"), "the Insert submenu", timeout=5, interval=0.05)
        self.app.type("g")              # Goodbye: the only item starting with g
        self.wait_closed()
        self.assertTrue(self.enabled("note2", "Copy"))

    def test_a_click_elsewhere_closes_it_and_does_nothing_else(self):
        self.open_context_menu("note1")
        self.app.click("lock2", settle=False)       # closes the menu, and doesn't check the box
        self.wait_closed()
        self.assertFalse(self.checked("note2", "Lock"))
        self.open_context_menu("note1")
        self.app.click_at((900, 700), False, False)       # beyond the window: another app
        self.wait_closed()

    def test_the_hotkeys_copy_and_paste(self):
        self.app.click("note1")
        self.app.key("ctrl+c")
        self.app.click("note2")
        self.assertFalse(self.enabled("note2", "Copy"))
        self.app.key("ctrl+v")
        self.assertTrue(self.enabled("note2", "Copy"))

    def test_hotkeys_do_not_fire_in_a_menu(self):
        self.app.click("note1")
        self.open_context_menu("note2")
        self.app.key("ctrl+c")
        self.app.close_menu()
        self.assertFalse(self.enabled("note2", "Paste"))

    def test_file_exit_quits_cleanly(self):
        try:
            self.app.choose_menu("menuBar", "File", "Exit")
        except Exception:
            pass                        # the app is gone before the driver's idle wait: expected
        process = self.app._process
        process.wait(5)
        self.assertEqual(process.returncode, 0)


if __name__ == "__main__":
    main()

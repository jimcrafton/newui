"""Unit tests for docgen: comment cleanup and Markdown (pure string logic), then the model and pages
built from a small header parsed for real with libclang.

Run from tools/docgen, with reflectgen's venv (docgen uses the same `clang` package - see README.md):

    ..\\reflectgen\\.venv\\Scripts\\python -m unittest discover -s unittests -p "test_*.py" -v
"""

import os
import shutil
import sys
import tempfile
import textwrap
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
DOCGEN = os.path.dirname(HERE)
sys.path.insert(0, DOCGEN)
sys.path.insert(0, os.path.dirname(DOCGEN))  # tools/, for reflectgen_lib

from docgen_lib.comments import comment_lines, render_inline, summary_lines, to_markdown  # noqa: E402
from docgen_lib.model import format_tokens  # noqa: E402


# ---------------------------------------------------------------------------
# Pure string logic - no clang involved.
# ---------------------------------------------------------------------------

class CommentLinesTest(unittest.TestCase):
    def test_strips_slashes_and_the_one_space_after_them(self):
        raw = "// First line\n        // second line"
        self.assertEqual(comment_lines(raw), ["First line", "second line"])

    def test_keeps_indentation_beyond_the_first_space(self):
        raw = "// Example:\n//\n//     a = b;\n//     c = d;"
        self.assertEqual(comment_lines(raw), ["Example:", "", "    a = b;", "    c = d;"])

    def test_drops_marker_only_lines_without_leaving_a_gap(self):
        raw = "// Text.\n// @reflect ignore=true\n// More."
        self.assertEqual(comment_lines(raw), ["Text.", "More."])

    def test_cuts_a_marker_that_follows_text(self):
        self.assertEqual(comment_lines("// Text. @reflect category=basic"), ["Text."])

    def test_a_comment_of_markers_only_is_empty(self):
        self.assertEqual(comment_lines("// @reflect category=basic\n//@scriptable"), [])

    def test_drops_rule_lines(self):
        self.assertEqual(comment_lines("// Text.\n// ----------------"), ["Text."])

    def test_block_and_doxygen_comments(self):
        self.assertEqual(comment_lines("/** Block\n * comment. */"), ["Block", "comment."])
        self.assertEqual(comment_lines("/// Doc line"), ["Doc line"])

    def test_none_and_empty(self):
        self.assertEqual(comment_lines(None), [])
        self.assertEqual(comment_lines(""), [])


class ToMarkdownTest(unittest.TestCase):
    def test_wrapped_lines_become_one_paragraph_and_empty_lines_split_paragraphs(self):
        md = to_markdown(["One line", "wrapped.", "", "Second."])
        self.assertEqual(md, "One line wrapped.\n\nSecond.")

    def test_a_list_with_a_wrapped_item(self):
        md = to_markdown(["Steps:", "- first", "  continued", "- second"])
        self.assertEqual(md, "Steps:\n\n- first continued\n- second")

    def test_an_indented_paragraph_is_code(self):
        md = to_markdown(["Like this:", "", "    a = b;", "    c = d;"])
        self.assertEqual(md, "Like this:\n\n```\na = b;\nc = d;\n```")

    def test_markdown_specials_in_prose_are_escaped(self):
        self.assertEqual(render_inline("a < b > c * d | e"), "a &lt; b &gt; c \\* d \\| e")

    def test_code_like_names_become_code(self):
        self.assertEqual(render_inline("see View::paint() and setBounds() and my_value"),
                         "see `View::paint()` and `setBounds()` and `my_value`")

    def test_template_names_keep_their_angle_brackets_as_code(self):
        self.assertEqual(render_inline("a std::vector<int> here"), "a `std::vector<int>` here")

    def test_urls_are_kept(self):
        self.assertEqual(render_inline("see https://example.com/a_b."), "see <https://example.com/a_b>.")

    def test_only_the_first_mention_of_a_target_is_a_link(self):
        link = {"Grid": "Grid.md", "Grid::rows()": "Grid.md#rows"}.get
        self.assertEqual(render_inline("Grid uses Grid::rows() and Grid again, Grid::rows() too", link),
                         "[`Grid`](Grid.md) uses [`Grid::rows()`](Grid.md#rows) and Grid again, `Grid::rows()` too")

    def test_existing_code_spans_are_kept_and_linked(self):
        self.assertEqual(render_inline("a `Grid` b", {"Grid": "Grid.md"}.get), "a [`Grid`](Grid.md) b")

    def test_an_unmatched_backtick_does_not_swallow_the_rest(self):
        self.assertEqual(render_inline("it`s fine"), "it's fine")


class SummaryTest(unittest.TestCase):
    def test_first_sentence(self):
        self.assertEqual(summary_lines(["First one. Second one."]), "First one.")

    def test_stops_at_a_dash_aside_after_a_long_enough_head(self):
        self.assertEqual(summary_lines(["Row-and-column (\"table\") layout - WPF style. More."]),
                         "Row-and-column (\"table\") layout")

    def test_keeps_a_short_head_and_its_aside(self):
        self.assertEqual(summary_lines(["A list - of things."]), "A list - of things.")

    def test_skips_a_leading_code_block(self):
        self.assertEqual(summary_lines(["    code();", "", "Then text."]), "Then text.")


class FormatTokensTest(unittest.TestCase):
    def test_reference_and_pointer_attach_to_the_type(self):
        self.assertEqual(format_tokens(["void", "f", "(", "const", "std", "::", "string", "&", "name", ",",
                                        "View", "*", "v", ")", "const"]),
                         "void f(const std::string& name, View* v) const")

    def test_template_arguments(self):
        self.assertEqual(format_tokens(["std", "::", "vector", "<", "int", ">", "values", "(", ")"]),
                         "std::vector<int> values()")

    def test_default_arguments(self):
        self.assertEqual(format_tokens(["void", "f", "(", "float", "w", "=", "1.0f", ")"]), "void f(float w = 1.0f)")


# ---------------------------------------------------------------------------
# The model and the pages, from a real (tiny) header parsed by libclang.
# ---------------------------------------------------------------------------

HEADER = textwrap.dedent("""\
    #pragma once
    #include <string>
    #include <vector>

    namespace newui {

    // How a shape is filled.
    // @reflect flags
    enum class Fill {
        None = 0,   // nothing drawn
        Solid = 1,
        // Every other row.
        Striped = 2,
    };

    // A thing on screen.
    // ---------------------------------------------
    // @reflect category=basic
    class Shape {
    public:
        Shape() = default;
        virtual ~Shape() = default;

        // The shape's name, shown in the designer.
        const std::string& name() const { return name_; }
        void setName(const std::string& name) { name_ = name; }

        // Stretches the shape. See Box::grow().
        void scale(float factor = 1.0f);
        // Stretches it unevenly.
        void scale(float x, float y);

        float opacity = 1.0f;  // 0 is invisible

    protected:
        // Draws it; override in a subclass.
        virtual void paint();

    private:
        void hidden();
        std::string name_;
    };

    // A rectangle - the simplest Shape.
    // @reflect category=basic
    class Box : public Shape {
    public:
        // Makes it bigger.
        void grow();
    };

    // @docgen hide
    class Internal {
    public:
        void x();
    };

    namespace detail {
        class Helper {};
    }

    // Draws every shape in order.
    void drawAll(const std::vector<Shape*>& shapes);

    }
    """)


class ModelAndPagesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from reflectgen_lib.parser import configure_libclang
        from reflectgen_lib.driver import translation_unit
        from docgen_lib.model import build_model
        from docgen_lib.render import render_site

        configure_libclang()
        cls.tmp = tempfile.mkdtemp(prefix="docgen_test_")
        inc = os.path.join(cls.tmp, "include")
        os.makedirs(os.path.join(inc, "newui"))
        header = os.path.join(inc, "newui", "shapes.h")
        with open(header, "w", encoding="utf-8") as f:
            f.write(HEADER)
        args = ["-I" + inc] + [a for a in os.environ.get("DOCGEN_TEST_CLANG_ARGS", "").split() if a]
        with translation_unit([header], args, tool="docgen_test", prelude_includes=()) as unit:
            cls.model = build_model(unit)
        cls.pages = render_site(cls.model)
        cls.classes = {c["name"]: c for c in cls.model["classes"]}

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_classes_found_and_hidden_ones_left_out(self):
        self.assertEqual(set(self.classes), {"newui::Shape", "newui::Box"})

    def test_class_comment_found_above_a_rule_and_a_marker(self):
        self.assertEqual(self.classes["newui::Shape"]["comment"], ["A thing on screen."])

    def test_header_spelling(self):
        self.assertEqual(self.classes["newui::Shape"]["header"], "newui/shapes.h")

    def test_reflected_view_merged(self):
        shape = self.classes["newui::Shape"]
        self.assertTrue(shape["reflected"])
        self.assertEqual(shape["categories"], ["basic"])
        props = {p["name"]: p for p in shape["properties"]}
        self.assertEqual(props["name"]["type"], "std::string")
        self.assertFalse(props["name"]["readOnly"])
        self.assertEqual(props["name"]["comment"], ["The shape's name, shown in the designer."])
        self.assertEqual(props["opacity"]["default"], "1.0f")

    def test_overloads_grouped_with_their_own_comments(self):
        scale = next(m for m in self.classes["newui::Shape"]["methods"] if m["name"] == "scale")
        self.assertEqual([o["signature"] for o in scale["overloads"]],
                         ["void scale(float factor = 1.0f)", "void scale(float x, float y)"])
        self.assertEqual(scale["comment"], ["Stretches the shape. See Box::grow()."])
        self.assertEqual(scale["overloads"][1]["comment"], ["Stretches it unevenly."])

    def test_private_members_left_out_and_protected_kept(self):
        methods = {m["name"]: m["access"] for m in self.classes["newui::Shape"]["methods"]}
        self.assertNotIn("hidden", methods)
        self.assertEqual(methods["paint"], "protected")

    def test_trailing_comments_on_fields_and_enum_values(self):
        opacity = next(f for f in self.classes["newui::Shape"]["fields"] if f["name"] == "opacity")
        self.assertEqual(opacity["comment"], ["0 is invisible"])
        fill = next(e for e in self.model["enums"] if e["name"] == "newui::Fill")
        values = {v["name"]: v["comment"] for v in fill["values"]}
        self.assertEqual(values["None"], ["nothing drawn"])
        self.assertEqual(values["Striped"], ["Every other row."])
        self.assertTrue(fill["flags"])

    def test_hierarchy(self):
        self.assertEqual(self.classes["newui::Shape"]["derived"], ["newui::Box"])
        self.assertEqual(self.classes["newui::Box"]["bases"][0]["name"], "newui::Shape")

    def test_free_functions(self):
        self.assertEqual([f["name"] for f in self.model["functions"]], ["drawAll"])

    def test_pages(self):
        self.assertEqual(set(self.pages), {"README.md", "Shape.md", "Box.md", "enums.md", "functions.md"})
        shape = self.pages["Shape.md"]
        self.assertIn("**Inherited by:** [Box](Box.md)", shape)
        self.assertIn("See [`Box::grow()`](Box.md#grow).", shape)
        self.assertIn("## Protected (for subclasses)", shape)
        self.assertIn("| [`name`](#name) | `std::string` |  | The shape's name, shown in the designer. |", shape)
        box = self.pages["Box.md"]
        self.assertIn("Inherited from [Shape](Shape.md): `name`, `opacity`", box)
        self.assertIn("| [Box](Box.md) | A rectangle - the simplest [`Shape`](Shape.md). |", self.pages["README.md"])


if __name__ == "__main__":
    unittest.main()

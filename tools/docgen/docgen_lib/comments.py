"""Turning the comment text libclang attaches to a declaration (cursor.raw_comment) into Markdown.

newui's headers use plain "//" comments, written as hard-wrapped prose: paragraphs separated by an
empty "//" line, "- " lists, the odd indented example, and tool markers ("@reflect ...",
"@scriptable ...") on lines of their own. Nothing here needs a doxygen-style comment.

Two steps, kept apart so each can be tested on its own:
  comment_lines(raw)        -> the comment's text lines: markers stripped, markers removed, dedented
  to_markdown(lines, link)  -> Markdown, with code-like names put in backticks and, through `link`,
                               turned into links to the page that documents them
"""

import re
import textwrap

# Tool markers that live in comments but are not documentation. A line holding only a marker is dropped;
# a marker that follows prose on the same line is cut off there.
MARKER_RE = re.compile(r"@(?:reflect|scriptable|docgen)\b.*$")

_LINE_PREFIX_RE = re.compile(r"^\s*(?:///?<?|//!<?|/\*\*?|\*/|\*(?!/))?")


def comment_lines(raw):
    """The text lines of a raw comment, without comment markers or tool markers, dedented, with no
    leading or trailing empty lines. [] for None, an empty comment, or a comment of markers only."""
    if not raw:
        return []
    lines = []
    for line in raw.replace("\r\n", "\n").split("\n"):
        stripped = line.strip()
        if stripped.endswith("*/"):
            stripped = stripped[:-2].rstrip()
        text = _LINE_PREFIX_RE.sub("", stripped, count=1)
        # One space after "//" belongs to the comment syntax, the rest is the text's own indentation.
        if text.startswith(" "):
            text = text[1:]
        text = MARKER_RE.sub("", text).rstrip()
        if re.fullmatch(r"[-=*#~_]{4,}", text.strip()):
            text = ""  # a "// -----" rule between sections, not text
        if not text and MARKER_RE.search(stripped):
            continue  # a marker-only line: no blank line left behind either
        lines.append(text)
    while lines and not lines[0].strip():
        lines.pop(0)
    while lines and not lines[-1].strip():
        lines.pop()
    return textwrap.dedent("\n".join(lines)).split("\n") if lines else []


_LIST_ITEM_RE = re.compile(r"^(\s*)([-*]|\d+[.)])\s+(.*)$")


def _blocks(lines):
    """Groups comment lines into ("para", [lines]), ("list", [items]) and ("code", [lines]) blocks.

    A run of lines between empty lines that is indented by two or more spaces throughout is code (an
    example or a diagram). Otherwise lines are read one at a time: a "- ", "* " or "1. " line starts a
    list item, an indented line after one continues it, and any other line is prose."""
    groups, current = [], []
    for line in lines + [""]:
        if line.strip():
            current.append(line)
        elif current:
            groups.append(current)
            current = []

    result = []
    for group in groups:
        if min(len(l) - len(l.lstrip(" ")) for l in group) >= 2:
            result.append(("code", textwrap.dedent("\n".join(group)).split("\n")))
            continue
        kind, content = None, []
        for line in group:
            m = _LIST_ITEM_RE.match(line)
            indent = len(line) - len(line.lstrip(" "))
            if m and len(m.group(1)) <= 1:
                if kind != "list":
                    if content:
                        result.append((kind, content))
                    kind, content = "list", []
                content.append(m.group(3).strip())
            elif kind == "list" and indent >= 1:
                content[-1] += " " + line.strip()
            else:
                if kind != "para":
                    if content:
                        result.append((kind, content))
                    kind, content = "para", []
                content.append(line.strip())
        if content:
            result.append((kind, content))
    return result


# A name worth showing as code: Qualified::names, calls(), or identifiers with an underscore.
_CODE_TOKEN_RE = re.compile(
    r"(?<![\w`.#@-])"
    r"(~?(?:[A-Za-z_]\w*::)*~?[A-Za-z_]\w*(?:<[^<>\s()]*(?:<[^<>\s()]*>)?[^<>\s()]*>)?(?:\(\))?)"
    r"(?![\w`])"
)
_URL_RE = re.compile(r"https?://\S+[^\s.,;:)]")


def _looks_like_code(token):
    if "::" in token or token.endswith("()") or "<" in token:
        return True
    return "_" in token.strip("_") and not token.isupper()


def _escape(text):
    return (text.replace("\\", "\\\\").replace("<", "&lt;").replace(">", "&gt;")
            .replace("*", "\\*").replace("|", "\\|"))


def render_inline(text, link=None):
    """Prose -> Markdown: existing `code spans` and URLs kept, code-like names wrapped in backticks,
    everything else escaped. When link(token) returns a target for a name, its first mention in the text
    becomes a link; later mentions stay plain, so a paragraph is not a wall of links."""
    if text.count("`") % 2 == 1:
        text = text.replace("`", "'")  # an unmatched backtick would swallow the rest of the text
    seen = set()

    def code(token):
        target = link(token) if link else None
        if target and target not in seen:
            seen.add(target)
            return f"[`{token}`]({target})"
        return f"`{token}`"

    out = []
    for i, part in enumerate(text.split("`")):
        if i % 2 == 1:
            out.append(code(part))  # a `code span` the author wrote
            continue
        pos = 0
        for m in list(_URL_RE.finditer(part)) + [None]:
            piece = part[pos:m.start()] if m else part[pos:]
            last = 0
            for t in _CODE_TOKEN_RE.finditer(piece):
                token = t.group(1)
                if not _looks_like_code(token):
                    # A plain word: only worth touching if it names something documented, the first time.
                    target = link(token) if link else None
                    if not target or target in seen:
                        continue
                out.append(_escape(piece[last:t.start()]))
                out.append(code(token))
                last = t.end()
            out.append(_escape(piece[last:]))
            if m:
                out.append(f"<{m.group(0)}>")
                pos = m.end()
    return "".join(out)


def to_markdown(lines, link=None):
    """Comment lines (from comment_lines()) -> Markdown text, "" for none."""
    parts = []
    for kind, content in _blocks(lines):
        if kind == "code":
            parts.append("```\n" + "\n".join(content) + "\n```")
        elif kind == "list":
            parts.append("\n".join("- " + render_inline(item, link) for item in content))
        else:
            parts.append(render_inline(" ".join(content), link))
    return "\n\n".join(parts)


_SENTENCE_END_RE = re.compile(r"(?<=[.!?])\s+(?=[A-Z(`\"])")


def summary_lines(lines):
    """The first sentence of the first paragraph, as one line of comment text (not yet Markdown)."""
    for kind, content in _blocks(lines):
        if kind == "code":
            continue
        text = " ".join(content) if kind == "para" else content[0]
        sentence = _SENTENCE_END_RE.split(text, maxsplit=1)[0]
        head, sep, _ = sentence.partition(" - ")
        if sep and len(head) >= 25 and head.count("(") == head.count(")"):
            sentence = head
        return sentence.rstrip(":;,")
    return ""

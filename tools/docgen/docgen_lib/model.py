"""Building docgen's documentation model from one parsed translation unit.

Two views of the same headers are merged here:
  - the C++ API: every public (and protected) class, struct, class template, enum, method, field and
    free function declared in the input headers, with the comment above each one;
  - the reflected view: what reflectgen_lib.find_declarations() reports - the properties, collections,
    events (delegates), categories and tags reflection exposes, which is what .newui files can use.

The model is plain dicts and lists, so it can be written out as JSON unchanged (docgen --json) and the
Markdown renderer works only from it. Classes and enums are keyed by their qualified name
("newui::GridLayout", "newui::SyncReturn::ReturnCode").
"""

import contextlib
import io
import linecache
import os
import re
import sys

from clang.cindex import AccessSpecifier, CursorKind

from reflectgen_lib.driver import include_spelling
from reflectgen_lib.parser import find_declarations, marker_annotations, qualified_name

from docgen_lib.comments import comment_lines

MODEL_VERSION = 1

_CLASS_KINDS = (CursorKind.CLASS_DECL, CursorKind.STRUCT_DECL, CursorKind.CLASS_TEMPLATE)
_METHOD_KINDS = (CursorKind.CXX_METHOD, CursorKind.FUNCTION_TEMPLATE, CursorKind.CONVERSION_FUNCTION)
_ACCESS = {AccessSpecifier.PUBLIC: "public", AccessSpecifier.PROTECTED: "protected", AccessSpecifier.PRIVATE: "private"}

# Namespaces whose contents are implementation detail, not API.
DEFAULT_SKIP_NAMESPACES = ("detail", "impl", "internal")


def docgen_annotations(cursor):
    """"@docgen hide" in a declaration's comment leaves it out of the documentation."""
    return marker_annotations(cursor, "@docgen")


def _is_hidden(cursor):
    return docgen_annotations(cursor).get("hide", "").lower() == "true"


# --- comments -------------------------------------------------------------------------------------------

def _trailing_comment(cursor):
    """The "// ..." after a declaration on its own line (enum values, fields), when nothing sits above it.
    libclang only attaches comments that come before a declaration, or doxygen "///<" ones."""
    end = cursor.extent.end
    if end.file is None:
        return None
    line = linecache.getline(end.file.name, end.line)
    rest = line[end.column - 1:] if end.column - 1 <= len(line) else ""
    m = re.match(r"\s*[,;]?\s*//(.*)$", rest)
    return "//" + m.group(1) if m else None


def _comment_block_above(cursor):
    """The "//" comment block above a declaration when libclang attached only a marker line to it - the
    common shape is a description, a "// ----" rule or an empty line, then "// @reflect ..." right above
    the class. Walks up past empty lines, marker-only lines and rules, then takes the block of "//" lines
    there. Stops at anything else (code), so it never borrows another declaration's comment."""
    start = cursor.extent.start
    if start.file is None:
        return None
    n = start.line - 1
    while n > 0:
        text = linecache.getline(start.file.name, n).strip()
        if not text or (text.startswith("//") and comment_lines(text) == []):
            n -= 1
            continue
        break
    block = []
    while n > 0:
        text = linecache.getline(start.file.name, n).strip()
        if not text.startswith("//"):
            break
        block.append(text)
        n -= 1
    return "\n".join(reversed(block)) if block else None


def _comment(cursor, trailing=False):
    lines = comment_lines(cursor.raw_comment)
    if not lines and cursor.raw_comment:
        lines = comment_lines(_comment_block_above(cursor))
    if not lines and trailing:
        lines = comment_lines(_trailing_comment(cursor))
    return lines


# --- signatures ----------------------------------------------------------------------------------------

_NO_SPACE_BEFORE = {",", ")", "]", ";", "::", "&", "&&", "*", "...", ">", ">>", "("}
_NO_SPACE_AFTER = {"(", "[", "::", "<", "~", "!"}


def format_tokens(tokens):
    """Source tokens back into readable C++: "const std :: string & name" -> "const std::string& name"."""
    out = ""
    prev = None
    for tok in tokens:
        if prev is None:
            out = tok
        else:
            space = True
            if tok in _NO_SPACE_BEFORE or prev in _NO_SPACE_AFTER:
                space = False
            if tok == "<" and re.match(r"[A-Za-z_]\w*$", prev or "") and prev not in ("operator",):
                space = False  # a template argument list, not less-than
            if tok == "(" and prev in ("if", "while", "for", "return", "sizeof", "noexcept", "alignof", "decltype"):
                space = tok != "(" or prev in ("if", "while", "for", "return")
            if prev in (",", ";"):
                space = True
            if tok == "*" and prev == "(":
                space = False
            if tok in ("&", "&&", "*") and prev in (",", "("):
                space = prev == ","
            out += (" " if space else "") + tok
        prev = tok
    return out


def declaration_tokens(cursor):
    """The tokens of a declaration, up to its body, its ';', or a constructor's initializer list."""
    tokens = []
    depth = 0
    seen_params = False
    for tok in cursor.get_tokens():
        s = tok.spelling
        if depth == 0 and s in ("{", ";"):
            break
        if depth == 0 and s == ":" and seen_params and cursor.kind == CursorKind.CONSTRUCTOR:
            break
        if s in ("(", "["):
            depth += 1
        elif s in (")", "]"):
            depth = max(0, depth - 1)
            if s == ")" and depth == 0:
                seen_params = True
        tokens.append(s)
    return tokens


def signature(cursor):
    sig = format_tokens(declaration_tokens(cursor))
    # Inline definitions written "= default"/"= delete"/"= 0" keep them; stray attribute macros stay too,
    # since they are what the header says.
    return re.sub(r"\s+", " ", sig).strip()


# --- the walk -------------------------------------------------------------------------------------------

def _access(cursor):
    return _ACCESS.get(cursor.access_specifier, "public")


def _bare(qname):
    return qname.rsplit("::", 1)[-1]


def _namespace(qname):
    return qname.rsplit("::", 1)[0] if "::" in qname else ""


class _Builder:
    def __init__(self, valid_paths, include_dirs, skip_namespaces):
        self.paths = {os.path.normcase(os.path.abspath(p)): p for p in valid_paths}
        self.include_dirs = include_dirs
        self.skip_namespaces = set(skip_namespaces)
        self.classes = {}
        self.enums = {}
        self.functions = []

    def _path(self, cursor):
        f = cursor.location.file
        if f is None:
            return None
        return self.paths.get(os.path.normcase(os.path.abspath(f.name)))

    def _header(self, path):
        return include_spelling(path, self.include_dirs).strip("<>") if path else ""

    def walk(self, cursor):
        for child in cursor.get_children():
            if child.kind == CursorKind.NAMESPACE:
                if child.spelling and child.spelling not in self.skip_namespaces and not child.spelling.startswith("_"):
                    self.walk(child)
                continue
            path = self._path(child)
            if path is None or _is_hidden(child):
                continue
            if child.kind in _CLASS_KINDS and child.is_definition():
                if child.kind != CursorKind.CLASS_TEMPLATE and child.get_num_template_arguments() != -1:
                    continue  # an explicit or partial specialization
                self.add_class(child, path)
            elif child.kind == CursorKind.ENUM_DECL and child.is_definition() and child.spelling:
                self.add_enum(child, path)
            elif child.kind in (CursorKind.FUNCTION_DECL, CursorKind.FUNCTION_TEMPLATE):
                if child.spelling.startswith("operator"):
                    continue
                self.functions.append({
                    "name": child.spelling,
                    "qualifiedName": qualified_name(child.semantic_parent) + "::" + child.spelling
                    if child.semantic_parent and child.semantic_parent.kind == CursorKind.NAMESPACE else child.spelling,
                    "header": self._header(path),
                    "signature": signature(child),
                    "comment": _comment(child),
                })

    def add_enum(self, cursor, path):
        qname = qualified_name(cursor)
        if qname in self.enums:
            return
        values = []
        for c in cursor.get_children():
            if c.kind == CursorKind.ENUM_CONSTANT_DECL:
                values.append({"name": c.spelling, "value": c.enum_value, "comment": _comment(c, trailing=True)})
        self.enums[qname] = {
            "name": qname,
            "bareName": _bare(qname),
            "header": self._header(path),
            "scoped": cursor.is_scoped_enum(),
            "comment": _comment(cursor),
            "values": values,
            "reflected": False,
            "flags": False,
        }

    def add_class(self, cursor, path):
        qname = qualified_name(cursor)
        if qname in self.classes:
            return
        if cursor.kind == CursorKind.CLASS_TEMPLATE:
            qname = qualified_name(cursor.semantic_parent) + "::" + cursor.spelling if cursor.semantic_parent \
                and cursor.semantic_parent.kind != CursorKind.TRANSLATION_UNIT else cursor.spelling
        kind = {CursorKind.STRUCT_DECL: "struct", CursorKind.CLASS_DECL: "class"}.get(cursor.kind, "class template")
        if cursor.kind == CursorKind.CLASS_TEMPLATE:
            kind = "struct template" if any(t.spelling == "struct" for t in list(cursor.get_tokens())[:40]) else "class template"
        info = {
            "name": qname,
            "bareName": _bare(qname),
            "namespace": _namespace(qname),
            "kind": kind,
            "templateParameters": [],
            "header": self._header(path),
            "comment": _comment(cursor),
            "bases": [],
            "derived": [],
            "nested": [],
            "constructors": [],
            "methods": [],
            "fields": [],
            "types": [],
            # Filled in from reflectgen's view by merge_reflection():
            "reflected": False,
            "categories": [],
            "tags": [],
            "properties": [],
            "collections": [],
            "events": [],
        }
        self.classes[qname] = info
        methods = {}
        default_access = "public" if cursor.kind == CursorKind.STRUCT_DECL else "private"
        for c in cursor.get_children():
            if c.kind in (CursorKind.TEMPLATE_TYPE_PARAMETER, CursorKind.TEMPLATE_NON_TYPE_PARAMETER,
                          CursorKind.TEMPLATE_TEMPLATE_PARAMETER):
                info["templateParameters"].append(c.spelling)
                continue
            if c.kind == CursorKind.CXX_BASE_SPECIFIER:
                base = c.referenced
                base_name = qualified_name(base) if base is not None else c.type.spelling
                info["bases"].append({"name": base_name, "spelling": c.type.spelling, "access": _access(c)})
                continue
            access = _access(c) if c.access_specifier != AccessSpecifier.INVALID else default_access
            if access == "private" or _is_hidden(c):
                continue
            if c.kind in _CLASS_KINDS and c.is_definition() and c.spelling:
                info["nested"].append(qualified_name(c) if c.kind != CursorKind.CLASS_TEMPLATE else qname + "::" + c.spelling)
                self.add_class(c, path)
            elif c.kind == CursorKind.ENUM_DECL and c.is_definition() and c.spelling:
                info["nested"].append(qualified_name(c))
                self.add_enum(c, path)
            elif c.kind in (CursorKind.TYPE_ALIAS_DECL, CursorKind.TYPEDEF_DECL, CursorKind.TYPE_ALIAS_TEMPLATE_DECL):
                info["types"].append({"name": c.spelling, "access": access, "signature": signature(c),
                                      "comment": _comment(c, trailing=True)})
            elif c.kind == CursorKind.CONSTRUCTOR:
                info["constructors"].append({"access": access, "signature": signature(c), "comment": _comment(c)})
            elif c.kind in _METHOD_KINDS:
                entry = methods.get((c.spelling, access))
                if entry is None:
                    entry = {"name": c.spelling, "access": access, "static": False, "virtual": False,
                             "overloads": [], "comment": []}
                    methods[(c.spelling, access)] = entry
                    info["methods"].append(entry)
                comment = _comment(c)
                entry["overloads"].append({"signature": signature(c), "comment": comment})
                entry["static"] = entry["static"] or c.is_static_method()
                entry["virtual"] = entry["virtual"] or c.is_virtual_method()
                if comment and not entry["comment"]:
                    entry["comment"] = comment
            elif c.kind in (CursorKind.FIELD_DECL, CursorKind.VAR_DECL):
                info["fields"].append({"name": c.spelling, "access": access, "type": c.type.spelling,
                                       "static": c.kind == CursorKind.VAR_DECL, "signature": signature(c),
                                       "comment": _comment(c, trailing=True)})
        # An overload's own comment is only kept where it says something the group's comment doesn't.
        for entry in info["methods"]:
            for o in entry["overloads"]:
                if o["comment"] == entry["comment"]:
                    o["comment"] = []


# --- reflection -----------------------------------------------------------------------------------------

def _plain_type(spelling):
    """"const std::string &" -> "std::string": the value type of a property, as .newui files see it."""
    t = re.sub(r"^\s*const\s+", "", spelling or "")
    t = re.sub(r"\s*&+\s*$", "", t)
    t = re.sub(r"\s+const\s*$", "", t)
    return t.strip()


def merge_reflection(classes, enums, reflected_classes, reflected_enums):
    for ri in reflected_enums:
        e = enums.get(ri.name)
        if e is not None:
            e["reflected"] = True
            e["flags"] = bool(ri.is_flags)

    for rc in reflected_classes:
        info = classes.get(rc.name)
        if info is None:
            continue
        info["reflected"] = True
        info["categories"] = list(rc.categories)
        info["tags"] = list(rc.tags)
        method_comments = {m["name"]: m["comment"] for m in info["methods"]}
        field_comments = {f["name"]: f["comment"] for f in info["fields"]}
        for pa in rc.property_accessors:
            if pa.scope != "Scope::Public":
                continue
            comment = method_comments.get(pa.getter_name) or method_comments.get(pa.setter_name) or []
            info["properties"].append({
                "name": pa.key,
                "type": _plain_type(pa.getter_return_type),
                "readOnly": pa.setter_name is None,
                "getter": pa.getter_name,
                "setter": pa.setter_name,
                "default": None,
                "tags": list(pa.tags),
                "comment": comment,
            })
        for f in rc.fields:
            if f.scope != "Scope::Public" or f.is_static:
                continue
            fld = next((x for x in info["fields"] if x["name"] == f.name), None)
            info["properties"].append({
                "name": f.name,
                "type": fld["type"] if fld else "",
                "readOnly": False,
                "getter": None,
                "setter": None,
                "default": f.defVal,
                "tags": [],
                "comment": field_comments.get(f.name, []),
            })
        for ca in rc.collection_accessors:
            if ca.scope != "Scope::Public":
                continue
            info["collections"].append({
                "name": ca.key,
                "type": _plain_type(ca.getter_return_type),
                "add": ca.add_name,
                "remove": ca.remove_name,
                "comment": method_comments.get(ca.getter_name) or [],
            })
        for d in rc.delegates:
            if d.scope != "Scope::Public":
                continue
            fld = next((x for x in info["fields"] if x["name"] == d.name), None)
            info["events"].append({
                "name": d.name,
                "type": fld["type"] if fld else "",
                "tags": list(d.tags),
                "comment": field_comments.get(d.name, []),
            })
        info["properties"].sort(key=lambda p: p["name"].lower())
        info["collections"].sort(key=lambda p: p["name"].lower())
        info["events"].sort(key=lambda p: p["name"].lower())


def link_hierarchy(classes):
    for info in classes.values():
        for base in info["bases"]:
            parent = classes.get(base["name"])
            if parent is not None and info["name"] not in parent["derived"]:
                parent["derived"].append(info["name"])
    for info in classes.values():
        info["derived"].sort(key=str.lower)


def build_model(unit, skip_namespaces=DEFAULT_SKIP_NAMESPACES):
    """unit: a reflectgen_lib.driver.ParsedUnit. Returns the documentation model (a dict)."""
    builder = _Builder(unit.valid_paths, unit.include_dirs, skip_namespaces)
    builder.walk(unit.tu.cursor)

    reflected_classes, reflected_enums = [], []
    # The parser reports each field default and each setter-without-getter on stderr - reflectgen's
    # build-log notes, not docgen's concern. Anything else it says is passed on.
    captured = io.StringIO()
    with contextlib.redirect_stderr(captured):
        declarations = find_declarations(unit.tu, unit.valid_paths)
    for line in captured.getvalue().splitlines():
        if " default val: " in line or "registered as a plain method instead" in line:
            continue
        sys.stderr.write(line + "\n")
    for classes, enums in declarations.values():
        reflected_classes.extend(classes)
        reflected_enums.extend(enums)
    merge_reflection(builder.classes, builder.enums, reflected_classes, reflected_enums)
    link_hierarchy(builder.classes)

    by_name = lambda d: sorted(d.values(), key=lambda x: x["name"].lower())
    return {
        "version": MODEL_VERSION,
        "classes": by_name(builder.classes),
        "enums": by_name(builder.enums),
        "functions": sorted(builder.functions, key=lambda f: (f["header"], f["name"].lower())),
    }

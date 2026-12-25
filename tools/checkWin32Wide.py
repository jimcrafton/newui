"""Fails on a narrow (A) or generic Win32 name in newui's src and include: every call names its W form (RegisterClassExW, never
RegisterClassExA or RegisterClassEx). Struct types count too (WNDCLASSEXW), and so do TCHAR, TEXT(), _T(), LPTSTR, LPCTSTR and CP_ACP.

    python tools/checkWin32Wide.py [--root <newui>] [--stamp <file>]
    python tools/checkWin32Wide.py --self-test
    python tools/checkWin32Wide.py --update-names "<Windows Kits>/10/Include/<version>"

The names are in win32WideNames.txt beside this script: every name the Windows SDK's headers define as its own W form. --update-names
writes it again from an SDK. Comments and string literals are not looked at, nor a name after "." or "->" or qualified by a class.
The newui build runs this (CMakeLists.txt).
"""
import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
NAMES_FILE = os.path.join(HERE, "win32WideNames.txt")
ALWAYS_REFUSED = {"TCHAR", "TEXT", "_T", "_TEXT", "LPTSTR", "LPCTSTR", "PTSTR", "PCTSTR", "CP_ACP"}
SKIPPED = re.compile(r'//[^\n]*|/\*.*?\*/|R"(\w*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|(?<![0-9A-Fa-f])\'(?:\\.|[^\'\\\n])+\'', re.S)
NAME = re.compile(r"(?<![\w.])(?<!->)(?<!\w::)(?:::)?([A-Za-z_]\w*)")


def problemsIn(text, names):
    text = SKIPPED.sub(lambda match: re.sub(r"[^\n]", " ", match.group()), text)
    found = []
    for number, line in enumerate(text.split("\n"), 1):
        for match in NAME.finditer(line):
            name = match.group(1)
            if name in ALWAYS_REFUSED:
                found.append((number, name, "is narrow or generic"))
            elif name in names:
                found.append((number, name, "is generic: use %sW" % name))
            elif name.endswith("A") and name[:-1] in names:
                found.append((number, name, "is the narrow form: use %sW" % name[:-1]))
    return found


def readNames():
    with open(NAMES_FILE, encoding="utf-8") as file:
        return set(file.read().split())


def updateNames(sdk):
    names = set()
    for folder in ("um", "shared"):
        for name in os.listdir(os.path.join(sdk, folder)):
            if name.lower().endswith(".h"):
                with open(os.path.join(sdk, folder, name), encoding="latin-1") as file:
                    text = file.read()
                pairs = re.findall(r"^[ \t]*#[ \t]*define[ \t]+(\w+)[ \t]+(\w+)[ \t]*(?://.*|/\*.*)?\r?$", text, re.M)
                pairs += [(b, a) for a, b in re.findall(r"typedef\s+(\w+)\s+(\w+)\s*;", text)]
                names.update(a for a, b in pairs if b == a + "W")
    if len(names) < 1000:
        sys.exit("checkWin32Wide: only %d names found in %s" % (len(names), sdk))
    with open(NAMES_FILE, "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(sorted(names)) + "\n")
    print("%d names written" % len(names))


def selfTest(names):
    refused = ["::RegisterClassExA(&c);", "WNDCLASSEXA c;", "GetMessage(&m, 0, 0, 0);", "::PostMessage(h, 0, 0, 0);", "auto* c = (CREATESTRUCT*)l;",
               "::SetWindowTextA(h, t);", "::OutputDebugStringA(t);", 'TEXT("x")', "::MultiByteToWideChar(CP_ACP, 0, a, 1, b, 1);", "x = 'a'; MessageBoxA(0);"]
    allowed = ["::RegisterClassExW(&c);", "// CreateWindowExA", '"GetMessage"', "/* PeekMessage\n */", "loop.GetMessage();", "loop->GetMessage();",
               "Loop::GetMessage();", "::DefWindowProcW(h, m, w, l);", "::MultiByteToWideChar(CP_UTF8, 0, a, 1, b, 1);", "const int n = 1'000;"]
    wrong = [t for t in refused if len(problemsIn(t, names)) != 1] + [t for t in allowed if problemsIn(t, names)]
    for text in wrong:
        print("self-test: wrong answer for " + repr(text))
    print("self-test " + ("FAILED" if wrong else "ok"))
    return 1 if wrong else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", default=os.path.dirname(HERE))
    parser.add_argument("--stamp")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--update-names", metavar="SDK")
    options = parser.parse_args()
    if options.update_names:
        updateNames(options.update_names)
        return 0
    names = readNames()
    if options.self_test:
        return selfTest(names)
    count = 0
    files = 0
    for folder in ("src", "include"):
        for path, _, entries in os.walk(os.path.join(options.root, folder)):
            for entry in sorted(entries):
                if entry.endswith((".cpp", ".h", ".in")):
                    files += 1
                    full = os.path.join(path, entry)
                    with open(full, encoding="utf-8", errors="replace") as file:
                        for number, name, why in problemsIn(file.read(), names):
                            count += 1
                            print("%s(%d): error: %s %s" % (full, number, name, why))
    if files == 0:
        print("checkWin32Wide: no sources under " + options.root)
        return 1
    if count:
        return 1
    if options.stamp:
        with open(options.stamp, "w") as file:
            file.write("ok\n")
    print("checkWin32Wide: ok, %d files" % files)
    return 0


if __name__ == "__main__":
    sys.exit(main())

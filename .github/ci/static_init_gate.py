#!/usr/bin/env python3
"""No static or global of a class type is initialised by `cond ? a : b`.

MSVC 19.51 under /std:c++20 leaves such a std::string empty, whichever way the condition goes and at every
optimisation level: `static const std::string k = c ? std::string("a") : F();`. A local, a member, an assignment and
a returned value come out right, so the form to write is a function's result: `static const std::string k = Read();`.
A scalar, an enum or a pointer is not concerned. The program reads the source text of src/votv-coop and names each
place; `--selftest` judges the forms below.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2] / "src" / "votv-coop"
TYPE = r"std::(?:w?string|vector|optional|function|unique_ptr|shared_ptr|map|unordered_map|set|deque|array)\b"
DECL = re.compile(r"(?m)^(?P<lead>[ \t]*)(?P<head>(?:(?:static|thread_local|inline|const|extern)\s+)*" + TYPE +
                  r"[^;(){}=&*]*?\s\w+)\s*(?:=|\{)")

BAD = ('static const std::string k = c ? std::string("a") : F();', "std::wstring g = c ? A() : B();",
       "    static std::vector<int> v = c\n        ? A()\n        : B();", "  static const std::string s{c ? A() : B()};",
       "inline const std::string k = Late(1, 2) ? A() : B();")
GOOD = ("static const std::string k = Read();", '    const std::string k = c ? std::string("a") : F();',
        "static const std::string k = [&] { return c ? A() : B(); }();", 'static const std::string k = F(c ? "a" : "b");',
        "static const Arm a = c ? ArmOf(x) : Arm::None;", 'static const std::string k = "really?";',
        "static const std::string* p = c ? &a : &b;", "std::string Read() { return c ? A() : B(); }")


def plain(text):
    """The text without comments and with empty literals, every newline kept."""
    out = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), text, flags=re.S)
    out = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', out)
    out = re.sub(r"'(?:\\.|[^'\\\n])'", "' '", out)
    return re.sub(r"//[^\n]*", "", out)


def hits(text):
    text = plain(text)
    for m in DECL.finditer(text):
        stored = re.search(r"\b(?:static|thread_local|inline)\b", m["head"])
        if m["lead"] and not stored:
            continue  # a local
        depth = 0
        for ch in text[m.end():]:
            if ch in "([{":
                depth += 1
            elif ch in ")]}":
                depth -= 1
            if depth < 0 or (ch == ";" and depth == 0):
                break
            if ch == "?" and depth == 0:
                yield text[:m.start("head")].count("\n") + 1, " ".join(m["head"].split())
                break


def selftest():
    wrong = [s for s in BAD if not list(hits(s))] + [s for s in GOOD if list(hits(s))]
    for s in wrong:
        print("static_init_gate: selftest judged wrongly:", " ".join(s.split()))
    return not wrong


def main():
    if not selftest():
        return 1
    if "--selftest" in sys.argv:
        print(f"static_init_gate: selftest PASS ({len(BAD)} refused, {len(GOOD)} accepted)")
        return 0
    files = [p for d in ("src", "include") for p in sorted((ROOT / d).rglob("*")) if p.suffix in (".cpp", ".h", ".inc")]
    found = [(p, n, h) for p in files for n, h in hits(p.read_text(encoding="utf-8", errors="replace"))]
    for p, n, h in found:
        print(f"static_init_gate: {p.relative_to(ROOT.parents[1]).as_posix()}:{n}: `{h}` is built from `?:`; "
              "MSVC leaves it empty. Give it a function's result.")
    print(f"static_init_gate: {'FAIL' if found else 'PASS'} ({len(files)} files)")
    return 1 if found or not files else 0


if __name__ == "__main__":
    sys.exit(main())

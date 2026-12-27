#!/usr/bin/env python3
"""bare_islive_gate -- a pointer kept past the call that found it is not asked by `IsLive(ptr)`.

`ue_wrap::reflection::IsLive(ptr)` reads the object's index out of the pointed memory, so once the engine has
given a freed object's address to a new one it answers for that other object. A kept pointer is asked by its
slot: a `ue_wrap::CachedObjRef`, or a `SlotId` beside it with `IsLiveAt` / `IsSlotStill`. Over
`src/votv-coop/src` and `src/votv-coop/include`, comments and literals set aside and `coop/dev/` and
`harness/` left out, this gate refuses `IsLive(X)` where X is

  * a name that says it is kept: `g_...`, `s_...`, `m_...`, a static as `sName`, or one ending in `_`;
  * a map entry's value, `it->second`;
  * a member or element of either, or what its `load()` or `Raw()` hands back.

A cast, a leading `*` or `&`, `this->` and a namespace before X are looked through. A kept pointer under any
other name is not seen.

The sites that may stay are rows of bare_islive_baseline.txt, one line each: <path> | <X> | <one word>. A row
stands for one call. A row no call matches any more is an error, and the number of rows is held at
BASELINE_CEILING, a number that is never raised.

  python .github/ci/bare_islive_gate.py                 # PASS/FAIL over the tree
  python .github/ci/bare_islive_gate.py --tree <dir>    # the same over <dir>
  python .github/ci/bare_islive_gate.py --list          # every call the gate sees, baselined or not
  python .github/ci/bare_islive_gate.py --drill         # the gate must fail each planted fault
"""
import collections
import pathlib
import re
import sys

from data_paths_gate import strip, tree_files

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BASELINE = HERE / "bare_islive_baseline.txt"
BASELINE_CEILING = 5  # never raised; the list shrinks
SOURCE_DIRS = ("src/votv-coop/src", "src/votv-coop/include")
LEFT_OUT = ("coop/dev/", "harness/")

CALL = re.compile(r"\bIsLive\s*\(")
CAST = re.compile(r"^(?:static_cast|reinterpret_cast|const_cast)\s*<[^()]*>\s*\((.*)\)$")
KEPT_NAME = r"(?:(?:g_|s_|m_)\w*|s[A-Z]\w*|[A-Za-z]\w*_)"
KEPT = re.compile(
    r"^(?:" + KEPT_NAME + r"\b|it->second\b)"
    r"(?:(?:\.|->)\w+(?!\w|\()|\[[^\]]*\]|(?:\.|->)(?:load|Raw)\([^()]*\))*$")
# What is looked through before X: a namespace or class qualifier, and `this->`.
QUALIFIER = re.compile(r"(?:[A-Za-z_]\w*::)+|^this->")


def first_argument(code, i):
    """The text of the first argument of a call whose '(' ends just before code[i]."""
    depth, j = 0, i
    while j < len(code):
        c = code[j]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            if not depth:
                break
            depth -= 1
        elif c == "," and not depth:
            break
        j += 1
    return code[i:j]


def kept_argument(arg):
    """The argument as the baseline names it, or None when the gate has nothing against it."""
    x = re.sub(r"\s+", "", arg) if "<" not in arg else " ".join(arg.split())
    while True:
        cast = CAST.match(x)
        stripped = cast.group(1).strip() if cast else x.lstrip("*&")
        stripped = QUALIFIER.sub("", stripped)
        if stripped == x:
            break
        x = stripped
    x = re.sub(r"\s+", "", x)
    return x if KEPT.match(x) else None


def calls(files):
    """files: {path, '/'-separated, under a source dir: text}. -> [(path, line, argument)]."""
    out = []
    for path, text in sorted(files.items()):
        if any(part in path for part in LEFT_OUT):
            continue
        code = strip(text)
        for m in CALL.finditer(code):
            x = kept_argument(first_argument(code, m.end()))
            if x:
                out.append((path, code.count("\n", 0, m.start()) + 1, x))
    return out


def source_files(base):
    files = {}
    for d in SOURCE_DIRS:
        folder = base / d
        if folder.is_dir():
            files.update({d + "/" + p: t for p, t in tree_files(folder).items()})
    return files


def judge(found, baseline_text, ceiling):
    """-> (faults, baseline rows)."""
    faults, rows = [], []
    for n, line in enumerate(baseline_text.splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        cells = [c.strip() for c in line.split("|")]
        if len(cells) != 3 or not all(cells) or len(cells[2].split()) != 1:
            faults.append("baseline line %d: not `<path> | <argument> | <one word>`" % n)
            continue
        rows.append((cells[0], cells[1]))
    spare = collections.Counter(rows)
    for path, line, x in found:
        if spare[(path, x)]:
            spare[(path, x)] -= 1
        else:
            faults.append("%s:%d: IsLive(%s) asks a kept pointer by its address; hold a CachedObjRef, or its SlotId "
                          "with IsLiveAt / IsSlotStill" % (path, line, x))
    for (path, x), n in sorted(spare.items()):
        for _ in range(n):
            faults.append("stale baseline row: %s | %s matches no call" % (path, x))
    if len(rows) > ceiling:
        faults.append("the baseline has %d rows, past its ceiling of %d" % (len(rows), ceiling))
    return faults, len(rows)


def drill():
    path = "src/votv-coop/src/coop/x/a.cpp"
    refused = (
        "R::IsLive(g_thing)", "R::IsLive(s_cls)", "R::IsLive(m_actor)", "R::IsLive(donor_)", "IsLive(it->second)",
        "R::IsLive(it->second.actor)", "R::IsLive(g_state.widget)", "R::IsLive(s_rows[i].prop)",
        "R::IsLive(g_world.load(std::memory_order_acquire))", "R::IsLive(static_cast<void*>(g_thing))",
        "R::IsLive(coop::x::g_thing)", "R::IsLive(this->actor_)", "R::IsLive(\n    g_thing)",
        "ue_wrap::reflection::IsLive(*g_slot)", "R::IsLive(g_pins[which].Raw())", "R::IsLive(sDonor)",
    )
    passed = (
        "R::IsLive(actor)", "R::IsLive(self)", "R::IsLive(slot)", "R::IsLive(p.actor)",
        "R::IsLiveAt(g_thing, g_slot)", "R::IsSlotStill(m_actor, m_slot)",
        "g_ref.Alive()", "R::IsLive(g_ref.Get())", "R::IsLive(Find(g_key))", "// R::IsLive(g_thing)\n",
        'Log("IsLive(g_thing)")', "bool IsLive(void* obj);",
    )
    bad = 0
    for text in refused:
        if not calls({path: text}):
            print("drill: the gate PASSED a planted fault: %r" % text)
            bad += 1
    for text in passed:
        if calls({path: text}):
            print("drill: the gate FAILED a clean text: %r" % text)
            bad += 1
    for left_out in ("src/votv-coop/src/coop/dev/a.cpp", "src/votv-coop/src/harness/a.cpp"):
        if calls({left_out: "R::IsLive(g_thing)"}):
            print("drill: the gate read a file it leaves out: %s" % left_out)
            bad += 1
    found = calls({path: "R::IsLive(g_a);\n"})
    row = path + " | g_a | pinned\n"
    lists = (
        ("a baselined call", found, row, 1, False),
        ("a second call of a baselined name", found + found, row, 1, True),
        ("a row with no call", [], row, 1, True),
        ("a row past the ceiling", found, row, 0, True),
        ("a row with no word", found, path + " | g_a | \n", 1, True),
        ("a row with two words", found, path + " | g_a | pinned twice\n", 1, True),
    )
    for name, hits, text, ceiling, must_fail in lists:
        if bool(judge(hits, text, ceiling)[0]) != must_fail:
            print("drill: the baseline is judged wrong: %s" % name)
            bad += 1
    print("bare_islive_gate drill: %s (%d planted fault(s), %d clean text(s), %d list case(s))"
          % ("PASS" if not bad else "FAIL", len(refused), len(passed), len(lists)))
    return 1 if bad else 0


def main():
    if "--drill" in sys.argv:
        return drill()
    base = ROOT
    if "--tree" in sys.argv:
        base = pathlib.Path(sys.argv[sys.argv.index("--tree") + 1])
    files = source_files(base)
    if not files:
        print("bare_islive_gate: FAIL (no source under %s)" % base)
        return 1
    found = calls(files)
    if "--list" in sys.argv:
        for path, line, x in found:
            print("%s:%d | %s" % (path, line, x))
        return 0
    baseline = BASELINE.read_text(encoding="utf-8") if BASELINE.is_file() else ""
    faults, rows = judge(found, baseline, BASELINE_CEILING)
    for f in faults:
        print(f)
    print("bare_islive_gate: %s (%d file(s) read, %d call(s) of a kept pointer, %d baseline row(s), %d fault(s))"
          % ("PASS" if not faults else "FAIL", len(files), len(found), rows, len(faults)))
    return 1 if faults else 0


if __name__ == "__main__":
    sys.exit(main())

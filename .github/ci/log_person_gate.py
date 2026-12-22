#!/usr/bin/env python3
"""log_person_gate -- a log line that prints a person's name or written text marks it.

WHY. A player attaches the bug-report zip to a public issue. The report's redactor can only replace what the log
marks (ue_wrap::log::Name / Text / Addr, src/votv-coop/include/ue_wrap/core/log.h), and an unmarked name is a name
in the zip. A new log site that prints a nick, a lobby name, a save slot, a reason or a hint sentence has to mark it,
and nothing else would notice a site that did not.

WHAT IT HOLDS. Every UE_LOGI/W/E, UE_LOG_AT and log::Write call in src/votv-coop whose string conversion (%s, %ls, %hs) takes
an argument that names a person or their text (the word list below) passes it through log::Name, log::Text,
log::Addr, LogEndpoint, LogEndpointList or config_registry::ValueForLog. A hit that is not marked and not in
.github/ci/log_person_gate_allow.txt fails.

THE LIMIT, STATED: this is a denylist of identifiers. It cannot see a sentence built earlier into a variable of
another name, nor a name that arrives under a word that is not on the list (`text`, `cmd` and `buffer` are not: the
code logs its own words under them). A mark under a wide format (%ls) is the compiler's to refuse (UE_LOG_AT). The rig's canary (a run whose log holds
a planted name outside a mark fails) is the check by execution; the two together are the guard.

THE EXCEPTION LIST. One line each: `<path> | <identifier> | <format string> | <reason>`, the path relative to the repo
root, the identifier as matched (lower case) and the call's format string as written. A line allows the hits of that
identifier under that format string in that file, so it cannot cover a later line. A line that matches no
hit is stale and fails, and the list's length is held at EXCEPTION_CEILING, a number that is never raised: a new
exception is a new line AND a raised ceiling in the same diff, which is the review.

Usage: log_person_gate.py [--root <repo>] [--report] [--selftest-only]
Exit 0 clean; 1 a hit, a stale or malformed exception line, a list past the ceiling, or a failing selftest.
"""
import argparse
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ALLOW = HERE / "log_person_gate_allow.txt"
SRC_DIRS = ("src/votv-coop/src", "src/votv-coop/include")
EXCEPTION_CEILING = 53  # never raised; the list shrinks

# Words that name a person or what a person wrote. Matched as whole identifiers, any case, with or without the
# prefix of a global, a static or a member (g_, s_, m_) or the underscore a member may end with.
PERSON = re.compile(
    r"(?<![A-Za-z0-9_])(?:[gms]_)?(nick|nickname|nicknames|nick(?!_?colou?r)_?\w*|\w*[a-z]Nick(?!colou?r)\w*|displayname|display_name|"
    r"lobbyname|lobby_name|hostgame|slotname|slot_name|\w*[a-z]SlotName|description|devicename|device_name|"
    r"sessionname|session_name|playername|player_name|peername|topic|hinttext|hint_text|"
    r"hostslot|\w*saveslot|basename|peergame|peergamebuild)"
    r"_?(?![A-Za-z0-9_])", re.I)
# Words a code path chooses most of the time and a peer's or a player's text carries on some routes: checked only in the
# files where a close text, a typed reason, a lobby label or an exception text is logged (the route files).
LOOSE = re.compile(r"(?<![A-Za-z0-9_])(?:[gms]_)?(label|detail|reason|close\.text)_?(?![A-Za-z0-9_])", re.I)
ROUTE_FILES = (
    "src/votv-coop/src/coop/session/join_progress.cpp",
    "src/votv-coop/src/coop/session/net_pump.cpp",
    "src/votv-coop/src/coop/session/session_join.cpp",
    "src/votv-coop/src/coop/session/host_start.cpp",
    "src/votv-coop/src/coop/session/host_state.cpp",
    "src/votv-coop/src/coop/net/session_start.cpp",
    "src/votv-coop/src/coop/net/session_teardown.cpp",
)
# The files every hint sentence and command reply passes through: a string argument there is marked or a known
# code-chosen helper, whatever it is called.
FUNNEL_FILES = (
    "src/votv-coop/src/coop/notice/hint_feed.cpp",
    "src/votv-coop/src/coop/commands/command_sync.cpp",
)
SAFE_FUNNEL = re.compile(r"\b(?:KindName|Describe|LogWord|LogId|LogName)\s*\(|^\"\"$|^[\w.>-]+\s*\?\s*\"\"\s*:\s*\"\"$")
# Words that name typed text in one file and a drill's label in the next: checked in the files a player's session
# runs, not in drills, probes, selftests, diagnostics and censuses (their text is chosen by the code).
GENERIC = re.compile(r"(?<![A-Za-z0-9_])(tag|slot|verdict|typed|line)(?![A-Za-z0-9_])", re.I)
DEVLIKE = re.compile(r"/(dev|autotest)/|selftest|probe|diag|census", re.I)
# `cond ? "a" : "b"` chooses between two fixed words: it names no text.
CHOICE = re.compile(r'^[^?]*\?\s*""\s*:\s*""$')
# A test of emptiness names no text: `detail.empty() ? "" : " -- "`.
EMPTINESS = re.compile(r"[A-Za-z_][\w:]*(?:\.|->)(?:empty|size|length)\(\)")
MARKED = re.compile(r"\blog::(?:Name|Text|Addr)\s*\(|\bLogEndpoint(?:List)?\s*\(|\bValueForLog\s*\(")
SPEC = re.compile(r"%(?P<flags>[-+ #0]*)(?P<width>\*|\d+)?(?:\.(?P<prec>\*|\d+))?"
                  r"(?:hh|h|ll|l|j|z|t|L|I64|I32)?(?P<conv>[diouxXeEfFgGaAcCsSpn%])")
CALL = re.compile(r"\b(UE_LOG(?:[IWE]|_AT)|log::Write(?:Uncaptured)?)\s*\(")
STRING_CONV = set("sS")


def split_args(s):
    args, depth, cur, instr, q, i = [], 0, [], False, "", 0
    while i < len(s):
        c = s[i]
        if instr:
            cur.append(c)
            if c == "\\" and i + 1 < len(s):
                cur.append(s[i + 1])
                i += 1
            elif c == q:
                instr = False
        elif c in "\"'":
            instr, q = True, c
            cur.append(c)
        elif c in "([{":
            depth += 1
            cur.append(c)
        elif c in ")]}":
            depth -= 1
            cur.append(c)
        elif c == "," and depth == 0:
            args.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
        i += 1
    if "".join(cur).strip():
        args.append("".join(cur).strip())
    return args


def calls(text):
    for m in CALL.finditer(text):
        ls = text.rfind("\n", 0, m.start()) + 1
        if "//" in text[ls:m.start()]:
            continue
        i = m.end()
        depth, instr, q, j = 1, False, "", i
        while j < len(text) and depth:
            c = text[j]
            if instr:
                if c == "\\":
                    j += 1
                elif c == q:
                    instr = False
            elif c in "\"'":
                instr, q = True, c
            elif c == "(":
                depth += 1
            elif c == ")":
                depth -= 1
            j += 1
        yield m.start(), m.group(1), text[i:j - 1]


LITERAL = re.compile(r'^(?:L?"(?:[^"\\]|\\.)*"\s*)+$', re.S)


def split_format(args):
    """-> (format text, the arguments after it); the format is the leading run of string literals."""
    fmt, k = "", 0
    while k < len(args) and LITERAL.match(args[k]):
        fmt += "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', args[k]))
        k += 1
    return fmt, args[k:]


def string_args(fmt, rest):
    """The arguments a %s / %ls / %hs conversion takes, in order."""
    out, idx = [], 0
    for m in SPEC.finditer(fmt):
        if m.group("conv") == "%":
            continue
        if m.group("width") == "*":
            idx += 1
        if m.group("prec") == "*":
            idx += 1
        if idx >= len(rest):
            break
        if m.group("conv") in STRING_CONV:
            out.append(rest[idx])
        idx += 1
    return out


def hits_in(text, route=False, funnel=False, generic=True):
    """-> [(line, identifier, format string)] of the unmarked person arguments of every log call in `text`.

    `route`: the loose words count too. `funnel`: every string argument must be marked or a known helper."""
    out = []
    for pos, _kind, body in calls(text):
        args = split_args(body)
        if (_kind.startswith("log::Write") or _kind == "UE_LOG_AT") and args:
            args = args[1:]
        fmt, rest = split_format(args)
        for a in string_args(fmt, rest):
            if MARKED.search(a):
                continue
            # A string literal argument is a fixed word, never a person's.
            code = EMPTINESS.sub("0", re.sub(r'L?"(?:[^"\\]|\\.)*"', '""', a))
            if CHOICE.match(code):
                continue
            m = PERSON.search(code) or (LOOSE.search(code) if route else None) or (GENERIC.search(code) if generic else None)
            if m:
                out.append((text.count("\n", 0, pos) + 1, m.group(1).lower(), fmt))
            elif funnel and not SAFE_FUNNEL.search(code) and not re.fullmatch(r"[0-9]+", code):
                out.append((text.count("\n", 0, pos) + 1, "(funnel argument)", fmt))
    return out


def scan(root):
    found = {}
    nfiles = 0
    for rel in SRC_DIRS:
        base = root / rel
        for p in sorted(base.rglob("*")):
            if p.suffix not in (".cpp", ".h", ".inc"):
                continue
            nfiles += 1
            text = p.read_text(encoding="utf-8", errors="replace")
            rel_p = p.relative_to(root).as_posix()
            for line, ident, fmt in hits_in(text, rel_p in ROUTE_FILES, rel_p in FUNNEL_FILES, not DEVLIKE.search(rel_p)):
                found.setdefault((rel_p, ident, fmt), []).append(line)
    return found, nfiles


def load_allow(path):
    """-> (rows [(path, identifier, format, reason)], malformed [text])"""
    rows, bad = [], []
    if not path.exists():
        return rows, bad
    for n, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = [x.strip() for x in line.split(" | ")]
        if len(parts) != 4 or not all(parts):
            bad.append("line {}: not `<path> | <identifier> | <format string> | <reason>`".format(n))
            continue
        rows.append((parts[0], parts[1].lower(), parts[2], parts[3]))
    return rows, bad


def check(root, allow_path, ceiling):
    """-> (problems, files read, allow rows). The whole path the gate takes, so the selftest can drive it."""
    found, nfiles = scan(root)
    rows, malformed = load_allow(allow_path)
    problems = list(malformed)
    if nfiles == 0:
        problems.append("no source file read under {} -- a wrong --root".format(root))
    if len(rows) > ceiling:
        problems.append("the exception list has {} lines, past its ceiling {}".format(len(rows), ceiling))
    allowed = {(p, i, f) for p, i, f, _r in rows}
    for key in sorted(found):
        if key not in allowed:
            problems.append("{}:{} prints `{}` unmarked in \"{}\" (log::Name / Text / Addr)".format(
                key[0], found[key][0], key[1], key[2][:60]))
    for p, i, f, _r in rows:
        if (p, i, f) not in found:
            problems.append("stale exception: {} | {} | {} matches no hit".format(p, i, f[:60]))
    return problems, nfiles, rows


def selftest():
    marked = 'UE_LOGI("x nick=\'%s\'", ue_wrap::log::Name(nick).c_str());'
    planted = 'UE_LOGI("x nick=\'%s\'", nick.c_str());'
    wide = 'UE_LOGI("slot %d asked \'%ls\'", slot, requestedNick.c_str());'
    fixed = 'UE_LOGI("role %s", "host");'
    nested = 'UE_LOGW("a %s b %s", Describe(code).id, peerName.c_str());'
    star = 'UE_LOGI("%*s %s", 4, pad, reasonText.c_str());'
    multi = 'UE_LOGI("x %s",\n        lobbyName.c_str());'
    comment = '// UE_LOGI("x %s", nick.c_str());'
    colour = 'UE_LOGI("c %s", nickColour.c_str());'
    empt = 'UE_LOGW("a %s%s", nick.empty() ? "" : " -- ", ue_wrap::log::Name(nick).c_str());'
    loose = 'UE_LOGW("x %s", r.detail.c_str());'
    funnel = 'UE_LOGI("x %s", row.text.c_str());'
    funnel_ok = 'UE_LOGI("x %s", KindName(kind));'
    cases = [
        (marked, 0, "a marked name passes"),
        (colour, 0, "a nick colour is no name"),
        (empt, 0, "a test of emptiness names no text"),
        (planted, 1, "a planted unmarked name fails"),
        (wide, 1, "a wide request name fails"),
        (fixed, 0, "a literal passes"),
        (nested, 1, "the argument under a %s that names a person fails, the code id does not"),
        (star, 0, "a `*` width keeps the argument count (reasonText is no listed word)"),
        (multi, 1, "a call split over lines is read whole"),
        (comment, 0, "a commented call is not read"),
        ('UE_LOGI("t %s", tag.c_str());', 1, "a typed tag fails"),
        ('UE_LOGI("t %s", g_intent.slot.c_str());', 1, "a slot member fails"),
        ('UE_LOGI("t %s", peerSlotText.c_str());', 0, "a longer identifier is not the word"),
        ('UE_LOGI("t %ls", g_hostSlot.c_str());', 1, "a global's prefix hides no word"),
        ('UE_LOGI("t %ls", g_storySaveSlot.c_str());', 1, "a save slot under a longer name fails"),
        ('UE_LOGI("t %s", lobbyName_.c_str());', 1, "a member's last underscore hides no word"),
        ('UE_LOG_AT(bad ? Level::Warn : Level::Info, "t %s", m_nick.c_str());', 1, "a line of a chosen level is read"),
        ('UE_LOGI("t %d", slot);', 0, "a number under %d is no text"),
    ]
    bad = []
    for src, want, what in cases:
        got = len(hits_in(src))
        if got != want:
            bad.append("{} (got {}, wanted {})".format(what, got, want))
    tiers = [
        (loose, True, False, 1, "a detail in a route file fails"),
        ('UE_LOGW("x %s", g_reason.c_str());', True, False, 1, "a global reason in a route file fails"),
        (loose, False, False, 0, "a detail elsewhere is a code word"),
        (funnel, False, True, 1, "an unmarked argument in a funnel file fails"),
        (funnel_ok, False, True, 0, "a known helper in a funnel file passes"),
    ]
    for src, route, fun, want, what in tiers:
        got = len(hits_in(src, route, fun))
        if got != want:
            bad.append("{} (got {}, wanted {})".format(what, got, want))
    bad.extend(selftest_path())
    return bad


def selftest_path():
    """The whole path on a planted tree: a refused line, an allowed one, a stale entry, a ceiling overrun."""
    import tempfile
    bad = []
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        src = root / SRC_DIRS[0]
        src.mkdir(parents=True)
        rel = (SRC_DIRS[0] + "/a.cpp")
        (src / "a.cpp").write_text('void f() {\n  UE_LOGI("one %s", nick.c_str());\n}\n', encoding="utf-8")
        allow = root / "allow.txt"

        def run(allow_text, ceiling):
            allow.write_text(allow_text, encoding="utf-8")
            return check(root, allow, ceiling)[0]

        if not any("prints `nick` unmarked" in p for p in run("", 5)):
            bad.append("path: a planted unmarked line is not refused")
        entry = "{} | nick | one %s | a fixed word\n".format(rel)
        if run(entry, 5):
            bad.append("path: an allowed line is still refused")
        other = "{} | nick | another %s | a fixed word\n".format(rel)
        got = run(other, 5)
        if not any("stale exception" in p for p in got) or not any("prints `nick`" in p for p in got):
            bad.append("path: an entry for another format string covers the line or is not stale")
        (src / "a.cpp").write_text('void f() {\n  UE_LOGI("one %s", ue_wrap::log::Name(nick).c_str());\n}\n', encoding="utf-8")
        if not any("stale exception" in p for p in run(entry, 5)):
            bad.append("path: a stale entry is not refused")
        (src / "a.cpp").write_text('void f() {\n  UE_LOGI("one %s", nick.c_str());\n}\n', encoding="utf-8")
        if not any("past its ceiling" in p for p in run(entry, 0)):
            bad.append("path: a list past its ceiling is not refused")
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", type=pathlib.Path, default=ROOT)
    ap.add_argument("--allow", type=pathlib.Path, default=None)
    ap.add_argument("--report", action="store_true", help="print every hit and exit 0")
    ap.add_argument("--selftest-only", action="store_true")
    args = ap.parse_args()
    root = args.root.resolve()
    allow_path = args.allow or (root / ".github" / "ci" / "log_person_gate_allow.txt")

    bad = selftest()
    if bad:
        for b in bad:
            print("log_person_gate selftest FAIL: " + b)
        return 1
    if args.selftest_only:
        print("log_person_gate: selftest ok")
        return 0
    if args.report:
        found, nfiles = scan(root)
        for (rel, ident, fmt), lines in sorted(found.items()):
            print("{} | {} | {} | {}".format(rel, ident, ",".join(map(str, lines)), fmt[:70]))
        print("{} (file, identifier, format) triples in {} files".format(len(found), nfiles))
        return 0
    problems, nfiles, rows = check(root, allow_path, EXCEPTION_CEILING)
    if problems:
        for p in problems:
            print("log_person_gate: " + p)
        print("log_person_gate: {} problem(s)".format(len(problems)))
        return 1
    print("log_person_gate: clean ({} files, {} exception line(s), ceiling {})".format(
        nfiles, len(rows), EXCEPTION_CEILING))
    return 0


if __name__ == "__main__":
    sys.exit(main())

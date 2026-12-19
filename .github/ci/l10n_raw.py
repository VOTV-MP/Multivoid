#!/usr/bin/env python3
"""l10n_raw -- the gate on raw English reaching a player-facing sink. It stands at 0: an unallowed hit is exit 2.

A player-facing English literal that did not come through l10n is a string a translator never sees. This gate reads
the files of src/votv-coop as tokens (l10n_pot.py's lexer) and flags a literal that flows straight into:

  native  a native (UMG) screen's text sink (AddText, BuildButton, SetText, SetStatus, SectionBody, HC::Build,
          TF::Create, BuildWindowShell, InjectCanvasButton, host_notice::Say), or sits as a wide literal in a table or a
          local that a screen reads later; over src/ui and include/ui, plus the host-start files and the session runtime that
          say the hosting notices (host_notice::Say)
  feed    a literal pushed into the chat feed (chat_feed::Push, PushDelayed, PushAction); over src/ui, src/coop,
          src/harness
  fmt     an l10n::Fmt or l10n::FmtSpan whose FORMAT is a literal, not an l10n::T: a composed line nobody can
          translate; over the same folders as feed

The F1 menu's ImGui rule (the `imgui` surface of the allowlist) is measured by a separate scan and not gated here: F1
retires to native screens and takes no new ImGui surface.

A hit is evidence: a literal that reaches a sink through a variable, or sits in a narrow static table without
L10N_MARK, is invisible to this scan, and the count is a floor. The runtime sink log (the dev row l10n_sink_log)
reads what this scan cannot.

  l10n_raw.py                      the scan of this tree against .github/ci/l10n_raw_allow.txt, then the selftest's line
  l10n_raw.py --selftest           the fixtures only (a failing selftest stops the scan: exit 1)
  l10n_raw.py --root <tree> [--allow <file>]   the scan of another tree (a lane's, a commit's checkout)

The allowlist (.github/ci/l10n_raw_allow.txt, the English-by-design list), one machine line each:
  Allow: <surface|*> <path-glob> -- <reason>        every hit of the surface in a file (fnmatch; * crosses folders)
  AllowText: <surface|*> <literal> -- <reason>      every hit whose decoded literal is exactly this text
A line may carry `// deslop: allow raw-string -- <reason>` (the line itself, or a comment-only line just above it).

Exit: 0 clean; 2 an unallowed hit; 1 a failing selftest, a file that could not be read, a surface that read no file
(a renamed folder or a wrong --root would otherwise read as clean), or an allowlist line that is malformed or matches
no hit (a stale line stands in for nothing).
"""

import fnmatch
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import l10n_pot as L  # noqa: E402  (the one lexer)

FIXTURES = HERE / "fixtures" / "l10n_raw"
DEFAULT_ALLOW = HERE / "l10n_raw_allow.txt"

GATED_COUNT = 0   # the number of unallowed hits this gate lets through; never raised, an allowlist line says why instead

SURFACES = ("imgui", "native", "feed", "fmt")   # the allowlist's vocabulary; the imgui lines belong to the deslop scan
FLOW_SURFACES = ("native", "feed", "fmt")
UI_DIR = "src/votv-coop/src/ui/"
SRC_DIR = "src/votv-coop/src/"
# (folder, file globs): native also reads the headers, where a screen's static answer tables live, and the two places
# outside src/ui that say the hosting notices (host_notice::Say): the host-start and session files, and the session runtime.
SURFACE_DIRS = {"native": ((UI_DIR, ("*.cpp", "*.h")), ("src/votv-coop/include/ui/", ("*.h",)),
                           (SRC_DIR + "coop/session/", ("host_*.cpp", "session_*.cpp")), (SRC_DIR + "harness/", ("session_runtime.cpp",))),
                "feed": tuple((SRC_DIR + d, ("*.cpp",)) for d in ("ui/", "coop/", "harness/")),
                "fmt": tuple((SRC_DIR + d, ("*.cpp",)) for d in ("ui/", "coop/", "harness/"))}
# name -> the argument indexes read by the player. A bare name matches by its last segment; a qualified one by itself.
NATIVE_SINKS = {"AddText": (1,), "BuildButton": (2,), "SetText": (1,), "SetStatus": (0, 1), "SectionBody": (1,),
                "HC::Build": (1,), "TF::Create": (1,), "host_notice::Say": (0,), "host_notice::SayCouldNotStart": (0,),
                "BuildWindowShell": (3,), "InjectCanvasButton": (1,)}
NATIVE_NOT_SINKS = ("TF::SetText",)      # a field's VALUE (a password, a nickname), never a label
FEED_SINKS = {"Push": (0,), "PushDelayed": (0,), "PushAction": (0,)}   # under chat_feed::
FMT_SINKS = {"Fmt": 2, "FmtSpan": 3}                                     # the format's argument index
LOOKUPS = ("T", "Tc", "Tn", "L10N_MARK", "L10N_MARK_C", "L10N_MARK_N")
# Calls a literal passes through on its way to a sink without becoming anything else.
PASS_CALLS = ("Widen", "Wide", "FromUtf8Lossy", "wstring", "string", "string_view", "wstring_view", "c_str")

WAIVER = re.compile(r"//\s*deslop:\s*allow\s+([a-z0-9-]+)\s*--\s*(\S.*)$")
CONVERSION = re.compile(r"%(?:[0-9]+\$)?[-+ #0]*[0-9]*(?:\.[0-9]+)?(?:ll|l|z|h)?[A-Za-z%]")


def visible_letters(lit):
    """Letters a player reads in a label: what stands before an `##id`, without its format conversions."""
    shown = CONVERSION.sub("", lit.split("##")[0])
    return sum(c.isalpha() for c in shown)


class FlowScan:
    """One file's text and the hits of the flow rule: the part of the deslop scan's Scan that the flow needs."""

    def __init__(self, rel, text):
        self.rel, self.text = rel, text
        self.lines = text.split("\n")
        self.hits, self.waived = [], []
        self.starts = [0] + [m.end() for m in re.finditer("\n", text)]

    def line_of(self, pos):
        lo, hi = 0, len(self.starts) - 1
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if self.starts[mid] <= pos:
                lo = mid
            else:
                hi = mid - 1
        return lo + 1

    def src(self, line):
        return self.lines[line - 1].strip()[:140] if 0 < line <= len(self.lines) else ""

    def waiver(self, line):
        """The reason a line (or a comment-only line just above it) waives raw-string with, or None."""
        for n in (line, line - 1):
            if not 0 < n <= len(self.lines):
                continue
            raw = self.lines[n - 1]
            if n == line - 1 and not raw.strip().startswith("//"):
                continue
            m = WAIVER.search(raw)
            if m and m.group(1) == "raw-string":
                return m.group(2).strip()
        return None

    def add(self, pos, lit, surface):
        line = self.line_of(pos)
        entry = {"rule": "raw-string", "file": self.rel, "line": line, "text": self.src(line), "lit": lit,
                 "surface": surface}
        why = self.waiver(line)
        if why:
            entry["reason"] = why
            self.waived.append(entry)
        else:
            self.hits.append(entry)


def lit_at(text, pos):
    """The decoded value of the string literal that starts at `pos` (narrow or wide), or None."""
    m = L.TOKEN.match(text, pos)
    if not m or m.lastgroup != "string":
        return None
    return L.decode(m.group("string"))


def _segments(name):
    return name.split("::")


def _is_lookup(name):
    seg = _segments(name)
    return seg[-1] in LOOKUPS and (len(seg) == 1 or seg[-2] == "l10n")


def _native_positions(name):
    if name in NATIVE_NOT_SINKS:
        return None
    seg = _segments(name)
    return NATIVE_SINKS.get("::".join(seg[-2:])) or NATIVE_SINKS.get(seg[-1])


def raw_flow(scan, toks, surfaces):
    """Add a raw-string hit to `scan` for every literal that flows straight into a native, feed or Fmt-format sink.
    Adjacent literals (one concatenated string) count once; two literals of a ternary count twice."""
    stack, last = [], -2
    for i, (kind, val, pos) in enumerate(toks):
        if kind == "punct":
            if val in "([{":
                prev = toks[i - 1] if i else ("", "", 0)
                # `Get<T>(...)`: a template call is a named call whose name is not read, never a bare group
                stack.append([prev[1] if val == "(" and prev[0] == "ident" else
                              "<template>" if val == "(" and prev[1] == ">" else None, 0])
            elif val in ")]}":
                if stack:
                    stack.pop()
            elif val == "," and stack:
                stack[-1][1] += 1
            continue
        if kind != "string":
            continue
        if last == i - 1:
            last = i
            continue
        lit = lit_at(scan.text, pos)
        if lit is None or visible_letters(lit) < 2:
            continue
        for name, idx in reversed(stack):
            if name is None:
                continue
            seg = _segments(name)
            surface = None
            if _is_lookup(name):
                break
            if seg[-1] in FMT_SINKS and (len(seg) == 1 or seg[-2] == "l10n"):
                surface = "fmt" if idx == FMT_SINKS[seg[-1]] else None
            elif len(seg) >= 2 and seg[-2] == "chat_feed" and seg[-1] in FEED_SINKS:
                surface = "feed" if idx in FEED_SINKS[seg[-1]] else None
            elif _native_positions(name) is not None:
                surface = "native" if idx in _native_positions(name) else None
            elif seg[-1] in PASS_CALLS:
                continue
            if surface in surfaces:
                scan.add(pos, lit, surface)
                last = i
            break
        else:
            # No call names this literal: a wide (UMG) string in a table, a local or a return. A native screen reads it
            # later, so it is a raw string when it reads as a phrase or a capitalised word (not a path, a class name
            # or a separator).
            if "native" in surfaces and scan.text.startswith('L"', pos) and \
                    (" " in lit.strip() or (lit[:1].isupper() and lit.isalpha())):
                scan.add(pos, lit, "native")
                last = i


def flow_hits(rel, text, surfaces=FLOW_SURFACES):
    """(hits, waived) of the flow rule over one file's text, for the named flow surfaces. Inline waivers count."""
    s = FlowScan(rel, text)
    raw_flow(s, list(L.tokens(text)), surfaces)
    return s.hits, s.waived


def load_allow(text):
    """[(kind, surface, glob_or_text, reason)] from `Allow: <surface|*> <glob> -- why` and `AllowText: <surface|*> <text> -- why`."""
    out = []
    for raw in text.splitlines():
        for kind in ("Allow", "AllowText"):
            if raw.startswith(kind + ":"):
                body = raw[len(kind) + 1:].strip()
                # a literal may hold " -- " itself, so AllowText splits at the LAST one (its reason holds none)
                head, sep, reason = body.rpartition(" -- ") if kind == "AllowText" else body.partition(" -- ")
                parts = head.split(None, 1)
                if sep and len(parts) == 2 and (parts[0] == "*" or parts[0] in SURFACES):
                    out.append((kind, parts[0], parts[1].strip(), reason.strip()))
    return out


def allowed_indexes(allow, hit):
    """The indexes in `allow` of every line that allows `hit` (a stale line is one that is never any of them)."""
    out = []
    for i, (kind, surface, what, _reason) in enumerate(allow):
        if surface not in ("*", hit["surface"]):
            continue
        if (kind == "Allow" and fnmatch.fnmatch(hit["file"], what)) or \
                (kind == "AllowText" and hit.get("lit", "").strip() == what):
            out.append(i)
    return out


def allowed_by(allow, hit):
    idx = allowed_indexes(allow, hit)
    return allow[idx[0]][3] if idx else None


def malformed_allow(text):
    """The numbers of the lines that start as an allow line and do not parse (no ` -- `, an unknown surface)."""
    return [n for n, raw in enumerate(text.splitlines(), 1)
            if raw.startswith(("Allow:", "AllowText:")) and not load_allow(raw)]


def run_scan(root, allow_text):
    """{"surfaces": {name: {"files", "hits", "allowed", "waived"}}, "errors": []} over the flow surfaces' folders."""
    allow = load_allow(allow_text)
    used = [0] * len(allow)
    res = {"surfaces": {s: {"files": 0, "hits": [], "allowed": [], "waived": []} for s in FLOW_SURFACES}, "errors": [],
           "allow": allow, "used": used, "malformed": malformed_allow(allow_text), "entries": {}}
    seen_files = {}
    for surface in FLOW_SURFACES:
        for d, globs in SURFACE_DIRS[surface]:
            for g in globs:
                found = sorted((root / d).rglob(g))
                res["entries"][(surface, d, g)] = len(found)
                for path in found:
                    seen_files.setdefault(path.relative_to(root).as_posix(), set()).add(surface)
    for rel, surfaces in sorted(seen_files.items()):
        try:
            text = (root / rel).read_text(encoding="utf-8", errors="replace")
        except OSError as e:
            res["errors"].append("%s: %s" % (rel, e.strerror or e))
            continue
        hits, waived = flow_hits(rel, text, tuple(s for s in FLOW_SURFACES if s in surfaces))
        for s in surfaces:
            res["surfaces"][s]["files"] += 1
        for h in hits:
            idx = allowed_indexes(allow, h)
            if idx:
                for i in idx:
                    used[i] += 1
                h["reason"] = allow[idx[0]][3]
                res["surfaces"][h["surface"]]["allowed"].append(h)
            else:
                res["surfaces"][h["surface"]]["hits"].append(h)
        for w in waived:
            res["surfaces"][w["surface"]]["waived"].append(w)
    return res


def _key(h):
    return (h["file"], h["line"])


def render(res):
    total = sum(len(res["surfaces"][s]["hits"]) for s in FLOW_SURFACES)
    out = ["l10n_raw: %d unallowed raw player string(s) in native/feed/fmt; the gate stands at %d"
           % (total, GATED_COUNT)]
    for s in FLOW_SURFACES:
        for h in sorted(res["surfaces"][s]["hits"], key=_key):
            out.append("raw-string[%s] %s:%d %s" % (s, h["file"], h["line"], h["text"]))
    out += ["error: " + e for e in res["errors"]]
    # A line of a flow surface that allowed nothing is stale. `*` and `imgui` lines serve the other scan too.
    stale = [a for a, n in zip(res["allow"], res["used"]) if n == 0 and a[1] in FLOW_SURFACES]
    out += ["error: allowlist line matches no hit: %s %s %s" % (a[0], a[1], a[2]) for a in stale]
    out += ["error: allowlist line %d is malformed (needs `<surface|*> <target> -- <reason>`)" % n
            for n in res["malformed"]]
    empty = [s for s in FLOW_SURFACES if res["surfaces"][s]["files"] == 0]
    out += ["error: the %s surface read no file (a folder was renamed, or --root is wrong)" % s for s in empty]
    # Each scanned folder and glob must read a file of its own: a surface that still reads src/ui reads 183 files
    # after the session files or the world boot were renamed away.
    gone = [k for k, n in sorted(res.get("entries", {}).items()) if n == 0]
    out += ["error: the %s surface read no file under %s (%s): renamed or moved?" % k for k in gone]
    for s in FLOW_SURFACES:
        r = res["surfaces"][s]
        out.append("  %-7s %3d file(s)  %4d hit(s)  %4d allowed  %3d waived"
                   % (s, r["files"], len(r["hits"]), len(r["allowed"]), len(r["waived"])))
    code = 1 if (res["errors"] or stale or res["malformed"] or empty or gone) else (2 if total > GATED_COUNT else 0)
    out.append("l10n_raw -> exit %d" % code)
    return "\n".join(out), code


# ---- the selftest -----------------------------------------------------------------------------------------------

def fixture(name):
    text = (FIXTURES / name).read_text(encoding="utf-8")
    path = re.search(r"^// fixture-path: (\S+)", text, re.M)
    expect = re.search(r"^// expect: (\S+) (\d+)", text, re.M)
    return (path.group(1) if path else "fixture/" + name), text, ((expect.group(1), int(expect.group(2))) if expect else None)


def selftest():
    failures = []
    for surf in FLOW_SURFACES:
        for kind in ("pos", "neg"):
            name = "raw_string_%s_%s.cpp" % (surf, kind)
            try:
                rel, text, expect = fixture(name)
            except OSError:
                failures.append("%s: fixture missing" % name)
                continue
            hits, _ = flow_hits(rel, text, (surf,))
            got = sum(1 for h in hits if h["surface"] == surf)
            if kind == "pos" and (not expect or expect[0] != "raw-string" or got != expect[1]):
                failures.append("%s: %s hits %d, expected %s" % (name, surf, got, expect))
            elif kind == "neg" and got != 0:
                failures.append("%s: %s hits %d, expected none" % (name, surf, got))
    allow = load_allow("Allow: native src/*/a.cpp -- why\nAllowText: feed JOIN -- OPEN -- a cue\nAllow: bogus x -- no\n"
                       "AllowText: * Title -- id\n")
    probe = {"surface": "native", "file": "src/votv/a.cpp", "lit": "x"}
    if len(allow) != 3 or not allowed_by(allow, probe) or allowed_by(allow, dict(probe, surface="feed")):
        failures.append("the allowlist: a file glob reads wrong (%d lines)" % len(allow))
    if not allowed_by(allow, {"surface": "feed", "file": "z.cpp", "lit": "JOIN -- OPEN"}) or \
            allowed_by(allow, {"surface": "feed", "file": "z.cpp", "lit": "JOIN"}) or \
            not allowed_by(allow, {"surface": "imgui", "file": "z.cpp", "lit": " Title "}):
        failures.append("the allowlist: AllowText reads wrong (a literal holding ' -- ', the * surface, trimming)")
    # an inline waiver on the line, or on a comment-only line above it, turns a hit into a waived one
    hits, waived = flow_hits("x.cpp", 'void F() {\n  // deslop: allow raw-string -- a cue\n'
                             '  chat_feed::Push("Hello there", k);\n'
                             '  chat_feed::Push("Hello again", k);  // deslop: allow raw-string -- another\n'
                             '  chat_feed::Push("Hello third", k);\n}\n', ("feed",))
    if len(hits) != 1 or len(waived) != 2:
        failures.append("inline waivers: %d hits, %d waived, expected 1 and 2" % (len(hits), len(waived)))
    # a gate that reads nothing, or an allowlist that names nothing, is not a clean gate
    if malformed_allow("Allow: native a.cpp no reason\nAllow: bogus x -- r\nAllowText: feed ok -- r\n# Allow: note\n") != [1, 2]:
        failures.append("the allowlist: a malformed line is not reported")
    if render(run_scan(HERE / "no_such_tree", ""))[1] != 1:
        failures.append("a root with no source folders must exit 1, not read as clean")
    probe_res = {"surfaces": {s: {"files": 1, "hits": [], "allowed": [], "waived": []} for s in FLOW_SURFACES},
                 "errors": [], "allow": [("Allow", "native", "x/*", "why"), ("Allow", "*", "y/*", "why")],
                 "used": [0, 0], "malformed": []}
    if render(probe_res)[1] != 1:
        failures.append("an allowlist line that matches nothing must exit 1")
    probe_res["used"] = [1, 0]
    if render(probe_res)[1] != 0:
        failures.append("a `*` line is judged by the other scan too, and a used line is not stale")
    probe_res["entries"] = {("native", "src/ui/", "*.cpp"): 183, ("native", "src/harness/", "world_boot.cpp"): 0}
    if render(probe_res)[1] != 1:
        failures.append("a scanned folder that yields no file must exit 1 even when its surface reads others")
    return failures, ("l10n_raw selftest: %s (3 surfaces x pos+neg, allowlist, inline waivers, empty and stale reads)"
                      % ("FAIL" if failures else "PASS"))


def main(argv):
    root, allow_path, only_selftest = ROOT, DEFAULT_ALLOW, False
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--selftest":
            only_selftest = True
        elif a in ("--root", "--allow") and i + 1 < len(argv):
            if a == "--root":
                root = pathlib.Path(argv[i + 1])
            else:
                allow_path = pathlib.Path(argv[i + 1])
            i += 1
        else:
            print("usage: l10n_raw.py [--selftest] [--root <tree>] [--allow <file>]", file=sys.stderr)
            return 1
        i += 1
    failures, summary = selftest()
    if only_selftest or failures:
        for f in failures:
            print("FAIL " + f)
        print(summary)
        return 1 if failures else 0
    try:
        allow_text = allow_path.read_text(encoding="utf-8")
    except OSError as e:
        print("l10n_raw: cannot read the allowlist %s: %s" % (allow_path, e), file=sys.stderr)
        return 1
    text, code = render(run_scan(root, allow_text))
    print(text)
    print(summary)
    return code


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

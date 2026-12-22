#!/usr/bin/env python3
"""settings_rows_gate -- every row the registry places in Settings has its control in the game's
Settings screen, and every control there names a row placed in Settings.

WHY THIS EXISTS. Every product row of the registry says where a player changes it (CFG_PLACE, or
CFG_FILE_ONLY with its reason), and the compiler holds that each row says something. It cannot hold
that the screen agrees: the mod's sections of the game's Settings draw exactly the rows that
mod_settings_rows.inc lists as MS_* lines. A row placed in Settings with no line reaches no screen,
and nothing would say so: a player would find it only by reading the registry. A line for a row
placed elsewhere offers a setting in a place its own definition denies.

A server rule (a row with kRowServer and a CFG_LABEL) is drawn by an MS_SERVER_CHECK / _ENUM /
_METRES / _PICK / _TEXT line, which takes label and description from the registry and writes through
the server-row path, so for those rows the kind of line is held too.

WHAT IT HOLDS:

  1. A row placed Settings has at least one MS_* line, and a row with an MS_* line is placed Settings.
  2. Every labelled server rule placed Settings has exactly one MS_SERVER_* line, every MS_SERVER_*
     line names a rule of that kind, and a row appears on one such line only.
  3. The reads were not empty (a wrong path would otherwise pass for "no rows, no lines").

    python .github/ci/settings_rows_gate.py [--root <tree>]
"""
import argparse
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]

REGISTRY_DIR = pathlib.Path("src/votv-coop/include/coop/config")
REGISTRY_FILES = "config_registry_rows*.inc"
TABLE = pathlib.Path("src/votv-coop/include/ui/mod_settings/mod_settings_rows.inc")

FLAGS = re.compile(r"CFG_ROWFLAGS\(\s*(\w+)\s*,([^)]*)\)")
LABEL = re.compile(r"CFG_LABEL\(\s*(\w+)\s*,")
PLACE = re.compile(r"CFG_PLACE\(\s*(\w+)\s*,\s*(\w+)\s*\)")
# A line of the screen's table that draws a row: every MS_* macro but the section's own, whose first
# argument is a section's name.
LINE = re.compile(r"^\s*MS_(?!SECTION\b)\w+\(\s*(\w+)\s*,", re.MULTILINE)
SERVER_LINE = re.compile(r"\bMS_SERVER_(?:CHECK|ENUM|METRES|PICK|TEXT)\(\s*(\w+)\s*,")


def code_of(path):
    """The text of `path` without its comment lines (//) and its preprocessor lines (#): a row list defines the
    annotation macros it uses, and such a definition names no row."""
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    return "\n".join(ln for ln in lines if not ln.lstrip().startswith(("//", "#")))


def registry(root):
    """(the rows placed Settings, the labelled server rules) as sets of row identifiers."""
    server, labelled, settings = set(), set(), set()
    for path in sorted((root / REGISTRY_DIR).glob(REGISTRY_FILES)):
        text = code_of(path)
        for m in FLAGS.finditer(text):
            if "kRowServer" in m.group(2):
                server.add(m.group(1))
        labelled.update(m.group(1) for m in LABEL.finditer(text))
        settings.update(m.group(1) for m in PLACE.finditer(text) if m.group(2) == "Settings")
    return settings, server & labelled


def problems(root):
    settings, rules = registry(root)
    table = code_of(root / TABLE)
    drawn = set(LINE.findall(table))
    server_lines = SERVER_LINE.findall(table)  # a repeat stays a repeat
    expected = rules & settings
    out = []
    if not settings or not drawn or not expected:
        out.append("an empty read: {} rows placed Settings, {} rows with a line, {} labelled server rules (the gate "
                   "read the wrong tree)".format(len(settings), len(drawn), len(expected)))
    for row in sorted(settings - drawn):
        out.append("{}: placed Settings with no MS_* line in {}".format(row, TABLE.as_posix()))
    for row in sorted(drawn - settings):
        out.append("{}: an MS_* line for a row that is not placed Settings".format(row))
    for row in sorted(expected - set(server_lines)):
        out.append("{}: a labelled server rule placed Settings with no MS_SERVER_* line".format(row))
    for row in sorted(set(server_lines) - expected):
        out.append("{}: an MS_SERVER_* line for a row that is not a labelled server rule placed Settings".format(row))
    for row in sorted({r for r in server_lines if server_lines.count(r) > 1}):
        out.append("{}: more than one MS_SERVER_* line".format(row))
    return out, len(settings), len(expected)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", type=pathlib.Path, default=ROOT)
    root = ap.parse_args().root.resolve()
    found, n_settings, n_rules = problems(root)
    for line in found:
        print("  " + line)
    if found:
        print("settings_rows_gate: FAIL ({} problem(s))".format(len(found)))
        return 1
    print("settings_rows_gate: PASS ({} rows placed Settings, {} of them labelled server rules)".format(
        n_settings, n_rules))
    return 0


if __name__ == "__main__":
    sys.exit(main())

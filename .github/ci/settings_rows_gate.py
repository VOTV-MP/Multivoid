#!/usr/bin/env python3
"""settings_rows_gate -- every product row of the registry says where a player changes it, every row
placed in Settings has its control in the game's Settings screen, and every control there names a row
placed in Settings. An act, folder, fact or meter line (MS_ACTION, MS_PLACE, MS_INFO, MS_METER) stands on no row and names none, and
so do a rule kept outside the config and its act (MS_SERVER_OWNED, MS_SERVER_ACTION).

WHY THIS EXISTS. Every product row of the registry says where a player changes it (CFG_PLACE, or
CFG_FILE_ONLY with its reason; a result row, kRowResult, which the mod alone writes, says neither). The compiler refuses a row that says nothing, but CI compiles nothing
on a push, so the gate holds that too. The compiler cannot hold
that the screen agrees: the mod's sections of the game's Settings draw exactly the rows that
mod_settings_rows.inc lists as MS_* lines. A row placed in Settings with no line reaches no screen,
and nothing would say so: a player would find it only by reading the registry. A line for a row
placed elsewhere offers a setting in a place its own definition denies.

A server rule (a row with kRowServer and a CFG_LABEL) is drawn by an MS_SERVER_CHECK / _ENUM /
_METRES / _PICK / _TEXT / _NUMBER line, which takes label and description from the registry and writes through
the server-row path, so for those rows the kind of line is held too.

WHAT IT HOLDS:

  1. A row placed Settings has at least one MS_* line, and a row with an MS_* line is placed Settings.
  2. Every labelled server rule placed Settings has exactly one MS_SERVER_* line, every MS_SERVER_*
     line names a rule of that kind, and a row appears on one such line only.
     An MS_ACTION, MS_PLACE, MS_INFO, MS_METER, MS_SERVER_OWNED or MS_SERVER_ACTION line is no control of a row, and its name is
     no row's.
  3. Every product row but a result row has a CFG_PLACE or a CFG_FILE_ONLY line. A dev row needs neither: a row of a
     config_registry_rows_dev*.inc file, of the list's dev block, or scoped Dev.
  4. The reads were not empty (a wrong path would otherwise pass for "no rows, no lines").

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
DEV_FILE_PREFIX = "config_registry_rows_dev"
TABLE = pathlib.Path("src/votv-coop/include/ui/mod_settings/mod_settings_rows.inc")

FLAGS = re.compile(r"CFG_ROWFLAGS\(\s*(\w+)\s*,([^)]*)\)")
LABEL = re.compile(r"CFG_LABEL\(\s*(\w+)\s*,")
PLACE = re.compile(r"CFG_PLACE\(\s*(\w+)\s*,\s*(\w+)\s*\)")
FILE_ONLY = re.compile(r"CFG_FILE_ONLY\(\s*(\w+)\s*,")
# A line that declares a row: one macro per kind of row. The other CFG_* macros mark a row declared above.
ROW = re.compile(r"^\s*CFG_(?:FLAG|INT|FLOAT|ENUM|ENUM_FAILCLOSED|STRING|IDENTITY)\(\s*(\w+)\s*,", re.MULTILINE)
DEV_SCOPE = re.compile(r"CFG_SCOPE\(\s*(\w+)\s*,\s*Dev\s*\)")
DEV_BLOCK = re.compile(r"^CFG_DEV_DEFAULT_SCOPE\b.*?^CFG_DEV_END\b", re.MULTILINE | re.DOTALL)
# A line of the screen's table that draws a row: every MS_* macro but the section's own, whose first argument is a section's
# name, and the lines that stand on no config row (acts, facts, meters, and a rule kept outside the config), whose first
# argument is their own name and no row's.
NO_ROW = r"(?:ACTION|PLACE|INFO|METER|SERVER_OWNED|SERVER_ACTION)"
LINE = re.compile(r"^\s*MS_(?!SECTION\b|" + NO_ROW + r"\b)\w+\(\s*(\w+)\s*,", re.MULTILINE)
NO_ROW_LINE = re.compile(r"^\s*MS_" + NO_ROW + r"\(\s*(\w+)\s*,", re.MULTILINE)
SERVER_LINE = re.compile(r"\bMS_SERVER_(?:CHECK|ENUM|METRES|PICK|TEXT|NUMBER)\(\s*(\w+)\s*,")


def code_of(path):
    """The text of `path` without its comment lines (//) and its preprocessor lines (#): a row list defines the
    annotation macros it uses, and such a definition names no row."""
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    return "\n".join(ln for ln in lines if not ln.lstrip().startswith(("//", "#")))


def registry(root):
    """(the rows placed Settings, the labelled server rules, the product rows, the product rows that say no place,
    every row) as sets of row identifiers."""
    server, labelled, settings, result = set(), set(), set(), set()
    product, dev, said, every = set(), set(), set(), set()
    for path in sorted((root / REGISTRY_DIR).glob(REGISTRY_FILES)):
        text = code_of(path)
        for m in FLAGS.finditer(text):
            if "kRowServer" in m.group(2):
                server.add(m.group(1))
            if "kRowResult" in m.group(2):
                result.add(m.group(1))
        labelled.update(m.group(1) for m in LABEL.finditer(text))
        settings.update(m.group(1) for m in PLACE.finditer(text) if m.group(2) == "Settings")
        said.update(m.group(1) for m in PLACE.finditer(text))
        said.update(FILE_ONLY.findall(text))
        dev.update(DEV_SCOPE.findall(text))
        every.update(ROW.findall(text))
        if not path.name.startswith(DEV_FILE_PREFIX):
            product.update(ROW.findall(DEV_BLOCK.sub("", text)))
    product -= dev | result
    return settings, server & labelled, product, product - said, every


def problems(root):
    settings, rules, product, unplaced, every = registry(root)
    table = code_of(root / TABLE)
    drawn = set(LINE.findall(table))
    server_lines = SERVER_LINE.findall(table)  # a repeat stays a repeat
    expected = rules & settings
    out = []
    if not settings or not drawn or not expected or not product:
        out.append("an empty read: {} product rows, {} rows placed Settings, {} rows with a line, {} labelled server rules "
                   "(the gate read the wrong tree)".format(len(product), len(settings), len(drawn), len(expected)))
    for name in sorted(set(NO_ROW_LINE.findall(table)) & every):
        out.append("{}: a line of no config row (an act, fact, meter or a rule kept outside the config) named as a config "
                   "row".format(name))
    for row in sorted(unplaced):
        out.append("{}: a product row with neither CFG_PLACE nor CFG_FILE_ONLY".format(row))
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
    return out, len(product), len(settings), len(expected)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", type=pathlib.Path, default=ROOT)
    root = ap.parse_args().root.resolve()
    found, n_product, n_settings, n_rules = problems(root)
    for line in found:
        print("  " + line)
    if found:
        print("settings_rows_gate: FAIL ({} problem(s))".format(len(found)))
        return 1
    print("settings_rows_gate: PASS ({} product rows, {} of them placed Settings, {} of those labelled server rules)"
          .format(n_product, n_settings, n_rules))
    return 0


if __name__ == "__main__":
    sys.exit(main())

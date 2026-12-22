#!/usr/bin/env python3
"""server_rows_gate -- every labelled server rule of the registry has its control in the game's
Settings screen, and every control of that section names such a rule.

WHY THIS EXISTS. A server rule (a registry row with kRowServer) that carries a label (CFG_LABEL) is a
rule the host is meant to change from a screen. Settings > Multiplayer: Server draws exactly the rows
that mod_settings_rows.inc lists as MS_SERVER_CHECK / _ENUM / _METRES / _PICK / _TEXT, taking label and
description from the registry. A new labelled server rule with no line there would reach no screen
at all, and nothing would say so: the host would find it only by reading the registry. The reverse
is as wrong: a line that names a row the registry does not label as a server rule would draw a
control that writes through the server-row path for a row it must never reach.

WHAT IT HOLDS:

  1. Every row that has CFG_ROWFLAGS with kRowServer and a CFG_LABEL has exactly one MS_SERVER_* line.
  2. Every MS_SERVER_* line names a row of that kind, and a row appears on one line only.
  3. The registry read was not empty (a wrong path would otherwise pass for "no rules, no lines").

A server row without a CFG_LABEL has no screen row, and is set by /set alone, on purpose.

    python .github/ci/server_rows_gate.py [--root <tree>]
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
LINE = re.compile(r"\bMS_SERVER_(?:CHECK|ENUM|METRES|PICK|TEXT)\(\s*(\w+)\s*,")


def code_of(path):
    """The text of `path` without its comment lines (a line that starts with //)."""
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    return "\n".join(ln for ln in lines if not ln.lstrip().startswith("//"))


def labelled_server_rows(root):
    """The identifiers of the rows that are server rules with a label."""
    server, labelled = set(), set()
    for path in sorted((root / REGISTRY_DIR).glob(REGISTRY_FILES)):
        text = code_of(path)
        for m in FLAGS.finditer(text):
            if "kRowServer" in m.group(2):
                server.add(m.group(1))
        labelled.update(m.group(1) for m in LABEL.finditer(text))
    return server & labelled


def table_rows(root):
    """The identifiers of the MS_SERVER_* lines, in order (a repeat stays a repeat)."""
    return LINE.findall(code_of(root / TABLE))


def problems(root):
    expected = labelled_server_rows(root)
    found = table_rows(root)
    out = []
    if not expected:
        out.append("no labelled server row was read from {}/{} (the gate read the wrong tree)".format(
            REGISTRY_DIR.as_posix(), REGISTRY_FILES))
    for row in sorted(expected - set(found)):
        out.append("{}: a labelled server rule with no MS_SERVER_* line in {}".format(row, TABLE.as_posix()))
    for row in sorted(set(found) - expected):
        out.append("{}: an MS_SERVER_* line for a row that is not a labelled server rule".format(row))
    for row in sorted({r for r in found if found.count(r) > 1}):
        out.append("{}: more than one MS_SERVER_* line".format(row))
    return out, len(expected), len(found)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", type=pathlib.Path, default=ROOT)
    root = ap.parse_args().root.resolve()
    found, n_rules, n_lines = problems(root)
    for line in found:
        print("  " + line)
    if found:
        print("server_rows_gate: FAIL ({} problem(s))".format(len(found)))
        return 1
    print("server_rows_gate: PASS ({} labelled server rules, {} control lines)".format(n_rules, n_lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())

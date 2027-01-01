#!/usr/bin/env python3
"""settings_rows_gate_drill -- show .github/ci/settings_rows_gate.py RED before trusting it green.

The gate reads the registry's row lists and the settings table. This drill copies the files the gate
reads into a throwaway tree, requires the gate to PASS it, and then breaks one thing per tree: a
control line removed, a line for a row that is no server rule, a line written twice, a new labelled
server rule with no line, an unlabelled server rule that must NOT be asked for a line, a Settings
place with no line, a line for a row with no place, a product row that says no place, and a fact or meter
line named as a row (an act, meter or outside-the-config rule line with a name of its own must stay GREEN). Every
mutant must turn the gate RED for the reason it is about (the unlabelled rule must stay GREEN).

Each tree has its own folder under the work directory and is written afresh on every run.

    python .github/ci/settings_rows_gate_drill.py [--work <dir>]
"""
import argparse
import pathlib
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
GATE = HERE / "settings_rows_gate.py"

sys.path.insert(0, str(HERE))
import settings_rows_gate as gate  # noqa: E402  (the paths the gate reads are the files it needs)

REGISTRY = gate.REGISTRY_DIR / "config_registry_rows.inc"
HAUNTS = gate.REGISTRY_DIR / "config_registry_rows_haunts.inc"  # the other file of product rows

# (name, file, old text, new text, exit code the gate must give, text its output must carry)
MUTANTS = [
    ("a control line removed", gate.TABLE,
     "MS_SERVER_CHECK(net_hunger_shared, kCoopRules)\n", "", 1,
     "net_hunger_shared: a labelled server rule placed Settings with no MS_SERVER_* line"),
    ("a line for a row that is no server rule", gate.TABLE,
     "MS_SERVER_CHECK(net_hunger_shared, kCoopRules)\n",
     "MS_SERVER_CHECK(net_hunger_shared, kCoopRules)\nMS_SERVER_CHECK(ui_chat_size, kCoopRules)\n", 1,
     "ui_chat_size: an MS_SERVER_* line for a row that is not a labelled server rule"),
    ("a line written twice", gate.TABLE,
     "MS_SERVER_CHECK(net_hunger_shared, kCoopRules)\n",
     "MS_SERVER_CHECK(net_hunger_shared, kCoopRules)\nMS_SERVER_CHECK(net_hunger_shared, kCoopRules)\n", 1,
     "net_hunger_shared: more than one MS_SERVER_* line"),
]


def plant(tree):
    for rel in (gate.TABLE, REGISTRY, HAUNTS):
        dest = tree / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / rel, dest)


def run_gate(tree):
    return subprocess.run([sys.executable, str(GATE), "--root", str(tree)], capture_output=True,
                          text=True, encoding="utf-8", errors="replace")


def mutate(tree, rel, old, new):
    path = tree / rel
    text = path.read_text(encoding="utf-8", errors="replace")
    if old not in text:
        return "anchor {!r} is not in {}".format(old, rel)
    path.write_text(text.replace(old, new, 1), encoding="utf-8", newline="")
    return None


def extra_mutants():
    """The arms that need text appended, not swapped, as (name, file, text, exit code, output): a new labelled
    server rule (RED), an unlabelled one (GREEN), a Settings place with no line, a line with no place and a product
    row that says no place (all RED)."""
    labelled = ("CFG_FLAG(drill_rule, \"drill.rule\", \"net\", false, nullptr, \"x\")\n"
                "CFG_ROWFLAGS(drill_rule, kRowServer | kRowLive)\n"
                "CFG_LABEL(drill_rule, \"Drill rule\")\n"
                "CFG_PLACE(drill_rule, Settings)\n")
    unlabelled = ("CFG_FLAG(drill_rule, \"drill.rule\", \"net\", false, nullptr, \"x\")\n"
                  "CFG_ROWFLAGS(drill_rule, kRowServer | kRowLive)\n"
                  "CFG_FILE_ONLY(drill_rule, \"the drill's\")\n")
    placed = ("CFG_FLAG(drill_place, \"drill.place\", \"ui\", false, nullptr, \"x\")\n"
              "CFG_PLACE(drill_place, Settings)\n")
    unplaced = "MS_CHECK(drill_unplaced, kProfile, \"x\", \"x\")\n"
    nowhere = ("CFG_FLAG(drill_nowhere, \"drill.nowhere\", \"ui\", false, nullptr, \"x\")\n"
               "CFG_SCOPE(drill_nowhere, Machine)\n")
    act = "MS_ACTION(drill_act, kProfile, \"x\", \"x\", \"x\", drill_press)\n"
    fact = "MS_INFO(nick_color, kProfile, \"x\", \"x\", drill_read)\n"
    meter = "MS_METER(drill_meter, kProfile, \"x\", \"x\", 0.0, 1.0, drill_read, drill_shown)\n"
    meter_as_row = "MS_METER(nick_color, kProfile, \"x\", \"x\", 0.0, 1.0, drill_read, drill_shown)\n"
    owned = "MS_SERVER_OWNED(drill_owned, kProfile, \"x\", \"x\", drill_options, drill_read, drill_write)\n"
    owned_as_row = "MS_SERVER_OWNED(nick_color, kProfile, \"x\", \"x\", drill_options, drill_read, drill_write)\n"
    server_act = "MS_SERVER_ACTION(drill_server_act, kProfile, \"x\", \"x\", \"x\", drill_press)\n"
    named = "nick_color: a line of no config row"
    return [("an act line needs no place", gate.TABLE, act, 0, "PASS"),
            ("a rule kept outside the config needs no place", gate.TABLE, owned, 0, "PASS"),
            ("a rule kept outside the config named as a row", gate.TABLE, owned_as_row, 1, named),
            ("an act of the host's needs no place", gate.TABLE, server_act, 0, "PASS"),
            ("a fact line named as a row", gate.TABLE, fact, 1, named),
            ("a meter line needs no place", gate.TABLE, meter, 0, "PASS"),
            ("a meter line named as a row", gate.TABLE, meter_as_row, 1, named),
            ("a new labelled server rule with no line", REGISTRY, labelled, 1,
             "drill_rule: a labelled server rule placed Settings with no MS_SERVER_* line"),
            ("an unlabelled server rule needs no line", REGISTRY, unlabelled, 0, "PASS"),
            ("a Settings place with no line", REGISTRY, placed, 1, "drill_place: placed Settings with no MS_* line"),
            ("a line with no place", gate.TABLE, unplaced, 1,
             "drill_unplaced: an MS_* line for a row that is not placed Settings"),
            ("a product row with no place", REGISTRY, nowhere, 1,
             "drill_nowhere: a product row with neither CFG_PLACE nor CFG_FILE_ONLY")]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", type=pathlib.Path, default=ROOT / "ignore_folder" / "gate-fixture-settings-rows",
                    help="where the throwaway trees are written (default: the git-ignored folder)")
    work = ap.parse_args().work.resolve()
    bad = []
    total = 0

    clean = work / "clean"
    plant(clean)
    r = run_gate(clean)
    total += 1
    ok = r.returncode == 0
    print("  {} the unmutated tree passes{}".format("PASS" if ok else "FAIL",
                                                    "" if ok else " -- " + r.stdout.strip()[-300:]))
    if not ok:
        bad.append("the clean tree")

    for i, (name, rel, old, new, code, fragment) in enumerate(MUTANTS):
        tree = work / "mutant{}".format(i)
        plant(tree)
        problem = mutate(tree, rel, old, new)
        total += 1
        if problem:
            print("  FAIL {} -- {}".format(name, problem))
            bad.append(name)
            continue
        r = run_gate(tree)
        ok = r.returncode == code and fragment in r.stdout
        print("  {} {}{}".format("PASS" if ok else "FAIL", name,
                                 "" if ok else " -- exit {}, {}".format(
                                     r.returncode, r.stdout.strip().splitlines()[-1:] or "no output")))
        if not ok:
            bad.append(name)

    for j, (name, rel, text, code, fragment) in enumerate(extra_mutants()):
        tree = work / "extra{}".format(j)
        plant(tree)
        path = tree / rel
        path.write_text(path.read_text(encoding="utf-8", errors="replace") + "\n" + text,
                        encoding="utf-8", newline="")
        total += 1
        r = run_gate(tree)
        ok = r.returncode == code and fragment in r.stdout
        print("  {} {}{}".format("PASS" if ok else "FAIL", name,
                                 "" if ok else " -- exit {}, {}".format(
                                     r.returncode, r.stdout.strip().splitlines()[-1:] or "no output")))
        if not ok:
            bad.append(name)

    if bad:
        print("settings_rows_gate_drill: {} of {} arms did not behave: {}".format(len(bad), total, "; ".join(bad)))
        return 1
    print("settings_rows_gate_drill: ALL {} arms behave, the clean tree PASSes".format(total))
    return 0


if __name__ == "__main__":
    sys.exit(main())

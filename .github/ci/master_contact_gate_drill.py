#!/usr/bin/env python3
"""master_contact_gate_drill -- show .github/ci/master_contact_gate.py RED before trusting it green.

The gate reads a tree of sources. This drill copies the files the gate names into a throwaway
tree, requires the gate to PASS it, and then breaks one thing per tree: a way out the gate lists
(WinHttp*, a name resolver, a new HTTP caller) added where it is not allowed, and each of the three
refusal calls removed from the file that must make it. Every one of those trees must turn the gate
RED, for the reason the mutant is about.

Each tree has its own folder under the work directory and is written afresh on every run (files are
overwritten, none is removed), so a mutant of one run can never leak into the clean tree of the next.

    python .github/ci/master_contact_gate_drill.py [--work <dir>]
"""
import argparse
import pathlib
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
GATE = HERE / "master_contact_gate.py"
SRC = ROOT / "src" / "votv-coop" / "src"

sys.path.insert(0, str(HERE))
import master_contact_gate as gate  # noqa: E402  (the constants the gate holds are the files it needs)

NEEDED = sorted({*gate.ALLOWED_HTTP, *gate.ALLOWED_RAW_CONNECT, *gate.ALLOWED_ICE_CONFIG,
                 *gate.PRESENT_CALLS, gate.SIGNALING_CLIENT, gate.SIGNALING_RESOLVE,
                 gate.REFRESH_CALLER, *(d for _p, d, _c in gate.PLAYER_TRIGGERED.values())})

# (name, file, how, the text the gate's FAIL line must carry)
#   ("append", s): s is added to the end of the (copied) file;
#   ("write", s): the file is written as s, so a new file is the same on every run;
#   ("swap", old, new): every `old` becomes `new`.
MUTANTS = [
    ("WinHttpOpen( called in lobby_client.cpp", "coop/net/lobby_client.cpp",
     ("append", "\nvoid MutantOut() { ::WinHttpOpen(nullptr, 0, nullptr, nullptr, 0); }\n"),
     "lobby_client.cpp: calls WinHttp*"),
    ("getaddrinfo( called in lobby_find.cpp", "coop/net/lobby_find.cpp",
     ("append", "\nvoid MutantResolve() { getaddrinfo(\"h\", \"1\", nullptr, nullptr); }\n"),
     "lobby_find.cpp: calls getaddrinfo"),
    ("MayContact( removed from http_client.cpp", "coop/net/http_client.cpp",
     ("swap", "online_services::MayContact(", "online_services::Maybe("),
     "http_client.cpp: no longer calls online_services::MayContact("),
    ("MayContact( removed from signaling_resolve.cpp", "coop/net/signaling_resolve.cpp",
     ("swap", "online_services::MayContact(", "online_services::Maybe("),
     "signaling_resolve.cpp: no longer calls online_services::MayContact("),
    ("MayContact( removed from lobby_create.cpp", "coop/net/lobby_create.cpp",
     ("swap", "online_services::MayContact(", "online_services::Maybe("),
     "lobby_create.cpp: no longer calls online_services::MayContact("),
    ("On( removed from master_slots.cpp", "coop/net/master_slots.cpp",
     ("swap", "online_services::On(", "online_services::Maybe("),
     "master_slots.cpp: no longer calls online_services::On("),
    ("a new file asks /v1/new through http::Request", "coop/net/rogue.cpp",
     ("write", "void Rogue() { http::Request({\"rogue\"}, url, \"/v1/new\", \"GET\"); }\n"),
     "rogue.cpp: calls the master (/v1/new)"),
    ("a second caller of relay_ping::Measure(", "coop/net/lobby_client.cpp",
     ("append", "\nvoid MutantPing() { relay_ping::Measure({}, false, {}); }\n"),
     "relay_ping::Measure callers are"),
]


def plant(tree, mutant=None):
    """Copy every needed source into `tree`, then apply `mutant` to it."""
    for rel in NEEDED:
        dest = tree / "src" / "votv-coop" / "src" / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(SRC / rel, dest)
    if mutant is None:
        return None
    _name, rel, how, _fragment = mutant
    path = tree / "src" / "votv-coop" / "src" / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    if how[0] == "write":
        path.write_text(how[1], encoding="utf-8", newline="")
        return None
    if how[0] == "append":
        path.write_text(path.read_text(encoding="utf-8", errors="replace") + how[1],
                        encoding="utf-8", newline="")
        return None
    text = path.read_text(encoding="utf-8", errors="replace")
    if how[1] not in text:
        return "anchor {!r} is not in {}".format(how[1], rel)
    path.write_text(text.replace(how[1], how[2]), encoding="utf-8", newline="")
    return None


def run_gate(tree):
    return subprocess.run([sys.executable, str(GATE), "--root", str(tree)], capture_output=True,
                          text=True, encoding="utf-8", errors="replace")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", type=pathlib.Path, default=ROOT / "ignore_folder" / "gate-fixture",
                    help="where the throwaway trees are written (default: the git-ignored folder)")
    work = ap.parse_args().work.resolve()
    bad = []

    clean = work / "clean"
    plant(clean)
    r = run_gate(clean)
    ok = r.returncode == 0
    print("  {} the unmutated tree passes{}".format("PASS" if ok else "FAIL",
                                                    "" if ok else " -- " + r.stdout.strip()[-300:]))
    if not ok:
        bad.append("the clean tree")

    for i, mutant in enumerate(MUTANTS):
        name, _rel, _how, fragment = mutant
        tree = work / "mutant{}".format(i)
        problem = plant(tree, mutant)
        if problem:
            print("  FAIL {} -- {}".format(name, problem))
            bad.append(name)
            continue
        r = run_gate(tree)
        ok = r.returncode == 1 and fragment in r.stdout
        print("  {} {}{}".format("PASS" if ok else "FAIL", name,
                                 "" if ok else " -- exit {}, {}".format(
                                     r.returncode, r.stdout.strip().splitlines()[-1:] or "no output")))
        if not ok:
            bad.append(name)

    if bad:
        print("master_contact_gate_drill: {} of {} arms did not behave: {}".format(
            len(bad), len(MUTANTS) + 1, "; ".join(bad)))
        return 1
    print("master_contact_gate_drill: ALL {} mutants FAIL as designed, the clean tree PASSes".format(
        len(MUTANTS)))
    return 0


if __name__ == "__main__":
    sys.exit(main())

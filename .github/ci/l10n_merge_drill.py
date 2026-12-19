#!/usr/bin/env python3
"""l10n_merge_drill -- show l10n_pack.py's pack merge, counts and placeholder check, and l10n_pot.py's gate that
runs them, RED before trusting them.

Fixture packs, a fixture template and a fixture source tree are written under a work folder (default
ignore_folder/l10n_merge_drill, which git ignores; nothing is ever deleted, a fixture is overwritten in place). Each
arm states what must hold; the red ones are the placeholder mismatches the runtime refuses, the shape mismatch that
must be refused and a bad pack that must fail the gate's own exit, and the green ones beside them are the near-misses
the runtime accepts and the check must leave quiet.

    python .github/ci/l10n_merge_drill.py [--work <folder>]
"""
import argparse
import os
import pathlib
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import l10n_pack as pk  # noqa: E402

ROOT = pathlib.Path(HERE).resolve().parents[1]

TEMPLATE = '''# template
msgid ""
msgstr ""
"Project-Id-Version: Multivoid\\n"
"Plural-Forms: nplurals=INTEGER; plural=EXPRESSION;\\n"

#: a.cpp
msgid "Alpha"
msgstr ""

#: b.cpp c.cpp
#, c-format
msgid "Hello %s"
msgstr ""

#: a.cpp
msgctxt "button"
msgid "Alpha"
msgstr ""

#: d.cpp
#, c-format
msgid "%d thing"
msgid_plural "%d things"
msgstr[0] ""
msgstr[1] ""

#: e.cpp
msgid "Brand new"
msgstr ""

#: f.cpp
#, c-format
msgid "%1$s met %2$s"
msgstr ""
'''

PACK = '''# A pack header comment.
msgid ""
msgstr ""
"Project-Id-Version: Multivoid\\n"
"Language: ru\\n"
"Plural-Forms: nplurals=3; plural=(n%10==1 && n%100!=11 ? 0 : n%10>=2 && n%10<=4 && (n%100<10 || n%100>=20) ? 1 : 2);\\n"

#, c-format
#, fuzzy
msgid "Hello %s"
msgstr "\u041f\u0440\u0438\u0432\u0435\u0442 %s"

# a translator note
msgid "Alpha"
msgstr "\u0410\u043b\u044c\u0444\u0430"

msgid "Gone"
msgstr "\u0423\u0448\u043b\u043e"

#, c-format
msgid "%d thing"
msgid_plural "%d things"
msgstr[0] "%d \u0432\u0435\u0449\u044c"
msgstr[1] "%d \u0432\u0435\u0449\u0438"
'''

results = []


def arm(name, ok, detail=""):
    results.append(bool(ok))
    print("  %-4s %s%s" % ("ok" if ok else "FAIL", name, "" if ok or not detail else " -- " + str(detail)))


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


def pack_with(entries):
    """A one-header pack of nplurals=3 followed by the given entry text, written as a file's text."""
    return PACK.split("#, c-format\n#, fuzzy")[0] + entries


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", default=str(ROOT / "ignore_folder" / "l10n_merge_drill"))
    work = pathlib.Path(ap.parse_args().work)
    tpl, pack = work / "template.pot", work / "ru.po"
    write(tpl, TEMPLATE)
    write(pack, PACK)

    # ---- the merge ------------------------------------------------------------------------------------------
    head_before = pk.parse_po(PACK)[0]
    first = pk.merge_pack(pack, tpl)
    _, _, got = pk.parse_po(first)
    by = {(e["ctx"] or "", e["id"]): e for e in got}
    arm("every template entry and no other, in template order",
        [(e["ctx"] or "", e["id"]) for e in got]
        == [("", "Alpha"), ("", "Hello %s"), ("button", "Alpha"), ("", "%d thing"), ("", "Brand new"),
            ("", "%1$s met %2$s")])
    arm("an entry the template dropped is gone", "Gone" not in first)
    arm("the header block is kept as it was", pk.parse_po(first)[0] == head_before)
    arm("a translated entry keeps its msgstr and its translator comment",
        by[("", "Alpha")]["strs"] == ["\u0410\u043b\u044c\u0444\u0430"]
        and by[("", "Alpha")]["comments"] == ["# a translator note"])
    arm("a fuzzy flag is kept beside c-format", "#, fuzzy, c-format\nmsgid \"Hello %s\"" in first)
    arm("a fuzzy entry keeps its msgstr", by[("", "Hello %s")]["strs"] == ["\u041f\u0440\u0438\u0432\u0435\u0442 %s"])
    arm("references come from the template", by[("", "Hello %s")]["refs"] == ["b.cpp c.cpp"])
    arm("a new entry is empty", by[("", "Brand new")]["strs"] == [""] and by[("button", "Alpha")]["strs"] == [""])
    arm("a plural keeps its forms and gains the pack's third",
        by[("", "%d thing")]["strs"] == ["%d \u0432\u0435\u0449\u044c", "%d \u0432\u0435\u0449\u0438", ""])
    arm("the same msgid under another context is another entry", len(by) == 6)
    raw = pack.read_bytes()
    arm("UTF-8, LF, no BOM, a final newline",
        b"\r" not in raw and not raw.startswith(b"\xef\xbb\xbf") and raw.endswith(b"\n") and raw.decode("utf-8"))
    pk.merge_pack(pack, tpl)
    arm("a second merge changes nothing", pack.read_bytes() == raw)
    write(pack, "\ufeff" + PACK.replace("\n", "\r\n"))
    pk.merge_pack(pack, tpl)
    arm("a BOM and CRLF in the input leave the same bytes out", pack.read_bytes() == raw)

    # ---- comment blocks a blank line sets apart are kept ----------------------------------------------------
    apart = ('# Lang file\n# by X\n\nmsgid ""\nmsgstr ""\n"Plural-Forms: nplurals=3; plural=(n != 1);\\n"\n\n'
             '# ---- section ----\n\n# note\nmsgid "Alpha"\nmsgstr "A"\n')
    write(pack, apart)
    merged = pk.merge_pack(pack, tpl)
    arm("a comment block before the header is kept byte for byte", merged.startswith(
        '# Lang file\n# by X\n\nmsgid ""\nmsgstr ""\n'), merged[:80])
    arm("a free-standing comment block before an entry is kept byte for byte",
        '\n# ---- section ----\n\n# note\n#: a.cpp\nmsgid "Alpha"\nmsgstr "A"\n' in merged)
    pk.merge_pack(pack, tpl)
    arm("a pack with set-apart comment blocks merges idempotently", pack.read_text(encoding="utf-8") == merged)

    # ---- escapes: read as the runtime reads them, written back as escapes -----------------------------------
    def unq(token):
        try:
            return pk.unquote(token)
        except ValueError:
            return ValueError

    arm("octal and hex escapes decode like the runtime's reader",
        unq('"\\033[0m"') == "\x1b[0m" and unq('"\\101"') == "A" and unq('"\\x41"') == "A" and unq('"\\x4a1"') == ValueError
        and unq('"\\7"') == "\a")
    arm("an escape the runtime refuses is refused (value 0, above 377, no hex digit, unknown)",
        all(unq(t) == ValueError for t in ('"\\0"', '"\\x00"', '"\\400"', '"\\x"', '"\\q"')))
    text = "a\ag\bh\fi\vj\x1b\t\r\x7f\"\\k"
    arm("control characters are written as escapes", pk.quote(text) == '"a\\ag\\bh\\fi\\vj\\033\\t\\r\\177\\"\\\\k"',
        pk.quote(text))
    arm("a quote and unquote round trip keeps every character", pk.unquote(pk.quote(text)) == text)
    multi = "one\ntwo\x1b\n"
    arm("a multi-line text quotes to one string per line and joins back",
        pk.quote(multi) == '""\n"one\\n"\n"two\\033\\n"'
        and "".join(pk.unquote(s) for s in pk.quote(multi).split("\n")[1:]) == multi)
    write(pack, pack_with('msgid "Alpha"\nmsgstr "\\033[1m\\a\\x41"\n'))
    out_text = pk.merge_pack(pack, tpl)
    arm("a merge writes the escapes back and a second one changes nothing",
        'msgstr "\\033[1m\\aA"' in out_text and pk.merge_pack(pack, tpl) == out_text, out_text[-120:])

    # ---- the counts -----------------------------------------------------------------------------------------
    write(pack, first)
    line, _ = pk.pack_report(pack)
    arm("the counts line (a plural with an empty form is empty)",
        line == "l10n: ru: 1 reviewed / 1 fuzzy / 4 empty (of 6)", line)

    # ---- the placeholder check ------------------------------------------------------------------------------
    def problems(entries):
        p = work / "check.po"
        write(p, pack_with(entries))
        return pk.placeholder_problems(p)

    def refused(msgid, tr):
        return len(problems('msgid "%s"\nmsgstr "%s"\n' % (msgid, tr))) == 1

    def taken(msgid, tr):
        return problems('msgid "%s"\nmsgstr "%s"\n' % (msgid, tr)) == []

    bad = problems('#, c-format, fuzzy\nmsgid "Hello %s"\nmsgstr "x %d"\n')
    arm("a placeholder mismatch in a fuzzy entry FAILS, naming the pack, the msgid and both sets",
        len(bad) == 1 and "check.po" in bad[0] and "Hello %s" in bad[0] and "['%s']" in bad[0] and "['%d']" in bad[0],
        bad)
    arm("the same mismatch in a reviewed entry FAILS", len(problems('#, c-format\nmsgid "Hello %s"\nmsgstr "x %d"\n')) == 1)
    arm("a lost placeholder FAILS", len(problems('#, c-format\nmsgid "Hello %s"\nmsgstr "x"\n')) == 1)
    arm("an empty msgstr is not judged", problems('#, c-format\nmsgid "Hello %s"\nmsgstr ""\n') == [])
    arm("a matching entry passes", problems('#, c-format, fuzzy\nmsgid "Hello %s"\nmsgstr "x %s"\n') == [])
    arm("numbered placeholders may be reordered",
        problems('#, c-format\nmsgid "%1$s met %2$s"\nmsgstr "%2$s x %1$s"\n') == [])
    arm("an unnumbered translation of a numbered msgid passes when its types match in order",
        taken("%1$s met %2$d", "%s x %d") and taken("%1$s met %2$s", "%s x %s"))
    arm("a numbered translation of an unnumbered msgid FAILS (the runtime refuses it)",
        refused("Hello %s", "x %1$s"))
    # The runtime keys on the argument number and the type; each red below passed the old spelling comparison.
    arm("numbers swapped over different types FAIL", refused("%1$s met %2$d", "%1$d met %2$s"))
    arm("an unnumbered reorder of a numbered msgid FAILS", refused("%1$s met %2$d", "%d met %s"))
    arm("a reorder of unnumbered conversions of different types FAILS", refused("%s x %d", "%d x %s"))
    arm("a stray percent in a translation FAILS", refused("%s ok", "100% %s ok"))
    arm("a percent in the translation of a line with none FAILS", refused("Plain", "100%% sure"))
    arm("a translation the grammar refuses FAILS (a '%n')", refused("%s ok", "%s %n"))
    arm("a different length modifier FAILS", refused("%d items", "%ld items"))
    # ...and each green below failed it, though the runtime takes it.
    arm("%i for %d passes", taken("%d items", "%i items"))
    arm("a changed width passes", taken("%5d items", "%d items") and taken("%d items", "%5d items"))
    arm("a changed precision passes", taken("%.0f cm", "%.1f cm"))
    arm("a flag on %s passes", taken("%s ok", "%-10s ok"))
    arm("a literal percent is no conversion: dropped or kept, it passes",
        taken("%d%% done", "%d done") and taken("100%% sure", "100 sure") and taken("100%% sure", "100%% x"))
    plural = '#, c-format\nmsgid "%d thing"\nmsgid_plural "%d things"\n'
    arm("a plural form 0 may match the singular msgid",
        problems(plural + 'msgstr[0] "%d a"\nmsgstr[1] "%d b"\nmsgstr[2] "%d c"\n') == [])
    arm("a plural form without its placeholder FAILS, form named",
        len(problems(plural + 'msgstr[0] "%d a"\nmsgstr[1] "b"\nmsgstr[2] "%d c"\n')) == 1
        and "msgstr[1]" in problems(plural + 'msgstr[0] "%d a"\nmsgstr[1] "b"\nmsgstr[2] "%d c"\n')[0])

    # ---- the shape mismatch is refused ----------------------------------------------------------------------
    write(pack, pack_with('msgid "%d thing"\nmsgstr "x"\n'))
    try:
        pk.merge_pack(pack, tpl)
        shape_refused = False
    except SystemExit as e:
        shape_refused = "resolve it by hand" in str(e)
    arm("a translated singular that is a plural in the template is refused, not guessed", shape_refused)

    # ---- the command, on a fixture tree: the template, the merge, the gate's exit ---------------------------
    tree = work / "tree"
    mod = tree / "src" / "votv-coop"
    write(mod / "third_party" / "imgui" / "imgui.h", "IMGUI_API bool Button(const char* label);\n")
    write(mod / "src" / "ui" / "hud.cpp",
          'void F() { l10n::T("Hello %s"); l10n::T("%1$s met %2$d"); l10n::T("Plain"); }\n')

    def pot_cli(*args):
        r = subprocess.run([sys.executable, os.path.join(HERE, "l10n_pot.py"), "--root", str(tree)] + list(args),
                           capture_output=True, text=True, encoding="utf-8", errors="replace")
        return r.returncode, r.stdout + r.stderr

    rc, out = pot_cli()
    arm("the fixture tree's template is written", rc == 0 and (mod / "locale" / "multivoid.pot").is_file(), out)
    cli = mod / "locale" / "ru.po"
    write(cli, pack_with(""))
    want = len(pk.parse_po(pk.read_text(mod / "locale" / "multivoid.pot"))[2])
    rc, out = pot_cli("--merge", str(cli))
    once = cli.read_bytes()
    rc2, _ = pot_cli("--merge", str(cli))
    arm("--merge fills a header-only pack with every template entry, empty",
        rc == 0 and ("%d empty, of %d)" % (want, want)) in out, out)
    arm("--merge is idempotent", rc2 == 0 and cli.read_bytes() == once)

    write(cli, pack_with('#, c-format, fuzzy\nmsgid "Hello %s"\nmsgstr "x %d"\n'))
    rc, out = pot_cli("--check")
    arm("the gate's --check exits 1 on a pack whose draft the runtime would refuse, naming it",
        rc == 1 and "l10n_pot: FAIL" in out and "ru.po: msgid 'Hello %s'" in out, out)
    write(cli, pack_with('#, c-format, fuzzy\nmsgid "%1$s met %2$d"\nmsgstr "%1$d met %2$s"\n'))
    rc, out = pot_cli("--check")
    arm("the gate's --check exits 1 on swapped argument numbers", rc == 1 and "ru.po: msgid '%1$s met %2$d'" in out, out)
    write(cli, pack_with('#, c-format, fuzzy\nmsgid "Hello %s"\nmsgstr "x %-5s"\n'))
    rc, out = pot_cli("--check")
    arm("the gate's --check exits 0 and prints the counts on a pack the runtime takes",
        rc == 0 and "l10n_pot: PASS" in out and "l10n: ru: 0 reviewed / 1 fuzzy / 0 empty (of 1)" in out, out)

    # ---- --merge refuses a stale template ---------------------------------------------------------------------
    write(mod / "src" / "ui" / "hud.cpp",
          'void F() { l10n::T("Hello %s"); l10n::T("%1$s met %2$d"); l10n::T("Plain"); l10n::T("Added later"); }\n')
    before = cli.read_bytes()
    rc, out = pot_cli("--merge", str(cli))
    arm("--merge refuses while the template lacks a source string, and leaves the pack alone",
        rc != 0 and "template is stale" in out and cli.read_bytes() == before, out)

    bad_n = results.count(False)
    if bad_n:
        print("l10n_merge_drill: FAIL (%d of %d arms)" % (bad_n, len(results)))
        return 1
    print("l10n_merge_drill: ALL PASS (%d arms)" % len(results))
    return 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="replace")
    sys.exit(main())

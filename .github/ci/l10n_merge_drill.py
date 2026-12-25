#!/usr/bin/env python3
"""l10n_merge_drill -- show l10n_pack.py's pack merge, counts and placeholder check, and l10n_pot.py's gate that
runs them, RED before trusting them.

Fixture packs, a fixture template and a fixture source tree are written under a work folder (default
ignore_folder/l10n_merge_drill, which git ignores; nothing is ever deleted, a fixture is overwritten in place). Each
arm states what must hold; the red ones are the placeholder mismatches the runtime refuses, the shape mismatch that
must be refused and a bad pack that must fail the gate's own exit, and the green ones beside them are the near-misses
the runtime accepts and the check must leave quiet. A changed English line must come out of a merge as a fuzzy
draft with its old English in `#|` lines, the plain regeneration must merge every pack, and --check must fail a pack
the template would change.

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
import l10n_pot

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


# The fixture trees' source file: one the extractor may read text from, taken from its own list, so that a file that leaves
# the mod does not leave this drill behind.
FIXTURE_CPP = next(p for p in l10n_pot.ALLOWLIST if p.startswith("src/") and p.endswith(".cpp"))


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
    def parses(text):
        try:
            return len(pk.parse_po(text)[2])
        except ValueError:
            return ValueError

    arm("a msgstr that a blank line cuts off from its msgid is refused, as the runtime refuses it",
        parses('msgid "A"\nmsgstr "x"\n\nmsgstr ""\n') == ValueError
        and parses('msgid "A"\nmsgstr "x"\n\nmsgid "B"\nmsgstr ""\n') == 2)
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
        why = str(e)
        shape_refused = ("ru.po" in why and "'%d thing'" in why and "make that entry the template's shape" in why
                         and "or empty its msgstr" in why)
    arm("a translated singular that is a plural in the template is refused, naming the pack, the msgid and the fix",
        shape_refused)

    # ---- the command, on a fixture tree: the template, the merge, the gate's exit ---------------------------
    tree = work / "tree"
    mod = tree / "src" / "votv-coop"
    write(mod / FIXTURE_CPP,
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
    write(cli, pack_with(""))
    pot_cli("--merge", str(cli))
    write(cli, cli.read_text(encoding="utf-8").replace('#, c-format\nmsgid "Hello %s"\nmsgstr ""',
                                                       '#, fuzzy, c-format\nmsgid "Hello %s"\nmsgstr "x %-5s"'))
    rc, out = pot_cli("--check")
    arm("the gate's --check exits 0 and prints the counts on a pack the runtime takes",
        rc == 0 and "l10n_pot: PASS" in out and "l10n: ru: 0 reviewed / 1 fuzzy / 2 empty (of 3)" in out, out)

    # ---- --merge refuses a stale template ---------------------------------------------------------------------
    write(mod / FIXTURE_CPP,
          'void F() { l10n::T("Hello %s"); l10n::T("%1$s met %2$d"); l10n::T("Plain"); l10n::T("Added later"); }\n')
    before = cli.read_bytes()
    rc, out = pot_cli("--merge", str(cli))
    arm("--merge refuses while the template lacks a source string, and leaves the pack alone",
        rc != 0 and "template is stale" in out and cli.read_bytes() == before, out)

    # ---- a changed English line keeps its translation as a fuzzy draft ---------------------------------------
    def tpl(*entries):
        return TEMPLATE.split("#: a.cpp")[0] + "".join("#: x.cpp\n%smsgstr \"\"\n\n" % e for e in entries)

    merged_texts, noted_log = [], []

    def merged_of(pack_entries, *entries):
        text, counts, _, noted = pk.merge_report(pack_with(pack_entries), tpl(*entries), "t.po")
        _, _, got_e = pk.parse_po(text)
        merged_texts.append(text)
        noted_log.append(noted)
        return text, counts, got_e

    text, counts, got_e = merged_of('msgid "Open the garage door"\nmsgstr "old-tr"\n', 'msgid "Open the garage gate"\n')
    arm("a planted edit of one word is carried as fuzzy with the old English beside it",
        counts == (0, 0, 1) and got_e[0]["strs"] == ["old-tr"] and "fuzzy" in got_e[0]["flags"]
        and '#| msgid "Open the garage door"\n' in text, text[-200:])
    probe = work / "carried.po"
    write(probe, text)
    arm("a carried entry passes the check and a second merge changes nothing",
        pk.placeholder_problems(probe) == [] and pk.merge_report(text, tpl('msgid "Open the garage gate"\n'))[0] == text
        and pk.count_pack(probe)[:3] == (0, 1, 0))
    text, counts, got_e = merged_of('msgid "Open the garage door"\nmsgstr "old-tr"\n', 'msgid "Settings"\n')
    arm("a rewrite below the threshold drops the old entry and leaves the new one empty",
        counts == (1, 1, 0) and got_e[0]["strs"] == [""] and "old-tr" not in text and "#|" not in text, text[-200:])
    text, counts, got_e = merged_of('msgid "Open door"\nmsgstr "A-tr"\n\nmsgid "Open the door"\nmsgstr "B-tr"\n',
                                    'msgid "Open the big door"\n')
    arm("two old entries competing for one new: the more similar wins, the other is dropped",
        counts == (0, 1, 1) and got_e[0]["strs"] == ["B-tr"] and "A-tr" not in text
        and '#| msgid "Open the door"\n' in text, text[-200:])
    text, counts, got_e = merged_of('msgid "Open the door"\nmsgstr "A-tr"\n',
                                    'msgid "Open the door!"\n', 'msgid "Open the door?"\n')
    arm("one old entry is used once: the first of two equally similar pairs in template order takes it",
        counts == (1, 0, 1) and got_e[0]["strs"] == ["A-tr"] and got_e[1]["strs"] == [""], text[-200:])
    text, counts, got_e = merged_of(
        '#, c-format\nmsgid "%d thing"\nmsgid_plural "%d things"\nmsgstr[0] "%d one"\nmsgstr[1] "%d few"\n',
        '#, c-format\nmsgid "%d small thing"\nmsgid_plural "%d small things"\nmsgstr[0] ""\nmsgstr[1] ""\n')
    arm("a plural is carried with its forms, padded to the pack's, and both old msgids are written",
        counts == (0, 0, 1) and got_e[0]["strs"] == ["%d one", "%d few", ""] and "fuzzy" in got_e[0]["flags"]
        and '#| msgid "%d thing"\n#| msgid_plural "%d things"\n' in text, text[-300:])
    text, counts, got_e = merged_of('msgid "Open the garage door"\nmsgstr ""\n', 'msgid "Open the garage gate"\n')
    arm("an old entry with an empty msgstr is not carried", counts == (1, 1, 0) and "#|" not in text)
    text, counts, got_e = merged_of('msgid "Open the door"\nmsgstr "ctx-less"\n',
                                    'msgctxt "button"\nmsgid "Open the door"\n')
    arm("an entry under another context is another entry: nothing is carried across contexts",
        counts == (1, 1, 0) and got_e[0]["strs"] == [""])
    text, counts, got_e = merged_of('#, fuzzy\n#| msgid "Open the old door"\nmsgid "Alpha"\nmsgstr "A"\n', 'msgid "Alpha"\n')
    arm("an exact match keeps its previous-msgid lines", counts == (0, 0, 0) and '#| msgid "Open the old door"\n' in text)
    text, counts, got_e = merged_of('#| msgid "Open the old door"\nmsgid "Alpha"\nmsgstr "A"\n', 'msgid "Alpha"\n')
    arm("an entry that is not fuzzy carries no previous-msgid lines: the merge removes them",
        counts == (0, 0, 0) and "#|" not in text and got_e[0]["strs"] == ["A"], text[-200:])
    one = '#, c-format\nmsgid "%d thing"\nmsgid_plural "%d things"\nmsgstr[0] "%d one"\nmsgstr[1] "%d few"\nmsgstr[2] "%d many"\n'
    two = '#, c-format\nmsgid "%d thing"\nmsgid_plural "%d things in total"\n'
    text, counts, got_e = merged_of(one, two)
    arm("a changed msgid_plural under the same msgid keeps the forms as a fuzzy draft with both old msgids",
        counts == (0, 0, 1) and got_e[0]["strs"] == ["%d one", "%d few", "%d many"] and "fuzzy" in got_e[0]["flags"]
        and '#| msgid "%d thing"\n#| msgid_plural "%d things"\n' in text
        and pk.merge_report(text, tpl(two))[0] == text, text[-300:])
    text, counts, got_e = merged_of(one, '#, c-format\nmsgid "%d thing"\nmsgid_plural "%d things"\n')
    arm("an unchanged plural stays reviewed, with no flag and no previous-msgid lines",
        counts == (0, 0, 0) and "fuzzy" not in got_e[0]["flags"] and "#|" not in text)
    text, counts, got_e = merged_of('msgid "Alpha"\nmsgstr "A"\n\n# the end of the file\n# second line\n', 'msgid "Alpha"\n')
    arm("a comment block that ends the file survives a merge byte for byte, and a second merge",
        text.endswith('msgstr "A"\n\n# the end of the file\n# second line\n')
        and pk.merge_report(text, tpl('msgid "Alpha"\n'))[0] == text, text[-120:])

    # ---- a draft whose placeholders no longer fit is kept as a note, never carried -----------------------------
    zh = "\u5f00\u623f\u65b9\u5f0f\uff1a%s"
    hosted = '#, c-format, fuzzy\nmsgid "Hosted with: %s"\nmsgstr "' + zh + '"\n'
    text, counts, got_e = merged_of(hosted, 'msgid "Hosted with"\n')
    note = '# draft before the English changed: "Hosted with: %s" -> "' + zh + '"\n'
    probe = work / "noted.po"
    write(probe, text)
    arm("a draft whose placeholders no longer fit is not carried: the entry is empty, unflagged, with no old English",
        counts == (0, 0, 0) and noted_log[-1] == ["Hosted with"] and got_e[0]["strs"] == [""]
        and "fuzzy" not in got_e[0]["flags"] and "#|" not in text and "msgstr \"\"\n" in text, text[-300:])
    arm("the old draft is kept as a translator comment, and the merged pack passes the check",
        note in text and got_e[0]["comments"] == [note.rstrip("\n")] and pk.placeholder_problems(probe) == []
        and pk.count_pack(probe)[:3] == (0, 0, 1), text[-300:])
    again = pk.merge_report(text, tpl('msgid "Hosted with"\n'))
    arm("the note survives a second merge byte for byte, and the second merge notes nothing",
        again[0] == text and again[1] == (0, 0, 0) and again[3] == [], again[0][-300:])
    text, counts, got_e = merged_of('#, c-format\nmsgid "Hello %s"\nmsgstr "hi %s"\n', '#, c-format\nmsgid "Hello there %s"\n')
    arm("a draft that still fits is carried as fuzzy, as before",
        counts == (0, 0, 1) and noted_log[-1] == [] and got_e[0]["strs"] == ["hi %s"] and "fuzzy" in got_e[0]["flags"]
        and "draft before" not in text, text[-300:])
    text, counts, got_e = merged_of(
        '#, c-format\nmsgid "%d thing"\nmsgid_plural "%d things"\nmsgstr[0] "%d one"\nmsgstr[1] "few"\n',
        '#, c-format\nmsgid "%d small thing"\nmsgid_plural "%d small things"\n')
    arm("a plural with one form that breaks is kept whole as notes, one line per form with its number",
        counts == (0, 0, 0) and noted_log[-1] == ["%d small thing"] and got_e[0]["strs"] == ["", "", ""]
        and "fuzzy" not in got_e[0]["flags"] and "#|" not in text
        and got_e[0]["comments"] == ['# draft before the English changed: "%d thing" -> [0] "%d one"',
                                     '# draft before the English changed: "%d thing" -> [1] "few"'], text[-400:])
    bad_plural = ('#, c-format\nmsgid "%d thing"\nmsgid_plural "%d things"\nmsgstr[0] "one"\nmsgstr[1] "few"\n'
                  'msgstr[2] "many"\n')
    text, counts, got_e = merged_of(bad_plural, two)
    arm("a changed msgid_plural whose old forms break is noted the same way, and a second merge changes nothing",
        counts == (0, 0, 0) and noted_log[-1] == ["%d thing"] and got_e[0]["strs"] == ["", "", ""]
        and len(got_e[0]["comments"]) == 3 and pk.merge_report(text, tpl(two))[0] == text, text[-400:])
    text, counts, got_e = merged_of('msgid "Quote \\"x\\"\\n"\nmsgstr "a \\"b\\"\\nc %d"\n', 'msgid "Quote \\"y\\"\\n"\n')
    arm("quotes and newlines in a noted draft are written escaped on one comment line",
        noted_log[-1] == ['Quote "y"\n'] and got_e[0]["comments"]
        == ['# draft before the English changed: "Quote \\"x\\"\\n" -> "a \\"b\\"\\nc %d"'], text[-300:])
    broken = [i for i, t in enumerate(merged_texts) if (write(probe, t), pk.placeholder_problems(probe))[1]]
    arm("every merge above writes a pack that passes the placeholder check", not broken and len(merged_texts) >= 15,
        (broken, len(merged_texts)))

    # ---- the plain run merges every pack; the check fails an unmerged one ------------------------------------
    tree2 = work / "tree2"
    mod2 = tree2 / "src" / "votv-coop"
    hud2 = mod2 / FIXTURE_CPP
    write(hud2, 'void F() { l10n::T("Hello %s"); l10n::T("Plain"); l10n::T("Open the garage gate"); }\n')

    def pot2(*args):
        r = subprocess.run([sys.executable, os.path.join(HERE, "l10n_pot.py"), "--root", str(tree2)] + list(args),
                           capture_output=True, text=True, encoding="utf-8", errors="replace")
        return r.returncode, r.stdout + r.stderr

    pot2()
    old_text = ('#, c-format\nmsgid "Hello %s"\nmsgstr "hi %s"\n\nmsgid "Open the garage door"\nmsgstr "old-tr"\n')
    ru2, de2 = mod2 / "locale" / "ru.po", mod2 / "locale" / "de.po"
    write(ru2, pack_with(old_text))
    write(de2, pack_with(old_text))
    rc, out = pot2("--check")
    arm("--check fails a pack the template would change, naming it and the counts, with the command",
        rc == 1 and "ru.po is not merged" in out and "de.po is not merged" in out and "add 1, drop 0, carry 1" in out
        and "l10n_pot.py" in out, out)
    rc, out = pot2()
    arm("the plain run merges every pack, one line each, and the pseudo-locale is not one",
        rc == 0 and "l10n: merged ru: +1 -0 ~1" in out and "l10n: merged de: +1 -0 ~1" in out
        and "merged en_XA" not in out, out)
    arm("both packs carry the edited line fuzzy with its old English",
        all('#| msgid "Open the garage door"\n' in p.read_text(encoding="utf-8")
            and 'msgstr "old-tr"' in p.read_text(encoding="utf-8") for p in (ru2, de2)))
    rc, out = pot2("--check")
    arm("--check passes after the regeneration, the counts line unchanged in form",
        rc == 0 and "l10n_pot: PASS" in out and "l10n: ru: 1 reviewed / 1 fuzzy / 1 empty (of 3)" in out, out)
    before = (ru2.read_bytes(), de2.read_bytes())
    rc, out = pot2()
    arm("a second plain run changes no pack and says +0 -0 ~0",
        (ru2.read_bytes(), de2.read_bytes()) == before and "l10n: merged ru: +0 -0 ~0" in out, out)
    write(hud2, 'void F() { l10n::T("Hello %d"); l10n::T("Plain"); l10n::T("Open the garage gate"); }\n')
    rc, out = pot2()
    rc2, out2 = pot2("--check")
    arm("a draft whose placeholders no longer fit is noted by the plain run, which names it, and --check passes",
        rc == 0 and "l10n: merged ru: +0 -0 ~0 !1" in out and 'l10n: ru: kept a draft as a note for "Hello %d"' in out
        and rc2 == 0 and "l10n_pot: PASS" in out2 and "l10n: ru: 0 reviewed / 1 fuzzy / 2 empty (of 3)" in out2, out + out2)
    ru_text = ru2.read_text(encoding="utf-8")
    arm("the noted pack keeps the old draft as a comment, and a second plain run changes no pack",
        '# draft before the English changed: "Hello %s" -> "hi %s"\n' in ru_text
        and pot2()[0] == 0 and ru2.read_text(encoding="utf-8") == ru_text, ru_text[-300:])

    # ---- all or nothing; the check writes nothing; a layout is not content; dropped translations are named ------
    tree3 = work / "tree3"
    mod3 = tree3 / "src" / "votv-coop"
    hud3 = mod3 / FIXTURE_CPP
    write(hud3, 'void F() { l10n::T("Hello %s"); l10n::T("Plain"); l10n::T("Open the garage gate"); }\n')

    def pot3(*args):
        r = subprocess.run([sys.executable, os.path.join(HERE, "l10n_pot.py"), "--root", str(tree3)] + list(args),
                           capture_output=True, text=True, encoding="utf-8", errors="replace")
        return r.returncode, r.stdout + r.stderr

    pot3()
    tpl3, pse3 = mod3 / "locale" / "multivoid.pot", mod3 / "locale" / "en_XA.po"
    ru3, zz3, de3 = mod3 / "locale" / "ru.po", mod3 / "locale" / "zz.po", mod3 / "locale" / "de.po"
    write(ru3, pack_with('#, fuzzy, c-format\nmsgid "Hello %s"\nmsgstr "hi %s"\n\n'
                         'msgid "Open the garage door"\nmsgstr "old-tr"\n'))
    write(zz3, pack_with('msgid "Plain"\nmsgid_plural "Plains"\nmsgstr[0] "a"\nmsgstr[1] "b"\nmsgstr[2] "c"\n'))
    write(hud3, 'void F() { l10n::T("Hello %s"); l10n::T("Plain"); l10n::T("Open the garage gate"); '
                'l10n::T("Added later"); }\n')

    def snap():
        return tuple(p.read_bytes() for p in (tpl3, pse3, ru3, zz3))

    before = snap()
    rc, out = pot3()
    arm("one pack that cannot be merged stops the regeneration: template, pseudo-locale and every pack unchanged",
        rc != 0 and snap() == before and b"Added later" not in tpl3.read_bytes(), out)
    arm("the refusal names the pack, the msgid and the fix",
        "zz.po" in out and "'Plain'" in out and "make that entry the template's shape" in out, out)
    rc, out = pot3("--check")
    arm("--check writes nothing, and a pack it cannot merge is named once, with one prefix",
        rc == 1 and snap() == before and "zz.po cannot be merged: zz.po: 'Plain'" in out
        and "l10n_pot: l10n_pot:" not in out, out)
    write(zz3, pack_with(""))
    rc, out = pot3()
    arm("with the bad pack fixed the regeneration merges every pack",
        rc == 0 and "l10n: merged ru: +2 -0 ~1" in out and "l10n: merged zz: +4 -0 ~0" in out, out)
    laid = ru3.read_bytes().decode("utf-8")
    wrapped = (laid.replace('msgstr "old-tr"', 'msgstr ""\n"old-"\n"tr"')
               .replace('#| msgid "Open the garage door"', '#| msgid ""\n#| "Open the garage door"')
               .replace("#, fuzzy, c-format", "#, c-format, fuzzy").rstrip("\n"))
    write(ru3, wrapped)
    rc, out = pot3("--check")
    arm("a re-wrapped pack with its flags in another order and no final newline passes --check",
        wrapped != laid and rc == 0 and "l10n_pot: PASS" in out, out)
    saved = ru3.read_bytes()
    rc, out = pot3()
    arm("the regeneration leaves such a pack as its translator saved it",
        rc == 0 and ru3.read_bytes() == saved and "l10n: merged ru: +0 -0 ~0" in out, out)
    write(ru3, wrapped.replace("#, c-format, fuzzy\n", "#, c-format, fuzzy\n#: stale.cpp\n", 1))
    rc, out = pot3("--check")
    arm("a pack whose references differ from the template's FAILS --check, and the plain run corrects it",
        rc == 1 and "ru.po is not merged" in out and pot3()[0] == 0 and "stale.cpp" not in ru3.read_text(encoding="utf-8"),
        out)
    gone = "".join('msgid "Gone %02d %s"\nmsgstr "t"\n\n' % (i, "z" * 70) for i in range(22))
    write(de3, pack_with(gone))
    rc, out = pot3()
    named = [ln for ln in out.splitlines() if "l10n: de: dropped translation of" in ln]
    arm("each dropped translation is named, truncated, at most 20 per pack, then a count",
        rc == 0 and len(named) == 20 and named[0] == 'l10n: de: dropped translation of "%s"' % ("Gone 00 " + "z" * 70)[:60]
        and "l10n: de: and 2 more dropped translations" in out and "l10n: merged de: +4 -22 ~0" in out, out)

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

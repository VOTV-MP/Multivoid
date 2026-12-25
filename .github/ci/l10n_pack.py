#!/usr/bin/env python3
"""l10n_pack -- reading, merging, counting and checking a translation pack (a locale/*.po file).

The pack tooling of l10n_pot.py, which imports it: the PO string codec, the conversion grammar (the translation
layer's printf_check, in Python), the parser, the msgmerge-style merge, the reviewed/fuzzy/empty counts and the
placeholder check. No file here is the template's: every function takes the paths it reads.

The placeholder check judges a translation as the runtime's po_reader.cpp finish() does, so a draft the check passes
is a draft the game loads once a reviewer clears its fuzzy flag:
  - a msgid without a '%' takes no '%' in its translation;
  - otherwise the translation must parse, number its conversions only if the msgid does, hold as many conversions,
    and agree per ARGUMENT NUMBER in type (`i` is `d`) and length; flags, width and precision may differ, and `%%`
    is not a conversion;
  - an unnumbered translation of a numbered msgid is read in order, so it must match in that order.
"""

import difflib
import re
import sys

# ---- the conversion grammar ---------------------------------------------------------------------------------

CONV = re.compile(r"%(?:(?P<num>[0-9]{1,3})\$)?(?P<flags>[-+ #0]*)(?P<width>[0-9]*)(?:\.(?P<prec>[0-9]*))?"
                  r"(?P<len>ll|l|z)?(?P<type>.)?")


def parse_format(fmt):
    """([(argno, type, length)], numbered) of a format, or ValueError with the reason (the runtime's Parse)."""
    out, numbered, i = [], None, 0
    while i < len(fmt):
        if fmt[i] != "%":
            i += 1
            continue
        if fmt[i + 1:i + 2] == "%":
            i += 2
            continue
        m = CONV.match(fmt, i)
        t = m.group("type")
        flags = m.group("flags")
        if t is None:
            raise ValueError("a conversion without its type")
        if t == "n":
            raise ValueError("a '%n' conversion")
        if t not in "diuxXofFeEgGs":
            raise ValueError("a conversion type outside d i u x X o f F e E g G s")
        if len(set(flags)) != len(flags):
            raise ValueError("a repeated flag")
        if len(m.group("width")) > 2 or (m.group("prec") or "").__len__() > 2:
            raise ValueError("a width or precision of more than two digits")
        if m.group("prec") is not None and t == "s":
            raise ValueError("a precision on %s")
        if m.group("len") and t not in "diuxXo":
            raise ValueError("a length modifier on a non-integer type")
        if "0" in flags and t == "s":
            raise ValueError("a '0' flag on %s")
        if ("+" in flags or " " in flags) and t not in "difFeEgG":
            raise ValueError("a '+' or ' ' flag on an unsigned or string type")
        if "#" in flags and t not in "xXofFeEgG":
            raise ValueError("a '#' flag on a type it has no form for")
        has = m.group("num") is not None
        if numbered is None:
            numbered = has
        elif numbered != has:
            raise ValueError("numbered and unnumbered conversions mixed")
        arg = int(m.group("num")) if has else len(out) + 1
        out.append((arg, "d" if t == "i" else t, m.group("len") or ""))
        i = m.end()
    nums = sorted(a for a, _, _ in out)
    if nums != list(range(1, len(out) + 1)):
        raise ValueError("an argument read twice or a gap in the numbers")
    if len(out) > 16:
        raise ValueError("more than 16 conversions")
    return out, bool(numbered)


def conversions(fmt):
    """[(argno, type, length)] or raises ValueError with the reason, for a msgid with a '%'."""
    return parse_format(fmt)[0]


def signature(fmt):
    return sorted(conversions(fmt)) if "%" in fmt else []


# ---- one PO string --------------------------------------------------------------------------------------------

ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", '"': '"', "a": "\a", "b": "\b", "f": "\f", "v": "\v"}
WRITTEN = {"\\": "\\\\", '"': '\\"', "\t": "\\t", "\r": "\\r", "\a": "\\a", "\b": "\\b", "\f": "\\f", "\v": "\\v"}


def unquote(token):
    """The text of one PO string (`"..."`), its escapes decoded as po_reader.cpp ReadString reads them: the named
    ones, octal of one to three digits and hex of one or two, none of them 0; ValueError on any other escape."""
    if len(token) < 2 or token[0] != '"' or token[-1] != '"':
        raise ValueError("not a quoted string: %r" % token)
    body, out, i = token[1:-1], bytearray(), 0
    while i < len(body):
        c = body[i]
        if c != "\\":
            out += c.encode("utf-8")
            i += 1
            continue
        if i + 1 >= len(body):
            raise ValueError("a backslash that ends a string")
        e = body[i + 1]
        i += 2
        if e in ESCAPES:
            out += ESCAPES[e].encode("utf-8")
            continue
        if e in "01234567":
            v = int(e)
            for _ in range(2):
                if i < len(body) and body[i] in "01234567":
                    v = v * 8 + int(body[i])
                    i += 1
            if v > 0xFF:
                raise ValueError("an octal escape above \\377")
        elif e == "x":
            j = i
            while j < len(body) and body[j] in "0123456789abcdefABCDEF":
                j += 1
            if j - i > 2:
                raise ValueError("a hex escape of more than two digits")
            if j == i:
                raise ValueError("a \\x escape with no digit")
            v = int(body[i:j], 16)
            i = j
        else:
            raise ValueError("an escape outside gettext's set: %r" % body[i - 2:i])
        if v == 0:
            raise ValueError("an escape whose value is 0")
        out.append(v)
    try:
        return out.decode("utf-8")
    except UnicodeDecodeError:
        raise ValueError("escapes that are not UTF-8 together: %r" % token)


def _written(part):
    return "".join(WRITTEN.get(ch) or ("\\%03o" % ord(ch) if ord(ch) < 32 or ord(ch) == 127 else ch) for ch in part)


def quote(s):
    """A PO string for the text, a control character as an escape (octal, three digits, as gettext writes it) and a
    text with newlines as the empty string followed by one line per newline."""
    parts = s.split("\n")
    if len(parts) == 1:
        return '"%s"' % _written(s)
    lines = [_written(p) + "\\n" for p in parts[:-1]] + ([_written(parts[-1])] if parts[-1] else [])
    return '""\n' + "\n".join('"%s"' % p for p in lines)


# ---- reading a pack -------------------------------------------------------------------------------------------

def blank_entry():
    return {"comments": [], "refs": [], "flags": [], "ctx": None, "id": None, "plural": None, "strs": [],
            "obsolete": False, "has_str": False, "lead": [], "prev": []}


def parse_po(text):
    """(header_lines, header_entry, entries): the raw lines of the header block (the comment blocks a blank line
    separates from it in front), its parsed form, and every live entry in file order as a dict of comments
    (translator and extracted), refs (`#:` payloads), flags, ctx, id, plural, strs (the msgstr forms), prev (its
    previous-msgid `#|` lines, raw) and lead (the comment-only blocks a blank line separates from it, each a list
    of raw lines). An obsolete (`#~`) block is not an entry."""
    return parse_po_tail(text)[:3]


def parse_po_tail(text):
    """parse_po's three, and the comment-only blocks that end the file after the last entry (each a list of raw
    lines)."""
    state = {"header": None}
    entries, cur, field, raw, lead = [], None, None, [], []

    def close():
        nonlocal cur, raw, lead
        if cur is not None and not cur["obsolete"]:
            if cur["id"] is None:
                if cur["has_str"]:
                    raise ValueError("a msgstr with no msgid after %r" % (entries[-1]["id"] if entries else ""))
                lead.append(raw)
            else:
                cur["lead"], lead = lead, []
                if state["header"] is None and cur["id"] == "" and cur["ctx"] is None:
                    lines = []
                    for block in cur["lead"]:
                        lines += block + [""]
                    state["header"] = (lines + raw, cur)
                else:
                    entries.append(cur)
        cur, raw = None, []

    for line in text.split("\n"):
        s = line.strip()
        if not s:
            close()
            field = None
            continue
        kw = s.partition(" ")[0]
        # Whatever follows a msgstr and is a comment or a msgctxt / msgid opens the next entry, blank line or not.
        if cur is not None and cur["has_str"] and (s.startswith("#") or kw in ("msgctxt", "msgid")):
            close()
        if cur is None:
            cur = blank_entry()
        raw.append(line)
        if s.startswith("#~"):
            cur["obsolete"] = True
        elif s.startswith("#|"):
            cur["prev"].append(line.rstrip())
        elif s.startswith("#:"):
            cur["refs"].append(s[2:].strip())
        elif s.startswith("#,"):
            cur["flags"] += [f.strip() for f in s[2:].split(",") if f.strip()]
        elif s.startswith("#"):
            cur["comments"].append(line.rstrip())
        elif s.startswith('"'):
            if field is None:
                raise ValueError("a string line with no keyword before it: %r" % s)
            val = unquote(s)
            if field == "ctx":
                cur["ctx"] += val
            elif field == "id":
                cur["id"] += val
            elif field == "plural":
                cur["plural"] += val
            else:
                cur["strs"][field] += val
        else:
            rest = s[len(kw):].strip()
            if kw == "msgctxt":
                cur["ctx"], field = unquote(rest), "ctx"
            elif kw == "msgid":
                cur["id"], field = unquote(rest), "id"
            elif kw == "msgid_plural":
                cur["plural"], field = unquote(rest), "plural"
            elif kw == "msgstr":
                cur["strs"], field, cur["has_str"] = [unquote(rest)], 0, True
            elif kw.startswith("msgstr["):
                n = int(kw[7:-1])
                if n != len(cur["strs"]):
                    raise ValueError("msgstr[%d] out of order in %r" % (n, cur["id"]))
                cur["strs"].append(unquote(rest))
                field, cur["has_str"] = n, True
            else:
                raise ValueError("a line this tool does not know: %r" % s)
    close()
    header = state["header"]
    return (header[0] if header else []), (header[1] if header else None), entries, lead


def pack_plurals(header_entry, name):
    """nplurals of a pack's Plural-Forms header; a pack without one cannot take a plural entry."""
    text = header_entry["strs"][0] if header_entry and header_entry["strs"] else ""
    m = re.search(r"Plural-Forms:[^\n]*?nplurals\s*=\s*([0-9]+)", text)
    if not m:
        sys.exit("l10n_pot: %s has no Plural-Forms header with an nplurals" % name)
    return int(m.group(1))


def read_text(path):
    data = path.read_bytes()
    if data.startswith(b"\xef\xbb\xbf"):
        data = data[3:]
    return data.decode("utf-8").replace("\r\n", "\n")


# ---- merging and counting a pack ----------------------------------------------------------------------------------

FUZZY_MIN = 0.6   # gettext's msgmerge threshold: the similarity of two msgids that makes one the other's old text


def previous_lines(ctx, msgid, plural):
    """The `#|` lines gettext writes for an entry's old English: msgctxt, msgid and msgid_plural, when present."""
    out = []
    for kw, val in (("msgctxt", ctx), ("msgid", msgid), ("msgid_plural", plural)):
        if val is None or (kw == "msgctxt" and not val):
            continue
        parts = quote(val).split("\n")
        out.append("#| %s %s" % (kw, parts[0]))
        out += ["#| " + p for p in parts[1:]]
    return out


def carry_pairs(missing, spare):
    """{index into `missing`: the entry of `spare` it takes its translation from}: every template entry the pack
    lacks, matched to the pack's unmatched translated entries of the same context and plural shape by the
    similarity of their msgids (>= FUZZY_MIN), best pair first, each old entry used once, ties by template order."""
    cands = []
    for mi, t in enumerate(missing):
        sm = difflib.SequenceMatcher(None)
        sm.set_seq2(t["id"])
        for si, o in enumerate(spare):
            if (o["ctx"] or "") != (t["ctx"] or "") or (o["plural"] is None) != (t["plural"] is None):
                continue
            sm.set_seq1(o["id"])
            if sm.real_quick_ratio() < FUZZY_MIN or sm.quick_ratio() < FUZZY_MIN:
                continue
            r = sm.ratio()
            if r >= FUZZY_MIN:
                cands.append((-r, mi, si))
    cands.sort()
    taken, used, pairs = set(), set(), {}
    for _, mi, si in cands:
        if mi in taken or si in used:
            continue
        taken.add(mi)
        used.add(si)
        pairs[mi] = spare[si]
    return pairs


NOTE_HEAD = "# draft before the English changed: "


def draft_problem(t, strs):
    """Why the runtime would refuse a draft's forms as the translation of template entry `t`, or None: the very
    judge --check applies to every non-empty form."""
    for s in strs:
        if s != "":
            why = conversion_problem(t["id"], t["plural"], s)
            if why:
                return why
    return None


def _escaped(text):
    """The text on one line: a newline as \\n, a quote as \\", as a PO string writes them."""
    return "\\n".join(_written(part) for part in text.split("\n"))


def draft_notes(old):
    """The translator-comment lines that keep an old entry's draft as text: one per non-empty form, `[n]` marking a
    plural's forms, escapes as a PO string writes them."""
    lines = []
    for i, s in enumerate(old["strs"]):
        if s == "":
            continue
        form = "" if old["plural"] is None else "[%d] " % i
        lines.append('%s"%s" -> %s"%s"' % (NOTE_HEAD, _escaped(old["id"]), form, _escaped(s)))
    return lines


def merge_report(pack_text, template_text, name="<pack>"):
    """(text, (new, dropped, carried), dropped_ids, noted_ids): the pack rewritten against the template, msgmerge-style: the
    header kept as it is, every template entry in template order, an entry the pack has keeping its msgstr, flags,
    translator comments, previous-msgid lines (while it stays fuzzy) and the comment blocks set apart before it,
    references from the template. An entry the pack lacks takes the translation of the pack's most similar
    unmatched entry as a fuzzy draft with that entry's English in `#|` lines (carried), else it is empty (new); so
    does an entry whose msgid_plural changed under the same msgid. An old entry neither exact nor carried is
    dropped, and dropped_ids lists the msgids of the dropped ones that held a translation. Comment blocks after
    the last entry stay. An entry that is a plural in one and a singular in the other, with a translation in it,
    is refused (SystemExit), never guessed. A carry whose forms the placeholder check would refuse against the new
    msgid is never written: the entry stays empty, unflagged, with the old forms as translator comments (the old
    entry is consumed, not dropped), and its new msgid is listed in noted_ids -- so a merged pack passes its own
    check."""
    head_lines, head, have, tail = parse_po_tail(pack_text)
    if head is None:
        sys.exit("l10n_pot: %s has no header block" % name)
    _, _, want = parse_po(template_text)
    nplurals = pack_plurals(head, name)
    old = {(e["ctx"] or "", e["id"]): e for e in have}
    keys = {(t["ctx"] or "", t["id"]) for t in want}
    missing = [t for t in want if (t["ctx"] or "", t["id"]) not in old]
    spare = [e for k, e in old.items() if k not in keys and any(e["strs"])]
    carried = carry_pairs(missing, spare)
    carry_of = {id(missing[mi]): o for mi, o in carried.items()}
    taken = {id(o) for o in carried.values()}
    dropped_ids = [e["id"] for e in spare if id(e) not in taken]
    dropped = sum(1 for k in old if k not in keys) - len(carried)
    for t in want:   # the same msgid whose msgid_plural changed: the reviewed forms stay, as a draft
        o = old.get((t["ctx"] or "", t["id"]))
        if (o is not None and o["plural"] is not None and t["plural"] is not None and o["plural"] != t["plural"]
                and any(o["strs"])):
            carry_of[id(t)] = o
    noted_of, noted_ids = {}, []
    for t in want:
        o = carry_of.get(id(t))
        if o is not None and draft_problem(t, o["strs"]):
            noted_of[id(t)] = carry_of.pop(id(t))
            noted_ids.append(t["id"])
    out = list(head_lines)
    for t in want:
        o = old.get((t["ctx"] or "", t["id"]))
        same_shape = o is not None and (o["plural"] is None) == (t["plural"] is None)
        if o is not None and not same_shape and any(o["strs"]):
            sys.exit("l10n_pot: %s: %r is a %s in the pack and a %s in the template -- in %s make that entry the "
                     "template's shape (write its forms by hand), or empty its msgstr, then run "
                     ".github/ci/l10n_pot.py again"
                     % (name, t["id"], "singular" if o["plural"] is None else "plural",
                        "singular" if t["plural"] is None else "plural", name))
        c = carry_of.get(id(t))
        nt = noted_of.get(id(t))
        src = c if c is not None else nt if nt is not None else o
        forms = nplurals if t["plural"] is not None else 1
        strs = list(src["strs"]) if c is not None or (nt is None and same_shape) else []
        if len(strs) > forms:
            sys.exit("l10n_pot: %s: %r has %d msgstr forms and the pack's nplurals is %d"
                     % (name, t["id"], len(strs), forms))
        strs += [""] * (forms - len(strs))
        flags = [f for f in (src["flags"] if src is not None else []) if f != "c-format"]
        if c is not None and "fuzzy" not in flags:
            flags.append("fuzzy")
        if nt is not None:
            flags = [f for f in flags if f != "fuzzy"]
        if "c-format" in t["flags"]:
            flags.append("c-format")
        out.append("")
        for block in (src["lead"] if src is not None else []):
            out += block + [""]
        out += src["comments"] if src is not None else []
        if nt is not None:
            out += draft_notes(nt)
        out += ["#: " + r for r in t["refs"]]
        if flags:
            out.append("#, " + ", ".join(flags))
        if c is not None:
            out += previous_lines(c["ctx"], c["id"], c["plural"])
        elif same_shape and "fuzzy" in flags:
            out += o["prev"]
        if t["ctx"]:
            out.append("msgctxt " + quote(t["ctx"]))
        out.append("msgid " + quote(t["id"]))
        if t["plural"] is not None:
            out.append("msgid_plural " + quote(t["plural"]))
            out += ["msgstr[%d] %s" % (i, quote(x)) for i, x in enumerate(strs)]
        else:
            out.append("msgstr " + quote(strs[0]))
    for block in tail:
        out += [""] + block
    return "\n".join(out) + "\n", (len(missing) - len(carried), dropped, len(carry_of)), dropped_ids, noted_ids


def _prev_view(lines):
    """A previous-msgid block as {keyword: its text}, so a wrapped `#|` string reads as the same block."""
    out, kw = {}, None
    try:
        for line in lines:
            body = line.strip()[2:].strip()
            if body.startswith('"'):
                out[kw] += unquote(body)
            else:
                kw, _, rest = body.partition(" ")
                out[kw] = unquote(rest.strip())
    except (KeyError, ValueError):
        return tuple(x.strip() for x in lines)
    return tuple(sorted(out.items()))


def content(text):
    """What a pack's text says, apart from how it is laid out: the header lines, then per entry its context, msgid,
    plural, msgstr forms, flag set, translator comments, reference tokens, previous-msgid block and set-apart
    comment blocks, in file order, then the comment blocks that end the file. A wrapped string, another flag order,
    a reference split over lines or a missing final newline do not change it."""
    head_lines, _, entries, tail = parse_po_tail(text)
    return (tuple(head_lines),
            tuple((e["ctx"] or "", e["id"], e["plural"], tuple(e["strs"]), frozenset(e["flags"]), tuple(e["comments"]),
                   tuple(r for x in e["refs"] for r in x.split()), _prev_view(e["prev"]),
                   tuple(tuple(b) for b in e["lead"])) for e in entries),
            tuple(tuple(b) for b in tail))


def differs(pack_text, merged_text):
    """True when the merge changed what the pack says (its layout alone does not count)."""
    return content(pack_text) != content(merged_text)


def merge_text(pack_text, template_text, name="<pack>"):
    """The pack's text merged against the template's (merge_report's first)."""
    return merge_report(pack_text, template_text, name)[0]


def merge_pack(pack, template):
    text = merge_text(read_text(pack), read_text(template), pack.name)
    pack.write_text(text, encoding="utf-8", newline="\n")
    return text


def count_pack(path):
    """(reviewed, fuzzy, empty, total) of a pack. An entry with any empty form is empty; else a `fuzzy` flag makes it
    fuzzy; else it is reviewed. A plural entry is one entry."""
    _, _, entries = parse_po(read_text(path))
    reviewed = fuzzy = empty = 0
    for e in entries:
        if not e["strs"] or any(s == "" for s in e["strs"]):
            empty += 1
        elif "fuzzy" in e["flags"]:
            fuzzy += 1
        else:
            reviewed += 1
    return reviewed, fuzzy, empty, len(entries)


# ---- the placeholder check ----------------------------------------------------------------------------------------

def holders(s):
    """The conversions of a format as spelled for a message, in argument order of appearance."""
    try:
        convs, numbered = parse_format(s)
    except ValueError as err:
        return ["<%s>" % err]
    return ["%" + ("%d$" % a if numbered else "") + n + t for a, t, n in convs]


def conversion_problem(msgid, plural, tr):
    """Why the runtime would refuse `tr` as a translation of `msgid` (and `msgid_plural`), or None when it takes it."""
    if "%" not in msgid and "%" not in (plural or ""):
        return "a '%' in the translation of a line that has none" if "%" in tr else None
    try:
        mid, mid_numbered = parse_format(msgid)
    except ValueError as err:
        return "the msgid is refused: %s" % err
    try:
        got, got_numbered = parse_format(tr)
    except ValueError as err:
        return "the translation is refused: %s" % err
    if got_numbered and not mid_numbered:
        return "argument numbers in the translation of a msgid that has none"
    if len(got) != len(mid):
        return "a different number of conversions than the msgid"
    want = {a: (t, n) for a, t, n in mid}
    for a, t, n in got:
        if want.get(a) != (t, n):
            return "argument %d is read as a different type or length than the msgid's" % a
    return None


def same_holders(msgid, tr):
    """True when the runtime takes `tr` as a translation of `msgid`."""
    return conversion_problem(msgid, None, tr) is None


def placeholder_problems(path):
    """One line per non-empty msgstr (fuzzy included: a draft is what the reviewer accepts) the runtime would refuse
    for its conversions, each plural form judged against the msgid as the runtime does."""
    problems = []
    _, _, entries = parse_po(read_text(path))
    for e in entries:
        for i, s in enumerate(e["strs"]):
            if s == "":
                continue
            why = conversion_problem(e["id"], e["plural"], s)
            if why:
                problems.append("%s: msgid %r%s: %s (the msgid has %s, its translation has %s)"
                                % (path.name, e["id"], "" if e["plural"] is None else " msgstr[%d]" % i, why,
                                   holders(e["id"]), holders(s)))
    return problems


def pack_report(po):
    """(counts line, placeholder problems) the check prints and fails on for one shipped pack."""
    r, f, e, t = count_pack(po)
    return ("l10n: %s: %d reviewed / %d fuzzy / %d empty (of %d)" % (po.stem, r, f, e, t),
            placeholder_problems(po))

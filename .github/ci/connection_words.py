#!/usr/bin/env python3
"""connection_words -- the gate that keeps the old connection words out of the player catalogue.

One word names one fact: a player reads Automatic, Open port, Join by IP, the server list, Your address. The words
below named several facts at once or a machine a player never meets, so no msgid of the template may carry them:

  p2p, direct connect, connection route, signaling, master server, net.ice

The one allowed msgid is the J28 end reason, which must name the ini key so a player can find it in multivoid.ini
(an exact match, not a substring: a second sentence naming net.ice is a hit).

Reads src/votv-coop/locale/multivoid.pot, the template l10n_pot.py generates from the sources, so a string reaches
this gate only through the catalogue (l10n_raw.py keeps strings out of it unmarked).

  connection_words.py             the scan of the template, then the selftest's line
  connection_words.py --selftest  the two fixtures only

Exit: 0 clean; 1 a hit, a failing selftest, or a template that reads 0 msgids (a wrong path would read as clean).
"""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
POT = ROOT / "src" / "votv-coop" / "locale" / "multivoid.pot"

# Lower-case; a msgid is lower-cased before the substring test.
FORBIDDEN = ("p2p", "direct connect", "connection route", "signaling", "master server", "net.ice")

# The exact msgid that may name the ini key (the J28 end reason).
ALLOWED_EXACT = (
    "Your address in multivoid.ini (net.ice) is not all or relay, or the file cannot be read, so internet sessions are "
    "refused until it is set in Settings > Multiplayer > Your address.",
)

_UNESCAPE = {"n": "\n", "t": "\t", '"': '"', "\\": "\\"}


def _decode(piece):
    """The text inside one pot string literal's quotes, escapes resolved."""
    return re.sub(r"\\(.)", lambda m: _UNESCAPE.get(m.group(1), m.group(1)), piece)


def read_msgids(text):
    """[(msgid, source file or '')] of a template: continuation lines joined, the header entry (empty msgid) dropped."""
    out = []
    sources = []
    cur = None
    for raw in text.splitlines():
        line = raw.strip()
        if line.startswith("#:"):
            if cur is None:
                sources.extend(line[2:].split())
            continue
        if line.startswith("msgid "):
            cur = [_decode(line[6:].strip()[1:-1])]
            continue
        if line.startswith("msgstr"):
            if cur is not None:
                msgid = "".join(cur)
                if msgid:
                    out.append((msgid, sources[0] if sources else ""))
            cur = None
            sources = []
            continue
        if cur is not None and line.startswith('"') and line.endswith('"') and len(line) >= 2:
            cur.append(_decode(line[1:-1]))
    return out


def hits(entries):
    """[(msgid, source, word)] for every msgid that carries a forbidden word and is not allowed exactly."""
    found = []
    for msgid, source in entries:
        if msgid in ALLOWED_EXACT:
            continue
        low = msgid.lower()
        for word in FORBIDDEN:
            if word in low:
                found.append((msgid, source, word))
                break
    return found


def selftest():
    dirty = '#: src/ui/a.cpp\nmsgid "Connection: p2p"\nmsgstr ""\n'
    clean = '#: src/ui/b.cpp\nmsgid "Hosted with: Open port"\nmsgstr ""\n'
    allowed = 'msgid "' + ALLOWED_EXACT[0] + '"\nmsgstr ""\n'
    ok = (len(hits(read_msgids(dirty))) == 1 and not hits(read_msgids(clean)) and not hits(read_msgids(allowed)))
    print("connection_words selftest: %s (one hit, one clean, the J28 exact match)" % ("PASS" if ok else "FAIL"))
    return ok


def main(argv):
    if not selftest():
        return 1
    if "--selftest" in argv:
        return 0
    if not POT.is_file():
        print("connection_words: %s is missing" % POT)
        return 1
    entries = read_msgids(POT.read_text(encoding="utf-8"))
    if not entries:
        print("connection_words: the template reads 0 msgids")
        return 1
    found = hits(entries)
    for msgid, source, word in found:
        print("connection_words: '%s' in a msgid (%s): %s" % (word, source or "no source", msgid))
    print("connection_words: %s (%d msgids, %d hits)" % ("FAIL" if found else "PASS", len(entries), len(found)))
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

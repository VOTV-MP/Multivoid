#!/usr/bin/env python3
"""connection_words -- the gate that keeps the old connection words out of the player catalogue and the player docs.

One word names one fact: a player reads Automatic, Open port, Join by IP, the server list, Your address. The words
below named several facts at once or a machine a player never meets, so no msgid of the template may carry them:

  p2p, direct connect, connection route, signaling, master server, net.ice

The one allowed msgid is the J28 end reason, which must name the ini key so a player can find it in multivoid.ini
(an exact match, not a substring: a second sentence naming net.ice is a hit).

Reads src/votv-coop/locale/multivoid.pot, the template l10n_pot.py generates from the sources, so a string reaches
this gate only through the catalogue (l10n_raw.py keeps strings out of it unmarked).

The player docs (the READMEs in every language, the Thunderstore README, the install guide) carry the same words in
seven languages, so they are scanned for DOC_FORBIDDEN, which adds what a translation calls the old master and a bare
LAN, and for DOC_PATTERNS: the old host mode Direct by name, and LAN not said as a VPN LAN. "On your own network" is
how a doc says LAN. A doc line may say "connect directly" in prose (friends connect directly to the host's PC);
"directly by IP" was the old name of Join by IP, and is gone with the mode name.

  connection_words.py             the scan of the template and the player docs, then the selftest's line
  connection_words.py --selftest  the two fixtures only

Exit: 0 clean; 1 a hit, a failing selftest, or a template that reads 0 msgids (a wrong path would read as clean).
"""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
POT = ROOT / "src" / "votv-coop" / "locale" / "multivoid.pot"

# Lower-case; a msgid is lower-cased before the substring test.
FORBIDDEN = ("p2p", "direct connect", "connection route", "signaling", "master server", "net.ice", "join by address")

# The player docs, relative to the repository root, and the words they may not carry. The site has its own repository
# and is not scanned here. Every translated README in docs/readme is read, so a new language is scanned from its first
# commit.
DOCS = ("README.md", ".github/ci/README_thunderstore.md", "docs/install.md", "docs/rules.md")
READMES = "docs/readme"
# The non-ASCII words are escaped, each named in its comment.
DOC_FORBIDDEN = FORBIDDEN + (
    "peer-to-peer", "master-server", "masterserver", "servidor maestro", "serveur ma\u00eetre", "servidor mestre",
    "\u043c\u0430\u0441\u0442\u0435\u0440-\u0441\u0435\u0440\u0432\u0435\u0440",  # the master, Russian
    "\u4e3b\u670d\u52a1\u5668",  # the master, Chinese
    "\u5c40\u57df\u7f51",  # LAN, Chinese
    "directly by ip", "direkt per ip", "directamente por ip", "directement par ip", "diretamente por ip",
    "\u043d\u0430\u043f\u0440\u044f\u043c\u0443\u044e \u043f\u043e ip",  # directly by IP, Russian
)
# Case-sensitive: Direct and its Spanish and Portuguese forms as a mode name (DirectX does not match), LAN not preceded
# by "VPN ". A wrapped "VPN" and "LAN" on two lines is a hit: the scan is per line, and the fix is one line.
DOC_PATTERNS = (re.compile(r"\bDirect(a|e|o)?\b"), re.compile(r"\bDiret(a|o)\b"), re.compile(r"(?<!VPN )\bLANs?\b"))

# One line per old phrasing the docs carried; each must hit on its own, so a dropped entry fails the selftest.
OLD_PHRASINGS = (
    "A Direct game.", "una partida Directa.", "un modo Directo.", "uma partida Direta.", "um modo Direto.",
    "outside a LAN.", "through the master server.", "den Master-Server.", "der Masterserver.", "el servidor maestro.",
    "au serveur ma\u00eetre.", "pelo servidor mestre.",
    "\u043c\u0430\u0441\u0442\u0435\u0440-\u0441\u0435\u0440\u0432\u0435\u0440\u0430",  # of the master, Russian
    "\u4e3b\u670d\u52a1\u5668",  # the master, Chinese
    "\u5c40\u57df\u7f51",  # LAN, Chinese
    "connect directly by IP", "direkt per IP", "directamente por IP", "directement par IP", "diretamente por IP",
    "\u043d\u0430\u043f\u0440\u044f\u043c\u0443\u044e \u043f\u043e IP",  # directly by IP, Russian
    "peer-to-peer", "P2P", "Direct connect", "the signaling relay", "connection route", "net.ice",
    "Friends can still use Join by address.",
)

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


def doc_hits(name, text):
    """[(where, word)] for every forbidden word or pattern in one doc's text."""
    found = []
    for n, line in enumerate(text.splitlines(), 1):
        low = line.lower()
        word = next((w for w in DOC_FORBIDDEN if w in low), None)
        if word is None:
            m = next((m for m in (p.search(line) for p in DOC_PATTERNS) if m), None)
            word = m.group(0) if m else None
        if word is not None:
            found.append(("%s:%d" % (name, n), word))
    return found


def selftest():
    dirty = '#: src/ui/a.cpp\nmsgid "Connection: p2p"\nmsgstr ""\n'
    clean = '#: src/ui/b.cpp\nmsgid "Hosted with: Open port"\nmsgstr ""\n'
    allowed = 'msgid "' + ALLOWED_EXACT[0] + '"\nmsgstr ""\n'
    ok = (len(hits(read_msgids(dirty))) == 1 and not hits(read_msgids(clean)) and not hits(read_msgids(allowed)))
    missed = [line for line in OLD_PHRASINGS if not doc_hits("d", line)]
    for line in missed:
        print("connection_words selftest: the old phrasing %r is not a hit" % line)
    doc_clean = "An Open port game, on your own network or a VPN LAN such as Radmin, on DirectX 11. [Relay](x)\n"
    ok = ok and not missed and not doc_hits("c", doc_clean)
    print("connection_words selftest: %s (one hit, one clean, the J28 exact match; %d old doc phrasings, one clean doc)"
          % ("PASS" if ok else "FAIL", len(OLD_PHRASINGS)))
    return ok


def main(argv):
    # A hit is printed with the doc's own text, which a Windows console's code page may not hold.
    sys.stdout.reconfigure(errors="backslashreplace")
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
    readmes = sorted(p.relative_to(ROOT).as_posix() for p in (ROOT / READMES).glob("*.md"))
    if not readmes:
        print("connection_words: %s holds no README (a wrong path would read as clean)" % READMES)
        return 1
    docs = DOCS + tuple(readmes)
    doc_found = []
    for rel in docs:
        path = ROOT / rel
        if not path.is_file():
            print("connection_words: the player doc %s is missing" % rel)
            return 1
        doc_found += doc_hits(rel, path.read_text(encoding="utf-8"))
    for where, word in doc_found:
        print("connection_words: '%s' in a player doc (%s)" % (word, where))
    bad = found or doc_found
    print("connection_words: %s (%d msgids, %d hits; %d player docs, %d hits)"
          % ("FAIL" if bad else "PASS", len(entries), len(found), len(docs), len(doc_found)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

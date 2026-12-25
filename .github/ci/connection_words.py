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

The same gate keeps the mod's sections of the game's Settings screen named. They stand on a page of their own, under the
Multiplayer button, so every MS_SECTION header of mod_settings_rows.inc is a bare name, never "Multiplayer: " and a name
(a file with no MS_SECTION at all fails: a wrong path would read as clean). The key bindings' header (kHeader of
mod_settings_binds_rows.cpp) stands among the game's keys and is "Multiplayer: " and a name. The names are read from the
table, never from a list here: a new section is covered the day it is added. Then no text names a section wrongly:

  - a path "Settings > Multiplayer: X" whose X is none of the table's names;
  - an old header or path: "Settings > Multiplayer" without a colon, "Settings > Voice chat", "Settings > Profile",
    "under Voice chat", "under Profile", "under Multiplayer" without a colon, "Multiplayer interface", "Multiplayer voice";
  - a path "Settings > Multiplayer: X > Y" whose Y is no row that stands in section X. A section's rows are its MS_* lines:
    a line's own label, or for a host's row of a config row (MS_SERVER_CHECK and its sisters) the CFG_LABEL of that row.

Those are scanned in every msgid, every player doc above, the docs that send a player to a section (SECTION_DOCS) and the
string literals of every config_registry_rows*.inc (the help text a player reads). A text is read as one line with its
whitespace runs joined, so a name wrapped over two lines is found, and the line where it starts is reported.

  connection_words.py             the scan of the template and the player docs, then the selftest's line
  connection_words.py --selftest  the fixtures only

Exit: 0 clean; 1 a hit, a failing selftest, a listed file that is missing, or a template that reads 0 msgids (a wrong
path would read as clean).
"""

import functools
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
POT = ROOT / "src" / "votv-coop" / "locale" / "multivoid.pot"
SECTIONS = ROOT / "src" / "votv-coop" / "include" / "ui" / "mod_settings" / "mod_settings_rows.inc"
BINDS = ROOT / "src" / "votv-coop" / "src" / "ui" / "mod_settings" / "mod_settings_binds_rows.cpp"
CONFIG_ROWS = ROOT / "src" / "votv-coop" / "include" / "coop" / "config"
CONFIG_ROWS_GLOB = "config_registry_rows*.inc"

# Lower-case; a msgid is lower-cased before the substring test.
FORBIDDEN = ("p2p", "direct connect", "connection route", "signaling", "master server", "net.ice", "join by address")

# The player docs, relative to the repository root, and the words they may not carry. The site has its own repository
# and is not scanned here. Every translated README in docs/readme is read, so a new language is scanned from its first
# commit.
DOCS = ("README.md", ".github/ci/README_thunderstore.md", "docs/install.md", "docs/rules.md")
READMES = "docs/readme"
# The docs that send a player to a section of the Settings screen: scanned for the section names only, not for the
# connection words (a doc about the code may say LAN).
SECTION_DOCS = ("docs/ui.md", "docs/join.md", "docs/master-server.md", "docs/moderation.md", "docs/players.md",
                "docs/voice-and-chat.md")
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
    "refused until it is set in Settings > Multiplayer: Connection > Your address.",
)

# The mod's sections of the game's Settings screen: a header names the section, and a text sends a player to it as
# "Settings > Multiplayer: <name>", the button and then the section. The key bindings' header carries this prefix.
SECTION_PREFIX = "Multiplayer: "
SECTION_LINE = re.compile(r"^\s*MS_SECTION\(")
SECTION_HEADER = re.compile(r'^\s*MS_SECTION\(\s*\w+\s*,\s*L10N_MARK_C\(\s*"settings section"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\)\s*\)\s*$')
# The rows of a section: the section id a header declares, a line with its own label, a host's row (its label is the
# registry's) and the registry's labels.
SECTION_ID = re.compile(r'^\s*MS_SECTION\(\s*(\w+)\s*,\s*L10N_MARK_C\(\s*"settings section"\s*,\s*"((?:[^"\\]|\\.)*)"',
                        re.MULTILINE)
# A label is marked plain, or, for an owned row, in the "settings row" context.
OWN_ROW = re.compile(r'^MS_(?!SECTION\b|SERVER_(?!OWNED\b|ACTION\b))\w+\(\s*\w+\s*,\s*(\w+)\s*,\s*'
                     r'(?:L10N_MARK\(|L10N_MARK_C\(\s*"settings row"\s*,)\s*"((?:[^"\\]|\\.)*)"', re.MULTILINE)
HOST_ROW = re.compile(r"^MS_SERVER_(?!OWNED\b|ACTION\b)\w+\(\s*(\w+)\s*,\s*(\w+)\b", re.MULTILINE)
CFG_LABEL = re.compile(r'CFG_LABEL\(\s*(\w+)\s*,\s*L10N_MARK\(\s*"((?:[^"\\]|\\.)*)"\s*\)\s*\)')
BINDS_HEADER = re.compile(r'constexpr\s+const\s+char\s*\*\s*kHeader\s*=\s*L10N_MARK\(\s*"((?:[^"\\]|\\.)*)"\s*\)\s*;')

# Between the words of a path a doc may put spaces, line breaks, bold or code marks.
_SEP = r"[\s*`]*"

# The old names, each case-insensitive: a path whose "Multiplayer" step has no colon (the old General), the old header
# words, and "under <old name>" (the old way to send a player to a section). None of them has a use in a current text.
OLD_SECTION_NAMES = (
    re.compile(r"settings" + _SEP + ">" + _SEP + r"multiplayer(?![*`]*:)", re.IGNORECASE),
    re.compile(r"settings" + _SEP + ">" + _SEP + r"voice chat", re.IGNORECASE),
    re.compile(r"settings" + _SEP + ">" + _SEP + r"profile", re.IGNORECASE),
    re.compile(r"under" + _SEP + r"voice chat", re.IGNORECASE),
    re.compile(r"under" + _SEP + r"profile", re.IGNORECASE),
    re.compile(r"under" + _SEP + r"multiplayer(?![*`]*:)", re.IGNORECASE),
    re.compile(r"multiplayer interface", re.IGNORECASE),
    re.compile(r"multiplayer voice", re.IGNORECASE),   # the key bindings' old header
)

# Fixtures of the selftest only: the table's own names and rows are read from mod_settings_rows.inc by the scan.
FIXTURE_NAMES = {
    "Profile": ("Your name",), "Connection": ("Online services", "Your address"), "Hosting": ("Player limit",),
    "Co-op rules": ("Holidays",), "Custom content": (), "Voice chat": ("Talk mode",), "Interface": ("Mod language",),
    "Nameplates": ("Style",),
}

# One old or wrong naming per entry; each must hit as a msgid and as a doc text, so a dropped pattern fails the selftest.
OLD_SECTION_PHRASINGS = (
    "Turn them on in Settings > Multiplayer, or join by IP.",
    "Settings > Multiplayer > Your address.",
    "Settings > Multiplayer interface",
    "Settings > Voice chat",
    "Settings > Profile",
    "Turn on Voice chat in Settings, under Voice chat.",
    "Your name is under Profile.",
    "The rows are under Multiplayer.",
    "Multiplayer interface: size, network stats, fonts.",
    "The four voice keys have rows under Multiplayer voice.",
    "Settings > Multiplayer: Genral > Online services.",
    "Settings > Multiplayer: Voice",
    "Settings > Multiplayer:Connection",
    "Settings > Multiplayer: General > Online services.",
    "Settings > Multiplayer: Server",
    "Settings >\nVoice chat",
    "**Settings > Voice chat**",
    "Settings > **Multiplayer** > Your address.",
    # The right row under the wrong section, and a row no section has.
    "Settings > Multiplayer: Profile > Online services.",
    "**Settings > Multiplayer: Hosting** > Holidays",
    "Settings > Multiplayer: Connection > Online servers.",
)
# Phrasings that name a section as ours and must stay clean.
NEW_SECTION_PHRASINGS = (
    "Settings > Multiplayer: Connection > Online services.",
    "Settings > Multiplayer: Voice chat",
    "Settings > Multiplayer: Voice chat > Talk mode",
    "Settings > Multiplayer: Profile",
    "Settings > Multiplayer: Interface",
    "Settings > Multiplayer: Co-op rules > Holidays, or /set.",
    "**Settings > Multiplayer: Connection**",
    "Settings >\nMultiplayer: Connection > Online services.",
    "The rows are under Multiplayer: Voice chat.",
    "Settings > Multiplayer: **Connection** > **Your address**",
    "Settings > Multiplayer: `Connection`",
    "Settings > **Multiplayer**: Connection",
    "**Settings > Multiplayer:** Connection",
    "Settings > Multiplayer: Connection\u4e2d",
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


def normalise(text):
    """(text with every whitespace run joined to one space, the offset in `text` of each of its characters)."""
    out = []
    starts = []
    for m in re.finditer(r"\S+", text):
        if out:
            out.append(" ")
            starts.append(m.start())
        out.append(m.group(0))
        starts.extend(range(m.start(), m.end()))
    return "".join(out), starts


@functools.lru_cache(maxsize=None)
def _patterns(names):
    """The old names, and the path whose step after "Multiplayer:" is none of `names`."""
    alt = "|".join(re.escape(n) for n in sorted(names, key=len, reverse=True)) or "(?!)"
    unknown = re.compile(r"(?i:settings" + _SEP + ">" + _SEP + r"multiplayer[*`]*):(?![*`]* [*`\"]*(?:" + alt + r")(?![A-Za-z0-9_]))")
    return OLD_SECTION_NAMES + (unknown,)


@functools.lru_cache(maxsize=None)
def _row_path(names):
    """A path that goes on from a section's name to a row: group 1 is the section, the row's words follow the match."""
    alt = "|".join(re.escape(n) for n in sorted(names, key=len, reverse=True)) or "(?!)"
    return re.compile(r"(?i:settings" + _SEP + ">" + _SEP + r"multiplayer[*`]*):[*`]* [*`\"]*(" + alt + r")(?![A-Za-z0-9_])"
                      r"[*`\"]*" + _SEP + ">" + r"[\s*`\"]*")


def _starts_with_row(text, labels):
    return any(text.startswith(label) and not re.match(r"[A-Za-z0-9_]", text[len(label):]) for label in labels)


def section_matches(text, names):
    """[(offset in `text` where the match starts, the matched words)] of every wrong naming of a mod section, in order.
    `names` maps each section's name to the labels of the rows that stand in it."""
    norm, starts = normalise(text)
    found = []
    for p in _patterns(tuple(names)):
        for m in p.finditer(norm):
            found.append((starts[m.start()], m.group(0)))
    for m in _row_path(tuple(names)).finditer(norm):
        rest = norm[m.end():]
        if not _starts_with_row(rest, names[m.group(1)]):
            found.append((starts[m.start()], m.group(0) + rest[:40]))
    return sorted(found)


def old_section_name(text, names):
    """The first wrong naming of a mod section that `text` carries, or None."""
    found = section_matches(text, names)
    return found[0][1] if found else None


def hits(entries, names):
    """[(msgid, source, word)] for every msgid that carries a forbidden word and is not allowed exactly."""
    found = []
    for msgid, source in entries:
        if msgid in ALLOWED_EXACT:
            continue
        low = msgid.lower()
        word = next((w for w in FORBIDDEN if w in low), None) or old_section_name(msgid, names)
        if word is not None:
            found.append((msgid, source, word))
    return found


def doc_hits(name, text, names, sections_only=False):
    """[(where, word)] for every forbidden word or pattern in one doc's text; with `sections_only`, only a wrong section name."""
    found = []
    if not sections_only:
        for n, line in enumerate(text.splitlines(), 1):
            low = line.lower()
            word = next((w for w in DOC_FORBIDDEN if w in low), None)
            if word is None:
                m = next((m for m in (p.search(line) for p in DOC_PATTERNS) if m), None)
                word = m.group(0) if m else None
            if word is not None:
                found.append((n, word))
    for offset, word in section_matches(text, names):
        found.append((text.count("\n", 0, offset) + 1, word))
    return [("%s:%d" % (name, n), word) for n, word in sorted(found)]


def literal_runs(text):
    """[(the concatenated text of a run of adjacent C string literals, the line of each of its characters)] of a source text,
    so a help text split over several literals reads as the player reads it. A literal does not span lines."""
    one = r'"(?:[^"\\\n]|\\.)*"'
    runs = []
    for m in re.finditer(one + r"(?:\s*" + one + r")*", text):
        chars = []
        lines = []
        for lit in re.finditer(r'"((?:[^"\\\n]|\\.)*)"', m.group(0)):
            piece = _decode(lit.group(1))
            line = text.count("\n", 0, m.start() + lit.start()) + 1
            chars.append(piece)
            lines.extend([line] * len(piece))
        runs.append(("".join(chars), lines))
    return runs


def literal_hits(name, text, names):
    """[(where, word)] for every wrong section name in the string literals of one source text."""
    found = []
    for run, lines in literal_runs(text):
        for offset, word in section_matches(run, names):
            found.append((lines[offset] if offset < len(lines) else lines[-1], word))
    return [("%s:%d" % (name, n), word) for n, word in sorted(found)]


def section_names(text):
    """The names of the mod's sections (their headers), read from the table's text."""
    names = []
    for raw in text.splitlines():
        if raw.lstrip().startswith("//"):
            continue
        m = SECTION_HEADER.match(raw)
        if m is not None and _section_why(m.group(1)) is None:
            names.append(m.group(1))
    return names


def section_rows(table_text, registry_texts):
    """{a section's name: the labels of the rows that stand in it}, read from the table's text and the registry's."""
    code = "\n".join(ln for ln in table_text.splitlines() if not ln.lstrip().startswith("//"))
    ids = {ident: header for ident, header in SECTION_ID.findall(code) if _section_why(header) is None}
    rows = {name: [] for name in section_names(table_text)}
    labels = {}
    for text in registry_texts:
        labels.update((row, _decode(label)) for row, label in CFG_LABEL.findall(text))
    for ident, label in OWN_ROW.findall(code):
        if ident in ids:
            rows[ids[ident]].append(_decode(label))
    for row, ident in HOST_ROW.findall(code):
        if ident in ids and row in labels:
            rows[ids[ident]].append(labels[row])
    return {name: tuple(found) for name, found in rows.items()}


def _section_why(header):
    """Why a section header is not a bare name, or None."""
    if not header.strip():
        return "an MS_SECTION header with no name"
    if header.lower().startswith("multiplayer"):
        return "the section header '%s' starts with 'Multiplayer': the page's button says that" % header
    return None


def _header_why(header):
    """Why the key bindings' header is not the prefix and a name, or None."""
    if not header.startswith(SECTION_PREFIX):
        return "the section header '%s' does not start with '%s'" % (header, SECTION_PREFIX)
    if not header[len(SECTION_PREFIX):].strip():
        return "the section header '%s' has no name after '%s'" % (header, SECTION_PREFIX)
    return None


def section_hits(text):
    """[(line, why)] for a mod_settings_rows.inc text: a header that is not a bare name or cannot be read, and a text
    with no MS_SECTION at all. A comment line (its macro list) is not a section."""
    found = []
    seen = 0
    for n, raw in enumerate(text.splitlines(), 1):
        if raw.lstrip().startswith("//") or not SECTION_LINE.match(raw):
            continue
        seen += 1
        m = SECTION_HEADER.match(raw)
        if m is None:
            found.append((n, "an MS_SECTION whose header is not a literal of the form L10N_MARK_C(\"settings section\", \"...\")"))
        else:
            why = _section_why(m.group(1))
            if why:
                found.append((n, why))
    if seen == 0:
        found.append((0, "no MS_SECTION at all (the gate read the wrong file)"))
    return found


def binds_hits(text):
    """[(line, why)] for the key bindings' source text: its header must be the prefix and a name too."""
    m = BINDS_HEADER.search(text)
    if m is None:
        return [(0, "no kHeader = L10N_MARK(\"...\") (the gate read the wrong file, or the header changed shape)")]
    why = _header_why(m.group(1))
    return [(text.count("\n", 0, m.start()) + 1, why)] if why else []


def selftest():
    dirty = '#: src/ui/a.cpp\nmsgid "Connection: p2p"\nmsgstr ""\n'
    clean = '#: src/ui/b.cpp\nmsgid "Hosted with: Open port"\nmsgstr ""\n'
    allowed = 'msgid "' + ALLOWED_EXACT[0] + '"\nmsgstr ""\n'
    n = FIXTURE_NAMES
    ok = (len(hits(read_msgids(dirty), n)) == 1 and not hits(read_msgids(clean), n) and not hits(read_msgids(allowed), n))
    missed = [line for line in OLD_PHRASINGS if not doc_hits("d", line, n)]
    for line in missed:
        print("connection_words selftest: the old phrasing %r is not a hit" % line)
    doc_clean = "An Open port game, on your own network or a VPN LAN such as Radmin, on DirectX 11. [Relay](x)\n"
    ok = ok and not missed and not doc_hits("c", doc_clean, n)
    ok = selftest_sections() and ok
    print("connection_words selftest: %s (one hit, one clean, the J28 exact match; %d old doc phrasings, one clean doc; "
          "%d old section phrasings, %d new ones clean, the section headers, the key bindings' header, the literals)"
          % ("PASS" if ok else "FAIL", len(OLD_PHRASINGS), len(OLD_SECTION_PHRASINGS), len(NEW_SECTION_PHRASINGS)))
    return ok


def selftest_sections():
    """The section gate on fixtures: each wrong naming must hit as a msgid, a doc and a source literal, each right one must
    stay clean, the match must start on its own line of a wrapped text, and the header checks must refuse a bare header,
    an empty name, an unreadable one and a file with no MS_SECTION."""
    ok = True
    n = FIXTURE_NAMES
    for phrase in OLD_SECTION_PHRASINGS:
        if not hits([(phrase, "")], n) or not doc_hits("d", phrase, n, True) or not literal_hits("l", '"%s"' % phrase.replace("\n", " "), n):
            print("connection_words selftest: the wrong section naming %r is not a hit" % phrase)
            ok = False
    for phrase in NEW_SECTION_PHRASINGS:
        if hits([(phrase, "")], n) or doc_hits("c", phrase, n, True) or literal_hits("l", '"%s"' % phrase.replace("\n", " "), n):
            print("connection_words selftest: the section naming %r is a hit" % phrase)
            ok = False
    where = doc_hits("w", "one\ntwo Settings >\nVoice chat\nfour", n, True)
    if [w for w, _ in where] != ["w:2"]:
        print("connection_words selftest: a wrapped name started on %r, expected w:2" % [w for w, _ in where])
        ok = False
    split = 'MS("The row is in Settings > Multiplayer: "\n   "Profil")\nMS("fine")\n'
    got = [w for w, _ in literal_hits("s", split, n)]
    if got != ["s:1"]:
        print("connection_words selftest: a name split over two literals read as %r, expected s:1" % got)
        ok = False
    owned = ('MS_SECTION(kA, L10N_MARK_C("settings section", "Multiplayer: Profile"))\n'
             'MS_SERVER_OWNED(x, kA, L10N_MARK_C("settings row", "Your name"), L10N_MARK("d"), o, r, w)\n')
    if section_rows(owned, ()) != {"Profile": ("Your name",)}:
        print("connection_words selftest: an owned row's label in its context is not read: %r" % section_rows(owned, ()))
        ok = False
    macro = '#define MS_SECTION(id, header)\n//   MS_SECTION(id, header)   a section\n'
    good = macro + 'MS_SECTION(kA, L10N_MARK_C("settings section", "Profile"))\nMS_CHECK(x)\n'
    prefixed = good + 'MS_SECTION(kB, L10N_MARK_C("settings section", "Multiplayer: Profile"))\n'
    odd = good + 'MS_SECTION(kB, L10N_MARK("Connection"))\n'
    nameless = good + 'MS_SECTION(kB, L10N_MARK_C("settings section", ""))\n'
    for name, text, want in (("a bare header", good, []), ("a prefixed header", prefixed, [(5, "")]),
                             ("an unreadable header", odd, [(5, "")]), ("a header with no name", nameless, [(5, "")]),
                             ("no MS_SECTION", "MS_CHECK(x)\n", [(0, "")]),
                             ("the macro comment alone", "//   MS_SECTION(id, header)\n", [(0, "")])):
        got = [line for line, _ in section_hits(text)]
        if got != [line for line, _ in want]:
            print("connection_words selftest: %s read as lines %r, expected %r" % (name, got, [line for line, _ in want]))
            ok = False
    if section_names(good + 'MS_SECTION(kB, L10N_MARK_C("settings section", "Voice chat"))\n') != ["Profile", "Voice chat"]:
        print("connection_words selftest: the names read from the table are not Profile and Voice chat")
        ok = False
    table = good.replace("MS_CHECK(x)\n", 'MS_CHECK(a, kA, L10N_MARK("Your name"),\n    L10N_MARK("d"))\n'
                                          "MS_SERVER_CHECK(b, kA)\n")
    got = section_rows(table, ['CFG_LABEL(b, L10N_MARK("Player limit"))'])
    if got != {"Profile": ("Your name", "Player limit")}:
        print("connection_words selftest: the rows read from the table are %r" % got)
        ok = False
    for name, text, want in (("a prefixed key bindings header", 'constexpr const char* kHeader = L10N_MARK("Multiplayer: Voice chat");', 0),
                             ("a bare key bindings header", 'x\nconstexpr const char* kHeader = L10N_MARK("Voice chat");', 1),
                             ("a nameless key bindings header", 'constexpr const char* kHeader = L10N_MARK("Multiplayer: ");', 1),
                             ("no key bindings header", "int x;", 1)):
        if len(binds_hits(text)) != want:
            print("connection_words selftest: %s read as %d hits, expected %d" % (name, len(binds_hits(text)), want))
            ok = False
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
    for path, what in ((SECTIONS, "the sections table"), (BINDS, "the key bindings' source")):
        if not path.is_file():
            print("connection_words: %s %s is missing" % (what, path))
            return 1
    rows = sorted(CONFIG_ROWS.glob(CONFIG_ROWS_GLOB))
    if not rows:
        print("connection_words: %s holds no %s (a wrong path would read as clean)" % (CONFIG_ROWS, CONFIG_ROWS_GLOB))
        return 1
    sections_text = SECTIONS.read_text(encoding="utf-8")
    names = section_rows(sections_text, [p.read_text(encoding="utf-8") for p in rows])
    if not any(names.values()):
        print("connection_words: no row of any section was read from %s" % SECTIONS)
        return 1
    section_found = [(SECTIONS.relative_to(ROOT).as_posix(), line, why) for line, why in section_hits(sections_text)]
    section_found += [(BINDS.relative_to(ROOT).as_posix(), line, why) for line, why in binds_hits(BINDS.read_text(encoding="utf-8"))]
    for rel, line, why in section_found:
        print("connection_words: %s (%s:%d)" % (why, rel, line))
    entries = read_msgids(POT.read_text(encoding="utf-8"))
    if not entries:
        print("connection_words: the template reads 0 msgids")
        return 1
    found = hits(entries, names)
    for msgid, source, word in found:
        print("connection_words: '%s' in a msgid (%s): %s" % (word, source or "no source", msgid))
    readmes = sorted(p.relative_to(ROOT).as_posix() for p in (ROOT / READMES).glob("*.md"))
    if not readmes:
        print("connection_words: %s holds no README (a wrong path would read as clean)" % READMES)
        return 1
    docs = DOCS + tuple(readmes)
    doc_found = []
    for rel in docs + SECTION_DOCS:
        path = ROOT / rel
        if not path.is_file():
            print("connection_words: the player doc %s is missing" % rel)
            return 1
        doc_found += doc_hits(rel, path.read_text(encoding="utf-8"), names, rel in SECTION_DOCS)
    for path in rows:
        doc_found += literal_hits(path.relative_to(ROOT).as_posix(), path.read_text(encoding="utf-8"), names)
    for where, word in doc_found:
        print("connection_words: '%s' in a player text (%s)" % (word, where))
    bad = found or doc_found or section_found
    print("connection_words: %s (%d msgids, %d hits; %d player docs, %d section docs, %d config files, %d hits; section headers, %d hits)"
          % ("FAIL" if bad else "PASS", len(entries), len(found), len(docs), len(SECTION_DOCS), len(rows), len(doc_found),
             len(section_found)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

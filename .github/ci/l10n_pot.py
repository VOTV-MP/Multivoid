#!/usr/bin/env python3
"""l10n_pot -- the mod's translation template, and the gate that keeps the call sites honest.

The template (src/votv-coop/locale/multivoid.pot) is every msgid the mod looks up, extracted from the files that may
hold player text: the allowlist below, kept by hand beside the translation layer's design and never guessed. A
contributor without the maintainer's local tools regenerates it with this script; MTA runs xgettext for the same
job, and ours is a script because the markers inside the config tables and the allowlist are ours.

Extraction reads C++ as tokens (comments and strings skipped as the compiler skips them), takes `l10n::T`,
`l10n::Tc`, `l10n::Tn`, `L10N_MARK`, `L10N_MARK_C` and `L10N_MARK_N` whose arguments are string literals, joins
adjacent literals and decodes escapes as the compiler does, and writes entries sorted by (msgctxt, msgid) with
file-name references and no line numbers, so the template changes only when a string does. A non-literal argument
(a drawer's `T(entry.name)`) is not extracted: its literal was marked where it is defined.

Usage:
  l10n_pot.py            writes the template and the pseudo-locale (locale/en_XA.po), then merges every pack
                         (locale/*.po but en_XA) against it and says what each gained, lost, carried (~) and kept as a note (!)
  l10n_pot.py --check    the gate: exits 1 on a stale template or pseudo-locale, a pack the template would change,
                         or any rule below
  l10n_pot.py --merge <pack.po>
                         rewrites one pack against the template, as msgmerge does: a new line empty, a gone one
                         dropped, a changed English line (msgids >= 60% alike) keeping its translation as a fuzzy
                         draft with the old English in `#|` lines (a draft whose placeholders no longer fit the new
                         English stays as translator comments on an empty entry); refused while the template is
                         stale. The pack tooling is l10n_pack.py.
  --root <dir>           with any of the above: the repository root to read and write, for the drill's fixture tree

The gate's rules (the translation layer's design, WP-4):
  1. an extraction call or marker with a literal argument in a file outside the allowlist;
  2. an English msgid with a '%' that the conversion grammar refuses, a msgid with two or more conversions that are
     not numbered, or a plural pair whose msgids differ in their conversions;
  3. an l10n::Fmt or l10n::FmtSpan call whose format is an l10n::T family call on literals and whose argument count
     differs from that msgid's conversions;
  4. a shipped pack (locale/*.po) holding a msgid the template does not;
  5. a non-empty msgstr of a shipped pack, a fuzzy draft included, that the runtime's printf check would refuse;
  6. a shipped pack whose content merging it against the template would change (run the plain command); a pack an
     editor re-wrapped or re-ordered the flags of says the same and passes, and the plain run leaves it as saved.
The check also prints, for every pack but the pseudo-locale, how much of it a person has reviewed; counts never fail.
"""

import pathlib
import re
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from l10n_pack import conversions, count_pack, differs, merge_pack, merge_report, pack_report, quote, signature  # noqa: E402
# Re-exported: the scripts that read a pack through this module (the lane's drafting tools) keep their names.
from l10n_pack import holders, merge_text, parse_po, read_text, same_holders  # noqa: E402,F401

ROOT = pathlib.Path(__file__).resolve().parents[2]
MOD = ROOT / "src" / "votv-coop"
TEMPLATE = MOD / "locale" / "multivoid.pot"
# The pseudo-locale: every line the English in [[ ]], its conversions intact. Embedded like a real pack, it is how a
# run proves every surface looks its text up -- the l10n drill's translated arm, a screenshot where a line without
# brackets is one that is not -- whatever a real pack covers, and the selftest's read of every embedded pack puts each
# English msgid through the C++ conversion check. Android's tag for the same instrument; a player may pick it.
PSEUDO = MOD / "locale" / "en_XA.po"
# The files that may hold player text (the design's D6), relative to src/votv-coop/. Edited with each call-site
# sheet; a file outside it may not extract.
ALLOWLIST = [
    "include/coop/commands/command_dispatcher.h",
    "include/coop/config/config_registry_rows.inc",
    "include/coop/config/config_registry_rows_haunts.inc",
    "include/coop/net/lobby_code.h",
    "include/coop/net/master_slots.h",
    "include/coop/permissions/permission_files.h",
    "include/coop/permissions/rights_lines.h",
    "include/ui/browser_code_window.h",
    "include/ui/mod_settings/mod_settings_rows.inc",
    "src/coop/bug_report/report_bundle.cpp",
    "src/coop/bug_report/report_files.cpp",
    "src/coop/bug_report/report_form.cpp",
    "src/coop/building/build_place.cpp",
    "src/coop/building/building_inert.cpp",
    "src/coop/building/roll_ask.cpp",
    "src/coop/build_trust/build_claim.cpp",
    "src/coop/cheats/cheat_request.cpp",
    "src/coop/cheats/cheat_told.cpp",
    "src/coop/cheats/birth_press.cpp",
    "src/coop/cheats/sandbox_gate.cpp",
    "src/coop/cheats/self_teleport.cpp",
    "src/coop/cheats/world_cheats.cpp",
    "src/coop/commands/command_complete.cpp",
    "src/coop/commands/command_sync.cpp",
    "src/coop/comms/chat_channels_file.cpp",
    "src/coop/server_profile/chat_choice.cpp",
    "src/coop/comms/chat_words.cpp",
    "src/coop/comms/mute_notice.cpp",
    "src/coop/comms/peer_action_feed.cpp",
    "src/coop/config/setting_words.cpp",
    "src/coop/content_policy/offer.cpp",
    "src/coop/content_policy/transfer_hud.cpp",
    "src/coop/creatures/kerfur_command_answer.cpp",
    "src/coop/dev/event_trigger.cpp",
    "src/coop/dev/hs_drill_host.cpp",
    "src/coop/dev/hs_drill_window.cpp",
    "src/coop/dev/mod_settings_drill_closed.cpp",
    "src/coop/dev/mod_settings_drill_closed_pair.cpp",
    "src/coop/dev/mod_settings_drill_page.cpp",
    "src/coop/dev/mod_settings_drill_refused.cpp",
    "src/coop/dispatch/event_feed.cpp",
    "src/coop/interactables/atv_passenger.cpp",
    "src/coop/interactables/atv_spawn_ask.cpp",
    "src/coop/interactables/claim_deny_gate.cpp",
    "src/coop/interactables/physmods_ask.cpp",
    "src/coop/interactables/world_repair.cpp",
    "src/coop/items/player_profile_notices.cpp",
    "src/coop/items/signal_module.cpp",
    "src/coop/items/walkie_item.cpp",
    "src/coop/items/walkie_rows.cpp",
    "src/coop/mod_environment/mods_notice.cpp",
    "src/coop/net/end_reason.cpp",
    "src/coop/notice/hint_queue.cpp",
    "src/coop/permissions/rights_told.cpp",
    "src/coop/custom_picture/custom_picture_names.cpp",
    "src/coop/object_content/kinds/paper_drawable_lane.cpp",
    "src/coop/object_content/kinds/whiteboard_lane.cpp",
    "src/coop/player/local_body.cpp",
    "src/coop/player/nameplate.cpp",
    "src/coop/player/nick_color.cpp",
    "src/coop/player/plate_right.cpp",
    "src/coop/player/player_profile_store.cpp",
    "src/coop/player/run_end_travel.cpp",
    "src/coop/player/sleep_sync.cpp",
    "src/coop/player/vidcam_hint.cpp",
    "src/coop/printer_model/printer_model_host.cpp",
    "src/coop/props/container_act_request.cpp",
    "src/coop/props/pack_handover.cpp",
    "src/coop/props/printer_job_client.cpp",
    "src/coop/props/prop_act_erie.cpp",
    "src/coop/props/prop_act_lines.cpp",
    "src/coop/props/prop_tool_flags.cpp",
    "src/coop/props/remover_request.cpp",
    "src/coop/save/save_transfer.cpp",
    "src/coop/server_skins/server_skins_host.cpp",
    "src/coop/session/player_handshake.cpp",
    "src/coop/session/player_handshake_prefs.cpp",
    "src/coop/session/host_code.cpp",
    "src/coop/session/host_start.cpp",
    "src/coop/session/host_state.cpp",
    "src/coop/session/player_handshake_version.cpp",
    "src/coop/session/server_settings_sync.cpp",
    "src/coop/voice/voice_chat.cpp",
    "src/coop/voice/walkie.cpp",
    "src/coop/session/session_join.cpp",
    "src/coop/session/session_manager.cpp",
    "src/coop/session/session_update_check.cpp",
    "src/coop/world/bury/bury_dig_client.cpp",
    "src/coop/world/cover_sync.cpp",
    "src/coop/world/media_device_sync.cpp",
    "src/harness/world_boot.cpp",
    "src/ui/moderation_window.cpp",
    "src/ui/host_access_window.cpp",
    "src/ui/browser_code_window.cpp",
    "src/ui/browser_input_screens.cpp",
    "src/ui/password_catcher.cpp",
    "src/ui/boot_warning_dialog.cpp",
    "src/ui/bug_report_window.cpp",
    "src/ui/chat/chat_bar.cpp",
    "src/ui/chat/chat_editor.cpp",
    "src/ui/chat/chat_editor_preview.cpp",
    "src/ui/chat/chat_editor_rows.cpp",
    "src/ui/chat/chat_lines.cpp",
    "src/ui/chat/chat_suggest.cpp",
    "src/ui/content_offer_dialog.cpp",
    "src/ui/data_place_dialogs.cpp",
    "src/ui/data_place_found.cpp",
    "src/ui/data_place_window.cpp",
    "src/ui/end_reason_dialog.cpp",
    "src/ui/game_build_dialog.cpp",
    "src/ui/host_tools/spawn_menu_strip.cpp",
    "src/ui/host_bar.cpp",
    "src/ui/host_session_settings.cpp",
    "src/ui/host_session_settings_build.cpp",
    "src/ui/host_session_settings_state.h",
    "src/ui/identity_notice.cpp",
    "src/ui/join_cover.cpp",
    "src/ui/link_format.cpp",
    "src/ui/mod_settings/mod_settings_binds_rows.cpp",
    "src/ui/mod_settings/mod_settings_content.cpp",
    "src/ui/mod_settings/mod_settings_host_rows.cpp",
    "src/ui/mod_settings/mod_settings_nameplates.cpp",
    "src/ui/mod_settings/mod_settings_place.cpp",
    "src/ui/mod_settings/mod_settings_profile.cpp",
    "src/ui/mod_settings/mod_settings_row_rules.cpp",
    "src/ui/mod_settings/mod_settings_rows.cpp",
    "src/ui/mod_settings/mod_settings_stage.cpp",
    "src/ui/multiplayer_menu.cpp",
    "src/ui/net_stats_panel.cpp",
    "src/ui/ping_marks.cpp",
    "src/ui/pause_players/pause_players.cpp",
    "src/ui/pause_players/pause_players_band.cpp",
    "src/ui/pause_players/pause_players_button.cpp",
    "src/ui/pause_players/pause_players_details.cpp",
    "src/ui/pause_players/pause_players_page.cpp",
    "src/ui/pause_players/pause_players_pool.cpp",
    "src/ui/pause_players/pause_players_records.cpp",
    "src/ui/pause_players/pause_players_rights.cpp",
    "src/ui/pause_players/pause_players_status.cpp",
    "src/ui/host_tools/event_words.cpp",
    "src/ui/host_tools/host_tools_creatures.cpp",
    "src/ui/host_tools/host_tools_event_list.cpp",
    "src/ui/host_tools/host_tools_event_pane.cpp",
    "src/ui/host_tools/host_tools_events.cpp",
    "src/ui/host_tools/host_tools_item_list.cpp",
    "src/ui/host_tools/host_tools_items.cpp",
    "src/ui/host_tools/host_tools_myself.cpp",
    "src/ui/host_tools/host_tools_rows.cpp",
    "src/ui/host_tools/host_tools_window.cpp",
    "src/ui/host_tools/host_tools_world.cpp",
    "src/ui/profile_hint.cpp",
    "src/ui/screenshot_key.cpp",
    "src/ui/server_browser_actions.cpp",
    "src/ui/server_browser_filter.cpp",
    "src/ui/server_browser_native.cpp",
    "src/ui/skins_screen/catalog_page.cpp",
    "src/ui/skins_screen/catalog_pane.cpp",
    "src/ui/skins_screen/catalog_tiles.cpp",
    "src/ui/skins_screen/convert_page.cpp",
    "src/ui/skins_screen/convert_pane.cpp",
    "src/ui/skins_screen/convert_words.cpp",
    "src/ui/skins_screen/skins_entry.cpp",
    "src/ui/skins_screen/skins_pane.cpp",
    "src/ui/skins_screen/skins_pieces.cpp",
    "src/ui/skins_screen/skins_screen.cpp",
    "src/ui/skins_screen/skins_tabs.cpp",
    "src/ui/skins_screen/skins_tiles.cpp",
    "src/ui/server_browser_pane.cpp",
    "src/ui/server_browser_panels.cpp",
    "src/ui/server_browser_table.cpp",
    "src/coop/player/skin_label.cpp",
    "src/coop/voice/toy_voice_words.cpp",
    "src/coop/dev/turn_on_drill.cpp",
    "src/coop/dev/turn_on_drill_fit.cpp",
    "src/coop/dev/skins_screen_drill_press.cpp",
    "src/coop/dev/catalog_drill.cpp",
    "src/coop/dev/catalog_drill_arms.cpp",
    "src/coop/dev/skins_convert_drill.cpp",
    "src/ui/services_turn_on.cpp", "src/ui/mod_settings/mod_settings_page.cpp",
    "src/ui/settings_check_dialog.cpp",
    "src/ui/thanks_msgids.inc",
    "src/ui/voice_lines.cpp",
    "src/ui/world_rules_window.cpp",
]
# The layer itself, which looks strings up on purpose and extracts nothing.
EXEMPT_DIRS = ("src/l10n/", "include/l10n/")

EXTRACT = {"l10n::T": ("id",), "l10n::Tc": ("ctx", "id"), "l10n::Tn": ("id", "plural", None),
           "L10N_MARK": ("id",), "L10N_MARK_C": ("ctx", "id"), "L10N_MARK_N": ("id", "plural")}
T_FAMILY = ("l10n::T", "l10n::Tc", "l10n::Tn")

HEADER = """# The Multivoid interface's translation template. Generated by .github/ci/l10n_pot.py; never edited by hand.
# A translation is a copy of this file named <ll_CC>.po (zh_CN.po), with msgstr filled in.
msgid ""
msgstr ""
"Project-Id-Version: Multivoid\\n"
"Content-Type: text/plain; charset=UTF-8\\n"
"Content-Transfer-Encoding: 8bit\\n"
"Plural-Forms: nplurals=INTEGER; plural=EXPRESSION;\\n"
"""


# ---- tokens ------------------------------------------------------------------------------------------------

TOKEN = re.compile(r"""
    (?P<comment>//[^\n]*|/\*.*?\*/)
  | (?P<raw>(?:u8|u|U|L)?R"(?P<delim>[^()\\ ]{0,16})\((?P<rawbody>.*?)\)(?P=delim)")
  | (?P<string>(?:u8|u|U|L)?"(?:[^"\\\n]|\\.)*")
  | (?P<char>(?:u8|u|U|L)?'(?:[^'\\\n]|\\.)*')
  | (?P<ident>[A-Za-z_][A-Za-z_0-9]*(?:::[A-Za-z_][A-Za-z_0-9]*)*)
  | (?P<punct>[()\[\]{},;])
  | (?P<other>\S)
""", re.S | re.X)


def decode(literal):
    """A narrow C++ string literal's bytes, as the compiler decodes them (the escapes our sources use)."""
    body = literal[literal.index('"') + 1:-1]
    out = bytearray()
    i = 0
    simple = {"n": 10, "t": 9, "r": 13, "\\": 92, '"': 34, "'": 39, "a": 7, "b": 8, "f": 12, "v": 11, "0": 0}
    while i < len(body):
        c = body[i]
        if c != "\\":
            out += c.encode("utf-8")
            i += 1
            continue
        e = body[i + 1]
        if e == "x":
            j = i + 2
            while j < len(body) and body[j] in "0123456789abcdefABCDEF":
                j += 1
            out.append(int(body[i + 2:j], 16) & 0xFF)
            i = j
        elif e == "u" or e == "U":
            n = 4 if e == "u" else 8
            out += chr(int(body[i + 2:i + 2 + n], 16)).encode("utf-8")
            i += 2 + n
        elif e in "01234567" and not (e == "0" and (i + 2 >= len(body) or body[i + 2] not in "01234567")):
            j = i + 1
            while j < len(body) and j < i + 4 and body[j] in "01234567":
                j += 1
            out.append(int(body[i + 1:j], 8) & 0xFF)
            i = j
        else:
            out.append(simple.get(e, ord(e)))
            i += 2
    try:
        return out.decode("utf-8")
    except UnicodeDecodeError:
        return None   # bytes a test feeds on purpose: never a msgid


def tokens(text):
    for m in TOKEN.finditer(text):
        kind = m.lastgroup
        if kind in ("comment",):
            continue
        if kind == "raw":
            yield ("string", None, m.start())   # a raw string is never a msgid here
        elif kind == "string":
            lit = m.group("string")
            yield ("string", None if lit[0] in "uUL" and not lit.startswith("u8") else decode(lit), m.start())
        elif kind == "delim" or kind == "rawbody":
            continue
        else:
            yield (kind, m.group(kind), m.start())


def calls(toks):
    """(name, args, position) for every identifier followed by '(', args as token lists split at top-level commas."""
    for i, (kind, val, pos) in enumerate(toks):
        if kind != "ident" or i + 1 >= len(toks) or toks[i + 1][1] != "(":
            continue
        depth, j, args, cur = 0, i + 1, [], []
        while j < len(toks):
            k, v, _ = toks[j]
            if k == "punct" and v in "([{":
                depth += 1
                if depth > 1:
                    cur.append(toks[j])
            elif k == "punct" and v in ")]}":
                depth -= 1
                if depth == 0:
                    args.append(cur)
                    break
                cur.append(toks[j])
            elif k == "punct" and v == "," and depth == 1:
                args.append(cur)
                cur = []
            else:
                cur.append(toks[j])
            j += 1
        yield val, args, pos, i


def literal(arg):
    """The joined value of an argument made only of adjacent string literals, else None."""
    if not arg or any(k != "string" for k, _, _ in arg) or any(v is None for _, v, _ in arg):
        return None
    return "".join(v for _, v, _ in arg)


# ---- the scan -------------------------------------------------------------------------------------------------

def scan():
    entries = {}   # (ctx, id) -> {"plural": str|None, "refs": set}
    problems = []
    sources = sorted(p for p in MOD.rglob("*") if p.suffix in (".cpp", ".h", ".inc") and "third_party" not in p.parts)
    for path in sources:
        rel = path.relative_to(MOD).as_posix()
        if rel.startswith(EXEMPT_DIRS):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        toks = list(tokens(text))
        allowed = rel in ALLOWLIST
        for name, args, pos, idx in calls(toks):
            line = text.count("\n", 0, pos) + 1
            where = "%s:%d" % (rel, line)
            if name in EXTRACT:
                roles = EXTRACT[name]
                vals = {}
                for role, arg in zip(roles, args):
                    if role:
                        vals[role] = literal(arg)
                if vals.get("id") is None:
                    continue   # a non-literal argument: marked where its literal lives
                if not allowed:
                    problems.append("%s: %s with a literal in a file outside the allowlist" % (where, name))
                    continue
                key = (vals.get("ctx") or "", vals["id"])
                e = entries.setdefault(key, {"plural": None, "refs": set()})
                e["refs"].add(rel)
                if "plural" in vals and vals["plural"] is not None:
                    e["plural"] = vals["plural"]
                try:
                    a = signature(vals["id"])
                    if vals.get("plural") is not None and signature(vals["plural"]) != a:
                        problems.append("%s: a plural pair whose msgids differ in their conversions" % where)
                    # A translation may number its conversions only if the msgid does; a msgid with two or
                    # more is numbered, so a translator can always reorder them.
                    for m in [vals["id"]] + ([vals["plural"]] if vals.get("plural") else []):
                        if len(signature(m)) >= 2 and not re.search(r"%[0-9]+\$", m):
                            problems.append("%s: msgid %r has two or more conversions and no argument numbers" % (where, m))
                except ValueError as err:
                    problems.append("%s: msgid %r refused by the conversion grammar: %s" % (where, vals["id"], err))
            elif name in ("l10n::Fmt", "l10n::FmtSpan") and args:
                fmt_index = 2 if name == "l10n::Fmt" else 3
                if len(args) <= fmt_index:
                    continue
                f = args[fmt_index]
                if not f or f[0][0] != "ident" or f[0][1] not in T_FAMILY:
                    continue
                inner = list(calls(f))
                if not inner:
                    continue
                iname, iargs, _, _ = inner[0]
                roles = EXTRACT.get(iname, ())
                msgid = None
                for role, arg in zip(roles, iargs):
                    if role == "id":
                        msgid = literal(arg)
                if msgid is None:
                    continue
                try:
                    want = len(conversions(msgid)) if "%" in msgid else 0
                except ValueError:
                    continue   # reported where the msgid is extracted
                have = len(args) - fmt_index - 1
                if have != want:
                    problems.append("%s: %s passes %d argument(s) for %r, which names %d" % (where, name, have, msgid, want))
    return entries, problems


def render(entries):
    out = [HEADER.rstrip("\n")]
    for (ctx, msgid) in sorted(entries):
        e = entries[(ctx, msgid)]
        out.append("")
        out.append("#: " + " ".join(sorted(e["refs"])))
        if "%" in msgid:
            out.append("#, c-format")
        if ctx:
            out.append("msgctxt " + quote(ctx))
        out.append("msgid " + quote(msgid))
        if e["plural"] is not None:
            out.append("msgid_plural " + quote(e["plural"]))
            out.append('msgstr[0] ""')
            out.append('msgstr[1] ""')
        else:
            out.append('msgstr ""')
    return "\n".join(out) + "\n"


def render_pseudo(entries):
    out = ["# The pseudo-locale en_XA: every line the English in [[ ]]. Generated by .github/ci/l10n_pot.py with the",
           "# template; never edited by hand. A test instrument: a line without brackets on screen is not looked up.",
           'msgid ""', 'msgstr ""',
           '"Project-Id-Version: Multivoid\\n"',
           '"Language: en_XA\\n"',
           '"Content-Type: text/plain; charset=UTF-8\\n"',
           '"Content-Transfer-Encoding: 8bit\\n"',
           '"Plural-Forms: nplurals=2; plural=(n != 1);\\n"']
    for (ctx, msgid) in sorted(entries):
        e = entries[(ctx, msgid)]
        out.append("")
        if "%" in msgid:
            out.append("#, c-format")
        if ctx:
            out.append("msgctxt " + quote(ctx))
        out.append("msgid " + quote(msgid))
        if e["plural"] is not None:
            out.append("msgid_plural " + quote(e["plural"]))
            out.append("msgstr[0] " + quote("[[" + msgid + "]]"))
            out.append("msgstr[1] " + quote("[[" + e["plural"] + "]]"))
        else:
            out.append("msgstr " + quote("[[" + msgid + "]]"))
    return "\n".join(out) + "\n"


def pack_msgids(path):
    """The (ctx, msgid) pairs a .po file defines, by a minimal scan; validating translations is the runtime's."""
    text = path.read_text(encoding="utf-8", errors="replace")
    pairs, ctx, cur, field = set(), "", None, None
    def unq(s):
        return bytes(s[1:-1], "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("msgctxt "):
            ctx, field = unq(line[8:]), "ctx"
        elif line.startswith("msgid "):
            cur, field = unq(line[6:]), "id"
        elif line.startswith('"'):
            if field == "id":
                cur += unq(line)
            elif field == "ctx":
                ctx += unq(line)
        elif line.startswith("msgstr") or line.startswith("msgid_plural"):
            if cur is not None and field == "id" and cur != "":
                pairs.add((ctx, cur))
            if line.startswith("msgstr"):
                ctx = ""
            field = None
    return pairs


def is_stale(path, want):
    have = path.read_text(encoding="utf-8").replace("\r\n", "\n") if path.exists() else ""
    return have != want


MAX_DROPPED_LINES = 20   # per pack: the regeneration names this many dropped translations, then counts the rest


def packs():
    """The shipped packs, every locale/*.po but the generated pseudo-locale."""
    return [po for po in sorted((MOD / "locale").glob("*.po")) if po.stem != "en_XA"]


def unmerged(po, template_text):
    """The check's problem lines for a pack whose content merging it against the template would change; how the
    file is laid out (a translator's editor wraps and orders as it likes) is not content."""
    pack_text = read_text(po)
    try:
        merged, (new, dropped, carried), _, noted = merge_report(pack_text, template_text, po.name)
    except SystemExit as err:
        return ["%s cannot be merged: %s" % (po.relative_to(ROOT).as_posix(), str(err).replace("l10n_pot: ", "", 1))]
    if not differs(pack_text, merged):
        return []
    return ["%s is not merged against the template (a merge would add %d, drop %d, carry %d as fuzzy, keep %d as a "
            "note%s) -- run .github/ci/l10n_pot.py"
            % (po.relative_to(ROOT).as_posix(), new, dropped, carried, len(noted),
               "" if new or dropped or carried or noted else "; its references, flags or comments differ")]


def set_root(root):
    global ROOT, MOD, TEMPLATE, PSEUDO
    ROOT = pathlib.Path(root).resolve()
    MOD = ROOT / "src" / "votv-coop"
    TEMPLATE = MOD / "locale" / "multivoid.pot"
    PSEUDO = MOD / "locale" / "en_XA.po"


def main():
    args = sys.argv[1:]
    if "--root" in args:
        at = args.index("--root")
        if at + 1 >= len(args):
            sys.exit("l10n_pot: --root takes the repository root")
        set_root(args[at + 1])
    entries, problems = scan()
    text = render(entries)
    pseudo = render_pseudo(entries)
    if "--merge" in args:
        at = args.index("--merge")
        if at + 1 >= len(args):
            sys.exit("l10n_pot: --merge takes the pack's path")
        pack = pathlib.Path(args[at + 1])
        if pack.stem == "en_XA":
            sys.exit("l10n_pot: en_XA is generated; run without arguments")
        if problems or is_stale(TEMPLATE, text):
            sys.exit("l10n_pot: the template is stale -- run .github/ci/l10n_pot.py (or --check for why), then merge")
        merge_pack(pack, TEMPLATE)
        r, f, e, t = count_pack(pack)
        print("l10n_pot: merged %s against the template (%d reviewed / %d fuzzy / %d empty, of %d)"
              % (pack, r, f, e, t))
        return 0
    if "--check" in args:
        for path, want in ((TEMPLATE, text), (PSEUDO, pseudo)):
            if is_stale(path, want):
                problems.append("%s is stale -- run .github/ci/l10n_pot.py" % path.relative_to(ROOT).as_posix())
        known = set(entries)
        for po in sorted((MOD / "locale").glob("*.po")):
            for pair in sorted(pack_msgids(po) - known):
                problems.append("%s holds %r, which the template does not" % (po.relative_to(ROOT).as_posix(), pair[1]))
            if po.stem != "en_XA":
                line, bad = pack_report(po)
                print(line)
                problems += bad
                problems += unmerged(po, text)
        for p in problems:
            print("l10n_pot: " + p)
        print("l10n_pot: %s (%d entries)" % ("FAIL" if problems else "PASS", len(entries)))
        return 1 if problems else 0
    if problems:
        for p in problems:
            print("l10n_pot: " + p)
        print("l10n_pot: not written -- fix the problems above")
        return 1
    merged = [(po, *merge_report(read_text(po), text, po.name)) for po in packs()]   # all read before any write
    TEMPLATE.parent.mkdir(parents=True, exist_ok=True)
    TEMPLATE.write_text(text, encoding="utf-8", newline="\n")
    PSEUDO.write_text(pseudo, encoding="utf-8", newline="\n")
    print("l10n_pot: wrote %s and %s (%d entries)" % (TEMPLATE.relative_to(ROOT).as_posix(),
                                                      PSEUDO.relative_to(ROOT).as_posix(), len(entries)))
    for po, merged_text, (new, dropped, carried), dropped_ids, noted_ids in merged:
        for msgid in dropped_ids[:MAX_DROPPED_LINES]:
            print('l10n: %s: dropped translation of "%s"' % (po.stem, msgid[:60].replace("\n", "\\n")))
        if len(dropped_ids) > MAX_DROPPED_LINES:
            print("l10n: %s: and %d more dropped translations" % (po.stem, len(dropped_ids) - MAX_DROPPED_LINES))
        for msgid in noted_ids[:MAX_DROPPED_LINES]:
            print('l10n: %s: kept a draft as a note for "%s"' % (po.stem, msgid[:60].replace("\n", "\\n")))
        if len(noted_ids) > MAX_DROPPED_LINES:
            print("l10n: %s: and %d more drafts kept as notes" % (po.stem, len(noted_ids) - MAX_DROPPED_LINES))
        if differs(read_text(po), merged_text):
            po.write_text(merged_text, encoding="utf-8", newline="\n")
        print("l10n: merged %s: +%d -%d ~%d !%d" % (po.stem, new, dropped, carried, len(noted_ids)))
    return 0


if __name__ == "__main__":
    sys.exit(main())

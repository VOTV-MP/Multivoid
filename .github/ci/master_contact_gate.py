#!/usr/bin/env python3
"""master_contact_gate -- census, by OPERATION, of everything that can tell an
outside server where this player is.

WHY THIS EXISTS. An external source review of the public tree (2026-08-30) asked a
question the project could not answer from its own code: can I run a server without
sending my IP to the master? Answering it took a census -- and the FIRST census was
wrong, because it was taken over the name of a helper (`http::Post` / `http::Get`)
rather than over the operation. Two whole classes were missing: the signaling leg
opens a RAW socket, and the ICE config hands GNS a STUN list and our own TURN
credentials. A gate that greps for `http::` would have reproduced exactly that
blind spot, so this one is written around the four classes instead.

WHAT IT HOLDS:

  1. Every master HTTP call site is a known one. A NEW endpoint, or an old one
     appearing in a new file, fails -- because "is this lane asked for by the
     player?" is a judgement, and a judgement belongs in review, not in a diff
     nobody looked at twice.

  2. `RefreshLatestVersion()` has exactly ONE caller, and it is the browser
     surface. This is the fix of b349de42 held in place: the update check used to
     fire at boot and on every main-menu entrance, so the master learned the
     player's address before they had made any multiplayer decision at all. The
     thanks list's `RefreshFromMaster()` is held to the same single caller, and `relay_ping::Measure()`,
     which tells every listed relay the player's address, to the lobby create.

  3. Raw socket connects live only in the signaling client, and the STUN/TURN
     config writes only in ice_config. Either spreading is a new class of contact
     and must be a deliberate, reviewed act.

  4. Every way OUT of the process is named. WinHttp* is called only in the HTTP client, the name
     resolvers only in the signaling pair and WSAStartup only there and in the relay measure, so a new
     file that dials a host by some other API (a resolver, an Internet* call, a download helper) fails
     here and not in review.

  5. The refusal is PRESENT where the contact is made: the HTTP client, the signaling resolver and the
     lobby create (before it measures the relays) each ask `online_services::MayContact(`, and the
     master slots read `online_services::On(`.
     A deleted call leaves every other check green, so its absence is its own failure.

It is a CENSUS gate, not a policy gate: it cannot tell whether a lane is asked for.
It fails on anything it has not been told about, and the fix for a legitimate
addition is to add it here, in the same commit, with a reason.
"""
import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]

# --- class 1: the master's HTTP surface --------------------------------------
# file (relative to SRC) -> the set of endpoints it may call. Every one of these
# is downstream of an action the player took; see b349de42's message for the
# lane-by-lane reasoning.
ALLOWED_HTTP = {
    "coop/net/lobby_announcer.cpp": {"/v1/heartbeat", "/v1/visibility", "/v1/leave"},
    # The create of a lobby, made only when the player hosts through a master (and by that lobby's own
    # re-announce). `/v1/host/challenge` is the nonce the create signs, the same action one call earlier.
    "coop/net/lobby_create.cpp": {"/v1/host/challenge", "/v1/host"},
    # `/v1/code/renew` is the host's New code button on the Players page: the host asked for it, and it is the running
    # lobby's own request, as the heartbeat is.
    "coop/net/lobby_announcer_code.cpp": {"/v1/code/renew"},
    # `<computed>` is the /v1/lobbies fetch: the path is assembled with query
    # parameters, so it reaches http::Get as a variable rather than a literal.
    # Declared explicitly so an unreadable endpoint still has to be admitted.
    # `/v1/thanks` is the thanks list the main menu rolls. It rides the browser's open beside
    # `/v1/latest`, and the build carries a fallback copy, so the title screen never asks for it.
    "coop/net/lobby_client.cpp": {"<computed>", "/v1/latest", "/v1/join", "/v1/thanks"},
    # `/v1/lobby` is the detail pane's fetch, fired when the player picks a row; `/v1/find` is the
    # search box's request. Both go through http::Request, which the pattern below now reads too.
    "coop/net/lobby_detail.cpp": {"/v1/lobby"},
    "coop/net/lobby_find.cpp": {"/v1/find"},
    # Not the master: the model catalog's one GET, to the two GitHub Pages hosts of the site. It is sent only for
    # what the player did on the catalog tab: the lists when the tab is opened, a picture when its tile or pane is
    # shown, a model when Download is pressed.
    "coop/model_catalog/catalog_fetch.cpp": {"<computed>"},
}

# --- class 2: the lanes that must stay player-triggered ----------------------
# The two master lanes fire when the player opens the server browser and nowhere else: opening it is
# a request to talk to the master, entering the title screen is not. The relay measure fires while
# the player's game is being listed. name -> (call pattern, the file that defines it, the one file
# that may call it).
REFRESH_CALLER = "ui/server_browser_surface.cpp"
PLAYER_TRIGGERED = {
    "RefreshLatestVersion": (
        re.compile(r"\bRefreshLatestVersion\s*\(\s*\)"),
        "coop/session/session_update_check.cpp", REFRESH_CALLER),
    "thanks_list::RefreshFromMaster": (
        re.compile(r"\bthanks_list::RefreshFromMaster\s*\(\s*\)"),
        "coop/thanks/thanks_list.cpp", REFRESH_CALLER),
    "relay_ping::Measure": (
        re.compile(r"\brelay_ping::Measure\s*\("),
        "coop/net/relay_ping.cpp", "coop/net/lobby_create.cpp"),
}

# --- classes 3 and 4: the raw socket and the ICE credentials -----------------
ALLOWED_RAW_CONNECT = {"coop/net/signaling_client.cpp"}
ALLOWED_ICE_CONFIG = {"coop/net/ice_config.cpp"}

# Two forms, and the second one is why this gate nearly shipped with the same blind
# spot the first census had. `lobby_client.cpp:46` calls `http::Get(masterUrl, path, ...)`
# where `path` is a VARIABLE, so a literal-only pattern silently counted six endpoints
# where there are seven -- an endpoint assembled at runtime is exactly the one a
# name-shaped census misses. A computed path is recorded as `<computed>` and must be
# declared like any other, so it cannot pass by being unreadable.
# The first argument is the call's `{"tag"}` or `{"tag", true}` contact (coop/net/online_services.h): a call
# without one is not read as a literal endpoint, so it is reported as a computed one and must be admitted.
HTTP_CALL = re.compile(r"http::(?:Post|Get|Request)\s*\(\s*\{[^}]*\}\s*,\s*[^,]+,\s*\"([^\"]+)\"")
HTTP_CALL_ANY = re.compile(r"http::(?:Post|Get|Request)\s*\(")
# `connect(` also matches ConnectByIPAddress and friends, so reject an identifier
# character before it. NO whitespace before the paren: the first version allowed
# `\s*` and promptly flagged five files whose only sin was English -- a comment
# reading "// connect (client log ...)" and a log string "for connect (opacity...".
# A C call has no space there, and prose almost always does.
RAW_CONNECT = re.compile(r"(?<![A-Za-z0-9_>])connect\(")


# TWO views of the same file, because the two question classes need opposite things.
# The endpoint census READS string literals -- they are the answer. The raw-connect
# and ICE checks must IGNORE them, or a log line mentioning the word reads as a call.
# Collapsing both onto one "code" view stripped the literals out from under the
# endpoint scan and silently dropped the count from seven to two; the gate stayed
# GREEN-ish while measuring almost nothing. Kept separate, and the printed count is
# what catches that class if it happens again.
def no_comments(text):
    """`/* */` and `//` comments removed, string literals intact."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group().count("\n"), text, flags=re.S)
    return "\n".join(line.split("//", 1)[0] for line in text.splitlines())


def code_only(text):
    """`//` comments AND string literals removed.

    Crude on purpose -- it does not need to parse C++, only to stop a sentence
    inside a log message from reading as a socket call.
    """
    return "\n".join(re.sub(r'"(?:[^"\\]|\\.)*"', '""', line)
                     for line in no_comments(text).splitlines())
ICE_WRITE = re.compile(r"k_ESteamNetworkingConfig_P2P_(?:STUN|TURN)_\w+")

# --- classes 4 and 5: the other ways out, and the refusal that guards them ---------------------
# A call is read on the `code_only` view, so a comment or a log line naming the API is not one.
HTTP_CLIENT = "coop/net/http_client.cpp"
SIGNALING_CLIENT = "coop/net/signaling_client.cpp"
SIGNALING_RESOLVE = "coop/net/signaling_resolve.cpp"
SIGNALING_PAIR = {SIGNALING_CLIENT, SIGNALING_RESOLVE}
# The host's measure of the relays its master lists: UDP to those relays' own ports, made only while a
# hosted game's lobby is being created.
RELAY_PING = "coop/net/relay_ping.cpp"
# name -> (call pattern, the files that may call it). The resolvers live in the resolve file and
# WSAStartup in the client, which is where each is today; the others have no caller, and the
# signaling pair is the only place one could be admitted.
OTHER_WAYS_OUT = {
    "WinHttp*": (re.compile(r"\bWinHttp[A-Z]\w*\s*\("), {HTTP_CLIENT}),
    "getaddrinfo / GetAddrInfo* / gethostbyname": (
        re.compile(r"\b(?:getaddrinfo|GetAddrInfo\w*|gethostbyname)\s*\("), {SIGNALING_RESOLVE}),
    "WSAStartup": (re.compile(r"\bWSAStartup\s*\("), {SIGNALING_CLIENT, RELAY_PING}),
    "DnsQuery*": (re.compile(r"\bDnsQuery\w*\s*\("), SIGNALING_PAIR),
    "InternetOpen*": (re.compile(r"\bInternetOpen\w*\s*\("), SIGNALING_PAIR),
    "URLDownload*": (re.compile(r"\bURLDownload\w*\s*\("), SIGNALING_PAIR),
}
# file -> the calls it must make. A missing call is a refusal nobody enforces.
MAY_CONTACT = re.compile(r"\bonline_services::MayContact\s*\(")
PRESENT_CALLS = {
    HTTP_CLIENT: [(MAY_CONTACT, "online_services::MayContact(")],
    SIGNALING_RESOLVE: [(MAY_CONTACT, "online_services::MayContact(")],
    "coop/net/lobby_create.cpp": [(MAY_CONTACT, "online_services::MayContact(")],
    "coop/net/master_slots.cpp": [(re.compile(r"\bonline_services::On\s*\("), "online_services::On(")],
}


def sources(src):
    for p in sorted(src.rglob("*.cpp")):
        yield p.relative_to(src).as_posix(), p.read_text(encoding="utf-8", errors="replace")


def main() -> int:
    ap = argparse.ArgumentParser(description="census of everything that can contact an outside server")
    ap.add_argument("--root", type=pathlib.Path, default=ROOT,
                    help="a tree shaped like the repository (default: this one)")
    src = ap.parse_args().root / "src" / "votv-coop" / "src"
    fails = []
    seen_http = {}
    seen_code = {}
    lane_callers = {name: set() for name in PLAYER_TRIGGERED}

    for rel, text in sources(src):
        strings = no_comments(text)   # endpoints LIVE in the literals
        code = code_only(text)        # calls must not be read out of prose
        literal = HTTP_CALL.findall(strings)
        for ep in literal:
            seen_http.setdefault(rel, set()).add(ep)
        computed = len(HTTP_CALL_ANY.findall(strings)) - len(literal)
        if computed > 0:
            seen_http.setdefault(rel, set()).add("<computed>")
        for name, (pattern, _definer, _caller) in PLAYER_TRIGGERED.items():
            if pattern.search(code):
                lane_callers[name].add(rel)
        if RAW_CONNECT.search(code) and rel not in ALLOWED_RAW_CONNECT:
            fails.append(f"{rel}: opens a raw socket connection. Only "
                         f"{sorted(ALLOWED_RAW_CONNECT)} may -- a new one is a new class "
                         f"of contact that no http:: census would see.")
        seen_code[rel] = code
        for name, (pattern, allowed) in OTHER_WAYS_OUT.items():
            if pattern.search(code) and rel not in allowed:
                fails.append(f"{rel}: calls {name}. Only {sorted(allowed)} may -- a way out of the "
                             f"process that is not the HTTP client or the signaling pair is a new "
                             f"class of contact.")
        if ICE_WRITE.search(code) and rel not in ALLOWED_ICE_CONFIG:
            fails.append(f"{rel}: writes STUN/TURN config. Only {sorted(ALLOWED_ICE_CONFIG)} "
                         f"may -- these hand a third party (and our relay) the player's address.")

    for rel, eps in sorted(seen_http.items()):
        allowed = ALLOWED_HTTP.get(rel)
        if allowed is None:
            fails.append(f"{rel}: calls the master ({', '.join(sorted(eps))}) and is not a "
                         f"known caller. Add it here with the reason it is player-triggered.")
            continue
        for ep in sorted(eps - allowed):
            fails.append(f"{rel}: new master endpoint '{ep}'. Say here why the player asked "
                         f"for it.")
    for rel in sorted(set(ALLOWED_HTTP) - set(seen_http)):
        fails.append(f"{rel}: listed as a master caller but calls nothing -- stale entry.")

    # The definition matches its own pattern and is not a call.
    for name, (_pattern, definer, caller) in PLAYER_TRIGGERED.items():
        callers = lane_callers[name] - {definer}
        if callers != {caller}:
            fails.append(f"{name} callers are {sorted(callers) or '[]'}; it must be called "
                         f"from {caller} and nowhere else: it gives an outside server the "
                         f"player's address, which only what the player did may ask for.")

    for rel, calls in PRESENT_CALLS.items():
        for pattern, label in calls:
            if rel not in seen_code:
                fails.append(f"{rel}: not found, so it cannot call {label}. The refusal must stay "
                             f"where the contact is made.")
            elif not pattern.search(seen_code[rel]):
                fails.append(f"{rel}: no longer calls {label}. Without it the contact is made "
                             f"whether or not the player allowed it.")

    for f in fails:
        print(f"master_contact_gate: FAIL: {f}")
    print(f"master_contact_gate: {len(fails)} FAIL "
          f"({sum(len(v) for v in seen_http.values())} master endpoints across "
          f"{len(seen_http)} files)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

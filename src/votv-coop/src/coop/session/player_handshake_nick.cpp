// coop/session/player_handshake_nick.cpp -- our own name, and the boundary its text crosses:
// what name we go by, and what text a name may contain. The two stores only make sense as a
// pair, the requested name (what the person typed) and the displayed name (what the host
// decided we are called), and every rule about which one is persisted lives in
// AdoptCanonicalNickname. Declared in player_handshake.h and player_handshake_detail.h.

#include "coop/session/player_handshake.h"

#include "player_handshake_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/nickname_arbiter.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/session_manager.h"
#include "coop/text/drawn_set.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <string>
#include <vector>

namespace coop::player_handshake {

namespace {

// The my-name default from the shared registry constant. SanitizeNickname's empty-result
// fallback stays "Player" on purpose: it runs on inbound remote nicks too, and a garbage
// remote nick must not render as our own default.
std::wstring g_localNick = coop::config_registry::MyNameDefaultW();
// What the person typed. The Join asks for this; g_localNick is what we display, which the
// host may rename for uniqueness. Two stores, one author each: the person owns the request,
// the host owns the display.
std::wstring g_requestedNick = g_localNick;
// Whether SanitizeNickname changed the last request we set: the raw string is never stored, so
// this bit is the only evidence that our own rules edited what the person asked for.
// AdoptCanonicalNickname needs it to decide whether a host-assigned suffix may persist.
bool g_requestWasAltered = false;

std::atomic<net::Session*> g_nickSession{nullptr};  // the session a changed `net.nick` row is told to

// What the person asks to be called, with the bit above.
void Request(const std::wstring& nick) {
    g_requestedNick = SanitizeNickname(nick);
    // Did our own rules alter the request? Recorded here, the only moment the raw string exists:
    // the store is already sanitised, so every later reader is blind to whatever was removed, and
    // the undrawn-letter scan in AdoptCanonicalNickname reads this same store. One bit is kept rather
    // than a second raw store that would need its own sanitisation at every use. Composing is no
    // alteration: it is the same name stored whole, so a number it earns is kept.
    g_requestWasAltered = (g_requestedNick != coop::text::ComposeNfc(nick));
}

}  // namespace

// A thin adapter over the one encoder in coop/text, kept because the wire code speaks
// vector<uint8_t>.
std::vector<uint8_t> ToUtf8(const std::wstring& w) {
    const std::string s = coop::text::ToUtf8(w);
    return std::vector<uint8_t>(s.begin(), s.end());
}

// Strict on the way in: the bytes came from a peer, so an ill-formed field is refused whole
// rather than repaired, since a repair invents a name nobody chose (a lenient decode would
// silently substitute U+FFFD). An empty return reads as no name, and the caller's placeholder
// takes over.
std::wstring FromUtf8(const uint8_t* p, int len) {
    if (len <= 0) return {};
    std::wstring out;
    if (!coop::text::FromUtf8Strict(reinterpret_cast<const char*>(p),
                                    static_cast<size_t>(len), &out)) {
        UE_LOGW("handshake: refused an ill-formed UTF-8 text field (%d bytes)", len);
        return {};
    }
    return out;
}

// The nickname sanitizer, the trust-boundary defence at the nameplate and feed surfaces; its
// shape follows VoidTogether-Server's SimplifyName (trim, cap), adapted to codepoints and to
// allow internal spaces. A peer's Join carries an arbitrary byte string of arbitrary length,
// which could otherwise inject control characters into the feed, a right-to-left override
// into the nameplate, combining marks that stack above the widget, or a string that overflows
// the plate and the join. Applied symmetrically to the inbound Join and to our own outbound
// name. Not a profanity filter.
std::wstring SanitizeNickname(const std::wstring& raw) {
    std::wstring out = raw;
    // Filter, compose, cap and trim until nothing changes: a dash trim can expose a leading space
    // or mark, and the host and every client must show one name. Composing follows the filter in
    // every pass because a removed character can leave a letter beside its accent, and precedes the
    // cap, which so counts codepoints as they are stored. It ends: after the first pass the name is
    // composed, and a pass changes it only by removing something.
    for (;;) {
        std::wstring next = coop::text::ComposeNfc(coop::text::FilterNameChars(out));
        // The cap is in codepoints, never wchar_t units, or an astral character could be cut in
        // half and leave an unpaired surrogate on the wire.
        next = coop::text::CapCodepoints(next, kNickMaxChars);
        // Trailing spaces and dashes.
        while (!next.empty() && (next.back() == L' ' || next.back() == L'-'))
            next.pop_back();
        // Leading dashes; leading spaces are already gone (FilterNameChars).
        size_t start = 0;
        while (start < next.size() && next[start] == L'-') ++start;
        if (start > 0) next.erase(0, start);
        if (next == out) break;
        out = next;
    }
    return out.empty() ? std::wstring(L"Player") : out;
}

bool RunNicknameSanitizerSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("nick_sanitizer selftest FAIL: %s", what);
    };

    struct Case { const wchar_t* in; const wchar_t* want; const char* what; const char* idem; };
    const Case cases[] = {
        {L"- a", L"a", "a dash then a space leaves no leading space",
         "idempotent after a dash then a space"},
        {L"-\u0301a", L"a", "a dash then a mark leaves no leading mark",
         "idempotent after a dash then a mark"},
        {L"- - a", L"a", "repeated dash-space prefixes all go",
         "idempotent after repeated dash-space prefixes"},
        {L"-\u0301-\u0301a", L"a", "repeated dash-mark prefixes all go",
         "idempotent after repeated dash-mark prefixes"},
        {L"--", L"Player", "a name of dashes is the default",
         "idempotent on the default name"},
        {L"e\x301", L"\xE9", "a loose accent is composed", "idempotent on a composed accent"},
        {L"z\x307", L"\x17C", "a loose dot above is composed", "idempotent on a composed dot"},
        {L"\x1112\x1161\x11AB", L"\xD55C", "Hangul jamo compose into their syllable",
         "idempotent on a composed syllable"},
        {L"q\x301", L"q\x301", "a mark with no composed form stays",
         "idempotent on an uncomposable mark"},
        {L"e\x200B\x301", L"\xE9", "a removed character leaves no loose accent",
         "idempotent after a removed character"},
    };
    for (const Case& c : cases) {
        const std::wstring once = SanitizeNickname(c.in);
        check(once == c.want, c.what);
        check(SanitizeNickname(once) == once, c.idem);
    }
    // Twenty letters typed as three units each, one of them removed: all twenty stay.
    std::wstring loose, whole;
    for (size_t i = 0; i < kNickMaxChars; ++i) {
        loose += L"e\x34F\x301";
        whole += L'\xE9';
    }
    check(SanitizeNickname(loose) == whole, "the cap counts composed letters");

    if (pass == total) {
        UE_LOGI("nick_sanitizer selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("nick_sanitizer selftest: %d/%d checks passed", pass, total);
    return false;
}

void SetLocalNickname(const std::wstring& nick) {
    // Sanitised on input too, so our own env setup cannot send garbage the other end then
    // sanitises; both ends agree on the displayable form.
    if (nick.empty()) return;
    // Both stores: this is a fresh request, and until a host arbitrates it the requested name is
    // the displayed one. Splitting them here is what lets a host rename us without the next
    // session re-asking for the suffix.
    Request(nick);
    g_localNick = g_requestedNick;
}

void AdoptCanonicalNickname(const std::wstring& canonical) {
    // The host assigned this. g_localNick is the single store the chat, the action feed, the
    // roster's local row and the nameplate derive from, so writing it is the whole display half.
    if (canonical.empty() || canonical == g_localNick) return;
    const std::wstring asked = g_requestedNick;
    g_localNick = canonical;

    // The keeping half: the name is now ours, so it becomes what we ask for, in this process and in
    // the ini, and the next session opens under it unless someone else already uses it. A name
    // displayed but not requested would silently revert on the next launch.
    if (canonical == g_requestedNick) return;

    // The persist split, decided here with no new wire kind. The arbiter collides names that
    // merely look alike: every letter the game's fonts do not draw folds to one sentinel, so two
    // names in such a script take a suffix though they share no character. That suffix is a fact
    // about the fonts, not about the person, and persisting it would make a drawing artefact
    // permanent. Only the receiving peer can tell the two apart, because only it knows what it
    // asked for: a genuine string clash is kept, while a request holding such a letter keeps
    // displaying the assigned name and keeps requesting the original. The predicate matches what
    // the fold does: U+FFFD is drawn, yet its fold key is pure sentinel.
    bool undrawnSuspect = false;
    for (size_t i = 0; i < asked.size() && !undrawnSuspect; ) {
        uint32_t cp = 0;
        i += coop::text::DecodeCodepoint(asked, i, &cp);
        if (!coop::text::DrawnInAName(cp) || cp == coop::nickname_arbiter::kAbsentSentinel)
            undrawnSuspect = true;
    }
    // The other way our own rules can earn a suffix: the scan above asks whether the request holds
    // something we cannot draw, and cannot ask whether we edited it, since it reads the sanitised
    // store; a name that lost a leading mark, an ignorable or a control character scans clean. The
    // same class as the undrawn letter: a local artefact, so it displays but does not persist.
    if (undrawnSuspect || g_requestWasAltered) {
        UE_LOGI("nick: host renamed us '%s' -> '%s' (display only -- %s, so the "
                "suffix is a local artefact and is NOT persisted)",
                ue_wrap::log::Name(asked).c_str(), ue_wrap::log::Name(canonical).c_str(),
                undrawnSuspect ? "the request contains characters this build "
                                 "cannot draw"
                               : "our own sanitizer altered the request");
        return;
    }

    g_requestedNick = canonical;
    const std::vector<uint8_t> u8 = ToUtf8(canonical);
    const std::string nickUtf8(reinterpret_cast<const char*>(u8.data()), u8.size());
    coop::session_manager::SetNickname(nickUtf8);  // the browser field shows it too
    coop::config::SetValue(coop::config_registry::rows::net_nick, nickUtf8.c_str());
    UE_LOGI("nick: host renamed us '%s' -> '%s' (kept: written to multivoid.ini)",
            ue_wrap::log::Name(asked).c_str(), ue_wrap::log::Name(canonical).c_str());
}

namespace {

// The host's own new name, given out as any other. A number it takes because a guest holds the name is shown and not kept
// in the ini: the next time this player hosts there is no guest before it.
void RenameHost(net::Session& session) {
    const std::wstring was = g_localNick;
    g_localNick = coop::nickname_arbiter::Assign(0, g_requestedNick);
    if (g_localNick == was) return;
    coop::roster_ledger::SetNick(0, g_localNick);
    SayRenamed(was, g_localNick);
    AssertRosterRow(session, 0);
}

// The `net.nick` row changed: the Settings field, or the host's assignment kept by AdoptCanonicalNickname, which is the name
// already asked for and ends at the compare. With no session the next one starts under it.
void OnNickRowChanged() {
    UE_ASSERT_GAME_THREAD("OnNickRowChanged");
    // [dev] The rename drill's red: the name waits for the next join, as it did before.
    static const bool red = coop::config::ResolveFlag(coop::config_registry::rows::nick_live_off);
    net::Session* const session = g_nickSession.load(std::memory_order_acquire);
    if (red || !session || !session->running()) return;
    const std::string text = coop::config::ResolveString(coop::config_registry::rows::net_nick);
    const std::wstring typed = coop::text::FromUtf8Lossy(text.data(), text.size());
    if (typed.empty() || SanitizeNickname(typed) == g_requestedNick) return;
    Request(typed);
    if (session->role() == net::Role::Host) RenameHost(*session);
    else AskNickOfHost(*session, g_requestedNick);
}

}  // namespace

void InstallNickRow(net::Session* session) {
    g_nickSession.store(session, std::memory_order_release);
    coop::config::Subscribe(coop::config_registry::rows::net_nick, &OnNickRowChanged);
    InstallNameHold(session);
}

const std::wstring& LocalNickname() { return g_localNick; }

const std::wstring& RequestedNickname() { return g_requestedNick; }

const std::wstring& NicknameForSlot(int slot) {
    // A thin ledger read; the placeholder fallback lives in the ledger, the one copy.
    return coop::roster_ledger::DisplayName(slot);
}

}  // namespace coop::player_handshake

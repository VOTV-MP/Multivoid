// coop/session/player_handshake_version.cpp -- the wire version gate.
//
// Third TU of the player_handshake module (see player_handshake_detail.h). Owns the validation that
// runs at the TOP of the Join handler: extract the peer's game target, build claim and game build from
// the Join payload (pure pre-pass, zero identity minting), byte-equality checks of the game target
// against our own coop::version::kGameTarget and of the game build against ours (coop/game_build), on a
// host the verdict on the build claim, and the refuse
// action -- host: Kick-with-reason plus a deduped feed line; client: join_progress::Fail popup. The
// identity's other half, the build number, IS the packet header's protocol version: anything not
// byte-equal was cut upstream by ParseHeader, so this gate only ever runs between same-build
// peers.

#include "player_handshake_detail.h"

#include "coop/build_trust/build_trust.h"
#include "coop/comms/chat_feed.h"
#include "coop/notice/hint_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/buildmark_red.h"
#include "coop/game_build/game_build.h"
#include "coop/net/join_wire.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/join_progress.h"
#include "coop/session/player_prefs_wire.h"
#include "coop/version.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace coop::player_handshake {
namespace {

// The kind of a refusal and the values its sentence names, beside the English verdict string: the
// verdict is also the wire reason, the dedup key and the log line, so the host's feed line is
// composed from this in the player's language and never from translating the verdict.
// GameMismatch: arg1 the server's game, arg2 the client's. The build kinds: arg1 the hash prefix.
enum class RefuseKind : uint8_t { Malformed, MalformedPrefs, GameMismatch, UnsignedBuild, ReleaseBuild };
struct RefuseLine {
    RefuseKind  kind = RefuseKind::Malformed;
    std::string arg1;
    std::string arg2;
};

// The wire-gate verdict (server/client-phrased -- the reason string travels in
// the GNS close and is read on EITHER end). `peerIsClient` = the validated peer
// is a client joining us-the-host; false = we-the-client validate the host's
// Join. Empty = compatible; `line` is set only for a verdict.
std::string WireVersionVerdict(const std::string& peerGame, const std::string& peerGameBuild, bool peerIsClient,
                               RefuseLine* line) {
    // The game target first: two dev builds can share a build number with different targets.
    const char* ourGame = coop::version::kGameTarget;
    if (peerGame != ourGame) {
        const std::string& srvGame = peerIsClient ? ourGame : peerGame;
        const std::string& cliGame = peerIsClient ? peerGame : ourGame;
        *line = {RefuseKind::GameMismatch, srvGame, cliGame};
        return "Game version mismatch: server plays VOTV " + srvGame +
               ", client has VOTV " + cliGame + ".";
    }
    // Then the game each side runs: one Multivoid on two different games would play two different worlds.
    // The sentence names both builds short enough for the 128-byte close reason (110 bytes at most).
    const std::string ourGameBuild = coop::game_build::Running().id.key;
    if (peerGameBuild != ourGameBuild) {
        const std::string ours = coop::game_build::VersionText(ourGameBuild);
        const std::string theirs = coop::game_build::VersionText(peerGameBuild);
        const std::string& srv = peerIsClient ? ours : theirs;
        const std::string& cli = peerIsClient ? theirs : ours;
        *line = {RefuseKind::GameMismatch, srv, cli};
        return "Game version mismatch: server plays VOTV " + srv + ", client has VOTV " + cli + ".";
    }
    return {};
}

// The first four bytes of a build's hash as 8 lowercase hex, enough to tell two builds apart in a
// log line and a popup's detail.
std::string ShaPrefixHex(const uint8_t* sha) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 4; ++i) {
        out.push_back(kHex[sha[i] >> 4]);
        out.push_back(kHex[sha[i] & 0xF]);
    }
    return out;
}

// Host feed-line dedup (a reconnect-looping refused client would otherwise spam
// the chat feed once per connection). One line per (nick + reason) per window;
// the WARN log stays undeduped -- it is the diagnostic.
uint64_t g_lastRefuseFeedMs = 0;
std::string g_lastRefuseFeedKey;
constexpr uint64_t kRefuseFeedDedupMs = 30000;

// The feed sentence for one refusal, one msgid per kind, the end-reason id kept as a %s identifier.
// Returns the bytes written, or -1 when the format is refused.
int FormatRefuseLine(char* buf, size_t size, const std::string& nickUtf8, const RefuseLine& r,
                     const char* code) {
    switch (r.kind) {
    case RefuseKind::GameMismatch:
        return l10n::Fmt(buf, size,
                         l10n::T("%1$s was turned away: Game version mismatch: server plays VOTV %2$s, "
                                 "client has VOTV %3$s. [%4$s]"),
                         nickUtf8.c_str(), r.arg1.c_str(), r.arg2.c_str(), code);
    case RefuseKind::UnsignedBuild:
        return l10n::Fmt(buf, size, l10n::T("%1$s was turned away: unsigned build %2$s [%3$s]"),
                         nickUtf8.c_str(), r.arg1.c_str(), code);
    case RefuseKind::ReleaseBuild:
        return l10n::Fmt(buf, size, l10n::T("%1$s was turned away: release build %2$s [%3$s]"),
                         nickUtf8.c_str(), r.arg1.c_str(), code);
    case RefuseKind::MalformedPrefs:
        return l10n::Fmt(buf, size,
                         l10n::T("%1$s was turned away: malformed join (a player choice out of range) [%2$s]"),
                         nickUtf8.c_str(), code);
    case RefuseKind::Malformed:
        break;
    }
    return l10n::Fmt(buf, size,
                     l10n::T("%1$s was turned away: malformed join (version field missing) [%2$s]"),
                     nickUtf8.c_str(), code);
}

// `nick` and `reason` (the English verdict and its code) are the dedup key; `nickUtf8` and `line`
// are what the player reads.
void PushRefuseFeedLineDeduped(const std::wstring& nick, const std::string& reason,
                               const std::string& nickUtf8, const RefuseLine& line, const char* code) {
    const std::string key = std::string(nick.begin(), nick.end()) + "|" + reason;
    const uint64_t now = ::GetTickCount64();
    if (key == g_lastRefuseFeedKey && now - g_lastRefuseFeedMs < kRefuseFeedDedupMs) return;
    g_lastRefuseFeedKey = key;
    g_lastRefuseFeedMs = now;
    char text[256];
    if (FormatRefuseLine(text, sizeof(text), nickUtf8, line, code) < 0) return;
    // A warning of the host's own: a refused join is an EVENT in this lobby, so it keeps the chat's History tier when it goes there.
    coop::hint_feed::Style st;
    st.level = 1;
    st.keep = coop::hint_feed::Keep::History;
    coop::hint_feed::Say(std::string(text), coop::hint_feed::Kind::HostNotice, st);
}

}  // namespace

bool ValidateJoinVersionOrRefuse(coop::net::Session& session, int senderSlot,
                                 const uint8_t* payload, size_t payloadLen) {
    std::string peerGame;
    std::string peerGameBuild;
    std::wstring refuseNick = L"A player";
    bool nickGiven = false;
    const uint8_t* peerSha = nullptr;
    std::string verdict;
    RefuseLine feedLine;
    net::EndReason code = net::EndReason::GameVersionRefused;
    bool unreadable = false;  // the chain or a value in it is malformed, which no game version explains
    // The walk is coop::net's, the one reader of the chain beside the handshake's own apply of its first
    // fields. A fail-closed refusal also covers a key that has not a key's shape, before anything compares
    // or shows it.
    std::string joinNickBytes;
    uint8_t peerPrefs = 0;
    uint8_t peerColorHas = 0;
    const bool walked = coop::net::ExtractJoinVersionFields(payload, payloadLen, &peerGame, &joinNickBytes,
                                                            &nickGiven, &peerSha,
                                                            &peerGameBuild, &peerPrefs, &peerColorHas);
    if (nickGiven) refuseNick = FromUtf8(reinterpret_cast<const uint8_t*>(joinNickBytes.data()),
                                         static_cast<int>(joinNickBytes.size()));
    if (!walked || !coop::game_build::KeyShapeOk(peerGameBuild)) {
        peerGameBuild.clear();
        verdict = "malformed join (version field missing)";
        feedLine.kind = RefuseKind::Malformed;
        unreadable = true;
    } else if (coop::player_prefs_wire::CheckJoinPrefsByte(peerPrefs, PrefsCheckMode()) != nullptr ||
               coop::player_prefs_wire::CheckColorHas(peerColorHas, PrefsCheckMode()) != nullptr) {
        // A flags byte with a bit this build does not know, or a colour flag over 1, is a malformed Join, refused with the
        // chain's other malformed cases (the same close code), not read with its unknown values ignored. A Join from
        // another build never gets here: the header's protocol version already cut it.
        verdict = "malformed join (a player choice out of range)";
        feedLine.kind = RefuseKind::MalformedPrefs;
        unreadable = true;
    } else {
        verdict = WireVersionVerdict(peerGame, peerGameBuild,
                                     session.role() == net::Role::Host, &feedLine);
    }
    // The host decides, both ways. MTA's server admits a join only when the client's netcode version
    // equals its own (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1913). A non-public
    // build carries a branch id in that version (reference/mtasa-blue/Shared/sdk/version.h:119-131; its
    // note at :36 says a custom public server admits only custom clients), so a client of the other
    // kind differs in the branch and is refused as DIFFERENT_BRANCH (CGame.cpp:2036-2039). Here the
    // host holds the branch rule. net.allow_other_builds is a deliberate divergence: no MTA setting
    // relaxes its kind check (the nearest is minclientversion, a version floor); kept so a self-built
    // host can host friends on the release build. A client judges no host.
    bool admittedOther = false;
    bool peerSigned = false;  // the signature this connection sent ahead of its Join verifies
    bool markSigned = false;  // what the host marks this player's build as
    if (verdict.empty() && session.role() == net::Role::Host) {
        peerSigned = PeerSignatureVerifies(session, senderSlot, peerSha);
        const bool sameBytes =
            std::memcmp(peerSha, coop::build_trust::Claim().sha256, coop::build_trust::kShaBytes) == 0;
        // [dev] The hash red marks by an equal hash instead of by the signature.
        markSigned = coop::dev::buildmark_red::Is(coop::dev::buildmark_red::Arm::Hash) ? sameBytes : peerSigned;
        // The kinds are compared only for a differing hash: a same-build join cannot change the
        // verdict. A release host refuses any other hash, an unsigned host a release client.
        bool hostSigned = false;
        bool refusedKind = false;
        if (!sameBytes) {
            hostSigned = coop::build_trust::ClaimIsSigned();
            refusedKind = hostSigned || peerSigned;
        }
        if (refusedKind) {
            if (coop::config::ResolveFlag(coop::config_registry::rows::net_allow_other_builds)) {
                admittedOther = true;
            } else if (hostSigned) {
                verdict = "unsigned build " + ShaPrefixHex(peerSha);
                feedLine = {RefuseKind::UnsignedBuild, ShaPrefixHex(peerSha), {}};
                code = net::EndReason::UnsignedClientRefused;
            } else {
                verdict = "release build " + ShaPrefixHex(peerSha);
                feedLine = {RefuseKind::ReleaseBuild, ShaPrefixHex(peerSha), {}};
                code = net::EndReason::ReleaseClientRefused;
            }
        }
    }
    if (verdict.empty()) {
        if (admittedOther) {
            UE_LOGI("player_handshake: admitted another build (slot=%d nick='%s' sha=%s): "
                    "net.allow_other_builds is on",
                    senderSlot, ue_wrap::log::Name(SanitizeNickname(refuseNick)).c_str(),
                    ShaPrefixHex(peerSha).c_str());
        }
        // The host's own mark on this player, set ahead of the rows that carry it (HandleJoinMessage).
        if (session.role() == net::Role::Host)
            coop::roster_ledger::SetBuildMark(senderSlot, markSigned ? coop::roster_ledger::BuildMark::Signed
                                                                     : coop::roster_ledger::BuildMark::Unsigned);
        return false;
    }
    refuseNick = SanitizeNickname(refuseNick);
    if (unreadable) code = net::EndReason::MalformedJoin;
    if (session.role() == net::Role::Host) {
        UE_LOGW("player_handshake: Join REFUSED (slot=%d nick='%s' game='%s' build='%s'): %s",
                senderSlot, ue_wrap::log::Name(refuseNick).c_str(), ue_wrap::log::Text(peerGame).c_str(), ue_wrap::log::Text(peerGameBuild).c_str(),
                ue_wrap::log::Text(verdict).c_str());
        const std::string nickUtf8 =
            nickGiven ? coop::chat_feed::ToUtf8(refuseNick) : std::string(l10n::T("A player"));
        PushRefuseFeedLineDeduped(refuseNick, verdict + " [" + net::Describe(code).id + "]", nickUtf8,
                                  feedLine, net::Describe(code).id);
        char reason[128];
        std::snprintf(reason, sizeof(reason), "%s", verdict.c_str());
        // The close carries the code and the sentence: their popup names both.
        session.Kick(senderSlot, code, reason);
    } else {
        // We-the-client refused the HOST's Join: surface our own popup -- a browser or direct join
        // is Active, so Fail pops the dialog and aborts, while an env boot is log-only -- and let
        // the host's SYMMETRIC gate close the wire, since the mismatch is byte-symmetric.
        UE_LOGW("player_handshake: host's Join REFUSED (game='%s' build='%s'): %s",
                ue_wrap::log::Text(peerGame).c_str(), ue_wrap::log::Text(peerGameBuild).c_str(), ue_wrap::log::Text(verdict).c_str());
        coop::join_progress::Fail(unreadable ? net::EndReason::HostJoinUnreadable
                                             : net::EndReason::GameVersionMismatch,
                                  verdict);
    }
    return true;
}

}  // namespace coop::player_handshake

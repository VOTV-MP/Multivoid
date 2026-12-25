// coop/session/player_handshake_signature.cpp -- see coop/session/player_handshake_signature.h. One TU of the
// player_handshake module (see player_handshake_detail.h): the client's send ahead of its Join, the host's
// take and hold, and the check the version gate asks for.

#include "coop/session/player_handshake_signature.h"

#include "player_handshake_detail.h"

#include "coop/dev/buildmark_red.h"
#include "coop/dev/hostile_drill_buildsig.h"
#include "coop/net/protocol.h"
#include "coop/version.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <mutex>

namespace coop::player_handshake {
namespace {

SignatureHold g_hold;
bool g_roleRefusalSaid = false;  // a client says it once a session

bool SlotOk(int slot) { return slot >= 0 && slot < coop::players::kMaxPeers; }

const char* RefusalName(SignatureRefusal why) {
    switch (why) {
        case SignatureRefusal::Size: return "size";
        case SignatureRefusal::Key: return "key";
        case SignatureRefusal::Twice: return "twice";
        case SignatureRefusal::Late: return "late";
    }
    return "?";
}

}  // namespace

bool SignatureHold::Put(int slot, uint32_t generation, uint8_t keyId, const uint8_t* sig) {
    if (!SlotOk(slot) || generation == 0) return false;
    Slot& s = slots_[slot];
    if (s.putGeneration == generation || s.closedGeneration == generation) return false;
    s.putGeneration = generation;
    s.held = true;
    s.value.keyId = keyId;
    std::memcpy(s.value.sig, sig, sizeof(s.value.sig));
    return true;
}

bool SignatureHold::Take(int slot, uint32_t generation, Held* out) {
    if (!SlotOk(slot) || generation == 0) return false;
    Slot& s = slots_[slot];
    if (s.putGeneration != generation || !s.held) return false;
    s.held = false;
    *out = s.value;
    return true;
}

void SignatureHold::Close(int slot, uint32_t generation) {
    if (SlotOk(slot) && generation != 0) slots_[slot].closedGeneration = generation;
}

bool SignatureHold::Closed(int slot, uint32_t generation) const {
    return SlotOk(slot) && generation != 0 && slots_[slot].closedGeneration == generation;
}

bool SignatureHold::Refuse(int slot, uint32_t generation, SignatureRefusal why) {
    if (!SlotOk(slot) || generation == 0) return false;
    Slot& s = slots_[slot];
    if (s.countGeneration != generation) {
        s.countGeneration = generation;
        for (uint32_t& n : s.counts) n = 0;
    }
    return ++s.counts[static_cast<int>(why)] == 1;
}

uint32_t SignatureHold::Refused(int slot, uint32_t generation, SignatureRefusal why) const {
    if (!SlotOk(slot) || generation == 0 || slots_[slot].countGeneration != generation) return 0;
    return slots_[slot].counts[static_cast<int>(why)];
}

void ResetSignatureState() {
    g_hold = SignatureHold{};
    g_roleRefusalSaid = false;
}

void CloseSignatureOf(coop::net::Session& session, int slot) {
    g_hold.Close(slot, session.peerGenerationForSlot(slot));
}

bool SendBuildSignature(coop::net::Session& session, int slot) {
    const coop::build_trust::BuildIdentity& claim = coop::build_trust::Claim();
    namespace drill = coop::dev::hostile_drill::buildsig;
    if (claim.step != coop::build_trust::SelfStep::SigPresent) {
        drill::NoSignature();
        return true;  // a build with no signature sends none
    }
    coop::net::BuildSignaturePayload p{};
    p.keyId = claim.sig.keyId;
    static_assert(sizeof(p.sig) == coop::build_trust::kSigBytes);
    std::memcpy(p.sig, claim.sig.sig, sizeof(p.sig));
    if (drill::Armed()) return drill::SendBeforeJoin(session, slot, p);  // [dev] the forged send
    return session.SendReliableToSlot(slot, coop::net::ReliableKind::BuildSignature, &p, sizeof(p));
}

void HandleBuildSignature(coop::net::Session& session, const coop::net::Session::ReliableMessage& msg) {
    UE_ASSERT_GAME_THREAD("g_hold (HandleBuildSignature)");
    if (session.role() != coop::net::Role::Host) {
        if (!g_roleRefusalSaid) {
            g_roleRefusalSaid = true;
            UE_LOGW("player_handshake: BuildSignature refused (role): only a host takes one");
        }
        return;
    }
    const int slot = msg.senderPeerSlot;
    if (slot < 1 || slot >= coop::players::kMaxPeers) return;
    const uint32_t generation = session.peerGenerationForSlot(slot);
    if (generation == 0) return;  // the sender has left the slot

    coop::net::BuildSignaturePayload p{};
    SignatureRefusal why = SignatureRefusal::Size;
    // [dev] The size red takes any length, the missing bytes read as zero.
    if (msg.payloadLen == sizeof(p) || coop::dev::buildmark_red::Is(coop::dev::buildmark_red::Arm::Size)) {
        std::memcpy(&p, msg.payload, std::min<size_t>(msg.payloadLen, sizeof(p)));
        if (p.keyId == 0)
            why = SignatureRefusal::Key;
        else if (g_hold.Closed(slot, generation))
            why = SignatureRefusal::Late;
        else if (g_hold.Put(slot, generation, p.keyId, p.sig))
            return;
        else
            why = SignatureRefusal::Twice;
    }
    if (g_hold.Refuse(slot, generation, why))
        UE_LOGW("player_handshake: slot %d BuildSignature refused (%s), the link kept", slot, RefusalName(why));
}

uint32_t SignatureRefusalsOf(coop::net::Session& session, int slot, SignatureRefusal why) {
    UE_ASSERT_GAME_THREAD("g_hold (SignatureRefusalsOf)");
    return g_hold.Refused(slot, session.peerGenerationForSlot(slot), why);
}

bool PeerSignatureVerifies(coop::net::Session& session, int slot, const uint8_t* joinSha) {
    SignatureHold::Held held;
    if (!g_hold.Take(slot, session.peerGenerationForSlot(slot), &held)) return false;
    if (coop::dev::buildmark_red::Is(coop::dev::buildmark_red::Arm::Trust)) return true;  // [dev] red
    // What the peer signed, rebuilt from the host's own game target and build number, both equal to the peer's
    // by the time the build is judged, and the hash its Join claims.
    coop::build_trust::SigFile sig;
    sig.keyId = held.keyId;
    sig.target = coop::version::kGameTarget;
    sig.build = static_cast<uint32_t>(coop::net::kProtocolVersion);
    std::memcpy(sig.sha256, joinSha, sizeof(sig.sha256));
    std::memcpy(sig.sig, held.sig, sizeof(sig.sig));
    return coop::build_trust::SignatureVerifies(sig, coop::build_trust::TrustsTestKey());
}

bool RunSignatureHoldSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        SignatureHold hold;
        uint8_t sig[coop::build_trust::kSigBytes] = {7, 8, 9};
        SignatureHold::Held got;
        const char* fail = nullptr;
        const auto expect = [&fail](bool ok, const char* what) {
            if (!ok && !fail) fail = what;
        };
        expect(hold.Put(1, 5, 255, sig), "a first put is held");
        expect(!hold.Put(1, 5, 255, sig), "a second put on one connection is refused");
        expect(!hold.Take(1, 6, &got), "another connection finds nothing");
        expect(hold.Take(1, 5, &got) && got.keyId == 255 && got.sig[0] == 7 && got.sig[2] == 9,
               "the connection takes what it put");
        expect(!hold.Take(1, 5, &got), "a signature is taken once");
        expect(!hold.Put(1, 5, 255, sig), "a taken signature still counts as the connection's one");
        expect(hold.Put(1, 6, 1, sig), "a later connection puts its own");
        hold.Close(1, 6);
        expect(hold.Closed(1, 6) && !hold.Closed(1, 7) && !hold.Closed(2, 6), "a Join closes its own connection alone");
        expect(hold.Take(1, 6, &got) && got.keyId == 1, "what was put before the Join is there to take after it");
        hold.Close(3, 9);
        expect(!hold.Put(3, 9, 255, sig), "a closed connection puts nothing");
        expect(!hold.Put(2, 0, 255, sig) && !hold.Take(2, 0, &got), "generation 0 names no connection");
        expect(hold.Refuse(1, 6, SignatureRefusal::Size) && !hold.Refuse(1, 6, SignatureRefusal::Size) &&
                   hold.Refused(1, 6, SignatureRefusal::Size) == 2,
               "a reason is said once and counted each time");
        expect(hold.Refuse(1, 7, SignatureRefusal::Size) && hold.Refused(1, 6, SignatureRefusal::Size) == 0,
               "a later connection's counts start anew");
        verdict = fail == nullptr;
        if (verdict) UE_LOGI("player_handshake signature hold selftest: PASS");
        else UE_LOGE("player_handshake signature hold selftest FAIL: %s", fail);
    });
    return verdict;
}

}  // namespace coop::player_handshake

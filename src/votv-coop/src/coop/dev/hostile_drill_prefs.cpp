// coop/dev/hostile_drill_prefs.cpp -- see coop/dev/hostile_drill_prefs.h.

#include "coop/dev/hostile_drill_prefs.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/local_body.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/player_handshake.h"
#include "coop/session/player_prefs_wire.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/log.h"

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace coop::dev::hostile_drill::prefs {
namespace {

using Clock = std::chrono::steady_clock;
using Kind = coop::net::ReliableKind;
using Bytes = std::vector<uint8_t>;
namespace pw = coop::player_prefs_wire;

constexpr auto kFailBound = std::chrono::seconds(180);  // a bound on the wait, never a verdict

// The malformed packets per kind, which the judge counts: one byte long, one byte short, one with a lying field.
constexpr uint32_t kEach = 3;

// The values the malformed packets carry are ones the host does NOT hold for the sender, so a packet that got through
// would change what it stores. Built-in skins: every peer loads them by asset path.
constexpr const char* kSkinA = "kerfur_omega";
constexpr const char* kSkinB = "kerfur_omega_h";
const uint32_t kColorA = coop::nick_color::Pack(12, 34, 56);
const uint32_t kColorB = coop::nick_color::Pack(65, 43, 21);

// ---- client (sender) ----
bool g_sent = false;

bool OwnJoinOver() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// A reliable of `kind` carrying exactly `bytes`, to the host: the one place the drill chooses a payload's length.
bool SendRaw(coop::net::Session* s, Kind kind, const Bytes& bytes) {
    return s->SendReliableToSlot(0, kind, bytes.data(), static_cast<int>(bytes.size()));
}

// A SkinChange's bytes: the slot and a record.
Bytes SkinOf(uint8_t slot, const coop::net::SkinRecord& record) {
    Bytes out{slot};
    coop::net::AppendSkinRecord(out, record);
    return out;
}

Bytes ColorOf(uint8_t slot, uint8_t has, uint32_t packed) {
    return {slot, has, coop::nick_color::R(packed), coop::nick_color::G(packed), coop::nick_color::B(packed)};
}

// ---- host (judge) ----
enum class Step { WaitArm, WaitSentinel, Done };
Step              g_step = Step::WaitArm;
int               g_slot = -1;
Clock::time_point g_armAt{};
constexpr int     kKindCount = 4;
constexpr Kind    kKinds[kKindCount] = {Kind::SkinChange, Kind::NameplateChange, Kind::NickColorChange, Kind::NickChange};
constexpr const char* kKindNames[kKindCount] = {"skin", "nameplate", "nick colour", "name"};
uint32_t          g_appliedBase[kKindCount] = {};
uint32_t          g_refusedBase[kKindCount] = {};
uint32_t          g_answeredBase[kKindCount] = {};
bool              g_plateAtArm = true;
coop::net::SkinRecord g_skinAtArm;
uint32_t          g_colorAtArm = 0;
std::wstring      g_nickAtArm;

uint32_t Applied(int i) { return coop::player_handshake::PrefApplies(g_slot, kKinds[i]) - g_appliedBase[i]; }
uint32_t Refused(int i) { return coop::player_handshake::PrefRefusals(g_slot, kKinds[i]) - g_refusedBase[i]; }
uint32_t Answered(int i) { return coop::player_handshake::PrefAnswers(g_slot, kKinds[i]) - g_answeredBase[i]; }

void Verdict(Arm a, bool pass, const std::string& detail) {
    if (pass) UE_LOGI("[HOSTILE-DRILL] %s PASS -- %s", ArmName(a), detail.c_str());
    else      UE_LOGW("[HOSTILE-DRILL] %s FAIL: %s", ArmName(a), detail.c_str());
    g_step = Step::Done;
}

std::string OfEach(uint32_t n, const char* what) {
    return std::to_string(n) + " of " + std::to_string(kEach) + " " + what;
}

void ArmHost(coop::net::Session* s, Arm a) {
    for (int slot = 1; slot < static_cast<int>(coop::net::kMaxPeers) && g_slot < 0; ++slot)
        if (s->IsSlotWorldReady(slot)) g_slot = slot;
    if (g_slot < 0) return;
    for (int i = 0; i < kKindCount; ++i) {
        g_appliedBase[i] = coop::player_handshake::PrefApplies(g_slot, kKinds[i]);
        g_refusedBase[i] = coop::player_handshake::PrefRefusals(g_slot, kKinds[i]);
        g_answeredBase[i] = coop::player_handshake::PrefAnswers(g_slot, kKinds[i]);
    }
    g_plateAtArm = coop::nameplate::VisibleForSlot(g_slot);
    g_skinAtArm = coop::roster_ledger::Get(g_slot).record;
    g_colorAtArm = coop::nick_color::PackedForSlot(g_slot);
    g_nickAtArm = coop::roster_ledger::Get(g_slot).nick;
    g_armAt = Clock::now();
    g_step = Step::WaitSentinel;
    UE_LOGI("[HOSTILE-DRILL] %s armed on slot %d (plate %s, skin '%s', colour %06x)", ArmName(a), g_slot,
            g_plateAtArm ? "visible" : "hidden", coop::net::WornName(g_skinAtArm, &coop::skins::BackupName, &coop::skins::HostSkinName).c_str(),
            static_cast<unsigned>(g_colorAtArm));
}

// The sentinel is the one well-formed nameplate change, sent behind the malformed packets on the same ordered lane, so
// once the host has applied a nameplate change every malformed packet before it has been judged. A nameplate change
// applied while fewer than three nameplate packets are refused is therefore a malformed one that got through.
void Judge(Arm a) {
    for (int i : {0, 2, 3}) {
        if (Applied(i) > 0) {
            Verdict(a, false, std::string("a malformed ") + kKindNames[i] + " change was applied");
            return;
        }
    }
    if (Applied(1) == 0) {
        if (Clock::now() - g_armAt > kFailBound) {
            UE_LOGW("[HOSTILE-DRILL] %s INCONCLUSIVE -- the sentinel never arrived (refused: skin %u, nameplate %u, "
                    "colour %u, name %u)", ArmName(a), Refused(0), Refused(1), Refused(2), Refused(3));
            g_step = Step::Done;
        }
        return;
    }
    if (Refused(1) < kEach) {
        Verdict(a, false, "a malformed nameplate change was applied (" + OfEach(Refused(1), "refused") + ")");
        return;
    }
    for (int i = 0; i < kKindCount; ++i) {
        if (Refused(i) != kEach) {
            Verdict(a, false, std::string(kKindNames[i]) + ": " + OfEach(Refused(i), "malformed packets refused"));
            return;
        }
        if (Answered(i) != Refused(i)) {
            Verdict(a, false, std::string(kKindNames[i]) + ": " + OfEach(Answered(i), "refusals answered"));
            return;
        }
    }
    if (coop::roster_ledger::Get(g_slot).record != g_skinAtArm ||
        coop::nick_color::PackedForSlot(g_slot) != g_colorAtArm || coop::roster_ledger::Get(g_slot).nick != g_nickAtArm) {
        Verdict(a, false, "the stored skin, nick colour or name moved");
        return;
    }
    if (Applied(1) != 1 || coop::nameplate::VisibleForSlot(g_slot) == g_plateAtArm) {
        Verdict(a, false, "the sentinel was not applied once (nameplate applies " + std::to_string(Applied(1)) + ")");
        return;
    }
    Verdict(a, true, "each of the twelve malformed packets was refused and answered, the stored skin, nick colour, name and "
                     "nameplate stayed until the sentinel, and the sentinel was applied");
}

}  // namespace

const char* ArmName(Arm a) { return a == Arm::PrefsMalformed ? "prefs_malformed" : "off"; }

void TickClient(coop::net::Session* s, Arm a) {
    if (g_sent || !OwnJoinOver()) return;
    const uint8_t self = coop::players::Registry::Get().LocalPeerId();
    if (self == 0 || self >= coop::players::kMaxPeers) return;  // no slot yet; wait
    g_sent = true;
    const uint8_t plateWant = coop::nameplate::LocalVisible() ? 0 : 1;
    const uint32_t color = coop::nick_color::LocalPacked() == kColorA ? kColorB : kColorA;
    const coop::net::SkinRecord skin =
        coop::skins::RecordOf(coop::local_body::LocalSkinName() == kSkinA ? kSkinB : kSkinA, {});

    Bytes skinLong = SkinOf(self, skin);
    skinLong.push_back('a');
    Bytes skinShort = SkinOf(self, skin);
    skinShort.pop_back();
    // A pak record whose length lies past the cap, written by hand: the builder cuts at the cap.
    Bytes skinLen49{self, 1, 1, static_cast<uint8_t>(coop::net::kSkinValueMaxBytes + 1)};
    skinLen49.insert(skinLen49.end(), coop::net::kSkinValueMaxBytes + 1, 'a');
    Bytes colorLong = ColorOf(self, 1, color);
    colorLong.push_back(0);
    Bytes colorShort = ColorOf(self, 1, color);
    colorShort.pop_back();

    // A name one byte long, one byte short, and one whose length lies past the cap.
    constexpr auto kLongName = static_cast<uint8_t>(coop::text::kNickMaxBytes + 1);
    Bytes nameLen81{self, kLongName};
    nameLen81.insert(nameLen81.end(), kLongName, 'z');

    const bool ok =
        SendRaw(s, Kind::NameplateChange, {self, plateWant, 0}) &&
        SendRaw(s, Kind::NameplateChange, {self}) &&
        SendRaw(s, Kind::NameplateChange, {self, 2}) &&
        SendRaw(s, Kind::NickColorChange, colorLong) &&
        SendRaw(s, Kind::NickColorChange, colorShort) &&
        SendRaw(s, Kind::NickColorChange, ColorOf(self, 2, color)) &&
        SendRaw(s, Kind::NickChange, {self, 3, 'z', 'z', 'z', 'z'}) &&
        SendRaw(s, Kind::NickChange, {self, 3, 'z', 'z'}) &&
        SendRaw(s, Kind::NickChange, nameLen81) &&
        SendRaw(s, Kind::SkinChange, skinLong) &&
        SendRaw(s, Kind::SkinChange, skinShort) &&
        SendRaw(s, Kind::SkinChange, skinLen49) &&
        SendRaw(s, Kind::NameplateChange, {self, plateWant});  // the sentinel: well-formed
    if (!ok) {
        UE_LOGW("[HOSTILE-DRILL] %s INCONCLUSIVE: a packet was not sent", ArmName(a));
        return;
    }
    UE_LOGI("[HOSTILE-DRILL] %s sent %u malformed packets of each kind and the sentinel for slot %u", ArmName(a), kEach,
            static_cast<unsigned>(self));
}

void TickHostJudge(coop::net::Session* s, Arm a) {
    if (g_step == Step::WaitArm) { ArmHost(s, a); return; }
    if (g_step == Step::Done) return;
    if (!s->HasPeerConn(g_slot)) {
        UE_LOGW("[HOSTILE-DRILL] %s INCONCLUSIVE -- the judged slot left before the verdict", ArmName(a));
        g_step = Step::Done;
        return;
    }
    Judge(a);
}

void OnDisconnect() {
    g_sent = false;
    g_step = Step::WaitArm;
    g_slot = -1;
    g_armAt = {};
    for (int i = 0; i < kKindCount; ++i) g_appliedBase[i] = g_refusedBase[i] = g_answeredBase[i] = 0;
    g_plateAtArm = true;
    g_skinAtArm = {};
    g_colorAtArm = 0;
    g_nickAtArm.clear();
}

}  // namespace coop::dev::hostile_drill::prefs

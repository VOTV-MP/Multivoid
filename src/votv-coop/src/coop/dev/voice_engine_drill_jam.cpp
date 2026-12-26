// coop/dev/voice_engine_drill_jam.cpp -- the voice engine drill's arms for a player's own jam; see
// coop/dev/voice_engine_drill.h. Only the host says a verdict: a client tells it each step as a marker word with its slot.
//   jam_notice  the host fires ventKnocker while the first client still joins; in its world it bursts on the radio key: the
//               radios read jammed there, static sounds on its own channel and its line reads "Radio interference". After the
//               console's `debug scrape` the same burst shows "You (radio)", not jammed and with no static; a second
//               ventKnocker jams it again.
//   radio_away  every peer speaks on the radio throughout, and counts per speaker the radio frames played and refused.
//               Leg 1: each hears both others. Leg 2: the first client visits the backrooms; it and the others, each from
//               its own reading of the level, refuse kLegFrames of each other and play none, the two in the world still
//               hear each other, and the visitor hears static and reads "Radio interference". Leg 3: the visitor leaves and each plays both others again.
// Each step ends on a count or a word, never on a time; a bound only says INVALID.
// Reds: voice_jam_tell_off, on the host (jam_notice); voice_radio_away_off, on every peer (radio_away).

#include "voice_engine_drill_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/interactables/sat_console_sync.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/jam.h"
#include "coop/voice/voice_chat.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/voice_lines.h"

#include "l10n/l10n.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <string>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace DM  = coop::dev::drill_marker;
namespace JAM = coop::voice::jam;
namespace LV  = coop::level_visit;
namespace R   = ue_wrap::reflection;
namespace VC  = coop::voice_chat;

constexpr DM::Tag  kTag = DM::Tag::kVoiceRadio;
// A client's marker is (word << 8) | its slot. The host's only marker is a go, and a client counts them.
constexpr uint32_t kDone = 1;     // the step is as it should be (jam_notice's first: this peer is ready)
constexpr uint32_t kFailed = 2;   // a check of the step failed
constexpr uint32_t kBroken = 3;   // the step could not be run
constexpr uint32_t kGo = 1;
constexpr double   kStepBoundMs = 300000.0;
constexpr int      kThirdSlot = 2;   // radio_away's third player
constexpr uint32_t kClientBits = (1u << kSpeakerSlot) | (1u << kThirdSlot);
constexpr uint64_t kLegFrames = 50;  // radio_away: the radio frames of a speaker that legs 2 and 3 end on

struct State {
    int step = 0;              // -1: this peer has said its last word
    double sinceMs = 0;        // host: when the step began
    uint32_t read = 0;         // host: the index of the next client marker
    uint32_t done = 0;         // host: the slots that have done the step, a bit each
    uint32_t goes = 0;         // client: the host's markers counted so far
    bool selfDone = false;     // host: its own part of the step
    bool counting = false;     // the step's counts have their base
    bool told = false;         // client: the step's word is sent
    bool fired = false, scraped = false, bursting = false;
    bool sawStatic = false, sawJamLine = false, sawRadioLine = false;
    uint64_t refusedLines = 0;                           // the SAT lane's host refusals before the console line
    uint64_t played[kThirdSlot + 1] = {};                // the base of the step's counts, by the speaker's slot
    uint64_t refused[kThirdSlot + 1] = {};
};
State g;

uint64_t Played(int slot) { return VC::DrillCountsOf(slot).radioFrames; }
uint64_t Refused(int slot) { return VC::DrillRefusedApart(slot); }
int Own() { return coop::players::Registry::Get().LocalPeerId(); }

void TakeBase() {
    for (int slot = 0; slot <= kThirdSlot; ++slot) {
        g.played[slot] = Played(slot);
        g.refused[slot] = Refused(slot);
    }
    g.counting = true;
}

void To(int step) {
    g.step = step;
    g.sinceMs = NowMs();
    g.done = 0;
    g.selfDone = g.counting = g.told = false;
    Info("%s step %d", ArmName(), step);
}

// Whether the player's own voice line, the last one standing, reads `msg` in the mod's language.
bool OwnLineReads(const char* msg) {
    const ui::voice_lines::View v = ui::voice_lines::Look();
    std::wstring text;
    return v.shown && v.rows > 0 && ui::mod_settings::calls::GetText(v.text[v.rows - 1], L"TextBlock", L"GetText", text) &&
           text == coop::text::FromUtf8Lossy(l10n::T(msg));
}

void Tell(coop::net::Session& session, uint32_t word) {
    DM::Send(session, kTag, (word << 8) | static_cast<uint32_t>(Own()));
}

// Client: the host's next go, taken once.
bool Go() {
    if (DM::Count(kTag) <= g.goes) return false;
    ++g.goes;
    return true;
}

// Host: the clients' words since the last tick. False once one has ended the run.
bool ReadWords() {
    while (g.read < DM::Count(kTag)) {
        const uint32_t token = DM::TokenAt(kTag, g.read++);
        const int slot = static_cast<int>(token & 0xFF);
        const uint32_t word = token >> 8;
        if (word == kFailed) {
            Fail("slot %d says its check of step %d failed (its log says what it read)", slot, g.step);
            return false;
        }
        if (word == kBroken) {
            Invalid("slot %d could not run step %d (its log says why)", slot, g.step);
            return false;
        }
        if (slot > 0 && slot <= kThirdSlot) g.done |= 1u << slot;
    }
    return true;
}

// ---- jam_notice ----

void NoticeHost(coop::net::Session& session) {
    const bool clientDone = (g.done & (1u << kSpeakerSlot)) != 0;
    switch (g.step) {
    case 0:   // the event before the client's world is up: only the join's own word can tell it
        if (!VC::Enabled()) return;
        if (!g.fired) g.fired = FireKnocker();
        if (GameCount() <= 0) {
            if (session.IsSlotWorldReady(kSpeakerSlot)) Invalid("the event did not run before the client's world was up");
            return;
        }
        return To(1);
    case 1:   // the client ready and in its world
        if (!clientDone || !session.IsSlotWorldReady(kSpeakerSlot)) return;
        DM::Send(session, kTag, kGo);
        return To(2);
    case 2:   // the client's burst in the event it joined in
        if (clientDone) To(3);
        return;
    case 3:
        if (!g.scraped) {
            g.refusedLines = coop::sat_console_sync::LaneCounts().hostRefused;
            g.scraped = RunScrape();
        }
        if (coop::sat_console_sync::LaneCounts().hostRefused > g.refusedLines)
            return Fail("the host's console refused `debug scrape`, so the event's count was never zeroed");
        if (!g.scraped || GameCount() != 0) return;
        DM::Send(session, kTag, kGo);
        return To(4);
    case 4:   // its burst after the event
        if (!clientDone) return;
        g.fired = false;
        return To(5);
    case 5:   // an event that starts with the client in the world
        if (!g.fired) g.fired = FireKnocker();
        if (GameCount() <= 0) return;
        DM::Send(session, kTag, kGo);
        return To(6);
    case 6:
        if (clientDone) Pass("static and the jam's line in the event it joined in and in a later one, the plain radio line between them");
        return;
    default: return;
    }
}

// One burst on the radio key, and what this player was shown while it ran. True once it has ended.
bool WatchBurst() {
    if (!g.bursting) {
        g.bursting = true;
        g.sawStatic = g.sawJamLine = g.sawRadioLine = false;
        TakeBase();
        VC::DrillBurst(kRadioBurst, coop::voice::Burst::Radio);
        return false;
    }
    g.sawStatic = g.sawStatic || Played(kSpeakerSlot) > g.played[kSpeakerSlot];
    g.sawJamLine = g.sawJamLine || OwnLineReads("Radio interference");
    g.sawRadioLine = g.sawRadioLine || OwnLineReads("You (radio)");
    if (!VC::DrillBurstIdle()) return false;
    g.bursting = false;
    return true;
}

void NoticeClient(coop::net::Session& session) {
    switch (g.step) {
    case 0:
        if (!VC::Enabled() || !coop::players::Registry::Get().Local()) return;
        Tell(session, kDone);
        return To(1);
    case 1:     // the burst in the event this peer joined in
    case 2:     // the one after it
    case 3: {   // and the one in the next event
        if (!g.bursting && !Go()) return;
        if (!WatchBurst()) return;
        const bool inEvent = g.step != 2;
        const bool ok = inEvent ? JAM::Jammed() && g.sawStatic && g.sawJamLine
                                : !JAM::Jammed() && g.sawRadioLine && !g.sawStatic;
        Info("the burst %s the event: jammed %d, static %d, the jam's line %d, the radio line %d", inEvent ? "in" : "after",
             JAM::Jammed() ? 1 : 0, g.sawStatic ? 1 : 0, g.sawJamLine ? 1 : 0, g.sawRadioLine ? 1 : 0);
        Tell(session, ok ? kDone : kFailed);
        return To(ok && g.step < 3 ? g.step + 1 : -1);
    }
    default: return;
    }
}

// ---- radio_away ----

// lib_C's travel as a clip calls it (loadLevel, this player its context), or the visited map's own end.
bool RunLib(const wchar_t* name, void* context, bool trip) {
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    void* const fn = lib ? R::FindFunction(R::ClassOf(lib), name) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !context || !f.Set<void*>(L"__WorldContext", context)) return false;
    if (trip && (!f.Set<R::FName>(L"level", ue_wrap::fname_utils::StringToFName(L"sl_backroomsObsolete")) ||
                 !f.Set<bool>(L"clearSubArea", true)))
        return false;
    return ue_wrap::Call(lib, f);
}

void* VisitedScript() {
    void* const level = LV::CurrentLevel();
    const int32_t off = level ? R::FindPropertyOffset(R::ClassOf(level), L"LevelScriptActor") : -1;
    return off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(level) + off) : nullptr;
}

// The host's part of each leg; it goes on once its own and both clients' are done.
void AwayHost(coop::net::Session& session) {
    switch (g.step) {
    case 0:   // leg 1: all heard
        if (!VC::Enabled()) return;
        if (!g.counting) TakeBase();
        g.selfDone = g.selfDone || (Played(kSpeakerSlot) > g.played[kSpeakerSlot] && Played(kThirdSlot) > g.played[kThirdSlot]);
        if (!g.selfDone || g.done != kClientBits) return;
        DM::Send(session, kTag, kGo);
        return To(1);
    case 1: {   // leg 2: the first client in another level
        const bool apart = LV::SlotBelow(kSpeakerSlot);
        if (!g.counting) {
            if (!apart) return;
            TakeBase();
        }
        if (apart && Played(kSpeakerSlot) > g.played[kSpeakerSlot])
            return Fail("a radio frame of the player in another level was played on the host");
        g.selfDone = g.selfDone || (Refused(kSpeakerSlot) - g.refused[kSpeakerSlot] >= kLegFrames &&
                                    Played(kThirdSlot) - g.played[kThirdSlot] >= kLegFrames);
        if (!g.selfDone || g.done != kClientBits) return;
        DM::Send(session, kTag, kGo);
        return To(2);
    }
    case 2:   // leg 3: back
        if (!g.counting) {
            if (LV::SlotBelow(kSpeakerSlot)) return;
            TakeBase();
        }
        g.selfDone = g.selfDone || (Played(kSpeakerSlot) - g.played[kSpeakerSlot] >= kLegFrames &&
                                    Played(kThirdSlot) - g.played[kThirdSlot] >= kLegFrames);
        if (!g.selfDone || g.done != kClientBits) return;
        return Pass("all three heard each other; with one in another level no radio crossed either way; back, all heard again");
    default: return;
    }
}

void AwayClient(coop::net::Session& session) {
    const int self = Own();
    if (self != kSpeakerSlot && self != kThirdSlot) return;
    const bool visitor = self == kSpeakerSlot;
    const int others[2] = {0, visitor ? kThirdSlot : kSpeakerSlot};
    // Leg 2's speakers in the other level: both others for the visitor, the visitor alone for the third player.
    const int* const away = visitor ? others : others + 1;
    const int awayCount = visitor ? 2 : 1;
    switch (g.step) {
    case 0:   // leg 1: all heard
        if (!VC::Enabled() || !coop::players::Registry::Get().Local()) return;
        if (!g.counting) TakeBase();
        for (const int slot : others)
            if (Played(slot) == g.played[slot]) return;
        Tell(session, kDone);
        return To(1);
    case 1:
        if (!Go()) return;
        if (visitor && !RunLib(L"loadLevel", coop::players::Registry::Get().Local(), true)) {
            Info("the trip's loadLevel did not run");
            Tell(session, kBroken);
            return To(-1);
        }
        return To(2);
    case 2: {   // leg 2: apart
        const bool apart = visitor ? LV::CurrentLevel() != nullptr : LV::SlotBelow(kSpeakerSlot);
        if (!g.counting) {
            if (!apart) return;
            TakeBase();
            g.sawJamLine = false;
        }
        if (visitor) g.sawJamLine = g.sawJamLine || OwnLineReads("Radio interference");
        bool refusedAll = true;
        for (int i = 0; i < awayCount; ++i) {
            const int slot = away[i];
            if (apart && Played(slot) > g.played[slot]) {
                Info("a radio frame of slot %d played here while it is in another level", slot);
                Tell(session, kFailed);
                return To(-1);
            }
            refusedAll = refusedAll && Refused(slot) - g.refused[slot] >= kLegFrames;
        }
        const bool worldHeard = visitor || Played(0) - g.played[0] >= kLegFrames;   // the two in the world go on
        if (!g.told && refusedAll && worldHeard) {
            const bool heardStatic = Played(self) > g.played[self];
            if (visitor && (!heardStatic || !g.sawJamLine)) {
                Info("in another level: static %d, the jam's line %d", heardStatic ? 1 : 0, g.sawJamLine ? 1 : 0);
                Tell(session, kFailed);
                return To(-1);
            }
            Tell(session, kDone);
            g.told = true;
        }
        if (!g.told || !Go()) return;
        if (visitor && !RunLib(L"End", VisitedScript(), false)) {
            Info("the visit's End did not run");
            Tell(session, kBroken);
            return To(-1);
        }
        return To(3);
    }
    case 3: {   // leg 3: back
        const bool back = visitor ? LV::CurrentLevel() == nullptr : !LV::SlotBelow(kSpeakerSlot);
        if (!g.counting) {
            if (!back) return;
            TakeBase();
            g.sawRadioLine = false;
        }
        if (visitor) g.sawRadioLine = g.sawRadioLine || OwnLineReads("You (radio)");
        for (const int slot : others)
            if (Played(slot) - g.played[slot] < kLegFrames) return;
        if (visitor && !g.sawRadioLine) {
            Info("back in the world the line does not read You (radio)");
            Tell(session, kFailed);
            return To(-1);
        }
        Tell(session, kDone);
        return To(-1);
    }
    default: return;
    }
}

}  // namespace

void JamInit() { g.read = g.goes = DM::Count(kTag); }

void JamHostTick(coop::net::Session& session) {
    if (g.sinceMs == 0) g.sinceMs = NowMs();
    if (!ReadWords()) return;
    if (NowMs() - g.sinceMs > kStepBoundMs)
        return Invalid("%s step %d did not end within %.0f s", ArmName(), g.step, kStepBoundMs / 1000.0);
    if (ArmOf() == Arm::JamNotice) NoticeHost(session);
    else AwayHost(session);
}

void JamClientTick(coop::net::Session& session) {
    if (ArmOf() == Arm::JamNotice) NoticeClient(session);
    else AwayClient(session);
}

void JamReset() { g = State{}; }

}  // namespace coop::dev::voice_engine_drill::detail

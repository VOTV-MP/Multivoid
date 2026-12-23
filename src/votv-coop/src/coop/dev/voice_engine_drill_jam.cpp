// coop/dev/voice_engine_drill_jam.cpp -- the voice engine drill's arms for a player's own jam (coop/voice/jam_notice); see
// coop/dev/voice_engine_drill.h.
//   jam_notice  the host fires ventKnocker and says go; the first client bursts on the radio key and must be told: the jam's static
//               on its own channel and the line "Radio interference". Then the host's console ends the jam and the same burst shows the
//               plain radio line with the jam's word clear. The client alone judges, at each burst's end.
//   radio_away  every peer speaks on the radio throughout (voice.test_tone, voice.mode=activation, voice_radio_hold). The first client
//               takes a trip to the backrooms, stays kDwellMs and comes back. Away: it hears no radio, reads that it is jammed and hears
//               static, and the host plays none of its frames and dropped some; back: each hears the other again. Both peers judge.
// A frame sent before the jam reached the host is in flight for a moment, so a count starts kSettleMs after its edge; a bound that
// runs out says INVALID. Reds, on the host: voice_jam_tell_off (jam_notice), voice_radio_away_off (radio_away).

#include "voice_engine_drill_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"
#include "coop/voice/jam_notice.h"
#include "coop/voice/voice_chat.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/voice_lines.h"

#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <string>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace DM = coop::dev::drill_marker;
namespace JN = coop::voice::jam_notice;
namespace LV = coop::level_visit;
namespace R  = ue_wrap::reflection;
namespace VC = coop::voice_chat;

constexpr DM::Tag  kTag = DM::Tag::kVoiceRadio;
constexpr uint32_t kReady = 1, kGo = 2, kLegDone = 3, kJudged = 4;
constexpr double   kStepBoundMs = 300000.0;
constexpr double   kSettleMs = 1500.0;
constexpr double   kDwellMs = 4000.0;
constexpr int      kThirdSlot = 2;   // a third player's radio reaches the visitor through the host's relay

struct State {
    int step = 0;
    double sinceMs = 0;
    uint32_t base = 0;        // the markers received when the arm began, or at the last step
    bool fired = false, scraped = false, bursting = false;
    bool sawStatic = false, sawJamLine = false, sawRadioLine = false;
    uint64_t radio0 = 0, radio2 = 0, own = 0;
    uint32_t dropped = 0;
};
State g;
bool g_listening = false;
bool g_below = false;   // HOST: the first client's last pose is below the visit floor

void To(int step) {
    g.step = step;
    g.sinceMs = NowMs();
    Info("%s step %d", ArmName(), step);
}
bool Late(const char* what) {
    if (NowMs() - g.sinceMs <= kStepBoundMs) return false;
    Invalid("%s did not happen within %.0f s", what, kStepBoundMs / 1000.0);
    return true;
}
uint64_t Radio(int slot) { return VC::DrillCountsOf(slot).radioFrames; }
int Own() { return coop::players::Registry::Get().LocalPeerId(); }

void OnPose(uint8_t slot, const coop::net::PoseSnapshot& pose) {
    if (slot == kSpeakerSlot) g_below = pose.z < LV::kVisitFloorZ;
}

// Whether the player's own voice line, the last one standing, reads `words`.
bool OwnLineReads(const char* words) {
    const ui::voice_lines::View v = ui::voice_lines::Look();
    std::wstring text;
    return v.shown && v.rows > 0 && ui::mod_settings::calls::GetText(v.text[v.rows - 1], L"TextBlock", L"GetText", text) &&
           text == coop::text::FromUtf8Lossy(words);
}

// ---- jam_notice ----

void NoticeHost(coop::net::Session& session) {
    if (g.step > 0 && DM::Last(kTag) == kJudged) {
        Info("the client has judged");
        To(-1);
        return;
    }
    switch (g.step) {
    case 0:
        if (VC::Enabled() && DM::Count(kTag) > g.base && session.IsSlotWorldReady(kSpeakerSlot)) To(1);
        return;
    case 1:
        if (!g.fired) g.fired = FireKnocker();
        if (GameCount() <= 0) return void(Late("the event"));
        g.base = DM::Count(kTag);
        DM::Send(session, kTag, kGo);
        return To(2);
    case 2:
        if (DM::Count(kTag) <= g.base) return void(Late("the client's first burst"));
        return To(3);
    case 3:
        if (!g.scraped) g.scraped = RunScrape();
        if (GameCount() != 0) return void(Late("the end of the event"));
        DM::Send(session, kTag, kGo);
        return To(4);
    case 4: Late("the client's verdict"); return;
    default: return;
    }
}

// The burst on the radio key, and what this player was shown while it ran. True once it has ended.
bool WatchBurst() {
    if (!g.bursting) {
        g.bursting = true;
        g.sawStatic = g.sawJamLine = g.sawRadioLine = false;
        g.own = Radio(Own());
        VC::DrillBurst(kRadioBurst, coop::voice::Burst::Radio);
        return false;
    }
    g.sawStatic = g.sawStatic || Radio(Own()) > g.own;
    g.sawJamLine = g.sawJamLine || OwnLineReads("Radio interference");
    g.sawRadioLine = g.sawRadioLine || OwnLineReads("You (radio)");
    if (!VC::DrillBurstIdle()) return false;
    g.bursting = false;
    return true;
}

void NoticeClient(coop::net::Session& session) {
    const bool go = DM::Count(kTag) > g.base;
    switch (g.step) {
    case 0:
        if (!VC::Enabled() || !coop::players::Registry::Get().Local()) return;
        DM::Send(session, kTag, kReady);
        return To(1);
    case 1:
        if (!g.bursting && !go) return void(Late("the host's go"));
        if (!WatchBurst()) return;
        if (JN::LocalWhy() != coop::net::kRadioJamEvent || !g.sawStatic || !g.sawJamLine) {
            Fail("the radio key held in the host's event: the host's word %u, static %d, the line %d",
                 static_cast<unsigned>(JN::LocalWhy()), g.sawStatic ? 1 : 0, g.sawJamLine ? 1 : 0);
            DM::Send(session, kTag, kJudged);
            return;
        }
        g.base = DM::Count(kTag);
        DM::Send(session, kTag, kLegDone);
        return To(2);
    case 2:
        if (!g.bursting && !go) return void(Late("the host's second go"));
        if (!WatchBurst()) return;
        if (JN::LocalWhy() == 0 && g.sawRadioLine)
            Pass("told of the jam by static and the line, and of its end by the plain radio line");
        else
            Fail("after the event: the host's word %u, the plain radio line %d", static_cast<unsigned>(JN::LocalWhy()), g.sawRadioLine ? 1 : 0);
        DM::Send(session, kTag, kJudged);
        return;
    default: return;
    }
}

// ---- radio_away ----

bool RunLib(const wchar_t* name, void* world, bool trip) {
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    ue_wrap::ParamFrame f(lib ? R::FindFunction(R::ClassOf(lib), name) : nullptr);
    if (!f.valid() || !world || !f.Set<void*>(L"__WorldContext", world)) return false;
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

void Count(coop::net::Session& session) {
    g.radio0 = Radio(0);
    g.radio2 = Radio(kThirdSlot);
    g.own = Radio(Own());
    g.dropped = session.VoiceJamState().Dropped();
}

void AwayHost(coop::net::Session& session) {
    const uint64_t heard = Radio(kSpeakerSlot);
    switch (g.step) {
    case 0:   // the visitor heard here, then gone
        if (heard == 0 || !g_below) return;
        return To(1);
    case 1:
        if (!g_below) return Invalid("the visit ended before its count began");
        if (NowMs() - g.sinceMs < kSettleMs) return;
        Count(session);
        g.own = heard;
        return To(2);
    case 2: {
        const uint32_t drops = session.VoiceJamState().Dropped() - g.dropped;
        if (heard > g.own) return Fail("a player in another level was heard on the radio (the host dropped %u of its frames)", drops);
        if (g_below) return void(Late("the visit's end"));
        if (drops == 0) return Fail("the visit ended with none of the visitor's radio frames dropped");
        Info("away: none of the visitor's radio frames played, %u dropped", drops);
        return To(3);
    }
    case 3:   // heard again, and the visitor's own verdict said
        if (heard > g.own && DM::Last(kTag) == kJudged) return Pass("the visitor's radio is silent while it is away and heard again after");
        Late("the visitor heard again and its verdict");
        return;
    default: return;
    }
}

void AwayClient(coop::net::Session& session) {
    switch (g.step) {
    case 0:   // both other players heard on the radio here first
        if (!VC::Enabled() || Radio(0) == 0 || Radio(kThirdSlot) == 0) return;
        if (!RunLib(L"loadLevel", coop::players::Registry::Get().Local(), true)) return Invalid("the trip's loadLevel did not run");
        return To(1);
    case 1:
        if (!LV::CurrentLevel()) return void(Late("the visitor's arrival in the map"));
        return To(2);
    case 2:
        if (NowMs() - g.sinceMs < kSettleMs) return;
        Count(session);
        return To(3);
    case 3: {
        if (NowMs() - g.sinceMs < kDwellMs) return;
        const uint64_t leaked = Radio(0) - g.radio0, relayed = Radio(kThirdSlot) - g.radio2, own = Radio(Own()) - g.own;
        const uint8_t why = JN::LocalWhy();
        if (leaked || relayed || !(why & coop::net::kRadioJamAway) || own == 0) {
            Fail("in another level: %llu radio frames of the host and %llu of the third player played, the host's word %u, %llu of static",
                 static_cast<unsigned long long>(leaked), static_cast<unsigned long long>(relayed), static_cast<unsigned>(why),
                 static_cast<unsigned long long>(own));
            DM::Send(session, kTag, kJudged);
        }
        if (!RunLib(L"End", VisitedScript(), false)) return Invalid("the visit's End did not run");
        return To(4);
    }
    case 4:
        if (LV::Visiting()) return void(Late("the visit's end"));
        Count(session);
        return To(5);
    case 5:
        if (JN::LocalWhy() != 0 || Radio(0) == g.radio0 || Radio(kThirdSlot) == g.radio2) return void(Late("the radio's return"));
        Pass("away: no radio heard, told of the jam, static on the key; back: both players heard again");
        DM::Send(session, kTag, kJudged);
        return;
    default: return;
    }
}

}  // namespace

void JamInit() {
    g.base = DM::Count(kTag);
    if (!g_listening) g_listening = coop::puppet_events::AddPoseListener(&OnPose);
}
void JamHostTick(coop::net::Session& session) { ArmOf() == Arm::JamNotice ? NoticeHost(session) : AwayHost(session); }
void JamClientTick(coop::net::Session& session) { ArmOf() == Arm::JamNotice ? NoticeClient(session) : AwayClient(session); }
void JamReset() {
    g = State{};
    g_below = false;
}

}  // namespace coop::dev::voice_engine_drill::detail

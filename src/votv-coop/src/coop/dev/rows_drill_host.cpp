// coop/dev/rows_drill_host.cpp -- the creature rows' drill's host: it raises each creature, brings it onto the guest,
// acts on it as the game would, judges his own side and says the only verdict. See coop/dev/rows_drill.h. Every wait
// ends on an event; a bound only says INVALID.

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/net/protocol.h"  // the cues
#include "coop/net/session.h"
#include "coop/player/hit_intent.h"
#include "coop/player/player_damage.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/rig_verdict.h"
#include "harness/session_runtime.h"

#include "ue_wrap/actors/krampus.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::rows_drill::detail {
namespace {

namespace ST = coop::dev::drill_stage;
namespace PS = harness::autotest::peer_signal;
namespace PD = coop::player_damage;
namespace PH = coop::player_hit;
namespace FI = ue_wrap::field_io;
namespace E  = ue_wrap::engine;
using ue_wrap::FVector;

// The last ten are the ones `on` does not run.
const char* const kSteps[] = {"krampus",  "duende",   "slither",  "crouch",       "antibreather",
                              "follower", "followpair", "gunthief", "furhunt",  "furalone",     "furgrave",
                              "furgravejoin",         "furgravelost",             "slapper",      "join"};

std::string Num(int n) { return std::to_string(n); }

bool PuppetAt(FVector& out) {
    void* const puppet = ST::Puppet();
    return puppet && E::TryGetActorLocation(puppet, out);
}

// The creature of `c` 15 m from the guest, `turn` degrees off their front and `lift` cm up, enrolled.
bool Raise(Cls c, Body& out, float lift = 0.f, float turn = 0.f) {
    return detail::Raise(kClass[c].cls, kClass[c].path, out, &ST::Puppet, lift, turn);
}

bool Begin(Cls c) { return TU::Asked("begin " + Num(c), 90); }
bool See(Cls c) { return TU::Asked("see " + Num(c), 90); }
bool End(Cls c, const Body& b) {
    Remove(b);
    return TU::Asked("end " + Num(c), 90);
}

// A judged action: the guest takes its counts and says it watches, `act` runs here in one game-thread task, and `hold`
// runs each 100 ms until the guest's answer is in.
template <class Act, class Hold>
bool Action(const std::string& command, int seconds, Act act, Hold hold) {
    int n = 0;
    if (!SendWatched(command, n)) return false;
    TU::OnGT(act);
    std::string text;
    return TU::Await(n, seconds, text, [] { return false; }, hold) == TU::Answer::Ok;
}

// The creature's punch was made on the guest's puppet, which refuses its sound here, and no hit was sent: the send is
// in the same call, so it will not come. Called in a wait, off the game thread.
void SentOrFail(uint32_t hushed, uint32_t delivered, const char* what) {
    TU::OnGT([&] {
        if (PD::HushedSounds() > hushed && PD::DeliveredCount() == delivered)
            TU::Fail("the %hs was made and never sent to the guest", what);
    });
}

// ---- krampus ----

bool Krampus() {
    Body k;
    if (!Begin(kKrampus) || !Raise(kKrampus, k) || !See(kKrampus) || !TU::Asked("hint", 30) ||
        !TU::Asked("drawn", 90))
        return false;
    float health = 0.f;
    uint32_t hushed = 0, played = 0, delivered = 0;
    bool moved = false;
    const auto stabbed = [&] {
        if (moved) SentOrFail(hushed, delivered, "stab");
        TU::OnGT([&] {
            const float now = Health();  // -1 when unread
            if (now >= 0.f && now < health - 0.5f) TU::Fail("the host was stabbed: health %.1f -> %.1f", health, now);
        });
    };
    if (!Action("stab", 90,
                [&] {
                    health = Health();
                    hushed = PD::HushedSounds();
                    played = PH::CuePlayedCount(coop::net::kPlayerHitCueStab);
                    delivered = PD::DeliveredCount();
                    // `stabPlayer` as a hunt leaves it: the host.
                    moved = Live(k) && ue_wrap::krampus::WriteStabPlayer(Live(k), Me()) && Bring(k, 0.f);
                },
                stabbed))
        return false;
    stabbed();
    if (TU::Over()) return false;
    if (!moved) {
        TU::Invalid("the krampus could not be brought onto the guest");
        return false;
    }
    bool silent = false;
    TU::OnGT([&] {
        silent = PD::HushedSounds() > hushed && PH::CuePlayedCount(coop::net::kPlayerHitCueStab) == played;
    });
    if (!silent) {
        TU::Fail("the stab sounded on the host");
        return false;
    }
    return End(kKrampus, k);
}

// ---- duende ----

bool Duende() {
    Body f;
    if (!Begin(kFunguy) || !Raise(kFunguy, f, 4000.f)) return false;  // high enough to be read in the air
    std::string hidden;
    if (TU::Ask("air", 90, hidden) != TU::Answer::Ok) return false;
    bool landed = false, read = false;
    TU::OnGT([&] { read = ReadBool(Live(f), L"landed", landed); });
    if (!read || landed) {
        TU::Invalid("he landed before the guest read him");
        return false;
    }
    if (hidden != "hidden") {
        TU::Fail("seen before he landed");
        return false;
    }
    if (!TU::Poll("the host's duende to land", 60, [&] {
            bool down = false;
            return ReadBool(Live(f), L"landed", down) && down;
        })) {
        TU::Invalid("the host's duende never landed");
        return false;
    }
    bool awake = true;
    TU::OnGT([&] { ReadBool(Live(f), L"awoken", awake); });
    if (awake) {
        TU::Invalid("he woke before the copy was read");
        return false;
    }
    if (!See(kFunguy) || !TU::Asked("landed", 90)) return false;
    bool moved = false;
    if (!Action("knock", 90,
                [&] {
                    moved = Bring(f, 0.f);
                    bool up = false;
                    if (moved && ReadBool(Live(f), L"awoken", up) && !up)
                        ue_wrap::component_calls::CallParamlessNamed(Live(f), L"awake");
                },
                [] {}))
        return false;
    if (!moved) {
        TU::Invalid("the duende could not be brought onto the guest");
        return false;
    }
    return TU::Asked("steps", 90) && End(kFunguy, f);
}

// ---- slither ----

// The squirm check of a slither the host walks: its own doMove, again every 5 s the answer is not in.
bool Squirm(Cls c, const Body& s) {
    const auto walk = [&] {
        if (void* const actor = Live(s)) ue_wrap::component_calls::CallParamlessNamed(actor, L"doMove");
    };
    int held = 0;
    return Action("squirm " + Num(c), 120, walk, [&] {
        if (++held % 50 == 0) TU::OnGT(walk);
    });
}

bool SwingLowers(const Body& s) {
    float before = 0.f;
    bool placed = false;
    TU::OnGT([&] { placed = Bring(s, 150.f) && ReadFloatAt(Live(s), L"health", before); });
    if (!placed) {
        TU::Invalid("the slither could not be brought to the guest's swing");
        return false;
    }
    if (!ST::Strike(kClass[kSlither].cls, "slither")) return false;
    float after = 0.f;
    bool alive = false;
    TU::OnGT([&] { alive = Live(s) && ReadFloatAt(Live(s), L"health", after); });
    if (!alive || after < before) return true;  // a swing that killed it ended it
    TU::Fail("the guest's swing did not lower the host's slither (health %.1f -> %.1f)", before, after);
    return false;
}

bool Slither() {
    Body s;
    if (!Begin(kSlither) || !Raise(kSlither, s) || !See(kSlither) || !Squirm(kSlither, s)) return false;
    bool jumped = false;
    if (!Action("bite", 90,
                [&] {
                    void* const actor = Live(s);
                    void* const puppet = ST::Puppet();
                    jumped = actor && puppet && Bring(s, 250.f) &&
                             FI::WriteObjectProperty(actor, L"jumpActor", puppet) &&
                             FI::WriteBoolProperty(actor, L"jumping", true) &&
                             ue_wrap::component_calls::CallParamlessNamed(actor, L"doJump");
                },
                [] {}))
        return false;
    if (!jumped) {
        TU::Invalid("the slither could not be made to jump at the guest");
        return false;
    }
    if (!SwingLowers(s) || !End(kSlither, s)) return false;
    Body cheese;
    return Begin(kCheese) && Raise(kCheese, cheese) && See(kCheese) && Squirm(kCheese, cheese) && End(kCheese, cheese);
}

// ---- crouch ----

// The guest takes the pose, and the pose stream has had the frames to carry its height and bit.
bool Posed(const char* pose) {
    if (!TU::Asked(pose, 90)) return false;
    if (ST::Frames(30)) return true;
    TU::Invalid("no frames were counted on the host");
    return false;
}

// The guest crouched or upright: the eye the host judges them by is where their camera is.
bool EyeIn(const char* pose) {
    if (!Posed(pose)) return false;
    float over = 0.f;
    bool read = false;
    TU::OnGT([&] {
        const coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        FVector eye{}, at{};
        read = rp && rp->TryGetEyePosition(eye) && PuppetAt(at);
        over = eye.Z - at.Z;
    });
    if (!read) {
        TU::Invalid("the guest's eye did not read on the host");
        return false;
    }
    return TU::Asked(TU::Text("eye %.1f", over), 90);
}

bool HitIn(const char* pose, const Body& s) {
    if (!Posed(pose)) return false;
    TU::OnGT([&] { FI::WriteFloatProperty(Live(s), L"health", 1e5f); });  // it outlives the axe
    return SwingLowers(s);
}

bool Crouch() {
    if (!EyeIn("crouch") || !EyeIn("stand")) return false;  // before any creature is near
    Body s;
    if (!Begin(kSlither) || !Raise(kSlither, s) || !See(kSlither)) return false;
    if (!HitIn("crouch", s) || !HitIn("stand", s)) return false;
    uint32_t refused = 0, applied = 0;
    TU::OnGT([&] {
        refused = coop::hit_intent::RefusedCount(1, "not facing");
        applied = coop::hit_intent::AppliedCount();
        Bring(s, 100.f);
    });
    if (!TU::Asked("backswing npc_goreSlither_C", 90)) return false;
    if (!TU::Poll("the host's answer to a swing the other way", 30, [&] {
            return coop::hit_intent::RefusedCount(1, "not facing") > refused ||
                   coop::hit_intent::AppliedCount() > applied;
        })) {
        TU::Invalid("the swing the other way was neither applied nor refused as not facing");
        return false;
    }
    bool hit = false;
    TU::OnGT([&] { hit = coop::hit_intent::AppliedCount() > applied; });
    if (hit) {
        TU::Fail("a swing with the creature behind the guest was applied");
        return false;
    }
    return End(kSlither, s);
}

// ---- antibreather ----

bool Mushroom(const Body& a) {
    bool set = false;
    TU::OnGT([&] {
        set = Live(a) && FI::WriteIntProperty(Live(a), L"mouthshroomType", kMushroom) &&
              ue_wrap::component_calls::CallParamlessNamed(Live(a), L"updShroom");
    });
    if (!set) TU::Invalid("the antibreather's mushroom could not be set");
    return set;
}

bool Antibreather() {
    Body a;
    if (!Begin(kAntibreather) || !Raise(kAntibreather, a) || !See(kAntibreather) || !Mushroom(a) ||
        !TU::Asked("shroom", 90) || !TU::Asked("rendered", 90))
        return false;
    uint32_t hushed = 0, played = 0, delivered = 0;
    bool placed = false;
    // `player` as its sight writes it: the guest, until the punch is sent.
    const auto aim = [&] {
        if (Live(a) && ST::Puppet()) FI::WriteObjectProperty(Live(a), L"player", ST::Puppet());
    };
    if (!Action("punch", 90,
                [&] {
                    hushed = PD::HushedSounds();
                    played = PH::CuePlayedCount(coop::net::kPlayerHitCueSlap);
                    delivered = PD::DeliveredCount();
                    placed = Bring(a, 60.f);
                    aim();
                },
                [&] {
                    SentOrFail(hushed, delivered, "slap");
                    TU::OnGT([&] {
                        if (PD::DeliveredCount() == delivered) aim();
                    });
                }))
        return false;
    if (!placed) {
        TU::Invalid("the antibreather could not be brought onto the guest");
        return false;
    }
    bool silent = false;
    TU::OnGT([&] {
        silent = PD::HushedSounds() > hushed && PH::CuePlayedCount(coop::net::kPlayerHitCueSlap) == played;
    });
    if (!silent) {
        TU::Fail("the slap sounded on the host");
        return false;
    }
    return End(kAntibreather, a);
}

// ---- the joiner's arm ----

// The Duende wakes on a roll 30 s after its birth, and seconds after anything enters its wake sphere: neither happens while
// the third peer joins.
bool Asleep(const Body& f) {
    bool set = false;
    TU::OnGT([&] {
        void* const actor = Live(f);
        void* const sphere = actor ? Property(actor, L"awakeRadius") : nullptr;
        set = sphere && ue_wrap::kismet_timer::Clear(actor, L"tryAwake") && E::SetComponentCollisionEnabled(sphere, 0);
    });
    if (!set) TU::Invalid("the duende could not be kept asleep");
    return set;
}

// An antibreather that sees a player drops its mushroom and runs, so the host's stands without its brain meanwhile.
bool Still(const Body& a) {
    bool set = false;
    TU::OnGT([&] { set = Live(a) && FI::WriteBoolProperty(Live(a), L"brainless", true); });
    if (!set) TU::Invalid("the antibreather could not be kept still");
    return set;
}

// What the third peer is judged by, on the host's own two: null while both stand as they were placed.
const char* Changed(const Body& funguy, const Body& breather) {
    bool awoken = true;
    int32_t type = -2;
    TU::OnGT([&] {
        ReadBool(Live(funguy), L"awoken", awoken);
        if (Live(breather)) ReadInt(Live(breather), L"mouthshroomType", type);
    });
    if (awoken) return "the host's duende woke while the third peer joined";
    return type == kMushroom ? nullptr : "the host's antibreather lost its mushroom while the third peer joined";
}

bool Join() {
    if (!TU::Poll("the third peer's first life", 900, [] {
            std::string text;
            return PS::Peek(kThirdIn, text);
        })) {
        TU::Invalid("no third peer joined (the rig's --clients 2)");
        return false;
    }
    Body funguy, slither, breather, krampus;
    if (!Raise(kFunguy, funguy, 100.f, 0.f) || !Asleep(funguy) || !Raise(kSlither, slither, 0.f, 90.f) ||
        !Raise(kAntibreather, breather, 0.f, 180.f) || !Still(breather) || !Raise(kKrampus, krampus, 0.f, 270.f) ||
        !Mushroom(breather))
        return false;
    if (!TU::Poll("the host's duende to land", 60, [&] {
            bool down = false;
            return ReadBool(Live(funguy), L"landed", down) && down;
        })) {
        TU::Invalid("the host's duende never landed");
        return false;
    }
    PS::Mark(kJoinMark);
    UE_LOGI("rows: the join arm stands");
    std::string answer;
    if (!TU::Poll("the third peer's judgement", 1200, [&] { return PS::Peek(kThirdAnswer, answer); })) {
        TU::Invalid("the third peer never judged (the rig's --rejoin)");
        return false;
    }
    const char* const changed = Changed(funguy, breather);
    Remove(funguy);
    Remove(slither);
    Remove(breather);
    Remove(krampus);
    if (changed) {
        TU::Invalid("%s", changed);
        return false;
    }
    if (answer.compare(0, 2, "ok") == 0) return true;
    if (answer.compare(0, 5, "FAIL ") == 0)
        TU::Fail("%s", answer.c_str() + 5);
    else
        TU::Invalid("the third peer: %s", answer.c_str());
    return false;
}

// The guest 60 m from the host, walked there by the director, before any creature stands.
bool Apart() {
    FVector at{};
    bool read = false;
    TU::OnGT([&] { read = Me() && E::TryGetActorLocation(Me(), at); });
    if (!read) {
        TU::Invalid("the host's place did not read");
        return false;
    }
    return TU::Asked(TU::Text("away %.0f %.0f %.0f", at.X, at.Y, at.Z), 600);
}

bool Run(const std::string& step) {
    if (step == "krampus") return Krampus();
    if (step == "duende") return Duende();
    if (step == "slither") return Slither();
    if (step == "crouch") return Crouch();
    if (step == "antibreather") return Antibreather();
    if (step == "follower") return FollowHost();
    if (step == "followpair") return PairHost();
    if (step == "gunthief") return GunThiefHost();
    if (step == "furhunt") return FurHuntHost();
    if (step == "furalone") return FurAloneHost();
    if (step == "furgrave") return FurGraveHost();
    if (step == "furgravejoin") return FurGraveJoinHost();
    if (step == "furgravelost") return FurGraveLostHost();
    if (step == "slapper") return SlapperHost();
    return Join();
}

bool Known(const std::vector<std::string>& steps) {
    for (const std::string& step : steps) {
        bool known = false;
        for (const char* const name : kSteps) known = known || step == name;
        if (!known) return false;
    }
    return !steps.empty();
}

}  // namespace

bool SendWatched(const std::string& command, int& n) {
    const int sent = TU::Send(command);
    n = sent;
    if (TU::Poll("the guest watching", 90, [sent] {
            std::string text;
            return PS::Peek(WatchingName(sent).c_str(), text) || PS::Peek(TU::AckName(sent).c_str(), text);
        }))
        return true;
    TU::Invalid("the guest never watched for '%hs'", command.c_str());
    return false;
}

void RunHost(const std::string& list) {
    std::vector<std::string> steps = TU::Split(list);
    if (steps.size() == 1 && steps[0] == "on") steps.assign(std::begin(kSteps), std::end(kSteps) - 10);
    if (!Known(steps)) {
        coop::rig_verdict::Say(TU::Tag(), coop::rig_verdict::Outcome::Invalid,
                               "rows_drill '%hs' is not off, on or a list of the steps", list.c_str());
        return;
    }
    if (!PS::Begin(TU::Tag())) return;
    // The gun-thief, pair and grave steps place both players themselves. Three have no guest: that step's arm, furalone
    // and slapper.
    const std::string only = steps.size() == 1 ? steps[0] : std::string();
    const bool placing = only == "gunthief" || only == "followpair" || only.compare(0, 8, "furgrave") == 0;
    const bool alone = only == "furalone" || only == "slapper" || (only == "gunthief" && GunThiefAlone());
    bool all = ST::HostUp() && (alone || (ST::GuestAlive() && (placing || Apart())));
    if (!all) UE_LOGW("rows: stage %hs", TU::Said().c_str());
    for (const std::string& step : steps) {
        if (!all) break;
        TU::StepIs(step);
        TU::OnGT([] { TU::Heal(); });
        all = Run(step) && !TU::Over();
        if (all) {
            TU::StepPassed();
            UE_LOGI("rows: %hs PASS:", step.c_str());
        } else {
            TU::Invalid("the step stopped with no reason said");  // dropped when a verdict is already said
            UE_LOGW("rows: %hs %hs", step.c_str(), TU::Said().c_str());
        }
    }
    if (all) TU::PassAll();
    TU::Send("done");
    UE_LOGI("rows: rows_drill DONE (%hs)", TU::Said().c_str());
}

}  // namespace coop::dev::rows_drill::detail

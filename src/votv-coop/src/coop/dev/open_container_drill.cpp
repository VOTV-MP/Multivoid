// coop/dev/open_container_drill.cpp -- see coop/dev/open_container_drill.h.

#include "coop/dev/open_container_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_ground.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/interactables/garbage_bin_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/nail.h"         // ReadRelativeTransform: it takes any actor
#include "ue_wrap/actors/prop_flags.h"   // CallSetPropProps
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::open_container_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace DG = coop::dev::drill_ground;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

// The witness: a bucket's own tick calls the container's body, which a client's copy must not run.
UE_FACT_FN(kRowRanTick, "dev.open_container_drill", L"prop_openContainer_C", L"ReceiveTick", Declared);
constexpr int            kTagRanTick = 0x4F434454;   // 'OCDT'
constexpr const wchar_t* kBucket = L"prop_bucket_C";

constexpr const char*    kVerdict = "open_container";
constexpr const char*    kHead    = "[OC-DRILL] ";
constexpr const wchar_t* kPatty   = L"prop_cookingFood_rawPatty_C";
constexpr const wchar_t* kClasses[] = {
    L"prop_openContainer_C",
    L"prop_openContainer_bowl_L_C",       L"prop_openContainer_bowl_M_C",       L"prop_openContainer_bowl_S_C",
    L"prop_openContainer_easterbasket_C", L"prop_openContainer_ffWdL_C",        L"prop_openContainer_ffWdLS_C",
    L"prop_openContainer_fridgeshelf1_C", L"prop_openContainer_fridgeshelf2_C", L"prop_openContainer_fridgeshelf3_C",
    L"prop_openContainer_plate_L_C",      L"prop_openContainer_plate_S_C",      L"prop_openContainer_scrapbox_C",
    L"prop_openContainer_wastebasket_C",  L"prop_bucket_C",
};
constexpr int      kN         = static_cast<int>(sizeof(kClasses) / sizeof(kClasses[0]));
constexpr uint64_t kBoundMs   = 120000;  // any step to its event; past it the run says INVALID
constexpr uint64_t kGlueMs    = 40000;  // the patties' glue: what is not glued by then is not glued
constexpr uint64_t kNudgeMs   = 15000;  // a patty not glued by then is laid again, lower, at rest
constexpr uint32_t kLandTicks = 180;    // laid containers to the patties: their tick on (0.5 s after begin play)
constexpr int      kRestTicks = 90;     // a moved container at rest this long has run its own tick there since
constexpr float    kGridCm    = 160.f;  // the containers' spacing
constexpr float    kAheadCm   = 350.f;  // the grid's first row before the puppet
constexpr float    kMoveCm    = 100.f;  // the host's move of each container
constexpr float    kOverCm    = 45.f;   // a patty this near its container's centre (in plan) lies in it
constexpr float    kPlaceCm   = 10.f;   // a client's patty this near the host's place, in the container's frame, is on it
// One patty is laid this far off its container and teleported in with the nudge, a move nothing streams: its copy on the
// client stays behind, so the client has it in place only by the host's word.
constexpr int      kFar       = 12;     // the scrapbox, the widest of them
constexpr float    kFarCm     = 300.f;
constexpr int      kPlacesPerLine = 6;  // a chat line holds this many places

enum class Arm : uint8_t { Off, Run, Join };
Arm Mode() {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::open_container_drill);
    static const Arm arm = v == "run" ? Arm::Run : v == "join" ? Arm::Join : Arm::Off;
    return arm;
}

enum class Step : uint8_t { Arm, Land, Glue, Settle, Read, Await, Done };
DG::Settle g_settle[kN];  // HOST: each moved container's rest
Step     g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
void*    g_box[kN] = {};
void*    g_patty[kN] = {};
uint32_t g_eid[kN] = {};  // CLIENT: the host's containers, by element id
bool     g_nudged = false;
FVector  g_off{};                           // HOST: from the far patty's container to where it is laid
bool     g_watched = false;                 // CLIENT: the witness's watch is in
std::atomic<bool>     g_count{false};       // CLIENT: from the drill's start, a bucket's run bodies are counted
std::atomic<uint32_t> g_bucketRan{0};

// The script gate skips every post of a cancelled body, so a call here is a body that ran.
void OnTickRan(const sg::Call& c) {
    if (!g_count.load(std::memory_order_relaxed) || !c.object) return;
    void* const cls = R::ClassOf(c.object);
    if (cls && R::NameEquals(R::NameOf(cls), kBucket)) g_bucketRan.fetch_add(1, std::memory_order_relaxed);
}

// The red that leaves the contents to the garbage container alone runs a bucket's tick by design, so the witness does not
// judge under it: that red fails at the contents.
bool WitnessJudges() {
    static const bool v = coop::config::ResolveEnum(::coop::config_registry::rows::open_container_off) != "1";
    return v;
}

void Next(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
}
uint64_t Since() { return ::GetTickCount64() - g_stepMs; }

int Count(uint32_t m) {
    int n = 0;
    for (; m; m &= m - 1) ++n;
    return n;
}
bool At(void* o, FVector& out) { return o && R::IsLive(o) && E::TryGetActorLocation(o, out); }
bool GluedTo(void* item, void* box) {
    void* parent = nullptr;
    return item && box && R::IsLive(item) && E::GetAttachParentActor(item, parent) && parent == box;
}
std::string Short(int i) {
    std::wstring w = kClasses[i];
    w = w.substr(5, w.size() - 7);  // past "prop_", before "_C"
    if (w == L"openContainer") return "base";
    if (w.rfind(L"openContainer_", 0) == 0) w.erase(0, 14);
    return std::string(w.begin(), w.end());
}

// The kinds a run has to have judged: one of each, glued on the host. The names of those `glued` lacks.
std::string Lacking(uint32_t glued) {
    static constexpr struct { const char* kind; const wchar_t* part; } kNeed[] = {
        {"a bowl", L"_bowl_"}, {"a plate", L"_plate_"}, {"a basket", L"basket"}, {"a bucket", L"prop_bucket_"}};
    std::string out;
    for (const auto& n : kNeed) {
        bool has = false;
        for (int i = 0; i < kN; ++i)
            has = has || ((glued >> i & 1u) && std::wstring(kClasses[i]).find(n.part) != std::wstring::npos);
        if (!has) out += (out.empty() ? "" : ", ") + std::string(n.kind);
    }
    return out;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost %s: %s", kHead, o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID", why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}
void ClientSays(const std::string& what) {
    UE_LOGI("%sclient: %s", kHead, what.c_str());
    DC::Say(std::string(kHead) + "c1 " + what);
}

// Is `item` over `box`: within kOverCm of its centre in plan? Asked alike on both machines, since a wide box may hold its
// patty further out on the host too.
bool Over(void* item, void* box) {
    FVector b{}, q{};
    return At(box, b) && At(item, q) &&
           std::sqrt((q.X - b.X) * (q.X - b.X) + (q.Y - b.Y) * (q.Y - b.Y)) <= kOverCm;
}

// A glued patty's place in its container's frame: its root's relative location.
bool PlaceOf(void* patty, FVector& out) {
    ue_wrap::FRotator rot{};
    return ue_wrap::nail::ReadRelativeTransform(patty, out, rot);
}

// HOST: the places of the patties glued now, a few to a line.
void SayPlaces() {
    std::string line;
    int said = 0;
    for (int i = 0; i < kN; ++i) {
        FVector p{};
        if (!GluedTo(g_patty[i], g_box[i]) || !PlaceOf(g_patty[i], p)) continue;
        char one[48];
        std::snprintf(one, sizeof(one), "%d:%.0f,%.0f,%.0f;", i, p.X, p.Y, p.Z);
        line += one;
        if (++said % kPlacesPerLine == 0) {
            DC::Say(std::string(kHead) + "host places " + line);
            line.clear();
        }
    }
    if (!line.empty()) DC::Say(std::string(kHead) + "host places " + line);
}

// CLIENT: the mask of the containers whose patty, glued here, stands on none of the host's places said for it; `compared`
// gets the ones a place was said for at all.
uint32_t Astray(uint32_t glued, void* const (&boxes)[kN], const std::vector<void*>& patties, uint32_t& compared) {
    std::vector<std::string> lines;
    DC::SeenRestsOf(std::string(kHead) + "host places ", &lines);
    uint32_t off = 0;
    for (const std::string& l : lines) {
        for (const char* c = l.c_str(); *c;) {
            int i = -1, used = 0;
            FVector at{};
            if (std::sscanf(c, "%d:%f,%f,%f;%n", &i, &at.X, &at.Y, &at.Z, &used) != 4 || used == 0) break;
            c += used;
            if (i < 0 || i >= kN || !(glued >> i & 1u)) continue;
            compared |= 1u << i;
            bool on = false;
            for (void* p : patties) {
                FVector q{};
                if (!GluedTo(p, boxes[i]) || !PlaceOf(p, q)) continue;
                const float dx = q.X - at.X, dy = q.Y - at.Y, dz = q.Z - at.Z;
                on = on || std::sqrt(dx * dx + dy * dy + dz * dz) <= kPlaceCm;
            }
            if (!on) off |= 1u << i;
        }
    }
    return off;
}

// The glued set as a mask; the client says its own as "glued=<mask>".
uint32_t g_hostGlued = 0;

void HostTick(coop::net::Session* s) {
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled()) return;
        const bool join = Mode() == Arm::Join;
        if (!join && (!s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready"))) return;
        if (g_stepMs == 0) g_stepMs = ::GetTickCount64();  // the bound runs from the client's ready
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        FVector at{};
        void* const body = join ? coop::players::Registry::Get().Local()
                                : rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
        if (!At(body, at)) {
            if (Since() > kBoundMs) HostEnds(RV::Outcome::Invalid, "the player to lay the containers before has no place");
            return;
        }
        const FVector f = E::GetActorForwardVector(body);
        const float fl = std::sqrt(f.X * f.X + f.Y * f.Y) > 0.1f ? std::sqrt(f.X * f.X + f.Y * f.Y) : 1.f;
        const float fx = f.X / fl, fy = f.Y / fl;
        int laid = 0;
        for (int i = 0; i < kN; ++i) {
            const float ahead = kAheadCm + kGridCm * static_cast<float>(i / 5), side = kGridCm * static_cast<float>(i % 5 - 2);
            const FVector p{at.X + fx * ahead - fy * side, at.Y + fy * ahead + fx * side, at.Z + 20.f};
            g_box[i] = ue_wrap::item_spawn::Spawn(kClasses[i], p);
            laid += g_box[i] ? 1 : 0;
            // Held where it is laid: a container that rolls away costs the run the time it coasts.
            if (g_box[i] && !ue_wrap::prop::CallSetPropProps(g_box[i], false, true, false, false))
                UE_LOGW("%shost: container %s could not be held", kHead, Short(i).c_str());
        }
        g_off = FVector{fx * kFarCm, fy * kFarCm, 0.f};
        UE_LOGI("%shost: laid %d of %d containers before %s", kHead, laid, kN, join ? "the host" : "slot 1");
        if (laid == 0) { HostEnds(RV::Outcome::Invalid, "no container spawned"); return; }
        Next(Step::Land);
        return;
    }
    case Step::Land: {
        if (++g_ticks < kLandTicks) return;
        int dropped = 0;
        for (int i = 0; i < kN; ++i) {
            FVector o{}, ext{};
            if (!g_box[i] || !R::IsLive(g_box[i]) || !E::GetActorBounds(g_box[i], true, o, ext)) continue;
            const FVector off = i == kFar ? g_off : FVector{};
            g_patty[i] = ue_wrap::item_spawn::Spawn(kPatty, FVector{o.X + off.X, o.Y + off.Y, o.Z + ext.Z + 8.f});
            dropped += g_patty[i] ? 1 : 0;
        }
        UE_LOGI("%shost: a patty dropped over %d containers", kHead, dropped);
        Next(Step::Glue);
        return;
    }
    case Step::Glue: {
        uint32_t glued = 0, live = 0;
        for (int i = 0; i < kN; ++i) {
            if (g_box[i] && R::IsLive(g_box[i])) live |= 1u << i;
            if (GluedTo(g_patty[i], g_box[i])) glued |= 1u << i;
        }
        if (!g_nudged && glued != live && Since() > kNudgeMs) {
            g_nudged = true;
            for (int i = 0; i < kN; ++i) {
                FVector o{}, ext{};
                if (glued >> i & 1u || !g_patty[i] || !R::IsLive(g_patty[i]) || !E::GetActorBounds(g_box[i], true, o, ext)) continue;
                E::SetActorLocation(g_patty[i], FVector{o.X, o.Y, o.Z + ext.Z * 0.4f + 4.f});
            }
            UE_LOGI("%shost: the patties not glued by %llu s laid again inside their containers", kHead,
                    static_cast<unsigned long long>(kNudgeMs / 1000));
        }
        if (glued != live && Since() < kGlueMs) return;
        if (Mode() == Arm::Join && !DC::SeenHas(std::string(kHead) + "c1 ready")) {
            if (Since() > kBoundMs) HostEnds(RV::Outcome::Invalid, "slot 1 never came in");
            return;
        }
        g_hostGlued = glued;
        std::string none;
        for (int i = 0; i < kN; ++i)
            if (!(glued >> i & 1u)) none += (none.empty() ? "" : ",") + Short(i);
        UE_LOGI("%shost: glued mask=%x; not glued here: %s", kHead, glued, none.empty() ? "none" : none.c_str());
        const std::string lacking = Lacking(glued);
        if (!lacking.empty()) { HostEnds(RV::Outcome::Invalid, "not glued on the host: " + lacking); return; }
        if (!(glued >> kFar & 1u)) {
            HostEnds(RV::Outcome::Invalid, "the patty brought from 3 m off is not glued on the host");
            return;
        }
        for (int i = 0; i < kN; ++i) {
            FVector p{};
            if (glued >> i & 1u && At(g_box[i], p)) E::SetActorLocation(g_box[i], FVector{p.X, p.Y + kMoveCm, p.Z + 2.f});
        }
        Next(Step::Settle);
        return;
    }
    case Step::Settle: {
        // What the move did here comes before the line: each moved container at rest, and every state of it sent.
        bool rest = true;
        for (int i = 0; i < kN; ++i) {
            FVector p{};
            if (g_hostGlued >> i & 1u && At(g_box[i], p))
                rest = DG::Stable(g_settle[i], p, DG::Quiet(g_box[i]), kRestTicks) && rest;
        }
        for (void* box : g_box)
            if (box && R::IsLive(box)) rest = !coop::garbage_bin_sync::Waits(box) && rest;
        if (!rest) {
            if (Since() > kBoundMs)
                HostEnds(RV::Outcome::Invalid, "the moved containers never rested, or the lane still had one to send");
            return;
        }
        std::string line = std::string(kHead) + "host moved eids=";
        for (int i = 0; i < kN; ++i) {
            // 0 is a container never laid. A laid one with no live element id cannot be named to the client.
            uint32_t eid = 0;
            if (g_box[i]) {
                const coop::element::ElementId id = R::IsLive(g_box[i])
                                                        ? coop::element::Registry::Get().EidForActor(g_box[i])
                                                        : coop::element::kInvalidId;
                if (id == coop::element::kInvalidId) {
                    HostEnds(RV::Outcome::Invalid, "no live element id on the host for container " + Short(i));
                    return;
                }
                eid = static_cast<uint32_t>(id);
            }
            line += (i ? "," : "") + std::to_string(eid);
        }
        SayPlaces();   // ahead of the eids, so the client has them when it reads
        DC::Say(line);
        Next(Step::Await);
        return;
    }
    case Step::Await: {
        std::string rest;
        if (DC::SeenRestOf(std::string(kHead) + "c1 exit ", &rest)) {
            unsigned cg = 0, cn = 0, ca = 0, cp = 0;
            const bool read =
                std::sscanf(rest.c_str(), "glued=%x over=%x astray=%x compared=%x", &cg, &cn, &ca, &cp) == 4;
            // Judged against the host's glue as it stands now: a container the move woke let go on the host too.
            uint32_t now = 0, over = 0;
            for (int i = 0; i < kN; ++i)
                if (GluedTo(g_patty[i], g_box[i])) {
                    now |= 1u << i;
                    if (Over(g_patty[i], g_box[i])) over |= 1u << i;
                }
            const uint32_t lost = (now & ~cg) | (over & ~cn), extra = cg & ~now, astray = now & ca;
            std::string why = "host glued " + std::to_string(Count(g_hostGlued)) + " of " + std::to_string(kN) + ", " +
                              std::to_string(Count(now)) + " after the move (" + std::to_string(Count(over)) +
                              " over their middle); the client's copies: " + std::to_string(Count(now & cg)) +
                              " glued, " + std::to_string(Count(over & cn)) + " over their middle";
            std::string miss, more, off;
            for (int i = 0; i < kN; ++i) {
                if (lost >> i & 1u) miss += (miss.empty() ? "" : ",") + Short(i);
                if (extra >> i & 1u) more += (more.empty() ? "" : ",") + Short(i);
                if (astray >> i & 1u) off += (off.empty() ? "" : ",") + Short(i);
            }
            if (!off.empty()) why += "; off the host's place on the client: " + off;
            if (!miss.empty()) why += "; lost on the client: " + miss;
            if (!more.empty()) why += "; glued on the client alone: " + more;
            const std::string lacking = Lacking(now);
            if (!lacking.empty()) why += "; not glued on the host after the move: " + lacking;
            const bool far3m = (now >> kFar & 1u) != 0;   // without the far patty no place was proven
            if (!far3m) why += "; the patty brought from 3 m off let go on the host";
            const uint32_t unsaid = now & cg & ~cp;
            if (unsaid) why += "; the client compared no place for " + std::to_string(Count(unsaid)) + " of them";
            const bool proven = far3m && !unsaid;
            const RV::Outcome o = !read || lost || extra || astray ? RV::Outcome::Fail
                                  : lacking.empty() && proven ? RV::Outcome::Pass : RV::Outcome::Invalid;
            HostEnds(o, why + " (" + rest + ")");
        } else if (DC::SeenRestOf(std::string(kHead) + "c1 done ", &rest)) {
            HostEnds(RV::Outcome::Invalid, "client: " + rest);
        } else if (Since() > kBoundMs) {
            HostEnds(RV::Outcome::Invalid, "the client never read its containers");
        }
        return;
    }
    default:
        return;
    }
}

void ClientTick() {
    void* const me = coop::players::Registry::Get().Local();
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady() || !me || coop::world_load_episode::InReconcileWindow()) return;
        if (!g_watched) {
            g_watched = sg::WatchName(kRowRanTick, kTagRanTick, nullptr, &OnTickRan) &&
                        sg::NameWatchLive(kRowRanTick, kTagRanTick);
            if (!g_watched) {
                ClientSays("done invalid the script gate took no watch on the container's tick");
                Next(Step::Done);
                return;
            }
        }
        g_bucketRan.store(0, std::memory_order_relaxed);
        g_count.store(WitnessJudges(), std::memory_order_relaxed);
        ClientSays("ready");
        Next(Step::Read);
        return;
    case Step::Read: {
        // The host's line is behind every state it sent; a state of one of its containers still waiting here for a prop is
        // not applied yet.
        std::string eids;
        void* boxes[kN] = {};
        bool ready = DC::SeenRestOf(std::string(kHead) + "host moved eids=", &eids);
        const char* c = eids.c_str();
        for (int i = 0; i < kN && *c; ++i) {
            g_eid[i] = static_cast<uint32_t>(std::strtoul(c, const_cast<char**>(&c), 10));
            if (*c == ',') ++c;
        }
        for (int i = 0; ready && i < kN; ++i) {
            if (!g_eid[i]) continue;
            boxes[i] = coop::element::LiveActorOfType(static_cast<coop::element::ElementId>(g_eid[i]),
                                                      coop::element::ElementType::Prop);
            ready = boxes[i] && !coop::garbage_bin_sync::Waits(boxes[i]);
        }
        if (!ready) {
            if (Since() > kBoundMs * 2) {
                ClientSays("done invalid the host never moved its containers, or one of them or its state still waits here");
                Next(Step::Done);
            }
            return;
        }
        uint32_t glued = 0, over = 0;
        const std::vector<void*> patties = R::FindObjectsByClass(kPatty);
        for (int i = 0; i < kN; ++i)
            for (void* p : patties) {
                if (!GluedTo(p, boxes[i])) continue;
                glued |= 1u << i;
                if (Over(p, boxes[i])) over |= 1u << i;
            }
        char line[64];
        uint32_t compared = 0;
        const uint32_t astray = Astray(glued, boxes, patties, compared);
        std::snprintf(line, sizeof(line), "exit glued=%x over=%x astray=%x compared=%x", glued, over, astray, compared);
        ClientSays(line);
        Next(Step::Done);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == Arm::Off || !s || !s->running()) return;
    // The witness holds to the run's end: a bucket's body that ran here since the drill's start is a failure at once.
    if (g_count.load(std::memory_order_relaxed) && s->connected() && g_bucketRan.load(std::memory_order_relaxed)) {
        g_count.store(false, std::memory_order_relaxed);
        UE_LOGI("%sclient FAIL: a bucket's tick ran on this client's copy", kHead);
        RV::Say(kVerdict, RV::Outcome::Fail, "a bucket's tick ran the container's body on the client's copy");
        Next(Step::Done);
        return;
    }
    if (g_step == Step::Done) return;
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else if (s->connected() && coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

void OnDisconnect() {
    g_count.store(false, std::memory_order_relaxed);
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
    g_hostGlued = 0;
    g_nudged = false;
    for (int i = 0; i < kN; ++i) {
        g_box[i] = g_patty[i] = nullptr;
        g_eid[i] = 0;
        g_settle[i] = DG::Settle{};
    }
}

}  // namespace coop::dev::open_container_drill

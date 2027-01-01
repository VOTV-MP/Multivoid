// coop/dev/roll_drill_host.cpp -- the roll drill on the host: what every leg stages and judges; see coop/dev/roll_drill.h.
// The drill's thread. Every wait is on an event and a bound only says INVALID.

#include "roll_drill_detail.h"

#include "picture_drill_detail.h"         // the host's picture files and the pick

#include "coop/building/building_state.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <sstream>

namespace coop::dev::roll_drill::detail {
namespace {

namespace E   = ue_wrap::engine;
namespace RA  = coop::roll_act;
namespace BS  = coop::building_state;
namespace PIC = coop::dev::picture_drill::detail;
namespace FX  = coop::dev::picture_drill::detail::fixture;
namespace MGP = ue_wrap::main_gamemode_pictures;
using ue_wrap::FVector;


HostState g_host;

}  // namespace

HostState& H() { return g_host; }

bool Wanted(const char* leg) {
    const std::vector<std::string> legs =
        TU::Split(coop::config::ResolveString(::coop::config_registry::rows::roll_drill_legs));
    return legs.empty() || std::find(legs.begin(), legs.end(), leg) != legs.end();
}

bool Cmd(const std::string& command, std::string& reply) {
    const TU::Answer answer = TU::Ask(command, kCmdS, reply);
    if (answer == TU::Answer::Gone) TU::Invalid("'%hs' was answered GONE", command.c_str());
    return answer == TU::Answer::Ok;
}

bool Cmd(const std::string& command) {
    std::string reply;
    return Cmd(command, reply);
}

bool ClearStage() {
    bool cleared = false;
    TU::OnGT([&] { cleared = LetPiecesThrough(); });
    if (!cleared) TU::Invalid("the host's pieces could not be walked");
    return cleared && Cmd("clear");
}

bool StageItem(const std::function<void*(const FVector& at)>& spawn, float angle, float dist, Staged& out) {
    out = Staged{};
    if (!ClearStage()) return false;
    bool spawned = false;
    TU::OnGT([&] {
        FVector floor{};
        if (!FloorAt(g_host.feet, g_host.yaw + angle, dist, floor)) return;
        out.actor.Set(spawn({floor.X, floor.Y, floor.Z + 15.f}));
        spawned = out.actor.Get() != nullptr;
    });
    if (!spawned) {
        TU::Invalid("the host's roll could not be spawned %.0f cm from the stand", dist);
        return false;
    }
    if (!TU::Poll("the host's roll with an element id and a key", kStepS, [&] {
            void* const roll = out.actor.Get();
            out.eid = EidOf(roll);
            out.key = KeyOf(roll);
            return out.eid != 0 && !out.key.empty() && out.key != L"None";
        })) {
        TU::Invalid("the host's roll got no element id or no key");
        return false;
    }
    return true;
}

bool SpawnHostRoll(bool rug, bool custom, float angle, float dist, Staged& out) {
    return StageItem([&](const FVector& at) { return SpawnRollAt(rug, custom, at); }, angle, dist, out);
}

bool HandOver(Staged& out) {
    const std::string eid = std::to_string(out.eid);
    if (!Cmd("see " + eid)) return false;
    bool gone = false;
    TU::OnGT([&] { gone = out.actor.Get() && E::DestroyActor(out.actor.Get()); });
    if (!gone) {
        TU::Invalid("the host's copy of the offered roll was not destroyed");
        return false;
    }
    out.actor.Reset();
    g_host.birth.Reset();
    return Cmd("hand " + eid);
}

bool IntoGuestHand(bool rug, bool custom, Staged& out) {
    return SpawnHostRoll(rug, custom, 60.f, 150.f, out) && HandOver(out);
}

RA::dev::Counts Snapshot() {
    RA::dev::Counts counts;
    TU::OnGT([&] { counts = RA::dev::Read(); });
    return counts;
}

bool Decided(const RA::dev::Counts& base, Decision& out) {
    out = Decision{};
    if (TU::Poll("the host's word on the ask", kStepS, [&] {
            const RA::dev::Counts now = RA::dev::Read();
            out.laid = now.lays > base.lays;
            out.took = now.takes > base.takes;
            for (int i = 0; i < coop::net::kPropActReasons; ++i)
                if (now.refused[i] > base.refused[i]) out.reason = i;
            out.tool = now.toolRefused > base.toolRefused;
            if (now.named > base.named) out.why = now.why;
            return out.laid || out.took || out.reason >= 0 || out.tool;
        }))
        return true;
    TU::Invalid("the host decided nothing");
    return false;
}

bool Look(World& out) {
    bool walked = false;
    TU::OnGT([&] { walked = CountsText(out.host); });
    if (!walked) {
        TU::Invalid("the host's world could not be walked");
        return false;
    }
    return Cmd("counts", out.guest);
}

int CountIn(const std::string& counts, int which) {
    std::istringstream in(counts);
    int n = -1;
    for (int i = 0; i <= which; ++i)
        if (!(in >> n)) return -1;
    return n;
}

bool Aim(const std::string& mode, Pose* preview) {
    std::string reply;
    if (!Cmd(mode, reply)) return false;
    if (!preview) return true;
    std::istringstream in(reply);
    float yaw = 0.f;
    if (!(in >> yaw) || !ReadPose(in, *preview)) {
        TU::Invalid("the guest's aim gave no preview: '%hs'", reply.c_str());
        return false;
    }
    return true;
}

bool Press(PressInfo& out) {
    std::string reply;
    if (!Cmd("press", reply)) return false;
    std::istringstream in(reply);
    if (!ReadPose(in, out.preview) || !(in >> out.drops >> out.asks >> out.swallowed)) {
        TU::Invalid("the guest's press did not read: '%hs'", reply.c_str());
        return false;
    }
    return true;
}

bool Held(const PressInfo& press, uint32_t& eid) {
    std::string reply;
    if (!Cmd(TU::Text("held %u %u", press.drops, press.asks), reply)) return false;
    eid = static_cast<uint32_t>(std::strtoul(reply.c_str(), nullptr, 10));
    if (eid && TU::Poll("the host's prop of the dropped roll", kStepS, [&] { return PropActor(eid) != nullptr; })) return true;
    TU::Invalid("the host holds no prop of the dropped roll, eid %u", eid);
    return false;
}

bool Hold(bool on) { return Cmd(on ? "arm" : "release"); }

bool PieceList(bool rug, std::vector<void*>& out) {
    bool walked = false;
    TU::OnGT([&] { walked = Pieces(rug, out); });
    if (!walked) TU::Invalid("the host's pieces could not be walked");
    return walked;
}

bool NewPiece(bool rug, const std::vector<void*>& before, Laid& out) {
    std::vector<void*> added;
    void* piece = nullptr;
    if (!TU::Poll("the laid piece with its element id", kStepS, [&] {
            std::vector<void*> now;
            if (!Pieces(rug, now)) return false;
            added.clear();
            for (void* a : now)
                if (std::find(before.begin(), before.end(), a) == before.end()) added.push_back(a);
            piece = added.empty() ? nullptr : added[0];
            out.eid = EidOf(piece);
            if (out.eid == 0) return false;
            out.rug = rug;
            out.facts = FactsOf(piece);
            out.actor.Set(piece);
            return true;
        })) {
        TU::Invalid("the laid piece got no element id");
        return false;
    }
    if (added.size() != 1) {
        TU::Fail("the lay made %zu pieces", added.size());
        return false;
    }
    return true;
}

bool JudgeLay(const Laid& piece, const Pose* preview, const std::wstring& rollKey, const std::string& guestCounts,
              bool handEmpty) {
    Pose at;
    std::wstring file;
    if (!ReadFacts(piece.facts, at, file)) {
        TU::Invalid("the laid piece's facts did not read: '%hs'", piece.facts.c_str());
        return false;
    }
    if (preview && (Dist(at.at, preview->at) > 1.f || AngleDiff(at.rot, preview->rot) > 1.f)) {
        TU::Fail("laid %.1f uu and %.1f deg from the preview", Dist(at.at, preview->at), AngleDiff(at.rot, preview->rot));
        return false;
    }
    bool dropLives = false, dropSeen = false;
    TU::OnGT([&] {
        dropSeen = g_host.birth.Raw() != nullptr;
        dropLives = g_host.birth.Get() != nullptr;
    });
    if (preview && !dropSeen) {
        TU::Invalid("the host's drop of the laid roll was never seen");
        return false;
    }
    if (dropLives) {
        TU::Fail("the host still has the dropped roll");
        return false;
    }
    if (!Cmd("same " + std::to_string(piece.eid) + " " + piece.facts)) return false;
    if (!Cmd("gone " + Hex(rollKey) + (handEmpty ? " 1" : " 0"))) return false;
    std::string now;
    if (!Cmd("counts", now)) return false;
    int before[2] = {}, after[2] = {};
    std::istringstream a(guestCounts), b(now);
    a >> before[0] >> before[1];
    b >> after[0] >> after[1];
    const int which = piece.rug ? 0 : 1;
    if (after[which] != before[which] + 1) {
        TU::Fail("the guest holds %d pieces of that kind, from %d", after[which], before[which]);
        return false;
    }
    g_host.laid.push_back(piece);
    return true;
}

bool EnsurePictures() {
    if (g_host.pictures) return true;
    FX::ArmWatch();
    if (!TU::Poll("the watch on the game's importAssets", kStepS, [] { return FX::WatchReady(); })) {
        TU::Invalid("the watch on importAssets never came live");
        return false;
    }
    std::string why;
    uint32_t posts = 0;
    bool started = false;
    TU::OnGT([&] {
        std::string dir;
        if (coop::dev::rig_asset_folder::CustomContentRule() != 1 || !coop::dev::rig_asset_folder::Check(&dir, &why)) {
            why = "no custom content rule or no rig_asset_folder: " + why;
            return;
        }
        if (!FX::Write(coop::text::FromUtf8Lossy(dir.data(), dir.size()), {MGP::List::Rugs, MGP::List::Posters})) {
            why = "the picture files could not be written";
            return;
        }
        g_host.pictures = true;
        posts = FX::Posts();
        started = FX::Import();
        if (!started) why = "the game's importAssets did not run";
    });
    if (!started) {
        TU::Invalid("%hs", why.c_str());
        return false;
    }
    if (!TU::Poll("the game's import", kStepS, [&] { return FX::Posts() != posts; })) {
        TU::Invalid("the game's import never ended");
        return false;
    }
    g_host.picture = FX::Name(0);
    // A roll of each kind painted on the host announces the picture's row to the guest.
    for (const bool rug : {true, false}) {
        Staged roll;
        if (!SpawnHostRoll(rug, true, 60.f, 220.f, roll)) return false;
        bool picked = false;
        TU::OnGT([&] { picked = FX::Listed(rug ? MGP::List::Rugs : MGP::List::Posters, 0) && PIC::CallPick(roll.actor.Get(), g_host.picture); });
        if (!picked) {
            TU::Invalid("the host's picture was not listed or not picked on its roll");
            return false;
        }
    }
    return true;
}

// The guest's drop the host took: the roll a lay from the hand is about.
void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource source, const std::wstring&, const std::wstring& cls,
             void* actor) {
    if (slot != 1 || source != coop::prop_drop_intent::BirthSource::DropIntent) return;
    if (BS::SameClassName(cls, L"prop_rug_C") || BS::SameClassName(cls, L"prop_rug_c_C") ||
        BS::SameClassName(cls, L"prop_poster_C") || BS::SameClassName(cls, L"prop_poster_c_C") || IsCandleItem(cls) ||
        IsFaucetItem(cls))
        g_host.birth.Set(actor);
}

}  // namespace coop::dev::roll_drill::detail

// coop/dev/picture_drill.cpp -- see coop/dev/picture_drill.h. The arm, the log, the verdict, the words, the piece reads and the
// tick; the halves are picture_drill_host.cpp and picture_drill_client.cpp.
//
// Every verdict is decided by an event: a word the other peer sent behind the lane's own message (one ordered stream), or the
// lane's own count at the moment an ask is served. A bound only says INVALID, and a verdict is said where it is decided with
// nothing after it.

#include "coop/dev/picture_drill.h"

#include "picture_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/custom_picture/custom_picture_dev.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::picture_drill::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;

namespace {

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false, g_isHost = false;
uint32_t g_markBase = 0;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

// The verdict's tag: the drill's name and the arm's, `picture-cross`.
std::string TagOf() {
    switch (CurrentArm()) {
    case Arm::Frame: return "picture-frame";
    case Arm::Poster: return "picture-poster";
    case Arm::Rug: return "picture-rug";
    case Arm::Flag: return "picture-flag";
    case Arm::Ownpick: return "picture-ownpick";
    case Arm::Cross: return "picture-cross";
    case Arm::Join: return "picture-join";
    case Arm::Deny: return "picture-deny";
    case Arm::Policyoff: return "picture-policyoff";
    case Arm::Forged: return "picture-forged";
    case Arm::Record: return "picture-record";
    case Arm::Hostrefresh: return "picture-hostrefresh";
    case Arm::Clientrefresh: return "picture-clientrefresh";
    case Arm::Hostile: return "picture-hostile";
    case Arm::RecordClient: return "picture-record_client";
    case Arm::Birth: return "picture-birth";
    case Arm::Rejoin: return "picture-rejoin";
    case Arm::Cached: return "picture-cached";
    case Arm::Damaged: return "picture-damaged";
    case Arm::Several: return "picture-several";
    case Arm::Later: return "picture-later";
    case Arm::Click: return "picture-click";
    case Arm::Remember: return "picture-remember";
    case Arm::Nothing: return "picture-nothing";
    case Arm::Kept: return "picture-kept";
    case Arm::No: return "picture-no";
    case Arm::Off: break;
    }
    return "picture";
}

void End(RV::Outcome outcome, const std::string& text) {
    RV::Say(TagOf().c_str(), outcome, "%s", text.c_str());
    if (g_session) DM::Send(*g_session, DM::Tag::kPicture, kEnded);
    g_ended = true;
    coop::custom_picture::dev::Arm(false);
    if (g_isHost) HostEnd();   // the host's pieces, then its picture files, on every verdict path
    else if (IsTwoLifeArm()) TwoLifeEnd();
    else if (IsConsentArm()) ConsentEnd();
}

// A frame's size is its class: h is dim 0, s 1, v 2, t 3 (each subclass carries its `dim` as the class default).
const PieceKind kFrame{L"prop_picture_h_C", L"mvdrill_host_frame"};
const PieceKind kFrameS{L"prop_picture_s_C", L"mvdrill_host_frame"};
const PieceKind kFrameV{L"prop_picture_v_C", L"mvdrill_host_frame"};
const PieceKind kFrameT{L"prop_picture_t_C", L"mvdrill_host_frame"};
const PieceKind kPoster{L"prop_poster_C_C", L"mvdrill_host_poster"};
const PieceKind kRug{L"prop_rug_c_C", L"mvdrill_host_rug"};
const PieceKind kFlag{L"prop_flag_C", L"mvdrill_host_flag"};
const PieceKind kWallPoster{L"poster_c_C", L"mvdrill_host_wallposter"};   // the class prop_poster_c_C's put() places

}  // namespace

const PieceKind& KindOf(Arm arm) {
    switch (arm) {
    case Arm::Poster: return kPoster;
    case Arm::Rug: return kRug;
    case Arm::Flag: return kFlag;
    default: return kFrame;
    }
}

const PieceKind& WallKind() { return kWallPoster; }

const PieceKind& FrameKind(int dim) {
    switch (dim) {
    case 1: return kFrameS;
    case 2: return kFrameV;
    case 3: return kFrameT;
    default: return kFrame;
    }
}

ue_wrap::main_gamemode_pictures::List ListOfArm(Arm arm) {
    using L = ue_wrap::main_gamemode_pictures::List;
    switch (arm) {
    case Arm::Poster: return L::Posters;
    case Arm::Rug: return L::Rugs;
    case Arm::Flag: return L::Flags;
    default: return L::PicsH;
    }
}

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::picture_drill);
        return v == "frame"    ? Arm::Frame
               : v == "poster" ? Arm::Poster
               : v == "rug"    ? Arm::Rug
               : v == "flag"   ? Arm::Flag
               : v == "ownpick" ? Arm::Ownpick
               : v == "cross"  ? Arm::Cross
               : v == "join"   ? Arm::Join
               : v == "deny"   ? Arm::Deny
               : v == "policyoff" ? Arm::Policyoff
               : v == "forged" ? Arm::Forged
               : v == "record" ? Arm::Record
               : v == "hostrefresh" ? Arm::Hostrefresh
               : v == "clientrefresh" ? Arm::Clientrefresh
               : v == "hostile" ? Arm::Hostile
               : v == "record_client" ? Arm::RecordClient
               : v == "birth" ? Arm::Birth
               : v == "rejoin" ? Arm::Rejoin
               : v == "cached" ? Arm::Cached
               : v == "damaged" ? Arm::Damaged
               : v == "several" ? Arm::Several
               : v == "later" ? Arm::Later
               : v == "click" ? Arm::Click
               : v == "remember" ? Arm::Remember
               : v == "nothing" ? Arm::Nothing
               : v == "kept" ? Arm::Kept
               : v == "no" ? Arm::No
                               : Arm::Off;
    }();
    return arm;
}

bool IsPickArm() {
    const Arm a = CurrentArm();
    return a == Arm::Frame || a == Arm::Poster || a == Arm::Rug || a == Arm::Flag;
}

bool UsesTwoPictures() { return IsPickArm() || CurrentArm() == Arm::Forged; }

bool IsRefreshArm() { return CurrentArm() == Arm::Hostrefresh || CurrentArm() == Arm::Clientrefresh; }

bool IsConsentArm() {
    const Arm a = CurrentArm();
    return a == Arm::Several || a == Arm::Later || a == Arm::Click || a == Arm::Remember || a == Arm::Nothing || a == Arm::Kept ||
           a == Arm::No;
}

bool IsTwoLifeArm() {
    const Arm a = CurrentArm();
    return a == Arm::Rejoin || a == Arm::Cached || a == Arm::Damaged;
}

int Life() {
    static const int life = static_cast<int>(coop::config::ResolveInt(::coop::config_registry::rows::picture_drill_life));
    return life;
}

bool On() { return CurrentArm() != Arm::Off; }
bool IsHostRole() { return g_isHost; }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[PICTURE-DRILL] [%c] %s", Who(), text.c_str());
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Invalid, text);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Fail, text);
}

void Pass(const char* why) { End(RV::Outcome::Pass, why); }

bool Ended() { return g_ended; }

bool RuleOn() {
    // The rule is read once this peer's world has settled; a read before that is not taken.
    const bool settled = g_isHost ? coop::players::Registry::Get().Local() && coop::host_world_settle::Settled()
                                  : coop::net_pump::HasAnnouncedWorldReady() &&
                                        coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
    if (!settled) return false;
    const int rule = coop::dev::rig_asset_folder::CustomContentRule();
    if (rule == 1) return true;
    if (rule < 0) Invalid("the world's custom content rule could not be read");
    else Invalid("the world's custom content rule is off (start the host with new_game_rules=customContent=1)");
    return false;
}

void MarkBase() { g_markBase = DM::Count(DM::Tag::kPicture); }
uint32_t MarkersSince() { return DM::Count(DM::Tag::kPicture) - g_markBase; }
uint32_t MarkerToken(uint32_t k) { return k < MarkersSince() ? DM::TokenAt(DM::Tag::kPicture, g_markBase + k) : 0u; }
bool PeerSaid(uint32_t word) {
    for (uint32_t k = 0; k < MarkersSince(); ++k)
        if (MarkerToken(k) == word) return true;
    return false;
}

uint32_t DataCount() {
    uint32_t n = 0;
    for (uint32_t k = 0; k < MarkersSince(); ++k)
        if (MarkerToken(k) & kData) ++n;
    return n;
}

uint32_t DataWordAt(uint32_t n) {
    for (uint32_t k = 0; k < MarkersSince(); ++k) {
        const uint32_t t = MarkerToken(k);
        if ((t & kData) && n-- == 0) return t;
    }
    return 0;
}

uint32_t IdWordAt(uint32_t n) {
    for (uint32_t k = 0; k < MarkersSince(); ++k) {
        const uint32_t t = MarkerToken(k);
        if ((t & 0xC0000000u) == kIdWord && n-- == 0) return t;
    }
    return 0;
}

// The first 30 bits of an id: enough to tell the id the host announced from another, in a word the lane carries.
uint32_t IdBitsOf(const std::array<uint8_t, 32>& id) {
    return ((static_cast<uint32_t>(id[0]) << 22) | (static_cast<uint32_t>(id[1]) << 14) | (static_cast<uint32_t>(id[2]) << 6) |
            (static_cast<uint32_t>(id[3]) >> 2)) &
           0x3FFFFFFFu;
}

bool IdMatches(uint32_t word, const std::array<uint8_t, 32>& id) {
    return (word & 0xC0000000u) == kIdWord && (word & 0x3FFFFFFFu) == IdBitsOf(id);
}

uint64_t Now() { return ::GetTickCount64(); }

uint32_t NameHash(const std::wstring& name) {
    if (name.empty()) return 0;
    uint32_t h = 2166136261u;  // FNV-1a over the name's UTF-16 units
    for (const wchar_t ch : name) {
        h ^= static_cast<uint32_t>(ch);
        h *= 16777619u;
    }
    h &= 0x7FFFu;
    return h ? h : 1u;
}

uint32_t PieceWord(uint32_t eid, const std::wstring& name) { return kData | (NameHash(name) << 16) | (eid & 0xFFFFu); }
uint32_t EidOfWord(uint32_t word) { return word & 0xFFFFu; }
uint32_t HashOfWord(uint32_t word) { return (word >> 16) & 0x7FFFu; }

bool ReadName(void* piece, std::wstring& out) {
    static R::InstanceOffset s_filename(L"filename");
    const int32_t off = piece ? s_filename.Of(piece) : -1;
    if (off < 0) return false;
    out = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(piece) + off));
    if (out == L"None") out.clear();
    return true;
}

void* PieceOf(uint32_t eid) {
    void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    return prop ? prop : EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Building);
}

uint32_t EidOf(void* piece) {
    const EL::ElementId eid = piece ? EL::Registry::Get().EidForActor(piece) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

bool CallPick(void* piece, const std::wstring& name) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(piece), L"intComs_texturePickerApply"));
    if (!f.valid()) return false;
    f.Set<int32_t>(L"index", 0);
    f.Set<R::FName>(L"pickedfilename", ue_wrap::fname_utils::StringToFName(name));
    return ue_wrap::Call(piece, f);
}

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    g_isHost = coop::roster::LocalIsHost();
    if (!g_started) {
        g_started = true;
        DM::Enable();
        MarkBase();
        coop::custom_picture::dev::Arm(true);
    }
    if (g_ended) return;
    if (PeerSaid(kEnded)) {
        Fact("the other peer said its verdict -- this one stops");
        g_ended = true;
        coop::custom_picture::dev::Arm(false);
        if (g_isHost) HostEnd();
        else if (IsTwoLifeArm()) TwoLifeEnd();
        else if (IsConsentArm()) ConsentEnd();
        return;
    }
    if (g_isHost) HostTick(*session);
    else ClientTick(*session);
}

}  // namespace coop::dev::picture_drill::detail

namespace coop::dev::picture_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    if (!detail::On()) return;
    if (detail::IsHostRole()) detail::HostOnDisconnect();
    else detail::ClientOnDisconnect();
}

}  // namespace coop::dev::picture_drill

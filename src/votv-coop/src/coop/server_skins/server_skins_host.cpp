// coop/server_skins/server_skins_host.cpp -- the host's side (see coop/server_skins/server_skins.h): the one file given
// out, the row guests are told and the bytes they get.
//
// The pick is judged when it changes, when a walk of the skin folder ends and when hosting starts, and at no other time.
// While the folder is being walked the last judged file of the same pick stands; a pick not judged yet keeps the host's
// word that its list is whole waiting. The file is read and hashed again on the skin worker before it is given out, so
// only the bytes the row names leave this PC.

#include "server_skins_detail.h"

#include "coop/content_policy/host_offer.h"
#include "coop/dev/server_skin_red.h"  // [dev] what the drill breaks or holds
#include "coop/net/session.h"
#include "coop/net/sha256.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_file/skin_worker.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <filesystem>
#include <memory>
#include <utility>

namespace coop::server_skins::detail::host {
namespace {

namespace CF  = coop::content_fetch;
namespace CP  = coop::content_policy;
namespace fs  = std::filesystem;
namespace LB  = coop::local_body;
namespace LIB = coop::skin_file::library;
namespace N   = coop::net;
namespace Red = coop::dev::server_skin_red;
namespace SK  = coop::skins;
namespace W   = coop::skin_file::worker;
using Bytes = N::bulk::Bytes;
using BytesPtr = N::bulk::BytesPtr;

// The file given out.
struct Offer {
    bool on = false;
    Id id{};
    uint32_t bytes = 0;
    std::string title;  // as the file says it
    fs::path path;
};

// The file read for a guest's ask, held until its stream takes it.
struct Read {
    Id id{};
    bool out = false;  // the read is not back
    BytesPtr bytes;
};

N::Session* g_session = nullptr;  // of the last tick, null before one
Offer g_offer;
std::string g_pick;          // the pick judged, or waiting to be
bool g_judged = false;       // that pick has been judged once
bool g_adult = false;        // and it is an adult file
bool g_hosting = false;      // hosting was seen to start
bool g_unsent = false;       // the row did not leave: tried again
bool g_heldByDrill = false;  // [dev] a judgement waits for the drill
bool g_goneOwed = false;     // the row of a file taken off at a pick goes after the record
Id g_gone{};
uint32_t g_generation = 1;   // a read of an earlier offer is dropped
Read g_read;
bool g_saidShared = false, g_saidAdult = false;  // once a session
uint32_t g_sharedLines = 0, g_adultLines = 0;

bool HostingNow() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

// To every guest whose world is up. With none there is nothing to send: a joiner gets the row with its join.
void SendRow() {
    g_unsent = false;
    if (!g_offer.on || !HostingNow() || !g_session->AnyWorldReadyPeer()) return;
    const N::SkinRowPayload p = RowPayload(g_offer.id, g_offer.bytes, g_offer.title);
    g_unsent = !g_session->SendReliable(N::ReliableKind::SkinRow, &p, sizeof(p));
}

void SendGone(const Id& id) {
    if (!HostingNow()) return;
    const N::SkinRowPayload p = GonePayload(id);
    g_session->SendReliable(N::ReliableKind::SkinRow, &p, sizeof(p));
}

// The offer becomes `next`. A new file: its row, then the record that names it. A file taken off: the record, then the
// row taken back. `inPick`: the body's owner is composing the record of a pick and announces it itself.
void Set(Offer next, bool inPick) {
    if (next.on == g_offer.on && (!next.on || next.id == g_offer.id)) {
        if (next.on) g_offer.path = std::move(next.path);  // the same bytes under another file name
        return;
    }
    const bool had = g_offer.on;
    const Id was = g_offer.id;
    g_offer = std::move(next);
    ++g_generation;
    g_read = {};
    g_unsent = false;
    if (g_offer.on) {
        UE_LOGI("server_skins: a skin file of %u bytes is given out", g_offer.bytes);
        SendRow();
        if (!inPick) LB::RemakeRecord();
    } else if (had) {
        UE_LOGI("server_skins: no skin file is given out");
        if (inPick) {
            g_goneOwed = true;
            g_gone = was;
        } else {
            LB::RemakeRecord();
            SendGone(was);
        }
    }
    if (had != g_offer.on) CP::host_offer::NotifyHostOfferChanged();
}

// What the pick `pick` makes the offer: its file when the library holds it as ready and not adult, else nothing.
void Judge(const std::string& pick, bool inPick) {
    if (pick != g_pick) {
        g_pick = pick;
        g_judged = false;
        g_adult = false;
    }
    if (Red::Is(Red::Arm::HoldWalk)) {
        g_heldByDrill = true;
        return;
    }
    Offer next;
    if (SK::IsFileSkin(pick)) {
        const bool walking = LIB::Walking();  // read first: a walk that ends before the find has published its files
        LIB::Entry found;
        fs::path path;
        const bool has = LIB::Find(pick, found, &path);
        if (has && found.state == LIB::State::Ready) {
            g_adult = found.adult;
            if (!found.adult || Red::Is(Red::Arm::ListAdult))
                next = Offer{true, found.id, found.bytes, std::move(found.title), std::move(path)};
        } else if (walking && !W::Stopping() && !(has && found.state == LIB::State::Refused)) {
            // Not judged yet. What was judged of this same pick stands until the walk ends.
            if (!g_offer.on || SK::FileSkinName(g_offer.id) != pick) Set({}, inPick);
            return;
        }
    }
    g_judged = true;
    Set(std::move(next), inPick);
}

// Hosting starts: the pick is judged anew, its folder read again.
void Start() {
    const std::string pick = LB::LocalSkinName();
    if (SK::IsFileSkin(pick)) LIB::Refresh(pick);
    Judge(pick, false);
}

// Once a session each, when somebody is there: that a guest can download the file, or that an adult one stays here.
void TellOnce(N::Session& s) {
    const bool shared = g_offer.on && !g_saidShared, adult = g_adult && !g_saidAdult;
    if ((!shared && !adult) || !s.AnyWorldReadyPeer()) return;
    if (shared) {
        g_saidShared = true;
        ++g_sharedLines;
        coop::hint_feed::Say(l10n::T("Guests can download the skin file you wear, to see you in it."),
                             coop::hint_feed::Kind::Notice);
    }
    if (adult) {
        g_saidAdult = true;
        ++g_adultLines;
        coop::hint_feed::Say(l10n::T("Others see your backup skin: adult skins are not shared yet."),
                             coop::hint_feed::Kind::Notice);
    }
}

void OnRead(const Id& id, uint32_t generation, BytesPtr bytes) {
    if (generation != g_generation || !g_read.out || g_read.id != id) return;
    if (bytes) {
        g_read.out = false;
        g_read.bytes = std::move(bytes);
        return;
    }
    UE_LOGW("server_skins: the file given out cannot be read as it was -- it is taken back and the folder read again");
    LIB::Distrust(SK::FileSkinName(id));
    g_read = {};
    Set({}, false);
    LIB::Refresh(g_pick);
}

// [dev] The drill's red arm: any ready file of the folder is given out, not the worn one alone.
bool InLibrary(const Id& id, uint32_t& bytes, fs::path& path) {
    if (!Red::Is(Red::Arm::ServeLibrary)) return false;
    LIB::Entry e;
    if (!LIB::Find(SK::FileSkinName(id), e, &path) || e.state != LIB::State::Ready || e.id != id) return false;
    bytes = e.bytes;
    return true;
}

bool Offered(const Id& id) { return HostingNow() && g_offer.on && g_offer.id == id; }

}  // namespace

void Tick(coop::net::Session& session) {
    g_session = &session;
    const bool hosting = HostingNow();
    if (hosting != g_hosting) {
        g_hosting = hosting;
        if (hosting) Start();
    }
    if (!hosting) return;
    if (g_heldByDrill && !Red::Is(Red::Arm::HoldWalk)) {
        g_heldByDrill = false;
        Judge(LB::LocalSkinName(), false);
    }
    if (g_unsent) SendRow();
    TellOnce(session);
}

void SendJoin(int slot) {
    if (!g_offer.on || !HostingNow()) return;
    const N::SkinRowPayload p = RowPayload(g_offer.id, g_offer.bytes, g_offer.title);
    if (g_session->SendReliableToSlot(slot, N::ReliableKind::SkinRow, &p, sizeof(p)))
        UE_LOGI("server_skins: the row sent to joiner slot %d", slot);
    else
        g_unsent = true;  // told to all again
}

void OnLastPeerLeft() {
    g_read = {};
    g_unsent = false;
}

void Clear() {
    const bool had = g_offer.on;
    g_offer = {};
    ++g_generation;
    g_read = {};
    g_pick.clear();
    g_judged = g_adult = g_hosting = g_unsent = g_heldByDrill = g_goneOwed = false;
    g_saidShared = g_saidAdult = false;
    if (had) CP::host_offer::NotifyHostOfferChanged();
}

void OnPicked(const std::string& name) {
    if (g_hosting) Judge(name, true);
}

void OnAnnounced() {
    if (!g_goneOwed) return;
    g_goneOwed = false;
    SendGone(g_gone);
}

void OnWalkEnd() {
    if (g_hosting) Judge(LB::LocalSkinName(), false);
}

std::string SharedId(const std::string& name) {
    if (!HostingNow() || !g_offer.on || SK::FileSkinName(g_offer.id) != name) return {};
    return std::string(reinterpret_cast<const char*>(g_offer.id.data()), g_offer.id.size());
}

bool OnlyMine(const std::string& name) {
    return !HostingNow() || (!LIB::Walking() && g_judged && name == g_pick && !g_adult);
}

uint32_t SizeOf(const Id& id) {
    if (Offered(id)) return g_offer.bytes;
    uint32_t bytes = 0;
    fs::path path;
    return InLibrary(id, bytes, path) ? bytes : 0;
}

CF::Ready ReadyOf(const Id& id) {
    uint32_t size = 0;
    fs::path path;
    if (Offered(id)) path = g_offer.path;
    else if (!InLibrary(id, size, path)) return CF::Ready::Gone;
    if (Red::Is(Red::Arm::HoldServe)) return CF::Ready::Reading;
    if (g_read.id == id) {
        if (g_read.bytes) return CF::Ready::Yes;
        if (g_read.out) return CF::Ready::Reading;
    }
    g_read = Read{id, true, nullptr};
    W::Post(W::Queue::Make, [id, path, generation = g_generation] {
        struct Back {  // told however the job ends
            Id id;
            uint32_t generation;
            BytesPtr bytes;
            ~Back() {
                ue_wrap::game_thread::Post([id = id, generation = generation, bytes = bytes] {
                    OnRead(id, generation, bytes);
                });
            }
        } back{id, generation, nullptr};
        auto data = std::make_shared<Bytes>();
        Id now{};
        if (LIB::ReadBytes(path, *data) == LIB::Read::Ok && N::Sha256(data->data(), data->size(), now.data()) && now == id)
            back.bytes = std::move(data);
    });
    return CF::Ready::Reading;
}

BytesPtr BytesOf(const Id& id) {
    if (g_read.id != id || !g_read.bytes) return {};
    BytesPtr bytes = std::move(g_read.bytes);
    g_read = {};
    return bytes;
}

bool HasOffer() { return g_offer.on; }

bool AllAnnounced() {
    if (!HostingNow()) return true;
    if (!g_hosting) return false;  // the pick has not been looked at yet
    if (!g_judged && !W::Stopping() && !Red::Is(Red::Arm::IgnoreWalk)) return false;
    return !g_unsent;
}

bool Entry(Id& id) {
    if (g_offer.on) id = g_offer.id;
    return g_offer.on;
}

uint32_t SaidShared() { return g_sharedLines; }
uint32_t SaidAdult() { return g_adultLines; }

}  // namespace coop::server_skins::detail::host

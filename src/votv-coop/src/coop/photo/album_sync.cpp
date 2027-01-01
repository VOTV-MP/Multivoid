// coop/photo/album_sync.cpp -- see coop/photo/album_sync.h.

#include "coop/photo/album_sync.h"

#include "album_header.h"
#include "album_ledger.h"
#include "album_send.h"
#include "album_state.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/host_alone.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/player/slot_count.h"  // kMaxPeers
#include "l10n/l10n.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/laptop_widget.h"
#include "ue_wrap/devices/photo_album.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

namespace coop::album_sync {
namespace {

namespace sg = ue_wrap::script_gate;
namespace L = coop::album_ledger;
namespace PA = ue_wrap::photo_album;
namespace Send = coop::album_send;

// The game says no signal of its own for a change of the album but these calls: the page's rebuild after every change
// (the change already in), the append's script run, the delete button, the two ways a print is made, and the instant
// camera's click and paper check, between which its print reads the album's end.
UE_FACT_FN(kRowPage, "photo_album", L"ui_laptop_C", L"genPhotos", Declared);
UE_FACT_FN(kRowAppend, "photo_album", L"mainGamemode_C", L"makePhoto", Declared);
UE_FACT_FN(kRowDelete, "photo_album", L"uicomp_photoSlot_C",
           L"BndEvt__Button_65_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kRowPrintClick, "photo_album", L"uicomp_photoSlot_C", L"goPrint", Declared);
UE_FACT_FN(kRowPrintShown, "photo_album", L"prop_photo_C", L"loadImage", Declared);
UE_FACT_FN(kRowCameraClick, "photo_album", L"prop_digcam_C", L"makePhoto", Declared);
UE_FACT_FN(kRowCameraPaper, "photo_album", L"prop_digcam_C", L"checkPaper", Declared);

constexpr int kTag = 0x50414C42;  // 'PALB'
constexpr int kPhotoTab = 7;      // the laptop's photo page

std::atomic<coop::net::Session*> g_session{nullptr};
bool                     g_installed = false;
bool                     g_read = false;  // the running world's album has been read
uintptr_t                g_world = 0;
std::vector<int32_t>     g_seen;     // each entry's byte count at the last look, 0 for an empty one
std::set<uint32_t>       g_printed;  // the numbers whose print is known; changes only by a print said or told
L::Arrivals              g_arrivals;
L::Kept                  g_kept;
uint32_t                 g_from = 0;          // a guest: the album's length the host said at world-ready
bool                     g_fromSaid = false;  // a guest: that word has come, so pictures may be written
ue_wrap::CachedObjRef    g_camera;
bool                     g_cameraBusy = false;
bool                     g_pageStale = false;  // the page was not on screen at a change: built when it is shown
bool                     g_pageDue = false;    // the words or arrivals taken in ask for the page, once a tick
bool                     g_tailOwed = false;   // host: the album's empty tail is cut once nobody else is in
std::atomic<bool>        g_up{false};          // the album is read; the net thread asks it before a picture is taken
uint64_t                 g_changes = 0;
std::atomic<int>         g_waitingBy[coop::players::kMaxPeers];
std::atomic<int>         g_waitingTotal{0};
coop::net::RefusalTally  g_refusals{"photo_album"};

coop::net::Session* Running() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

bool IsHost(const coop::net::Session& s) { return s.role() == coop::net::Role::Host; }

// Somebody else is in the session: a host alone plays the game as it is.
bool Company(coop::net::Session& s) { return IsHost(s) ? !coop::net::HostAlone(s) : s.connected(); }

bool NumbersOff() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::album_numbers_off);
    return off;
}

void CountWaiting() {
    g_waitingTotal.store(g_arrivals.Size(), std::memory_order_relaxed);
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot)
        g_waitingBy[slot].store(g_arrivals.From(slot), std::memory_order_relaxed);
}

void Forget() {
    g_read = false;
    g_world = 0;
    g_seen.clear();
    g_printed.clear();
    g_arrivals.Clear();
    CountWaiting();
    g_kept.Clear();
    g_from = 0;
    g_fromSaid = false;
    g_camera.Reset();
    g_cameraBusy = g_pageStale = g_pageDue = g_tailOwed = false;
    g_up.store(false, std::memory_order_release);
    Send::CloseAll();
}

// What was seen and what is printed are read from the save once per world, never at a player's own change.
void Read(uintptr_t world) {
    std::vector<int32_t> printed;
    if (!PA::Sizes(g_seen, printed)) return;
    g_printed.clear();
    for (size_t n = 0; n < printed.size(); ++n)
        if (printed[n] > 0) g_printed.insert(static_cast<uint32_t>(n));
    g_world = world;
    g_read = true;
    g_up.store(true, std::memory_order_release);
    coop::net::Session* const s = Running();
    g_tailOwed = s && IsHost(*s);  // cut from the tick: this may run inside a call of the game's
    UE_LOGI("photo_album: read the album -- %zu entries, %lld pictures, %zu printed", g_seen.size(),
            static_cast<long long>(std::count_if(g_seen.begin(), g_seen.end(), [](int32_t n) { return n > 0; })),
            g_printed.size());
}

void Saw(uint32_t number, int32_t bytes) {
    if (number >= g_seen.size()) g_seen.resize(number + 1, 0);
    g_seen[number] = bytes;
}

// ---- this player's own changes ----

void Took(uint32_t number) {
    ++g_changes;
    std::vector<uint8_t> jpeg;
    PA::Bytes(static_cast<int32_t>(number), jpeg);
    const bool known = coop::album_header::Now() == coop::album_header::State::Ready;
    UE_LOGI("photo_album: this player took picture %u (%zu bytes, the encoder's header: %s)", number, jpeg.size(),
            !known ? "not made" : coop::album_header::Matches(jpeg.data(), jpeg.size()) ? "yes" : "no");
    Send::OweAll(Send::What::Picture, number);
}

void PrintNoted(int32_t number) {
    if (number < 0 || !Running() || !state::Known()) return;
    const uint32_t n = static_cast<uint32_t>(number);
    if (g_printed.count(n) != 0 || PA::PrintedSize(number) == 0) return;
    g_printed.insert(n);
    ++g_changes;
    UE_LOGI("photo_album: this player printed picture %u", n);
    Send::OweAll(Send::What::Printed, n);
}

// The page's rebuild: the change that caused it is already in the arrays.
void OnPage(const sg::Call&) {
    if (!Running()) return;
    if (!g_read || PA::World() != g_world) {  // the first look at this world: what stands there is nobody's new picture
        state::Known();
        return;
    }
    std::vector<int32_t> now, printed;
    if (!PA::Sizes(now, printed)) return;
    const size_t count = std::max(now.size(), g_seen.size());
    for (size_t i = 0; i < count; ++i) {
        const int32_t was = i < g_seen.size() ? g_seen[i] : 0;
        const int32_t is = i < now.size() ? now[i] : 0;
        const uint32_t n = static_cast<uint32_t>(i);
        if (is != 0 && is != was) {
            Took(n);
        } else if (is == 0 && was != 0) {
            ++g_changes;
            UE_LOGI("photo_album: this player deleted picture %u", n);
            Send::OweAll(Send::What::Deleted, n);
        }
    }
    g_seen = std::move(now);
}

// The album is filled with empty entries, which are what a deleted picture leaves, up to this peer's own next number,
// in the same script run as the append: nothing comes between.
sg::Verdict OnBeforeAppend(const sg::Call&) {
    coop::net::Session* const s = Running();
    if (!s || !state::Known() || !Company(*s) || NumbersOff()) return sg::Verdict::Run;
    const uint32_t slot = IsHost(*s) ? 0u : coop::players::Registry::Get().LocalPeerId();
    const int32_t count = PA::Count();
    if (slot >= static_cast<uint32_t>(coop::players::kMaxPeers) || count < 0) return sg::Verdict::Run;
    const uint32_t next = L::NextOwnNumber(std::max(static_cast<uint32_t>(count), g_from), slot);
    if (next > static_cast<uint32_t>(count) && next < L::kNumberBound && PA::PadTo(static_cast<int32_t>(next))) {
        if (next > g_seen.size()) g_seen.resize(next, 0);
    }
    return sg::Verdict::Run;
}

// The delete button frees the entry's bytes before the page is rebuilt, so they are kept here: a print of the same
// picture may be on its way.
sg::Verdict OnBeforeDelete(const sg::Call& call) {
    if (!Running() || !state::Known()) return sg::Verdict::Run;
    const int32_t number = PA::SlotNumber(call.object);
    std::vector<uint8_t> jpeg;
    if (number >= 0 && PA::Bytes(number, jpeg)) g_kept.Put(static_cast<uint32_t>(number), std::move(jpeg));
    return sg::Verdict::Run;
}

void OnPrintClick(const sg::Call& call) { PrintNoted(PA::SlotNumber(call.object)); }

void OnPrintShown(const sg::Call& call) { PrintNoted(PA::PrintNumber(call.object)); }

sg::Verdict OnBeforeCameraClick(const sg::Call& call) {
    if (Running() && PA::CameraWillPrint(call.object)) {
        g_camera.Set(call.object);
        g_cameraBusy = true;
    }
    return sg::Verdict::Run;
}

void OnCameraPaper(const sg::Call& call) {
    if (g_cameraBusy && g_camera.Is(call.object)) g_cameraBusy = false;
}

void RegisterWatches() {
    struct Watch {
        const ue_wrap::facts::Function& row;
        sg::PreFn  pre;
        sg::PostFn post;
    };
    const Watch watches[] = {
        {kRowPage, nullptr, &OnPage},
        {kRowAppend, &OnBeforeAppend, nullptr},
        {kRowDelete, &OnBeforeDelete, nullptr},
        {kRowPrintClick, nullptr, &OnPrintClick},
        {kRowPrintShown, nullptr, &OnPrintShown},
        {kRowCameraClick, &OnBeforeCameraClick, nullptr},
        {kRowCameraPaper, nullptr, &OnCameraPaper},
    };
    int live = 0;
    for (const Watch& w : watches) {
        if (sg::WatchName(w.row, kTag, w.pre, w.post))
            ++live;
        else
            UE_LOGE("photo_album: the script-body gate refused the watch on '%ls' -- the album is not whole between players",
                    w.row.Name());
    }
    UE_LOGI("photo_album: %d of %zu watches registered", live, std::size(watches));
}

// ---- what arrives ----

void PageChanged() {
    void* const page = ue_wrap::laptop_widget::Widget();
    int tab = -1;
    if (page && ue_wrap::laptop_widget::ReadTab(page, tab) && tab == kPhotoTab) {
        g_pageStale = false;
        PA::RefreshPage();
    } else {
        g_pageStale = true;
    }
}

// The instant camera is between its click and its print, which reads the album's end.
bool CameraPrinting() {
    if (g_cameraBusy && !g_camera.Alive()) g_cameraBusy = false;
    return g_cameraBusy;
}

// The numbers used up at the album's end come back: nobody else is connected, so no peer holds one of them. Never from a
// script watch, where a call of the game's may hold a number of the tail.
void CutTail(coop::net::Session& s) {
    if (!g_tailOwed || !coop::net::HostAlone(s) || Send::AnyOpen() || g_arrivals.Size() != 0 || CameraPrinting()) return;
    if (PA::World() != g_world || !PA::Ready()) return;
    g_tailOwed = false;
    const int32_t gone = PA::TrimTail();
    if (gone <= 0) return;
    g_seen.resize(static_cast<size_t>(std::max(PA::Count(), 0)), 0);
    g_kept.Clear();  // bytes kept for a number that a later picture will take
    g_pageDue = true;  // its slots were made from the longer album
    UE_LOGI("photo_album: cut %d empty entries at the album's end, %zu are left", gone, g_seen.size());
}

// The seat on the host that `connection` is; 0 when it has left.
uint8_t SlotOfConnection(coop::net::Session& s, uint32_t connection) {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (s.PeerConnectionOf(slot) == connection) return static_cast<uint8_t>(slot);
    return 0;
}

// One waiting picture a tick, decoded by the game's own decoder into both arrays, then the words noted on it.
void WriteArrival(coop::net::Session& s) {
    if (g_arrivals.Size() == 0) return;
    if (PA::World() != g_world) {
        state::Known();  // another world: what waited is forgotten with the rest
        return;
    }
    if (!PA::Ready() || (!IsHost(s) && !g_fromSaid)) return;
    if (CameraPrinting()) return;
    L::Arrival a;
    if (!g_arrivals.Pop(a)) return;
    CountWaiting();
    if (!PA::Put(static_cast<int32_t>(a.number), a.bytes.data(), a.bytes.size())) {
        UE_LOGW("photo_album: picture %u did not decode -- not written", a.number);
    } else {
        Saw(a.number, static_cast<int32_t>(a.bytes.size()));
        ++g_changes;
        UE_LOGI("photo_album: wrote picture %u from slot %d (%zu bytes)", a.number, a.slot, a.bytes.size());
        if (IsHost(s)) Send::OweAll(Send::What::Picture, a.number, a.connection);
        for (const L::Noted& w : a.words) state::ApplyWord(a.number, w.word, w.from);
    }
    if (g_arrivals.Size() == 0) g_pageDue = true;
}

void SayFull() {
    coop::hint_feed::Say(l10n::T("The album is full: this picture stays on your computer only"),
                         coop::hint_feed::Kind::Refusal);
}

void Refuse(uint8_t sender, const char* why) {
    g_refusals.Note(sender, why, coop::net::RefusalTally::Clock::now());
}

// ---- the host's pictures, on a guest ----

coop::net::bulk::Reason AdmitHostPicture(int, uint32_t number, uint32_t) {
    if (!g_up.load(std::memory_order_acquire)) return coop::net::bulk::Reason::Busy;  // the host tries again
    if (number >= L::kNumberBound) return coop::net::bulk::Reason::SinkRefused;
    return g_waitingTotal.load(std::memory_order_relaxed) >= L::kArrivalRoom ? coop::net::bulk::Reason::Busy
                                                                            : coop::net::bulk::kAdmitted;
}

bool CheckHostPicture(int, const std::vector<uint8_t>& jpeg, bool& headerMatches) {
    headerMatches = false;
    return coop::album_header::Walks(jpeg.data(), jpeg.size(), L::kPictureBytes);
}

bool TakeHostPicture(int, uint32_t connection, uint32_t number, std::vector<uint8_t>&& jpeg, bool) {
    if (!state::Known()) return false;
    state::Wait(L::Arrival{number, 0, connection, std::move(jpeg), {}});
    return true;
}

void HostPictureRefused(int, uint32_t) {
    if (g_up.load(std::memory_order_acquire)) Refuse(0, "a picture of the host's was not taken");  // not up: nothing judged
}

const Send::Taker kGuestTaker{&AdmitHostPicture, &CheckHostPicture, &TakeHostPicture, &HostPictureRefused};

}  // namespace

namespace state {

bool Known() {
    const uintptr_t world = PA::World();
    if (g_world != 0 && world != g_world) Forget();
    if (!g_read && world != 0 && PA::Ready()) Read(world);
    return g_read;
}

const std::set<uint32_t>& Printed() { return g_printed; }

bool     Waiting(uint32_t number) { return g_arrivals.Has(number); }
uint32_t WaitingEnd() { return g_arrivals.End(); }
int      WaitingCount() { return g_arrivals.Size(); }
uint64_t WaitingBytes() { return g_arrivals.Bytes(); }

void Wait(L::Arrival&& arrival) {
    g_arrivals.Add(std::move(arrival));
    CountWaiting();
}

bool NoteWaiting(uint32_t number, L::Word w, uint32_t from) { return g_arrivals.Note(number, w, from); }

int WaitingNow(int slot) {
    return slot >= 0 && slot < coop::players::kMaxPeers ? g_waitingBy[slot].load(std::memory_order_relaxed) : 0;
}
int WaitingNowTotal() { return g_waitingTotal.load(std::memory_order_relaxed); }

void ApplyWord(uint32_t number, L::Word w, uint32_t from) {
    coop::net::Session* const s = Running();
    const int32_t index = static_cast<int32_t>(number);
    if (!s || !PA::Ready()) return;
    if (w == L::Word::Deleted) {
        if (number >= g_seen.size() || g_seen[number] == 0) return;  // already empty: nothing to pass on
        std::vector<uint8_t> jpeg;
        if (PA::Bytes(index, jpeg)) g_kept.Put(number, std::move(jpeg));
        Saw(number, 0);  // before the write: our own change is nobody's new one
        if (!PA::Clear(index)) return;
        ++g_changes;
        g_pageDue = true;
        UE_LOGI("photo_album: picture %u is deleted", number);
        if (IsHost(*s)) Send::OweAll(Send::What::Deleted, number, from);
        return;
    }
    if (g_printed.count(number) != 0) return;
    const bool fill = PA::PrintedSize(index) == 0;
    if (fill) {
        std::vector<uint8_t> jpeg;
        if (!PA::Bytes(index, jpeg)) {
            const std::vector<uint8_t>* const kept = g_kept.Of(number);
            if (!kept) return;
            jpeg = *kept;
        }
        if (IsHost(*s) && from != 0) {  // a guest's print counts into the printed copies' own room
            std::vector<int32_t> pictures, printed;
            if (!PA::Sizes(pictures, printed)) return;
            uint64_t total = 0;
            for (const int32_t n : printed) total += static_cast<uint64_t>(n);
            if (!L::PrintsHaveRoom(total, jpeg.size())) {
                Refuse(SlotOfConnection(*s, from), "a print past the prints' room");
                return;
            }
        }
        if (!PA::PutPrinted(index, jpeg.data(), jpeg.size())) return;
    }
    g_printed.insert(number);  // before the prints load again: their load is not this player's print
    ++g_changes;
    UE_LOGI("photo_album: picture %u is printed", number);
    if (fill) PA::RefreshPrints(index);
    if (IsHost(*s)) Send::OweAll(Send::What::Printed, number);  // the asker too
}

bool LatelyEmptied(uint32_t number) { return g_kept.Of(number) != nullptr; }

bool Up() { return g_up.load(std::memory_order_acquire); }
void CutTailWhenAlone() { g_tailOwed = true; }
bool TailSettled() { return g_read && !g_tailOwed; }

uint64_t ChangesSeen() { return g_changes; }

}  // namespace state

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_installed) return;  // asked again every pump tick
    g_installed = true;
    Send::SetGuestTaker(&kGuestTaker);
    Send::Install(session);
    RegisterWatches();
}

void Tick(coop::net::Session& session) {
    if (g_refusals.Open()) g_refusals.Flush(coop::net::RefusalTally::Clock::now());
    if (!session.running()) return;
    if (!g_read && !state::Known()) return;  // once a world: until it is up
    if (!Send::Idle() && PA::World() != g_world) state::Known();  // what another world was owed is forgotten
    WriteArrival(session);
    if (g_pageDue) {  // once, however many words and pictures came
        g_pageDue = false;
        PageChanged();
    }
    Send::Pump(session);
    CutTail(session);
}

void OnState(coop::net::Session& session, const coop::net::AlbumPayload& p, uint8_t senderSlot) {
    if (session.role() != coop::net::Role::Client) return;
    if (senderSlot != 0) return Refuse(senderSlot, "a state of the album from a slot other than the host's");
    if (p.count > L::kWordsPerMessage || p.pad != 0) return Refuse(senderSlot, "a state of the album of a wrong shape");
    const bool known = state::Known();
    switch (p.op) {
    case coop::net::AlbumOp::From:
        if (p.count != 1 || p.n[0] >= L::kNumberBound) return Refuse(senderSlot, "an album length out of bounds");
        g_from = p.n[0];
        g_fromSaid = true;
        UE_LOGI("photo_album: the host's album ends at %u", g_from);
        break;
    case coop::net::AlbumOp::Anew:
        if (!known) {
            UE_LOGW("photo_album: the host's album follows, but this player's is not up -- an older save's pictures stay");
            return;
        }
        PA::ClearAll();
        if (!CameraPrinting()) PA::TrimTail();  // an older save may be longer than the host's album, and its end is the host's
        g_seen.assign(static_cast<size_t>(std::max(PA::Count(), 0)), 0);
        g_printed.clear();
        g_kept.Clear();
        UE_LOGI("photo_album: the album is emptied, and the host's follows");
        g_pageDue = true;
        break;
    case coop::net::AlbumOp::Full:
        for (int i = 0; i < p.count; ++i) Send::Drop(0, p.n[i]);
        SayFull();
        break;
    case coop::net::AlbumOp::Printed:
    case coop::net::AlbumOp::Deleted: {
        if (!known) return;
        const L::Word w = p.op == coop::net::AlbumOp::Printed ? L::Word::Printed : L::Word::Deleted;
        for (int i = 0; i < p.count; ++i) {
            if (p.n[i] >= L::kNumberBound) return Refuse(senderSlot, "an album number out of bounds");
            if (!g_arrivals.Note(p.n[i], w, 0)) state::ApplyWord(p.n[i], w, 0);
        }
        break;
    }
    default:
        Refuse(senderSlot, "an unknown word of the album");
        break;
    }
}

void OnPhotoTabShown() {
    if (!g_pageStale) return;
    g_pageStale = false;
    PA::RefreshPage();
}

void OnDisconnect() { Forget(); }

bool RunSelftest() { return coop::album_ledger::RunSelftest(); }

}  // namespace coop::album_sync

// coop/content_fetch/content_fetch.cpp -- the one instance of the module (see coop/content_fetch/content_fetch.h): the
// session, what the content policy lets this client do, the store of kept files, the host's sender and upload share, and the
// transfer line.

#include "coop/content_fetch/content_fetch.h"

#include "fetch_serve.h"
#include "fetch_sink.h"
#include "fetch_table.h"
#include "offer_book.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"   // the picture drill's reds
#include "coop/content_budget/content_budget.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "coop/content_policy/transfer_hud.h"
#include "coop/content_store/content_store.h"
#include "coop/mod_data/data_place.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/file_type.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/net/sha256.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace coop::content_fetch {
namespace {

namespace B = coop::net::bulk;
namespace CP = coop::content_policy;
namespace Budget = coop::content_budget;
namespace Store = coop::content_store;

std::atomic<coop::net::Session*> g_session{nullptr};
KindRows   g_kinds;
FetchTable g_table;
FetchServe g_serve;
OfferBook  g_book;   // game thread: what the host named, and what of it may be downloaded
FileSink   g_sink{g_table, g_kinds, &Store::Keep};
coop::net::RefusalTally g_tally{"content_fetch"};   // game thread
uint32_t   g_published = 0;               // the counts' revision the transfer line was last told
bool       g_worldListening = false;

// What the connection's one line says (TellJoin). Game thread.
struct JoinTimes {
    uint64_t firstRowMs = 0;   // when something was first wanted; 0: nothing yet
    uint64_t lastDoneMs = 0;   // when the store last answered a read
    uint32_t read = 0;         // kept files that gave their product
    bool     said = false;
} g_join;

void NoteWanted(FetchTable::Needed needed) {
    if (needed == FetchTable::Needed::Taken && g_join.firstRowMs == 0) g_join.firstRowMs = coop::net::NowMs();
}

void Note(int slot, const char* why) {
    g_tally.Note(static_cast<uint8_t>(slot < 0 ? 0 : slot), why, coop::net::RefusalTally::Clock::now());
}

Gates GatesNow() {
    Gates gates;
    for (uint8_t k = 0; k < std::min<size_t>(CP::kKindCount, kMaxKinds); ++k) {
        const CP::Kind kind = static_cast<CP::Kind>(k);
        if (CP::MayShow(kind)) gates.show |= static_cast<uint8_t>(1u << k);
        const CP::Downloads downloads = CP::DownloadsOf(kind);
        if (downloads == CP::Downloads::All) gates.all |= static_cast<uint8_t>(1u << k);
        if (downloads == CP::Downloads::Listed) gates.listed |= static_cast<uint8_t>(1u << k);
    }
    return gates;
}

// The transfer line follows the counts of the kinds the policy knows.
void Publish() {
    const uint32_t revision = g_table.CountsRevision();
    if (revision == g_published) return;
    g_published = revision;
    for (uint8_t k = 0; k < std::min<size_t>(CP::kKindCount, kMaxKinds); ++k) {
        if (!g_kinds.Find(k)) continue;
        const Counts c = g_table.CountsOf(k);
        CP::transfer_hud::Progress p;
        p.total = c.asked;
        p.done = c.landed;
        p.failed = c.failed;
        p.bytesTotal = c.bytesAsked;
        p.bytesDone = c.bytesLanded;
        CP::transfer_hud::Update(static_cast<CP::Kind>(k), p);
    }
}

// ---- the two messages ----

static_assert(static_cast<uint8_t>(DenyWhy::NeverAnnounced) == static_cast<uint8_t>(coop::net::FileDenyWhy::NeverAnnounced) &&
                  static_cast<uint8_t>(DenyWhy::NoLongerKept) == static_cast<uint8_t>(coop::net::FileDenyWhy::NoLongerKept) &&
                  static_cast<uint8_t>(DenyWhy::SendFailed) == static_cast<uint8_t>(coop::net::FileDenyWhy::SendFailed) &&
                  kDenyWhyMax == coop::net::kFileDenyWhyMax,
              "the wire's reasons are the module's");

// False when the message could not leave: the ask is then tried again.
bool SendWant(uint8_t kind, const Id& id) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return false;
    coop::net::FileWantPayload p{};
    static_assert(sizeof(p.id) == kIdBytes);
    p.kind = kind;
    std::memcpy(p.id, id.data(), id.size());
    if (!s->SendReliable(coop::net::ReliableKind::FileWant, &p, sizeof(p))) return false;
    g_book.Asked(kind, id);
    return true;
}

// ---- the book of what the host named (offer_book.h) ----

bool g_allowAll = false;   // [dev] the picture drill's red: the book says yes to every file
bool MayDownload(const FileKey& file, uint32_t bytes) { return g_allowAll || g_book.MayDownload(file.kind, file.id, bytes); }

OfferBook::Standing StandingOf(const FileKey& file, uint32_t bytes) {
    if (g_table.Refused(file.kind, file.id)) return OfferBook::Standing::Refused;
    const KindRow* const row = g_kinds.Find(file.kind);
    if (row && row->holds && row->holds(file.id)) return OfferBook::Standing::Here;
    return Store::Has(file.id, bytes) && !g_table.Missed(file.kind, file.id) ? OfferBook::Standing::Here
                                                                           : OfferBook::Standing::Absent;
}

// A named file joins the book when its kind could take it: an empty one, or one past the kind's largest, is never asked for.
void Book(uint8_t kind, const Id& id, uint32_t bytes) {
    const KindRow* const row = g_kinds.Find(kind);
    if (!row || bytes == 0 || bytes > row->largest) return;
    if (!g_book.Announced(kind, id, bytes)) Note(0, "a file named past the book's size");
}

// What the offer reads of the book and tells it (coop/content_policy/offer).
CP::offer::Listing ListNow(CP::Kind kind) {
    const OfferBook::Listing l = g_book.List(static_cast<uint8_t>(kind), &StandingOf);
    return CP::offer::Listing{l.count, l.bytes, l.onDisk};
}

uint32_t MarkNow() { return g_book.Mark(); }

uint32_t NamedOf(CP::Kind kind) { return g_book.Named(static_cast<uint8_t>(kind), &StandingOf); }
uint32_t PendingOf(CP::Kind kind) { return g_book.Pending(static_cast<uint8_t>(kind), &StandingOf); }
uint32_t UntoldOf(CP::Kind kind) { return g_book.Untold(static_cast<uint8_t>(kind), &StandingOf); }
void TellOf(CP::Kind kind) { g_book.Tell(static_cast<uint8_t>(kind), &StandingOf); }

// Every part of it only grows, so their sum moves when any does.
uint64_t BookRevision() {
    return static_cast<uint64_t>(g_book.Revision()) + g_table.StandingRevision() + Store::Revision() +
           (Store::Ready() ? 1 : 0);
}

void Answered(CP::Kind kind, bool yes, uint32_t upTo) {
    if (yes) g_book.Allow(static_cast<uint8_t>(kind), upTo);
    else g_book.Deny(static_cast<uint8_t>(kind));
    g_table.Wake();
}

// The host will not answer this slot's ask: it is told, so the ask ends (Source's INetChannel::DenyFile, inetchannel.h:48).
void SendDeny(int slot, uint8_t kind, const Id& id, DenyWhy why) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    coop::net::FileDenyPayload p{};
    static_assert(sizeof(p.id) == kIdBytes);
    p.kind = kind;
    std::memcpy(p.id, id.data(), id.size());
    p.why = static_cast<uint8_t>(why);
    s->SendReliableToSlot(static_cast<uint8_t>(slot), coop::net::ReliableKind::FileDeny, &p, sizeof(p));
}

Landed LandProduct(uint8_t kind, const Id& id, void* product) {
    const KindRow* const row = g_kinds.Find(kind);
    return row ? row->land(id, product) : Landed::Refuse;
}

// ---- the kept files (coop/content_store) ----

static_assert(static_cast<uint8_t>(FetchTable::ReadEnd::Product) == static_cast<uint8_t>(Store::Answer::Product) &&
                  static_cast<uint8_t>(FetchTable::ReadEnd::Miss) == static_cast<uint8_t>(Store::Answer::Miss) &&
                  static_cast<uint8_t>(FetchTable::ReadEnd::Refused) == static_cast<uint8_t>(Store::Answer::Refused),
              "a read ends as the store says");

// The row `content.keep` in bytes: off keeps none. A value that cannot be read is no bound at all, so a slip in the file
// deletes nothing.
std::optional<uint64_t> KeepBound() {
    std::string token;
    if (coop::config::ResolveFailClosed(coop::config_registry::rows::content_keep, token) !=
        coop::config::FailClosedRead::Value)
        return std::nullopt;
    if (token == "off") return 0;
    return static_cast<uint64_t>(std::strtoull(token.c_str(), nullptr, 10)) << 20;   // the row's megabytes
}

void OnKeepChanged() { Store::SetBound(KeepBound()); }

// The store's read of a kept file, judged there by the kind's own check. The table takes only registered kinds.
void ReadKept(uint64_t ticket, uint8_t kind, const Id& id, uint32_t bytes) {
    Store::Read(ticket, id, bytes, [check = g_kinds.Find(kind)->check](const Id& file, const uint8_t* data, size_t len) {
        Checked checked = check(file, data, len);
        return Store::Product{std::move(checked.product), checked.refusal};
    });
}

StoreGate StoreNow() {
    StoreGate store;
    store.ready = Store::Ready();
    store.revision = Store::Revision();
    store.has = &Store::Has;
    store.read = &ReadKept;
    return store;
}

void TakeReads() {
    Store::Done done;
    while (Store::TakeDone(done)) {
        g_join.lastDoneMs = coop::net::NowMs();
        if (done.answer == Store::Answer::Product) ++g_join.read;
        g_table.ReadDone(done.ticket, static_cast<FetchTable::ReadEnd>(done.answer), std::move(done.product.product),
                         done.product.refusal, g_join.lastDoneMs);
    }
}

// Once a connection, the first time the table has nothing left to do for what was wanted: how much came from this PC, how
// long after the first row the last read ended, and how much was downloaded.
void TellJoin() {
    if (g_join.said || g_join.firstRowMs == 0 || GatesNow().show == 0 || !g_table.Quiet()) return;
    g_join.said = true;
    uint32_t downloaded = 0;
    for (uint8_t k = 0; k < std::min<size_t>(CP::kKindCount, kMaxKinds); ++k) downloaded += g_table.CountsOf(k).landed;
    const uint64_t took = g_join.lastDoneMs > g_join.firstRowMs ? g_join.lastDoneMs - g_join.firstRowMs : 0;
    UE_LOGI("content_fetch: %u read in %llu ms, %u downloaded", static_cast<unsigned>(g_join.read),
            static_cast<unsigned long long>(took), static_cast<unsigned>(downloaded));
}

// ---- the host's side ----

Budget::ItemKey ItemOf(uint8_t kind, const Id& id) {
    Budget::ItemKey item{static_cast<uint16_t>(Budget::kFileFamily + kind), 0};
    std::memcpy(&item.key, id.data(), sizeof(item.key));
    return item;
}

bool StartStream(int slot, uint32_t epoch, uint8_t kind, const Id& id, const B::BytesPtr& bytes) {
    B::FileMeta meta;
    meta.kind = kind;
    std::memcpy(meta.id, id.data(), id.size());
    uint8_t wire[B::kMetaBytes];
    B::EncodeFileMeta(meta, wire);
    B::SendOptions opts;
    opts.onEnd = [slot, epoch, kind, id](B::Handle, const B::SendStatus& status) {
        g_serve.StreamEnded(slot, epoch, kind, id, status.state == B::SendState::Done, coop::net::NowMs());
    };
    return B::Send(slot, B::kTypeFile, wire, bytes, opts).Valid();
}

FetchServe::Calls HostCalls() {
    FetchServe::Calls calls;
    calls.known = [](uint8_t kind) { return g_kinds.Find(kind) != nullptr; };
    calls.sizeOf = [](uint8_t kind, const Id& id) -> uint32_t {
        const KindRow* const row = g_kinds.Find(kind);
        return row ? row->sizeOf(id) : 0;
    };
    calls.bytesOf = [](uint8_t kind, const Id& id) {
        const KindRow* const row = g_kinds.Find(kind);
        return row ? row->bytesOf(id) : B::BytesPtr{};
    };
    calls.readyOf = [](uint8_t kind, const Id& id) {
        const KindRow* const row = g_kinds.Find(kind);
        return row && row->readyOf ? row->readyOf(id) : Ready::Yes;
    };
    calls.deny = &SendDeny;
    calls.allows = [](uint64_t nowMs, int slot, uint8_t kind, const Id& id, size_t bytes) {
        return Budget::Allows(nowMs, ItemOf(kind, id), slot, bytes);
    };
    calls.spend = [](uint64_t nowMs, int slot, uint8_t kind, const Id& id, size_t bytes) {
        return Budget::Spend(nowMs, ItemOf(kind, id), slot, bytes, false);   // one peer's: the file is not busy for the others
    };
    calls.delivered = &Budget::Delivered;
    calls.start = &StartStream;
    return calls;
}

// ---- each tick ----

void TellEnds() {
    static std::vector<Event> events;   // game thread; kept so the steady state allocates nothing
    events.clear();
    g_table.Collect(events);
    for (const Event& e : events) {
        if (e.what == Told::Unasked) Note(0, e.rule);
        const KindRow* const row = g_kinds.Find(e.kind);
        if (row && row->told) row->told(e.what, e.id, e.rule);
    }
    uint8_t stopped = 0;
    while (g_table.TakeStopped(stopped))
        UE_LOGW("content_fetch: %u files of kind %u were refused -- the kind asks for nothing more on this connection",
                static_cast<unsigned>(FetchTable::kRefusedPerKind), static_cast<unsigned>(stopped));
    if (g_table.TakeBoundReached())
        UE_LOGW("content_fetch: custom content from this host reached %llu MB -- the rest is not downloaded",
                static_cast<unsigned long long>(FetchTable::kChargeBound >> 20));
}

void OnWorldChange() noexcept {
    g_table.WorldChange();
    g_serve.WorldChange();
    g_book.WorldChange();
    CP::offer::OnWorldChange();   // the host's word that its list is whole was about the rows now gone
    if (!g_join.said) g_join = {};   // the counts begin again, so the line's times do
    Publish();
}

}  // namespace

void Register(const KindRow& row) {
    if (!g_kinds.Set(row)) {
        UE_LOGE("content_fetch: kind %u did not register (taken, out of range, too large or incomplete)",
                static_cast<unsigned>(row.number));
        return;
    }
    g_table.SetKind(row.number, row.largest);
}

void Init() {
    static bool started = false;   // boot thread
    if (started) return;
    started = true;
    // The store drill's reds (never set in play).
    Store::DevBlind(coop::config::ResolveFlag(coop::config_registry::rows::content_red_store_blind));
    Store::DevSkipHash(coop::config::ResolveFlag(coop::config_registry::rows::content_red_store_hash_off));
    g_allowAll = coop::config::ResolveFlag(coop::config_registry::rows::content_allow_all);
    coop::config::Subscribe(coop::config_registry::rows::content_keep, &OnKeepChanged);
    Store::Start(coop::data_place::DownloadedDir(), KeepBound(), &coop::net::Sha256);
    if (const std::wstring left = coop::data_place::LeavingDownloaded(); !left.empty())
        Store::Empty(left, &coop::data_place::LeftDownloaded);
    CP::offer::RegisterBook(
        CP::offer::Book{&BookRevision, &Store::Ready, &NamedOf, &ListNow, &MarkNow, &PendingOf, &UntoldOf, &TellOf, &Answered});
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool installed = false;   // game thread: the subsystems' install pass comes every tick
    if (installed) return;
    installed = true;
    if (!B::RegisterType(B::FileSpec(&g_sink))) UE_LOGE("content_fetch: the File type did not register -- no file can cross");
    g_serve.SetCalls(HostCalls());
    // The picture drill's reds (never set in play), read here on the game thread before the net thread and the worker ask.
    g_table.SetWantcheckOff(coop::config::ResolveFlag(coop::config_registry::rows::picture_red_wantcheck_off));
    g_sink.SetIdcheckOff(coop::config::ResolveFlag(coop::config_registry::rows::picture_red_idcheck_off));
    g_serve.SetMuteDenials(coop::config::ResolveFlag(coop::config_registry::rows::picture_drill_no_deny));
    RunSelftest();
}

void Tick() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    const uint64_t now = coop::net::NowMs();
    TakeReads();
    TellEnds();
    if (s->role() == coop::net::Role::Host) g_serve.Tick(now);
    else if (s->connected()) g_table.Pump(now, GatesNow(), StoreNow(), &MayDownload, &SendWant);
    g_table.Land(GatesNow(), &LandProduct);
    if (s->role() != coop::net::Role::Host) CP::offer::Tick();   // the window, the line and the button follow the book
    TellJoin();
    Publish();
    g_tally.Flush(coop::net::RefusalTally::Clock::now());
}

void OnPeerLeft(int slot) { g_serve.PeerLeft(slot); }

void OnDisconnect() {
    g_table.Disconnect();
    g_serve.Disconnect();
    g_book.Clear();
    g_join = {};
    Publish();
}

void Need(uint8_t kind, const Id& id, uint32_t bytes) {
    const FetchTable::Needed needed = g_table.Need(kind, id, bytes);
    NoteWanted(needed);
    if (needed == FetchTable::Needed::Full) Note(0, "a file wanted past the table's size");
    if (needed == FetchTable::Needed::Oversize) Note(0, "a file announced empty or past its kind's largest");
}

void Named(uint8_t kind, const Id& id, uint32_t bytes) { Book(kind, id, bytes); }

void Announced(uint8_t kind, const Id& id, uint32_t bytes) {
    Book(kind, id, bytes);
    const FetchTable::Needed needed = g_table.Announced(kind, id, bytes);
    NoteWanted(needed);
    if (needed == FetchTable::Needed::Full) Note(0, "a file wanted past the table's size");
    if (needed == FetchTable::Needed::Oversize) Note(0, "a file announced empty or past its kind's largest");
}

void Forget(uint8_t kind, const Id& id) {
    g_book.Unnamed(kind, id);
    g_table.Forget(kind, id);
}
void RoomCame(uint8_t kind) { g_table.RoomCame(kind); }
bool Refused(uint8_t kind, const Id& id) { return g_table.Refused(kind, id); }
Counts CountsOf(uint8_t kind) { return g_table.CountsOf(kind); }
bool Quiet() { return g_table.Quiet(); }

void OnWant(int slot, uint8_t kind, const Id& id) {
    switch (g_serve.OnWant(slot, kind, id)) {
    case FetchServe::Answer::Duplicate:   Note(slot, "a second ask for a file already queued, or asked again, for this peer"); break;
    case FetchServe::Answer::QueueFull:   Note(slot, "an ask past the peer's queue"); break;
    case FetchServe::Answer::UnknownKind: Note(slot, "an ask for a file of a kind nobody registered"); break;
    case FetchServe::Answer::Denied:      Note(slot, "an ask for a file the host does not give out"); break;
    case FetchServe::Answer::Queued:
    case FetchServe::Answer::NotAPeer:    break;
    }
}

void OnDeny(uint8_t kind, const Id& id, DenyWhy why) {
    if (!g_table.Denied(kind, id, why, coop::net::NowMs())) Note(0, "a denial that finds no ask out");
}

void NoteWireRefusal(int senderSlot, const char* why) { Note(senderSlot, why); }

Tallies TalliesNow() {
    return Tallies{g_table.Waiting(), g_table.Outstanding(), g_table.WantsSent(), g_table.DenialsTaken(), g_serve.DenialsOwed()};
}

bool IsServing(uint8_t kind, const Id& id) { return g_serve.IsServing(kind, id); }

}  // namespace coop::content_fetch

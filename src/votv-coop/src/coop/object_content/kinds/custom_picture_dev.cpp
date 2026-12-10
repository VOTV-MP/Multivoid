// coop/object_content/kinds/custom_picture_dev.cpp -- see coop/object_content/kinds/custom_picture_dev.h. Reads of the kind's own
// tables for the [dev] picture drill, its event watcher, and the drill's four reds (the knobs that disable one client check each).

#include "coop/object_content/kinds/custom_picture_dev.h"

#include "custom_picture_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <algorithm>
#include <tuple>
#include <vector>

namespace coop::object_content::custom_picture::dev {
namespace {

static_assert(std::tuple_size<Id>::value == kIdBytes, "the drill's id is the kind's id");

bool ListOf(uint8_t list, names::List& out) {
    if (list >= ue_wrap::main_gamemode_pictures::kListCount) return false;
    out = static_cast<names::List>(list);
    return true;
}

Id ToDev(const custom_picture::Id& id) {
    Id out{};
    std::copy(id.begin(), id.end(), out.begin());
    return out;
}

custom_picture::Id FromDev(const Id& id) {
    custom_picture::Id out{};
    std::copy(id.begin(), id.end(), out.begin());
    return out;
}

void Fill(const names::Row& r, Row& out) {
    out.list = static_cast<uint8_t>(r.list);
    out.name = r.name;
    out.id = ToDev(r.id);
    out.bytes = r.bytes;
}

}  // namespace

namespace {
EventFn g_watcher = nullptr;
bool    g_haveEvicted = false;
Id      g_evictedId{};
bool    g_evictedReferenced = false;
}  // namespace

static_assert(kRowBound == names::kMaxRows && kHeldBound == store::kMaxHeld, "the drill holds the lane to the lane's own bounds");

void Arm(bool on) {
    g_drillArmed = on;
    g_haveEvicted = false;
    if (!on) g_watcher = nullptr;
}

void Watch(EventFn fn) { g_watcher = fn; }

void Emit(Event event, const char* what) {
    if (g_drillArmed && g_watcher) g_watcher(event, what);
}

void Evicted(const custom_picture::Id& id, bool referenced) {
    if (!g_drillArmed) return;
    g_haveEvicted = true;
    g_evictedId = ToDev(id);
    g_evictedReferenced = referenced;
    Emit(Event::Evicted, referenced ? "referenced" : "unreferenced");
}

bool LastEvicted(Id& out, bool& referenced) {
    if (!g_haveEvicted) return false;
    out = g_evictedId;
    referenced = g_evictedReferenced;
    return true;
}

size_t RowCount() { return names::Count(); }
size_t HeldCount() { return store::HeldCount(); }

std::wstring ForgedName(size_t k) { return L"mvforge_" + std::to_wstring(k) + L".png"; }

bool RowOf(uint8_t list, const std::wstring& name, Row& out) {
    names::List l = names::List::Posters;
    names::Row r;
    if (!ListOf(list, l) || !names::Find(l, name, r)) return false;
    Fill(r, out);
    return true;
}

bool RowAt(size_t index, Row& out) {
    const std::vector<names::Row>& rows = names::Rows();
    if (index >= rows.size()) return false;
    Fill(rows[index], out);
    return true;
}

bool Held(const Id& id) { return store::Has(FromDev(id)); }

void* HeldTexture(const Id& id) { return store::TextureOf(FromDev(id)); }

bool MvName(const Id& id, std::wstring& out) {
    ue_wrap::reflection::FName name{};
    if (!store::NameOf(FromDev(id), name)) return false;
    out = ue_wrap::reflection::ToString(name);
    return true;
}

size_t RepaintsQueued() { return gate::RepaintsQueued(); }

bool Gated(void* piece, std::wstring& name) { return gate::NameOf(piece, name); }

const char* LastGateDecision(void* piece) {
    switch (gate::LastDecisionOf(piece)) {
    case gate::Decision::Hide: return "hide";
    case gate::Decision::Cancel: return "cancel";
    case gate::Decision::Swap: return "swap";
    case gate::Decision::Run: return "run";
    case gate::Decision::None: break;
    }
    return "none";
}

size_t Outstanding() { return want::Count(); }
size_t Waiting() { return want::Queued(); }
uint32_t WantsSent() { return want::WantsSent(); }
uint32_t DenialsTaken() { return want::DenialsTaken(); }

bool Announced(uint8_t list, const std::wstring& name) {
    names::List l = names::List::Posters;
    return ListOf(list, l) && host::IsAnnounced(l, name);
}

bool AnnouncedId(uint8_t list, const std::wstring& name, Id& out) {
    names::List l = names::List::Posters;
    custom_picture::Id id{};
    if (!ListOf(list, l) || !host::IdOf(l, name, id)) return false;
    out = ToDev(id);
    return true;
}

uint32_t DenialsOwed() { return want::DenialsOwed(); }

}  // namespace coop::object_content::custom_picture::dev

namespace coop::object_content::custom_picture::red {

bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_red_gate_off);
    return s;
}

bool ReappendOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_red_reappend_off);
    return s;
}

bool IdcheckOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_red_idcheck_off);
    return s;
}

bool WantcheckOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_red_wantcheck_off);
    return s;
}

void Prime() {
    (void)GateOff();
    (void)ReappendOff();
    (void)IdcheckOff();
    (void)WantcheckOff();
}

}  // namespace coop::object_content::custom_picture::red

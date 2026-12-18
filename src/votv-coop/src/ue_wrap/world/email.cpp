// ue_wrap/world/email.cpp -- see ue_wrap/world/email.h.

#include "ue_wrap/world/email.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

#include <chrono>
#include <cstring>

namespace ue_wrap::email {
namespace {

namespace R  = ue_wrap::reflection;
namespace FT = ue_wrap::ftext_utils;

// Fstruct_email member offsets (struct stride 0x50; phase-2 impl RE SS3.2 --
// member names are GUID-mangled in the cooked struct, dump offsets
// authoritative per the door_box precedent).
constexpr int32_t kEmail_new      = 0x00;  // bool
constexpr int32_t kEmail_pfp      = 0x08;  // UTexture2D*
constexpr int32_t kEmail_username = 0x10;  // enum byte
constexpr int32_t kEmail_date     = 0x14;  // FIntVector (re-stamped by addEmail)
constexpr int32_t kEmail_topic    = 0x20;  // FText (0x18)
constexpr int32_t kEmail_text     = 0x38;  // FText (0x18)
constexpr int32_t kEmailStride    = 0x50;

struct TArrayView { uint8_t* data; int32_t num; int32_t max; };

int32_t g_offSaveSlot = -1;   // mainGamemode_C::saveSlot
int32_t g_offEmails = -1;     // saveSlot_C::emails
int32_t g_offLaptop = -1;     // mainGamemode_C::laptop (Uui_laptop_C*)
void* g_addEmailFn = nullptr; // mainGamemode_C::addEmail(Fstruct_email item)
void* g_delEmailFn = nullptr; // ui_laptop_C::delEmail(int32 Index)

// The text library addEmail's item is minted with: an instance, not a class, so it keeps its own 2 s pace (saved_signals'
// g_nameLib).
std::chrono::steady_clock::time_point g_nextTextLibTry{};
bool g_textLib = false;

class_ready::Group* g_group = nullptr;

// The game mode, the world-save container and the laptop widget are loaded, and again each time any is listed anew
// (class_ready), so what is read from the old class is read again. Refused when a member is missing: the lane stays off.
bool OnReady(void*, void* const* classes) {
    g_offSaveSlot = R::FindPropertyOffset(classes[0], L"saveSlot");
    g_offLaptop = R::FindPropertyOffset(classes[0], L"laptop");
    g_addEmailFn = R::FindFunction(classes[0], L"addEmail");
    g_offEmails = R::FindPropertyOffset(classes[1], L"emails");
    g_delEmailFn = R::FindFunction(classes[2], L"delEmail");
    if (g_offSaveSlot < 0 || g_offEmails < 0 || !g_addEmailFn || g_offLaptop < 0 || !g_delEmailFn) {
        UE_LOGW("ue_email: a member is missing (saveSlot=%d emails=%d addEmail=%d laptop=%d delEmail=%d) -- the lane stays "
                "off for this listing", g_offSaveSlot, g_offEmails, g_addEmailFn ? 1 : 0, g_offLaptop, g_delEmailFn ? 1 : 0);
        return false;
    }
    UE_LOGI("ue_email: resolved (saveSlot=0x%X emails=0x%X laptop=0x%X addEmail=yes delEmail=yes)",
            g_offSaveSlot, g_offEmails, g_offLaptop);
    return true;
}

void OnGone(void*) {
    g_offSaveSlot = g_offEmails = g_offLaptop = -1;
    g_addEmailFn = g_delEmailFn = nullptr;
}

void ResolvePass() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {L"mainGamemode_C", L"saveSlot_C", L"ui_laptop_C"};
        g_group = class_ready::Watch(kNames, 3, &OnReady, &OnGone, nullptr);
    }
    if (g_textLib) return;
    const auto now = std::chrono::steady_clock::now();
    if (now < g_nextTextLibTry) return;
    g_nextTextLibTry = now + std::chrono::seconds(2);
    g_textLib = FT::Resolved();
}

TArrayView* Emails() {
    void* gm = world_singleton::Gamemode();
    if (!gm || g_offSaveSlot < 0 || g_offEmails < 0) return nullptr;
    void* slot = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gm) + g_offSaveSlot);
    if (!slot || !R::IsLive(slot)) return nullptr;
    return reinterpret_cast<TArrayView*>(reinterpret_cast<uint8_t*>(slot) + g_offEmails);
}

}  // namespace

bool EnsureResolved() {
    ResolvePass();
    return class_ready::IsReady(g_group);
}

int32_t EmailCount() {
    TArrayView* a = Emails();
    if (!a) return -1;
    if (a->num < 0 || a->num > 4096) return -1;  // sanity
    return a->num;
}

bool ReadRow(int32_t index, Row& out) {
    TArrayView* a = Emails();
    if (!a || index < 0 || index >= a->num) return false;
    uint8_t* rp = a->data + static_cast<size_t>(index) * kEmailStride;
    out.username = *(rp + kEmail_username);
    out.pfpLeaf.clear();
    void* pfp = *reinterpret_cast<void**>(rp + kEmail_pfp);
    if (pfp && R::IsLive(pfp)) out.pfpLeaf = R::ToString(R::NameOf(pfp));
    out.topic = FT::FTextToString(rp + kEmail_topic);
    out.text  = FT::FTextToString(rp + kEmail_text);
    return true;
}

bool ReadRowKey(int32_t index, RowKey& out) {
    TArrayView* a = Emails();
    if (!a || index < 0 || index >= a->num) return false;
    const uint8_t* rp = a->data + static_cast<size_t>(index) * kEmailStride;
    std::memcpy(&out.topicData, rp + kEmail_topic, sizeof(out.topicData));
    std::memcpy(&out.textData, rp + kEmail_text, sizeof(out.textData));
    std::memcpy(&out.pfp, rp + kEmail_pfp, sizeof(out.pfp));
    std::memcpy(&out.dateX, rp + kEmail_date, sizeof(out.dateX));
    out.username = *(rp + kEmail_username);
    return true;
}

bool DelEmail(int32_t index) {
    TArrayView* a = Emails();
    if (!a || index < 0 || index >= a->num) return false;
    void* gm = world_singleton::Gamemode();
    if (!gm || g_offLaptop < 0 || !g_delEmailFn) return false;
    void* laptop = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gm) + g_offLaptop);
    if (!laptop || !R::IsLive(laptop)) return false;
    ue_wrap::ParamFrame f(g_delEmailFn);
    if (!f.valid()) return false;
    if (!f.Set(L"Index", index)) return false;
    return ue_wrap::Call(laptop, f);
}

RowApply AddEmail(const Row& row) {
    using Res = RowApplyResult;
    // The three the game cannot be asked yet: no world, the verb not found in it, or the text library
    // not found (until it is, every text fails, whatever the row holds).
    void* gm = world_singleton::Gamemode();
    if (!gm) return {Res::NotNow, "no gamemode"};
    if (!g_addEmailFn) return {Res::NotNow, "addEmail not resolved"};
    if (!g_textLib) return {Res::NotNow, "the text library not resolved"};
    // Every other failure is final for the row: the verb's layout and the text library are fixed for
    // the process, so what fails here fails on every try.
    ue_wrap::ParamFrame f(g_addEmailFn);
    if (!f.valid()) return {Res::Refused, "addEmail's parameter frame could not be built"};
    // Hand-build the 0x50 Fstruct_email in place inside the frame's `item`
    // param: new=true, pfp resolved-or-null, username byte, date zeroed
    // (addEmail re-stamps it from the synced daynightCycle clock), topic/text
    // minted FTexts (the +1 mint refs deliberately leak; the receiving
    // Array_Add deep-copies with proper refs -- ftext_utils doctrine).
    uint8_t item[kEmailStride] = {};
    item[kEmail_new] = 1;
    if (!row.pfpLeaf.empty()) {
        void* pfp = R::FindObject(row.pfpLeaf.c_str(), L"Texture2D");
        std::memcpy(item + kEmail_pfp, &pfp, sizeof(pfp));  // null-safe (empty brush)
    }
    item[kEmail_username] = row.username;
    if (!FT::MintFText(row.topic.c_str(), item + kEmail_topic) ||
        !FT::MintFText(row.text.c_str(), item + kEmail_text))
        return {Res::Refused, "a text could not be made an FText"};
    if (!f.SetRaw(L"item", item, kEmailStride)) return {Res::Refused, "the item parameter was refused"};
    if (!ue_wrap::Call(gm, f)) return {Res::Refused, "addEmail faulted"};
    return {Res::Applied, ""};
}

}  // namespace ue_wrap::email

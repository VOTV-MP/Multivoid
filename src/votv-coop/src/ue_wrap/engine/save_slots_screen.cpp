// ue_wrap/engine/save_slots_screen.cpp -- see ue_wrap/engine/save_slots_screen.h.

#include "ue_wrap/engine/save_slots_screen.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/bound_event.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/level_name.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <optional>
#include <string>

namespace ue_wrap::save_slots_screen {

namespace R = ue_wrap::reflection;

namespace {

// A UPROPERTY pointer field by name off a live object; null when the object or the field is missing.
void* PtrField(void* owner, const wchar_t* field) {
    if (!owner || !R::IsLive(owner)) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(owner), field);
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(owner) + off) : nullptr;
}

// The Play button's handler: the one bound-event stub whose name holds the K2Node number the game's Blueprint gave it
// (BndEvt__button_apply_K2Node_ComponentBoundEvent_9_OnButtonClickedEvent__DelegateSignature in the game's dump).
constexpr const wchar_t* kStubPrefix = L"BndEvt__";
constexpr const wchar_t* kStubNeedle = L"ComponentBoundEvent_9_OnButtonClickedEvent";
constexpr int32_t kSelfHitTestInvisible = 4;

}  // namespace

void* MainMenuScreen() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return nullptr;
    if (ue_wrap::engine::CurrentLevelName() != L"menu") return nullptr;
    void* const screen = PtrField(menu, L"umg_saveSlots");
    return screen && R::IsLive(screen) ? screen : nullptr;
}

std::wstring SelectedSlot(void* screen) {
    void* const row = PtrField(screen, L"selected");
    if (!row || !R::IsLive(row)) return {};
    const int32_t off = R::FindPropertyOffset(R::ClassOf(row), L"slotName");
    return off >= 0 ? ue_wrap::field_io::ReadFStringAt(row, off) : std::wstring();
}

PlayState ReadPlayState() {
    PlayState s;
    void* const gi = ue_wrap::world_singleton::GameInstance();
    if (!gi) return s;
    void* const cls = R::ClassOf(gi);
    const int32_t slotOff = R::FindPropertyOffset(cls, L"slotName");
    const int32_t saveOff = R::FindPropertyOffset(cls, L"save_gameInst");
    if (slotOff < 0 || saveOff < 0) return s;
    s.slotName = ue_wrap::field_io::ReadFStringAt(gi, slotOff);
    s.save = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(gi) + saveOff);
    s.read = true;
    return s;
}

bool VersionPanelOpen(void* screen, bool& read) {
    void* const panel = PtrField(screen, L"CanvasPanel_48");
    const std::optional<uint8_t> vis = panel ? ue_wrap::umg::WidgetVisibility(panel) : std::nullopt;
    read = vis.has_value();
    return vis && *vis == kSelfHitTestInvisible;
}

bool PressPlay(void* screen, std::string& why) {
    static std::wstring sStub;   // the class's one Play stub, kept once found
    if (sStub.empty()) {
        const ue_wrap::engine::BoundEventStub f = ue_wrap::engine::FindBoundEventStub(screen, kStubPrefix, kStubNeedle);
        if (f.matches != 1) {
            why = f.matches == 0 ? "the slot screen's Play stub was not found" : "more than one Play stub matched on the slot screen";
            UE_LOGW("save_slots_screen: %s (%d BndEvt stubs declared, %d matched)", why.c_str(), f.declared, f.matches);
            return false;
        }
        sStub = f.name;
    }
    if (!ue_wrap::engine::CallBoundEvent(screen, sStub.c_str())) {
        why = "the slot screen's Play stub could not be called";
        return false;
    }
    return true;
}

std::wstring NewSlotFullName(void* screen) {
    void* const box = PtrField(screen, L"ETB_slotName");
    void* const gi = ue_wrap::world_singleton::GameInstance();
    if (!box || !gi) return {};
    void* const fn = R::FindFunction(R::ClassOf(box), L"GetText");
    const int32_t modeOff = R::FindPropertyOffset(R::ClassOf(gi), L"gamemode");
    if (!fn || modeOff < 0) return {};
    ue_wrap::ParamFrame f(fn);
    uint8_t text[ue_wrap::ftext_utils::kFTextSize] = {};
    if (!f.valid() || !ue_wrap::Call(box, f) || !f.GetRaw(L"ReturnValue", text, static_cast<int32_t>(sizeof(text)))) return {};
    const std::wstring typed = ue_wrap::ftext_utils::FTextToString(text);
    std::wstring prefix;
    if (typed.empty() || !ue_wrap::engine::GetSavePrefix(*(static_cast<const uint8_t*>(gi) + modeOff), prefix)) return {};
    return prefix + typed;
}

void* LoadLevelWorldContext(const script_gate::Call& call) {
    if (!call.locals || !call.function) return nullptr;
    static int32_t sCtxOff = -1;
    if (sCtxOff < 0) sCtxOff = R::FindParamOffset(call.function, L"__WorldContext");
    return sCtxOff >= 0 ? *reinterpret_cast<void* const*>(call.locals + sCtxOff) : nullptr;
}

}  // namespace ue_wrap::save_slots_screen

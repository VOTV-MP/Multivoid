// ui/pause_players/pause_players_details.cpp -- the Players page's details column. See ui/pause_players/pause_players.h.
//
// Shown while a player is picked: their name, the connection, ping and skin, and "Their voice, for you": a volume and a mute
// that are the viewer's alone (voice_chat::SetSlotVolume, no host, no wire), and under them "Mute for everyone", the host's
// mute of chat and voice, for a viewer who holds that right. That check shows the roster row's flag and nothing else: a press
// opens the mute window or sends `unmute`, and the row repaints it when the host has changed it. On the viewer's own row it
// is "Your voice", with one check that mutes the microphone for everyone (voice_chat::SetMuted). The volume is the game's own settings row
// (uicomp_settingsSlot_C, its float-slider kind) made the way ui/mod_settings makes its rows, so it looks and sounds like the
// game's; its value box is collapsed, since a typed value moves the slider by SetValue, which broadcasts nothing, and the
// volume would never reach the voice. The page shows the percent in its own text.

#include "ui/pause_players/pause_players.h"

#include "coop/commands/command_sync.h"
#include "coop/moderation/moderation.h"
#include "coop/permissions/grants_core.h"
#include "coop/permissions/rights_lines.h"
#include "coop/permissions/rights_told.h"
#include "coop/player/skin_label.h"
#include "coop/session/local_grants.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "l10n/l10n.h"
#include "ui/link_format.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/moderation_window.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/pause_players/pause_players_cache.h"
#include "ui/pause_players/pause_players_kit.h"
#include "ui/pause_players/pause_players_pool.h"
#include "ui/pause_players/pause_players_rights.h"
#include "ui/pause_players/pause_players_state.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_click.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

namespace ui::pause_players::detail {
namespace {

namespace E   = ue_wrap::engine;
namespace U   = ue_wrap::umg;
namespace P   = ue_wrap::profile;
namespace R   = ue_wrap::reflection;
namespace FIO = ue_wrap::field_io;
namespace NS  = ui::native_screen;
namespace NR  = ui::native_screen_rows;
namespace WC  = ue_wrap::widget_click;
namespace M   = ui::pause_players::model;

namespace C   = ui::mod_settings::calls;

constexpr float kVolMax = 2.f;
// The same two values every row of ui/mod_settings carries: an FName no branch of the game's settings switches names, and an
// index no member of its settings has, so the game's own handler never writes its settings copy for this row.
constexpr const wchar_t* kSpecialCase = L"multivoid_setting";
constexpr int32_t kFreeIndex = -1;

struct Widgets {
    void* box = nullptr;
    void* title = nullptr;
    void* connection = nullptr;
    void* ping = nullptr;
    void* skin = nullptr;
    void* skinLabel = nullptr;     // says so while the skin cannot be worn here: the column has no room for another row
    void* buildBox = nullptr;      // "Multivoid": shown only while the picked player's build is unsigned
    void* build = nullptr;
    void* voiceHead = nullptr;     // the sub-head, the volume row (another player's only) and the mute row under it
    void* voiceHeadText = nullptr;
    void* volumeBox = nullptr;
    void* volumeRow = nullptr;
    void* slider = nullptr;
    void* valueBox = nullptr;      // the row's textbox_value, kept collapsed (see CollapseValueBox)
    void* percent = nullptr;
    void* muteBox = nullptr;
    void* muteLabel = nullptr;
    void* mute      = nullptr;   // the check button (the kit's)
    void* muteImage = nullptr;   // what SetCheck paints
    void* everyoneBox = nullptr;     // "Mute for everyone": its row, check button and picture
    void* everyone = nullptr;
    void* everyoneImage = nullptr;
    void* ownBox = nullptr;          // the guest's own row: what the host gave him or took
    void* ownText = nullptr;
    void* desc = nullptr;
};
Widgets g_w;
bool    g_rebinding = false;

// What the column's widgets hold now (ui/pause_players/pause_players_cache.h): a refresh writes a field only when it moved, and the volume row's
// slider, which costs the game's own `upd`, moves only when the picked slot or its volume did.
struct Held {
    int                         boxVis = -1;
    int                         voiceVis = -1;    // the sub-head and the mute row
    int                         volumeVis = -1;
    int                         checked = -1;
    int                         everyoneVis = -1;
    int                         everyoneChecked = -1;
    int                         ownVis = -1;
    int                         buildVis = -1;
    int                         slot = -1;
    float                       volume = -1.f;
    std::optional<std::wstring> title, connection, ping, skin, skinLabel, build, percent, voiceHead, muteLabel, own, desc;
};
Held g_held;

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// The paragraph that says what the "unsigned build" row means.
std::wstring BuildMeaning() {
    return Wide(l10n::T("This copy of the mod carries no signature of a Multivoid release. A build someone compiled "
                        "themselves looks the same. It says nothing about the player."));
}

unsigned g_volumeWrites = 0;  // the drill reads it: a rebind must never add to it

void WriteVolume(int slot, float v) {
    ++g_volumeWrites;
    coop::voice_chat::SetSlotVolume(slot, v);
}

float Round2(float v) { return std::round(v * 100.f) / 100.f; }

// The picked row of another real player, or null: a synthetic row has an inert voice, and the viewer's own is OwnVoice's.
const M::Entry* VoiceTarget() {
    const M::Entry* e = M::ByPlayerNo(M::PickedNo());
    return (e && !e->synthetic && !e->isLocal) ? e : nullptr;
}

// The viewer's own picked row while its microphone is open, or null: what there is to mute.
const M::Entry* OwnVoice() {
    const M::Entry* e = M::ByPlayerNo(M::PickedNo());
    return (e && e->isLocal && !e->voiceDisabled && !e->micMissing) ? e : nullptr;
}

// The picked row the viewer may mute for everyone: another real player, not the host, and the viewer holds the right.
const M::Entry* MuteTarget() {
    const M::Entry* e = VoiceTarget();
    return e && !e->isHost && coop::session::local_grants::Has(coop::permissions::grants::Projected::Mute) ? e : nullptr;
}

void ShowChecked(bool on) {
    if (g_held.checked == (on ? 1 : 0)) return;
    NR::SetCheck(g_w.muteImage, on);
    g_held.checked = on ? 1 : 0;
}

void ShowEveryoneChecked(bool on) {
    if (g_held.everyoneChecked == (on ? 1 : 0)) return;
    NR::SetCheck(g_w.everyoneImage, on);
    g_held.everyoneChecked = on ? 1 : 0;
}

void ShowVolume(float v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(v * 100.f)));
    cache::PutText(g_w.percent, g_held.percent, Wide(buf));
    ShowChecked(v <= 0.f);
}

// The slider already shows `v` when the player dragged it, and the card's mic word reads the volume ("muted for you"): the
// held volume follows the write, and the picked card is bound again.
void AfterWrite(int slot, float v) {
    g_held.slot = slot;
    g_held.volume = v;
    pool::RowList().RebindRank(M::PickedRank());
}

// The slider's own event: its value is the viewer's new volume for that slot, written only when it differs from the last
// written. A rebind moves the slider with SetValue, which does not broadcast, and the flag guards the same path.
void OnVolume(void*, void* params) {
    if (g_rebinding || !params || !page_state::PageShown()) return;
    const M::Entry* e = VoiceTarget();
    if (!e) return;
    const float v = std::clamp(Round2(*reinterpret_cast<const float*>(params)), 0.f, kVolMax);
    if (v != coop::voice_chat::SlotVolume(e->slot)) WriteVolume(e->slot, v);
    ShowVolume(v);
    AfterWrite(e->slot, v);
}

// Mute for me: derived from the volume, one truth. Pressed at a volume above 0 it remembers the volume and sets 0; at 0 it
// sets the remembered value (1.0 until remembered, never 0). On the own row the same check mutes the microphone, for everyone.
void OnMuteClicked(void*, void*) {
    if (!page_state::PageShown()) return;
    if (const M::Entry* own = OwnVoice()) {
        coop::voice_chat::SetMuted(!coop::voice_chat::Muted());
        M::ApplyMic(own->slot);
        DetailsRefresh();
        pool::RowList().RebindRank(M::PickedRank());
        return;
    }
    const M::Entry* e = VoiceTarget();
    if (!e) return;
    const float cur = coop::voice_chat::SlotVolume(e->slot);
    if (cur > 0.f) {
        M::RememberVolume(e->slot, cur);
        WriteVolume(e->slot, 0.f);
    } else {
        WriteVolume(e->slot, M::RememberedVolume(e->slot));
    }
    DetailsRefresh();
    pool::RowList().RebindRank(M::PickedRank());
}

// The host's block about the picked guest: absent for the viewer's own row and until the player's id is proved.
void ShowRightsBlock() {
    const M::Entry* e = M::ViewerIsHost() ? VoiceTarget() : nullptr;
    rights_block::Target target;
    if (e) target = {coop::moderation::ProvedIdOf(e->slot, e->playerNo), e->nick, e->playerNo};
    rights_block::Show(rights_block::Place::Seat, target.id.empty() ? nullptr : &target);
}

namespace RL = coop::permissions::rights;
namespace RT = coop::permissions::rights_told;

std::string Said(const char* format, const std::string& list) {
    char line[1024];
    return l10n::Fmt(line, sizeof(line), format, list.c_str()) < 0 ? std::string() : std::string(line);
}

// A guest's own row, from the bits he was sent: what the host gave him beyond the usual and what was taken, empty with
// neither.
std::string OwnRights() {
    uint32_t bits = 0;
    for (const RL::Line& line : RL::kLines)
        if (line.phrase && coop::session::local_grants::Has(line.bit)) bits |= RL::BitOf(line);
    const RL::Change c = RL::ChangeOf(RL::UsualBits(), bits);
    std::string out;
    if (c.given) out = Said(l10n::T("The host lets you: %s."), RT::Phrases(c.given));
    if (c.taken)
        out += (out.empty() ? "" : "\n") + Said(l10n::T("The host does not let you: %s."), RT::Phrases(c.taken));
    return out;
}

// The details' line about the acts on another player: which of them this viewer has, from the rights table, and which
// ask twice. The host reads the second sentence alone, since nobody gave him his.
std::string ActsNote(bool host) {
    namespace LG = coop::session::local_grants;
    using coop::permissions::grants::Projected;
    const char* const confirm = l10n::T("Ban and the crematorium ask to confirm.");
    if (host) return confirm;
    std::string acts;
    if (LG::Has(Projected::Tp)) RT::Append(acts, l10n::T("teleport to players"));
    for (const RL::Line& line : RL::kLines)
        if ((line.inRun || line.part == RL::Part::Moderation) && LG::Has(line.bit)) RT::Append(acts, l10n::T(line.phrase));
    if (acts.empty()) return {};
    std::string out = Said(l10n::T("The host lets you: %s."), acts);
    if (!LG::Has(Projected::Ban) && !LG::Has(Projected::Cremate)) return out;
    char both[1024];
    return l10n::Fmt(both, sizeof(both), l10n::T("%1$s %2$s"), out.c_str(), confirm) < 0 ? out : std::string(both);
}

// A press asks and paints nothing: the row's flag is the host's and repaints the check when it has changed.
void OnEveryoneClicked(void*, void*) {
    if (!page_state::PageShown()) return;
    const M::Entry* e = MuteTarget();
    if (!e) return;
    ShowReply(L"");
    DropArm();   // another press
    const std::string who = CommandWordOf(e->slot, e->playerNo);
    if (e->muted) {
        coop::command_sync::Submit("unmute " + who);
    } else {
        ui::moderation_window::Target t;
        t.kind = ui::moderation_window::Kind::Mute;
        t.who = who;
        t.nick = e->nick;
        ui::moderation_window::Open(t);
    }
    BandRefresh();
}

// The row's value box takes a typed number, and its commit moves the slider with SetValue, which does not broadcast: a typed volume
// would never reach the voice, so the box stays collapsed. The row shows it from beginCalc only (uicomp_settingsSlot.cpp:2246, the
// one SetVisibility in the class: visible for variableType 0 or 2), and beginCalc is also the row's Construct, which runs when the
// page's Slate tree is first built, after our build-time collapse. upd and the hover and commit handlers never touch the
// visibility, so one collapse after each upd we call keeps it down; the row's state cannot say "slider kind, box hidden".
void CollapseValueBox() {
    if (!dev::Red("valuebox")) E::SetWidgetVisibility(g_w.valueBox, 1);   // the drill's red: the row's own show stands
}

bool MakeVolumeRow(void* settings, void* col) {
    void* const row = ui::mod_settings::detail::CreateWidget(settings, L"uicomp_settingsSlot_C");
    void* const slider = row ? NS::DonorField(row, L"slider_v_flo") : nullptr;
    void* const valueBox = row ? NS::DonorField(row, L"textbox_value") : nullptr;
    if (!slider || !valueBox) {
        UE_LOGE("pause_players: the game's settings row did not build (row=%p slider=%p value box=%p)", row, slider, valueBox);
        return false;
    }
    const std::wstring name = Wide(l10n::T("Volume"));
    const std::wstring desc = Wide(l10n::T("Their volume, for you alone"));
    bool ok = FIO::WriteIntProperty(row, L"variableIndex", kFreeIndex) && FIO::WriteIntProperty(row, L"variableType", 2) &&
              FIO::WriteNameProperty(row, L"specialCase", kSpecialCase) && FIO::WriteObjectProperty(row, L"parent", settings) &&
              FIO::WriteTextProperty(row, L"name", name.c_str()) && FIO::WriteTextProperty(row, L"description", desc.c_str()) &&
              FIO::WriteIntProperty(row, L"min", 0) && FIO::WriteIntProperty(row, L"max", static_cast<int32_t>(kVolMax)) &&
              // decimals 2: the row's upd rounds to them, and 0 would snap the volume to 0, 1 or 2.
              FIO::WriteIntProperty(row, L"decimals", 2) &&
              C::SetFloat(slider, L"Slider", L"SetMinValue", L"InValue", 0.f) &&
              C::SetFloat(slider, L"Slider", L"SetMaxValue", L"InValue", kVolMax) && C::Void(row, nullptr, L"beginCalc");
    if (!ok) {
        UE_LOGE("pause_players: the volume row's fields could not be set");
        return false;
    }
    E::SetWidgetVisibility(valueBox, 1);
    void* const hb = NS::Spawn(L"HorizontalBox", col);
    if (!hb) return false;
    NS::AddHFill(hb, row, 1.f, NS::kFill, NS::kCenter);
    g_w.percent = NS::AddText(hb, L"100%", 12, NS::Value(), NS::kJustRight, 0.f);
    if (!g_w.percent) return false;
    NS::SetSlotPadding(NS::SlotOf(g_w.percent), P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 8.f, 0.f);
    if (void* s = U::AddChild(col, hb)) NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 2.f);
    if (!WC::BindDelegate(slider, L"OnValueChanged", &OnVolume)) {
        UE_LOGE("pause_players: the volume slider's change could not be bound");
        return false;
    }
    g_w.volumeBox = hb;
    g_w.volumeRow = row;
    g_w.slider = slider;
    g_w.valueBox = valueBox;
    return true;
}

}  // namespace

bool BuildDetails(void* menu, void* detailsBox, void* detailsColumn, void* donorBtn) {
    g_w = Widgets{};
    g_held = Held{};
    g_w.box = detailsBox;
    void* const settings = NS::DonorField(menu, L"umg_settings");
    if (!settings) {
        UE_LOGE("pause_players: the menu holds no umg_settings -- the details column is not built");
        return false;
    }
    void* const col = detailsColumn;
    void* titleFrame = nullptr;
    void* const titleHb = kit::FramedRow(col, NS::Black(), &titleFrame);
    g_w.title = titleHb ? NS::AddText(titleHb, L"", 16, NS::Text(), NS::kJustLeft, 1.f) : nullptr;
    void *b1, *b2, *b3;
    g_w.connection = kit::ValueRow(col, Wide(l10n::T("Connection")).c_str(), &b1);
    g_w.ping = kit::ValueRow(col, Wide(l10n::T("Ping")).c_str(), &b2);
    g_w.skin = kit::ValueRow(col, Wide(l10n::T("Skin")).c_str(), &b3, 1.f, &g_w.skinLabel);
    g_w.build = kit::ValueRow(col, Wide(l10n::T("Multivoid")).c_str(), &g_w.buildBox);
    void* headFrame = nullptr;
    void* const headHb = kit::FramedRow(col, NS::RowBg(), &headFrame);
    g_w.voiceHeadText = headHb ? NS::AddText(headHb, L"", 12, NS::Accent(), NS::kJustLeft, 1.f) : nullptr;
    if (!g_w.title || !g_w.connection || !g_w.ping || !g_w.skin || !g_w.skinLabel || !g_w.build ||
        !g_w.voiceHeadText) {
        UE_LOGE("pause_players: the details column did not build");
        return false;
    }
    E::SetWidgetVisibility(g_w.buildBox, 1);   // shown for an unsigned build alone
    g_held.buildVis = 1;
    g_w.voiceHead = headFrame;
    if (!MakeVolumeRow(settings, col)) return false;

    void* muteFrame = nullptr;
    void* const muteHb = kit::FramedRow(col, NS::RowBg(), &muteFrame);
    if (!muteHb) return false;
    NR::Row muteRow;
    muteRow.controls = muteHb;
    g_w.muteLabel = NS::AddText(muteHb, L"", 12, NS::Text(), NS::kJustLeft, 1.f);
    if (!g_w.muteLabel) return false;
    g_w.mute = NR::BuildCheckButton(muteRow, &g_w.muteImage);
    if (!g_w.mute || !WC::BindClicked(g_w.mute, &OnMuteClicked)) {
        UE_LOGE("pause_players: the mute toggle did not build or bind");
        return false;
    }
    g_w.muteBox = muteFrame;

    void* everyoneFrame = nullptr;
    void* const everyoneHb = kit::FramedRow(col, NS::RowBg(), &everyoneFrame);
    if (!everyoneHb || !NS::AddText(everyoneHb, Wide(l10n::T("Mute for everyone")).c_str(), 12, NS::Text(), NS::kJustLeft, 1.f))
        return false;
    NR::Row everyoneRow;
    everyoneRow.controls = everyoneHb;
    g_w.everyone = NR::BuildCheckButton(everyoneRow, &g_w.everyoneImage);
    if (!g_w.everyone || !WC::BindClicked(g_w.everyone, &OnEveryoneClicked)) {
        UE_LOGE("pause_players: the mute for everyone check did not build or bind");
        return false;
    }
    g_w.everyoneBox = everyoneFrame;

    void* ownFrame = nullptr;
    void* const ownHb = kit::FramedRow(col, NS::RowBg(), &ownFrame);
    g_w.ownText = ownHb ? NS::AddText(ownHb, L"", 12, NS::Text(), NS::kJustLeft, 1.f) : nullptr;
    if (!g_w.ownText) return false;
    U::SetAutoWrapText(g_w.ownText, true);
    E::SetWidgetVisibility(ownFrame, 1);
    g_w.ownBox = ownFrame;
    g_held.ownVis = 1;
    if (!rights_block::Build(rights_block::Place::Seat, col, donorBtn, &DetailsRefresh)) return false;

    // The description pane sits at the bottom: a spacer takes the rest of the column above it.
    void* const spacer = NS::Spawn(L"SizeBox", col);
    if (spacer) NS::AddVFill(col, spacer, 1.f, NS::kFill, NS::kFill);
    void* const pane = NS::AddFramedBox(col, NS::Black(), sizes::kRingPx);
    g_w.desc = pane ? NS::AddText(pane, L"", 12, NS::Value(), NS::kJustLeft, 0.f) : nullptr;
    if (!g_w.desc) return false;
    U::SetAutoWrapText(g_w.desc, true);
    NS::SetSlotPadding(NS::SlotOf(g_w.desc), P::off::UOverlaySlot_Padding, 8.f, 8.f, 8.f, 8.f);
    NS::AddVFill(col, pane, 0.f, NS::kFill, NS::kBottom);
    return true;
}

void DetailsRefresh() {
    if (!g_w.box) return;
    const M::Entry* e = M::ByPlayerNo(M::PickedNo());
    cache::PutVisible(g_w.box, g_held.boxVis, e ? 0 : 1);
    if (!e) return;
    cache::PutText(g_w.title, g_held.title, Wide(e->nick.c_str()));
    const bool noLink = e->link == coop::net::LinkKind::Local;
    cache::PutText(g_w.connection, g_held.connection, noLink ? std::wstring(L"-") : Wide(ui::link_format::LinkLabel(e->link)));
    char ping[16];
    ui::link_format::FormatPing(e->ping, e->link, ping, sizeof(ping));
    cache::PutText(g_w.ping, g_held.ping, noLink ? std::wstring(L"-") : Wide(ping));
    cache::PutText(g_w.skin, g_held.skin,
                   Wide(e->worn.empty() ? l10n::T("Default") : coop::skin_label::Of(e->worn).c_str()));
    cache::PutText(g_w.skinLabel, g_held.skinLabel,
                   Wide(e->notHere ? l10n::T("Skin (not installed)") : l10n::T("Skin")));
    const bool unsignedBuild = e->build == coop::roster_ledger::BuildMark::Unsigned;
    if (unsignedBuild) cache::PutText(g_w.build, g_held.build, Wide(l10n::T("unsigned build")));
    cache::PutVisible(g_w.buildBox, g_held.buildVis, unsignedBuild ? 0 : 1);
    ShowRightsBlock();

    const M::Entry* voice = VoiceTarget();
    const M::Entry* own = OwnVoice();
    const int vis = voice || own ? 0 : 1;
    if (g_held.voiceVis != vis) {
        E::SetWidgetVisibility(g_w.voiceHead, static_cast<uint8_t>(vis));
        E::SetWidgetVisibility(g_w.muteBox, static_cast<uint8_t>(vis));
        g_held.voiceVis = vis;
    }
    cache::PutVisible(g_w.volumeBox, g_held.volumeVis, voice ? 0 : 1);
    cache::PutText(g_w.voiceHeadText, g_held.voiceHead, Wide(own ? l10n::T("Your voice") : l10n::T("Their voice, for you")));
    cache::PutText(g_w.muteLabel, g_held.muteLabel, Wide(own ? l10n::T("Mute my microphone") : l10n::T("Mute for me")));
    if (own) ShowChecked(own->micMuted);
    const M::Entry* everyone = MuteTarget();
    cache::PutVisible(g_w.everyoneBox, g_held.everyoneVis, everyone ? 0 : 1);
    if (everyone) ShowEveryoneChecked(everyone->muted);
    if (voice) {
        const float v = coop::voice_chat::SlotVolume(voice->slot);
        // The slider moves when the picked slot or its volume did: SetValue and the game's `upd` are not free, and a ping
        // tick on the row has nothing to tell them. The drill's red moves it on every refresh, with a write.
        if (g_held.slot != voice->slot || g_held.volume != v || dev::Red("volume")) {
            // SetValue does not broadcast; the flag guards the path anyway.
            g_rebinding = true;
            C::SetFloat(g_w.slider, L"Slider", L"SetValue", L"InValue", v);
            C::Void(g_w.volumeRow, nullptr, L"upd");
            CollapseValueBox();
            g_rebinding = false;
            g_held.slot = voice->slot;
            g_held.volume = v;
            if (dev::Red("volume")) WriteVolume(voice->slot, v);   // the drill's red: a rebind writes
        }
        ShowVolume(v);
    }
    char text[320];
    // With "Mute for everyone" standing above, "the mute" would name that check too.
    if (everyone)
        l10n::Fmt(text, sizeof(text), l10n::T("The volume and \"Mute for me\" are yours alone: %s and the others hear no change."),
                  e->nick.c_str());
    else
        l10n::Fmt(text, sizeof(text), l10n::T("The volume and the mute are yours alone: %s and the others hear no change."),
                  e->nick.c_str());
    std::wstring body;
    if (voice) body = Wide(text);
    else if (own) body = Wide(l10n::T("While it is muted, nobody hears you. A key for it can be set in Settings, under Binds."));
    else if (e->micMissing) body = Wide(l10n::T("No microphone was found, so nobody hears you. Choose one in Settings > Multiplayer: Voice chat."));
    // One's own row has no button that acts on another player. A host's note stands while such a button is on screen.
    const bool host = M::ViewerIsHost();
    const std::string acts = !own && (!host || page_state::BandAnyShown()) ? ActsNote(host) : std::string();
    if (!acts.empty()) body = body.empty() ? Wide(acts.c_str()) : body + L"\n\n" + Wide(acts.c_str());
    const std::string mine = !host && e->isLocal ? OwnRights() : std::string();
    cache::PutText(g_w.ownText, g_held.own, Wide(mine.c_str()));
    cache::PutVisible(g_w.ownBox, g_held.ownVis, mine.empty() ? 1 : 0);
    const std::wstring note = rights_block::Note(rights_block::Place::Seat);
    if (!note.empty()) body = body.empty() ? note : body + L"\n\n" + note;
    // Last: what the "unsigned build" row above means.
    if (unsignedBuild) body = body.empty() ? BuildMeaning() : body + L"\n\n" + BuildMeaning();
    cache::PutText(g_w.desc, g_held.desc, body);
}

void* VolumeSliderNow() { return g_w.slider; }
void* MuteButtonNow() { return g_w.mute; }
unsigned VolumeWritesNow() { return g_volumeWrites; }
bool SliderValueNow(float& out) {
    return g_w.slider && ui::mod_settings::calls::GetFloat(g_w.slider, L"Slider", L"GetValue", out);
}

void VolumeStateNow(dev::VolumeView& out) {
    out.box = g_w.box;
    out.voiceHead = g_w.voiceHead;
    out.volumeBox = g_w.volumeBox;
    out.muteBox = g_w.muteBox;
    out.everyone = g_held.everyoneVis == 0 ? g_w.everyone : nullptr;
    out.row = g_w.volumeRow;
    out.slider = g_w.slider;
    out.valueBox = g_w.valueBox;
    const M::Entry* e = M::ByPlayerNo(M::PickedNo());
    out.haveEntry = e != nullptr;
    out.slot = e ? e->slot : -1;
    out.isLocal = e && e->isLocal;
    out.synthetic = e && e->synthetic;
    out.voiceTarget = VoiceTarget() != nullptr;
}

std::wstring OwnRightsNow() {
    std::wstring out;
    if (g_w.ownText) ui::mod_settings::calls::GetText(g_w.ownText, L"TextBlock", L"GetText", out);
    return out;
}

std::wstring DescNow() {
    std::wstring out;
    if (g_w.desc) ui::mod_settings::calls::GetText(g_w.desc, L"TextBlock", L"GetText", out);
    return out;
}

std::wstring SkinNow() {
    std::wstring out;
    if (g_w.skin) ui::mod_settings::calls::GetText(g_w.skin, L"TextBlock", L"GetText", out);
    return out;
}

bool BuildRowNow(dev::BuildRowView& out) {
    const M::Entry* e = M::ByPlayerNo(M::PickedNo());
    out.playerNo = e ? e->playerNo : 0;
    if (!e || !g_w.buildBox) return false;
    out.mark = e->build;
    out.row.clear();
    const std::optional<uint8_t> vis = U::WidgetVisibility(g_w.buildBox);
    if (!vis) return false;
    if (*vis != 1 && !ui::mod_settings::calls::GetText(g_w.build, L"TextBlock", L"GetText", out.row)) return false;
    out.help = DescNow().find(BuildMeaning()) != std::wstring::npos;
    return true;
}

bool NotHereNow() {
    std::wstring label;
    if (g_w.skinLabel) ui::mod_settings::calls::GetText(g_w.skinLabel, L"TextBlock", L"GetText", label);
    return label == Wide(l10n::T("Skin (not installed)"));
}

void ForgetDetails() {
    for (void* b : {g_w.mute, g_w.everyone, g_w.slider})
        if (b) WC::Unbind(b);
    rights_block::Forget(rights_block::Place::Seat);
    g_w = Widgets{};
    g_held = Held{};
    g_rebinding = false;
}

}  // namespace ui::pause_players::detail

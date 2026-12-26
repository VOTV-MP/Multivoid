// coop/dev/message_colours_drill.cpp -- see coop/dev/message_colours_drill.h.

#include "coop/dev/message_colours_drill.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/peer_action_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_skin.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/space_renderer.h"
#include "ue_wrap/world/email.h"
#include "ue_wrap/world/profile.h"
#include "ui/chat/chat_bar.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::message_colours_drill {
namespace {

namespace CD = ue_wrap::console_desk;
namespace CF = coop::chat_feed;
namespace CR = ::coop::config_registry;
namespace DC = coop::dev::drill_chat;
namespace HF = coop::hint_feed;
namespace PA = coop::peer_action_feed;
namespace RV = coop::rig_verdict;
namespace UE = ue_wrap::email;

constexpr const char* kTag = "msgcolours";
constexpr uint64_t kBoundMs = 60000;       // a wait with no event past this is INVALID, never a verdict
constexpr uint64_t kPollMs = 250;
constexpr int      kPicturePolls = 6;      // the lines are built and past their arrival ramp when the picture is taken
constexpr const wchar_t* kSubject = L"msgcolours secret subject";
constexpr const char*    kSubjectUtf8 = "msgcolours secret subject";

// The guest's words, each after the step it judged.
constexpr const char* kUp = "mc up";
constexpr const char* kSkinOff = "mc skin off ok";
constexpr const char* kRule = "mc rule ok";
constexpr const char* kSkinOn = "mc skin on ok";
constexpr const char* kMailHere = "mc mail here";
constexpr const char* kMail = "mc mail ok";
constexpr const char* kSignal = "mc signal ok";

enum class Step : uint8_t {
    Start,
    HostJoinLines, HostSkinOff, HostRule, HostSkinOn, HostMailMade, HostMailGone, HostSignal,
    SkinOff, Rule, SkinOn, MailHere, MailGone, Signal, RefusalChat, AllChat, PictureLive, OpenBar, PictureAll,
    Done,
};
constexpr const char* kStepNames[] = {
    "the start", "the guest in the world and the join lines", "the skin line held at the guest", "the rule line at the guest",
    "the skin line at the guest", "the email at the guest", "the email's line at the guest", "the signal's line at the guest",
    "the skin line held", "the rule line", "the skin line", "the host's email", "the deleted email's line", "the caught signal's line",
    "the answers in the chat", "every kind in the chat", "the live picture", "the chat open", "the open picture", "done",
};
static_assert(sizeof(kStepNames) / sizeof(kStepNames[0]) == static_cast<size_t>(Step::Done) + 1, "a name per step");

const CR::EnumRow* const kRows[] = {
    &CR::rows::ui_messages_joins,     &CR::rows::ui_messages_connecting, &CR::rows::ui_messages_skins,
    &CR::rows::ui_messages_shared_work, &CR::rows::ui_messages_host_rest, &CR::rows::ui_messages_rules,
    &CR::rows::ui_messages_cheats,    &CR::rows::ui_messages_answers};

Step          g_step = Step::Start;
uint64_t      g_boundFromMs = 0;
uint64_t      g_nextPollMs = 0;
int           g_polls = 0;
HF::KindTally g_base;            // the tally the step is judged against
std::string   g_signalName;      // HOST: the name of the signal it caught
bool          g_ruleSet = false, g_rowsSet = false, g_barOpen = false;

bool Armed() {
    static const bool on = coop::config::ResolveFlag(CR::rows::message_colours_drill);
    return on;
}

HF::KindTally Tally(HF::Kind k) { return HF::Read().byKind[static_cast<size_t>(k)]; }
uint64_t Said(const HF::KindTally& t) { return t.popup + t.chat + t.hidden + t.silenced; }

void Go(Step s) {
    g_step = s;
    g_boundFromMs = 0;
    g_polls = 0;
    UE_LOGI("msgcolours: next: %s", kStepNames[static_cast<size_t>(s)]);
}

void End(RV::Outcome o, const char* fmt, ...) {
    char why[360];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    if (g_ruleSet) coop::config::ResetServerRowForSession(CR::rows::chat_skin_changes.row);
    if (g_rowsSet)
        for (const CR::EnumRow* row : kRows) coop::config::ResetValue(*row);
    if (g_barOpen) ui::chat_bar::Close();
    g_ruleSet = g_rowsSet = g_barOpen = false;
    RV::Say(kTag, o, "%s", why);
    g_step = Step::Done;
}

void Bound() {
    const uint64_t now = ::GetTickCount64();
    if (!g_boundFromMs) g_boundFromMs = now;
    if (now - g_boundFromMs > kBoundMs)
        End(RV::Outcome::Invalid, "60 s with no event while waiting for %s", kStepNames[static_cast<size_t>(g_step)]);
}

// The newest chat line holding `words`: found, its colour, whether it has a coloured nick, whether it stays out of the history, its text.
struct Found {
    bool        found = false;
    uint32_t    rgb = 0;
    bool        nick = false;
    bool        passing = false;
    std::string text;
};
Found LineWith(std::string_view words) {
    Found out;
    CF::ForEachLine([&](const CF::LineView& v) {
        if (v.text.find(words) == std::string_view::npos) return;
        out = Found{true, v.bodyRgb, v.nickLen > 0, v.passing, std::string(v.text)};
    });
    return out;
}

// One line of `kind` went to `place` and nowhere else since g_base; in the chat it holds `words` in its kind's colour. False
// with the run ended.
bool Went(HF::Kind kind, HF::Place place, const char* what, std::string_view words) {
    const HF::KindTally t = Tally(kind);
    const uint64_t popup = t.popup - g_base.popup, chat = t.chat - g_base.chat, hidden = t.hidden - g_base.hidden,
                   silenced = t.silenced - g_base.silenced;
    if (popup != (place == HF::Place::Popup ? 1u : 0u) || chat != (place == HF::Place::Chat ? 1u : 0u) || hidden != 0 ||
        silenced != (place == HF::Place::Silenced ? 1u : 0u)) {
        End(RV::Outcome::Fail, "%s went to: popup %llu, chat %llu, hidden %llu, silenced %llu", what,
            static_cast<unsigned long long>(popup), static_cast<unsigned long long>(chat),
            static_cast<unsigned long long>(hidden), static_cast<unsigned long long>(silenced));
        return false;
    }
    if (place != HF::Place::Chat) return true;
    const Found line = LineWith(words);
    if (!line.found) {
        End(RV::Outcome::Fail, "%s was counted to the chat and no chat line holds its words", what);
        return false;
    }
    if (line.rgb != HF::ChatColourOf(kind)) {
        End(RV::Outcome::Fail, "%s stands in the chat in colour %06X, its kind's is %06X", what, line.rgb, HF::ChatColourOf(kind));
        return false;
    }
    UE_LOGI("msgcolours: %s is in the chat in %06X", what, line.rgb);
    return true;
}

// A shared-work line: in the chat, the nick marked, ending at its verb, `secret` in no line of the chat.
bool SharedWorkLine(const char* what, std::string_view verb, const std::string& secret) {
    if (!Went(HF::Kind::SharedWork, HF::Place::Chat, what, verb)) return false;
    const Found line = LineWith(verb);
    if (!line.nick || !line.text.ends_with(verb)) {
        End(RV::Outcome::Fail, "%s does not end at its verb, or its nick has no colour", what);
        return false;
    }
    if (!secret.empty() && LineWith(secret).found) {
        End(RV::Outcome::Fail, "%s: a chat line names what it was about", what);
        return false;
    }
    return true;
}

// The save's row with the drill's subject, -1 when there is none.
int32_t MailRow() {
    if (!UE::EnsureResolved()) return -1;
    for (int32_t i = UE::EmailCount() - 1; i >= 0; --i) {
        UE::Row row;
        if (UE::ReadRow(i, row) && row.topic == kSubject) return i;
    }
    return -1;
}

// ---- the host ----

// The desk's signal field written as a finished catch writes it, from a signal of the sky; the lane's detector announces it.
bool CatchSignal() {
    std::vector<ue_wrap::space_renderer::SignalRow> sky;
    if (!ue_wrap::space_renderer::ReadSignals(sky)) return false;
    for (const auto& from : sky) {
        if (from.objectName.empty() || from.objectName == L"None") continue;
        CD::CoordSignal sig;
        sig.x = 777001.f;
        sig.type = from.type;
        sig.strength = 1.f;
        sig.frequency = 1.f;
        sig.frequencySpread = sig.polaritySpread = 0.5f;
        sig.objectName = from.objectName;
        g_signalName = CF::ToUtf8(from.objectName);
        return CD::WriteCoordSignal(sig);
    }
    return false;
}

void HostTick(coop::net::Session& s) {
    switch (g_step) {
    case Step::Start:
        Go(Step::HostJoinLines);
        return;
    case Step::HostJoinLines:
        if (!s.IsSlotWorldReady(1)) return;   // the guest's boot is the rig's to watch
        if (!Said(Tally(HF::Kind::Join)) || !DC::SeenHas(kUp)) return Bound();
        g_base = {};
        if (!Went(HF::Kind::Join, HF::Place::Chat, "the guest's join line", " joined the game")) return;
        if (Tally(HF::Kind::Connecting).chat != 1 || Tally(HF::Kind::Connecting).popup != 0)
            return End(RV::Outcome::Fail, "the guest's connecting line was not one chat line");
        if (coop::config::ResolveFlag(CR::rows::chat_skin_changes))
            return End(RV::Outcome::Invalid, "chat.skin_changes is on at the start");
        drill_skin::AnnounceAnother(s);
        return Go(Step::HostSkinOff);
    case Step::HostSkinOff:
        if (!DC::SeenHas(kSkinOff)) return Bound();
        if (const Found word = LineWith(kSkinOff); word.found && word.rgb != 0)
            return End(RV::Outcome::Fail, "a player's own words stand in the chat in colour %06X", word.rgb);
        if (coop::config::SetForSession(CR::rows::chat_skin_changes, "1") == coop::config::SetResult::Refused)
            return End(RV::Outcome::Invalid, "the skin changes rule could not be set for this session");
        g_ruleSet = true;
        return Go(Step::HostRule);
    case Step::HostRule:
        if (!DC::SeenHas(kRule)) return Bound();
        drill_skin::AnnounceAnother(s);
        return Go(Step::HostSkinOn);
    case Step::HostSkinOn: {
        if (!DC::SeenHas(kSkinOn)) return Bound();
        UE::Row row;
        row.topic = kSubject;
        row.text = L"msgcolours";
        if (!UE::EnsureResolved() || UE::AddEmail(row).result != ue_wrap::RowApplyResult::Applied)
            return End(RV::Outcome::Invalid, "the host's email could not be added");
        return Go(Step::HostMailMade);
    }
    case Step::HostMailMade: {
        if (!DC::SeenHas(kMailHere)) return Bound();
        g_base = Tally(HF::Kind::SharedWork);
        const int32_t at = MailRow();
        if (at < 0 || !UE::DelEmail(at)) return End(RV::Outcome::Invalid, "the host's email could not be deleted");
        return Go(Step::HostMailGone);
    }
    case Step::HostMailGone:
        if (!DC::SeenHas(kMail) || Said(Tally(HF::Kind::SharedWork)) == Said(g_base)) return Bound();
        if (!SharedWorkLine("the deleted email's line at the host", " deleted an email", kSubjectUtf8)) return;
        g_base = Tally(HF::Kind::SharedWork);
        if (!CatchSignal()) return End(RV::Outcome::Invalid, "no signal of the sky to write to the desk");
        return Go(Step::HostSignal);
    case Step::HostSignal:
        if (!DC::SeenHas(kSignal) || Said(Tally(HF::Kind::SharedWork)) == Said(g_base)) return Bound();
        if (!SharedWorkLine("the caught signal's line at the host", " caught a signal", g_signalName)) return;
        UE_LOGI("msgcolours: HOST HALF DONE");
        return Go(Step::Done);
    default:
        return;
    }
}

// ---- the guest ----

// The places a guest's kinds have by default, the host's skin rule off by default among them.
bool DefaultsStand() {
    for (const HF::Kind k : {HF::Kind::Join, HF::Kind::Leave, HF::Kind::Connecting, HF::Kind::SharedWork, HF::Kind::HostRest,
                             HF::Kind::PlayerCheat})
        if (HF::PlaceNow(k) != HF::Place::Chat) return false;
    for (const HF::Kind k : {HF::Kind::RuleChange, HF::Kind::Refusal, HF::Kind::HostNotice, HF::Kind::Confirm, HF::Kind::Notice})
        if (HF::PlaceNow(k) != HF::Place::Popup) return false;
    return HF::PlaceNow(HF::Kind::Skin) == HF::Place::Silenced;
}

void Refuse() { PA::Announce(coop::players::Registry::Get().LocalPeerId(), PA::Action::OrderUnaffordable); }

// One line a kind as the game words it, over a player's own words, for the pictures.
void SayAll() {
    CF::Reset();
    const auto act = [](const char* nick, const char* rest, uint32_t argb, HF::Kind kind) {
        HF::Style st;
        st.peerAction = true;
        st.nickLen = static_cast<uint8_t>(std::string_view(nick).size());
        st.nickArgb = argb;
        HF::Say(std::string(nick) + rest, kind, st);
    };
    HF::Say("Joined Anna's game", HF::Kind::Notice);
    HF::Say("Vera is connecting to the game...", HF::Kind::Connecting);
    HF::Say("Vera joined the game", HF::Kind::Join);
    HF::Say("Oleg left the game", HF::Kind::Leave);
    HF::Say("Another program holds the game's port", HF::Kind::HostNotice);
    HF::Say("Anna changed skin to Kerfur", HF::Kind::Skin);
    act("Anna", " saved the game", 0xFFFFFFFFu, HF::Kind::HostRest);
    CF::PushAction("Anna: did you see the lights over the lake?", 0, 4, 0xFFFFFFFFu);
    act("Vera", " caught a signal", 0xFF66CCFFu, HF::Kind::SharedWork);
    HF::Say("Vera added 500 points", HF::Kind::PlayerCheat);
    HF::Say("Server setting changed: Voice range: 30 m.", HF::Kind::RuleChange);
    act("Oleg", " could not order: there were not enough credits", 0xFFFFB070u, HF::Kind::Refusal);
    HF::Say("Not ready yet, try again in a moment.", HF::Kind::Refusal);
    act("Oleg", " sold it for 40 points (the host's price)", 0xFFFFB070u, HF::Kind::Confirm);
}

void Picture(const wchar_t* file) {
    UE_LOGI("msgcolours: shot coop-screenshots/%ls %s", file, harness::screenshot::CaptureNamed(file) ? "written" : "NOT written");
}

void GuestTick() {
    switch (g_step) {
    case Step::Start:
        if (!coop::players::Registry::Get().Local() || !DefaultsStand()) return Bound();
        if (bool popups = false; !ue_wrap::profile::ReadSettingsEnablePopups(popups) || !popups)
            return End(RV::Outcome::Invalid, "the game's own popups setting is off here, or cannot be read");
        g_base = Tally(HF::Kind::Skin);
        DC::Say(kUp);
        return Go(Step::SkinOff);
    case Step::SkinOff:
        if (Said(Tally(HF::Kind::Skin)) == Said(g_base)) return Bound();
        if (!Went(HF::Kind::Skin, HF::Place::Silenced, "a skin line with the rule at its default", "")) return;
        g_base = Tally(HF::Kind::RuleChange);
        DC::Say(kSkinOff);
        return Go(Step::Rule);
    case Step::Rule:
        if (Said(Tally(HF::Kind::RuleChange)) == Said(g_base) || HF::PlaceNow(HF::Kind::Skin) != HF::Place::Chat) return Bound();
        if (!Went(HF::Kind::RuleChange, HF::Place::Popup, "the changed rule's line", "")) return;
        g_base = Tally(HF::Kind::Skin);
        DC::Say(kRule);
        return Go(Step::SkinOn);
    case Step::SkinOn:
        if (Said(Tally(HF::Kind::Skin)) == Said(g_base)) return Bound();
        if (!Went(HF::Kind::Skin, HF::Place::Chat, "a skin line with the rule on", " changed skin to ")) return;
        DC::Say(kSkinOn);
        return Go(Step::MailHere);
    case Step::MailHere:
        if (MailRow() < 0) return Bound();
        g_base = Tally(HF::Kind::SharedWork);
        DC::Say(kMailHere);
        return Go(Step::MailGone);
    case Step::MailGone:
        if (Said(Tally(HF::Kind::SharedWork)) == Said(g_base)) return Bound();
        if (!SharedWorkLine("the deleted email's line", " deleted an email", kSubjectUtf8)) return;
        g_base = Tally(HF::Kind::SharedWork);
        DC::Say(kMail);
        return Go(Step::Signal);
    case Step::Signal: {
        if (Said(Tally(HF::Kind::SharedWork)) == Said(g_base)) return Bound();
        CD::CoordSignal sig;
        const std::string name = CD::ReadCoordSignal(sig) ? CF::ToUtf8(sig.objectName) : std::string();
        if (name.empty()) return End(RV::Outcome::Invalid, "the guest's desk does not hold the caught signal");
        if (!SharedWorkLine("the caught signal's line", " caught a signal", name)) return;
        DC::Say(kSignal);
        g_base = Tally(HF::Kind::Refusal);
        Refuse();
        if (!Went(HF::Kind::Refusal, HF::Place::Popup, "a refusal", "")) return;
        g_rowsSet = true;
        coop::config::SetValue(CR::rows::ui_messages_answers, "chat");
        return Go(Step::RefusalChat);
    }
    case Step::RefusalChat:
        if (HF::PlaceNow(HF::Kind::Refusal) != HF::Place::Chat) return Bound();
        g_base = Tally(HF::Kind::Refusal);
        Refuse();
        if (!Went(HF::Kind::Refusal, HF::Place::Chat, "a refusal with the answers in the chat", " could not order")) return;
        coop::config::SetValue(CR::rows::ui_messages_rules, "chat");
        return Go(Step::AllChat);
    case Step::AllChat:
        for (size_t i = 0; i < static_cast<size_t>(HF::Kind::kCount); ++i)
            if (HF::PlaceNow(static_cast<HF::Kind>(i)) != HF::Place::Chat) return Bound();
        SayAll();
        if (const Found cheat = LineWith("added 500 points"), refusal = LineWith("Not ready yet");
            !cheat.found || cheat.passing || !refusal.found || !refusal.passing)
            return End(RV::Outcome::Fail, "a cheat's line does not stay in the chat's history, or a refusal that names nobody does");
        return Go(Step::PictureLive);
    case Step::PictureLive:
        if (++g_polls < kPicturePolls) return;
        Picture(L"msgcolours-live.png");
        ui::chat_bar::Open();
        g_barOpen = true;
        return Go(Step::OpenBar);
    case Step::OpenBar:
        if (!ui::chat_bar::IsOpen()) return Bound();
        return Go(Step::PictureAll);
    case Step::PictureAll:
        if (++g_polls < kPicturePolls) return;
        Picture(L"msgcolours-all.png");
        return End(RV::Outcome::Pass, "each line went where its kind goes by default, in its colour, and named no subject and no signal");
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!Armed() || g_step == Step::Done || !s) return;
    const bool host = s->role() == coop::net::Role::Host;
    if (host ? !s->running() : !s->connected()) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextPollMs) return;
    g_nextPollMs = now + kPollMs;
    DC::SeenHas(kUp);   // the first read starts the record of the rows this peer sees
    if (host) HostTick(*s);
    else GuestTick();
}

void OnSessionEnd() {
    if (!Armed() || g_step == Step::Start || g_step == Step::Done) return;
    End(RV::Outcome::Invalid, "the session ended before the verdict");
}

}  // namespace coop::dev::message_colours_drill

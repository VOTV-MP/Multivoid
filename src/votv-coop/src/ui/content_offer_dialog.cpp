// ui/content_offer_dialog.cpp -- see ui/content_offer_dialog.h.

#include "ui/content_offer_dialog.h"

#include "coop/content_policy/offer_prompt.h"
#include "coop/dev/native_dialog_drill.h"                // the drill's red-arm seam
#include "coop/custom_picture/custom_picture.h"   // the ceilings the tooltip says
#include "l10n/l10n.h"
#include "ui/native_dialog.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace ui::content_offer_dialog {

using coop::content_policy::kKindCount;
using coop::content_policy::server_memory::Answer;
namespace offer_prompt = coop::content_policy::offer_prompt;
namespace ND = ui::native_dialog;

namespace {

const std::string kTag = "content_offer";

// The ticks and the Remember box, game thread: reset when a new Arm's token is seen, kept across a dialog the game took away
// unanswered. A kind's tick starts set unless the answer in force for it is No; Remember starts set only where every kind
// offered has a yes to all of the host's files.
struct Choices {
    uint64_t token = 0;
    bool     ticked[kKindCount] = {};
    bool     remember = false;
};
Choices g_choices;

// A picture's (?) line: the ceilings the store keeps.
std::string PicturesHelp() {
    char text[320];
    const std::string most = coop::content_policy::offer::BytesText(coop::custom_picture::kMaxPictureBytes);
    l10n::Fmt(text, sizeof(text),
              l10n::T("These are the host's own files. At most %1$llu pictures are taken, each of at most %2$s. "
                      "One added later is downloaded by itself only with Remember."),
              static_cast<unsigned long long>(coop::custom_picture::kMaxHeldPictures), most.c_str());
    return text;
}

// What each kind is called in the window and what its (?) says, in Kind order. A kind added to content_kind.h does not
// build until it has both, so a remembered server's window names a new kind in its own words.
struct KindText {
    const char* label;
    std::string (*help)();
};
constexpr KindText kKindText[] = {
    {L10N_MARK("Pictures (posters, rugs, flags, paintings)"), &PicturesHelp},
};
static_assert(sizeof(kKindText) / sizeof(kKindText[0]) == kKindCount, "every content kind needs its label and its (?) text");

// The (?) of the server line: why a nick is not an identity, and the key's first 8 hex that is.
std::string IdentityHelp(const offer_prompt::Snapshot& snap) {
    char tip[320];
    const std::string first8 = snap.hostKey.size() >= 12 ? snap.hostKey.substr(4, 8) : std::string();
    if (first8.empty())
        std::snprintf(tip, sizeof(tip), "%s", l10n::T("This server's identity is not known, so an answer cannot be remembered."));
    else
        l10n::Fmt(tip, sizeof(tip),
                  l10n::T("A name can be claimed by anyone. This server's key starts with %1$s, and no other "
                          "server can present it."),
                  first8.c_str());
    return tip;
}

// An answer: Download says Yes for each ticked kind and No for the rest, Not now says No for all. Both carry the
// Remember box, and the snapshot the dialog was built from, whose token the policy checks.
void PostChoices(const offer_prompt::Snapshot& snap, bool download) {
    Answer choices[kKindCount] = {};
    for (size_t i = 0; i < kKindCount; ++i)
        if (snap.present[i]) choices[i] = (download && g_choices.ticked[i]) ? Answer::Yes : Answer::No;
    offer_prompt::PostAnswer(snap, choices, g_choices.remember);
}

void Sync();

// The game took the dialog away unanswered (a level travel, the menu going): the question is still owed, so ask it again. A
// dialog the kit could not show is not asked again: the same failure would come back at once.
void OnDropped(ND::Dropped why) {
    if (why == ND::Dropped::Taken && offer_prompt::IsOpen()) Sync();
}

// A kind's row: what it is called, how many of its files the host names, and what is downloaded of them.
void KindLine(char (&line)[200], const char* label, const coop::content_policy::offer::Listing& l) {
    const unsigned long long count = l.count;
    const unsigned long long fetched = l.count - l.onDisk;
    if (fetched == 0) {
        l10n::Fmt(line, sizeof(line), l10n::T("%1$s: all %2$llu on this PC, nothing to download"), label, count);
        return;
    }
    const std::string size = coop::content_policy::offer::BytesText(l.bytes);
    if (l.onDisk == 0)
        l10n::Fmt(line, sizeof(line),
                  l10n::Tn("%1$s: %2$llu file to download, %3$s", "%1$s: %2$llu files to download, %3$s", l.count), label,
                  count, size.c_str());
    else
        l10n::Fmt(line, sizeof(line), l10n::T("%1$s: %2$llu to download, %3$s (%4$llu more on this PC)"), label, fetched,
                  size.c_str(), static_cast<unsigned long long>(l.onDisk));
}

ND::Spec Compose(const offer_prompt::Snapshot& snap) {
    ND::Spec spec;
    spec.tag = kTag;
    spec.title = l10n::T("This server has custom content");
    // A download is consent: a stray Enter must not give it. Escape is the left button. The native_dialog_drill's red arm
    // leaves Enter on, as the kit's default has it, so the drill's Enter check must fail.
    spec.enterAnswers = coop::dev::native_dialog_drill::Disabled(coop::dev::native_dialog_drill::Fix::OfferEnter);
    // The nick is a stranger's text, and the kit shows it as a literal (an FText), so a `%` or markup in it means nothing.
    spec.body.push_back({std::string(l10n::T("Server:")) + " " + snap.nick, ND::Tone::Body, IdentityHelp(snap)});
    spec.body.push_back({l10n::T("Nothing is downloaded until you choose. These are the server's own files."), ND::Tone::Detail, {}});

    bool fetches = false;   // a yes to the window downloads something
    for (size_t i = 0; i < kKindCount; ++i) {
        if (!snap.present[i]) continue;
        const KindText& kt = kKindText[static_cast<size_t>(snap.entry[i].kind)];
        char line[200];
        KindLine(line, l10n::T(kt.label), snap.entry[i].listing);
        fetches = fetches || snap.entry[i].listing.count != snap.entry[i].listing.onDisk;
        ND::Check check;
        check.label = line;
        check.help = kt.help();
        check.on = g_choices.ticked[i];
        check.onToggle = [i](bool on) { g_choices.ticked[i] = on; };
        spec.checks.push_back(std::move(check));
    }
    ND::Check remember;
    remember.label = l10n::T("Remember, also for what the host adds later");
    remember.help = l10n::T("Kept in content_servers.txt in the game folder, under this server's key. Change it any time: "
                            "Custom content on the Players page, or Remembered servers in Settings.");
    remember.on = g_choices.remember;
    remember.bar = true;    // the game's check row: one framed band at the window's bottom
    remember.onToggle = [](bool on) { g_choices.remember = on; };
    spec.checks.push_back(std::move(remember));

    // The first window's left button answers No; a reopened window's only leaves it.
    ND::Button left;
    left.role = ND::Role::Back;
    if (snap.reopened) {
        left.label = l10n::T("Back");
        // The native_dialog_drill's red arm: Back here answers No, as the first window's left button does.
        if (coop::dev::native_dialog_drill::Disabled(coop::dev::native_dialog_drill::Fix::ReopenAnswers))
            left.onClick = [snap] { PostChoices(snap, false); };
        else
            left.onClick = [snap] { offer_prompt::Leave(snap); };
    } else {
        left.label = l10n::T("Not now");
        left.onClick = [snap] { PostChoices(snap, false); };
    }
    ND::Button download;
    download.label = fetches ? l10n::T("Download") : l10n::T("Show");
    download.role = ND::Role::Confirm;
    download.onClick = [snap] { PostChoices(snap, true); };
    spec.buttons.push_back(std::move(left));
    spec.buttons.push_back(std::move(download));
    spec.onDropped = &OnDropped;
    return spec;
}

// A new Arm is a new window: the ticks and the Remember box start over.
void Start(const offer_prompt::Snapshot& snap) {
    g_choices = Choices{};
    g_choices.token = snap.token;
    bool offered = false, lasting = true;
    for (size_t i = 0; i < kKindCount; ++i) {
        if (!snap.present[i]) continue;
        offered = true;
        lasting = lasting && snap.entry[i].lasting;
        g_choices.ticked[i] = snap.entry[i].inForce != Answer::No;
    }
    g_choices.remember = offered && lasting;
}

// Game thread: bring the dialog in line with the model. Open replaces a dialog of the same tag.
void Sync() {
    offer_prompt::Snapshot snap;
    if (!offer_prompt::Read(snap)) {
        ND::Close(kTag);
        return;
    }
    if (g_choices.token != snap.token) Start(snap);
    ND::Open(Compose(snap));
}

}  // namespace

void Init() { offer_prompt::SetChangeListener(&Sync); }

}  // namespace ui::content_offer_dialog

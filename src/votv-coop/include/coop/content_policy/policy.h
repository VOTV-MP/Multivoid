// coop/content_policy/policy.h -- what THIS client takes of the custom content a host offers: two gates per kind, kept
// apart as Source keeps a download and a display (cl_spraydisable, read at draw time,
// reference/source-sdk-2013/src/game/client/c_te_playerdecal.cpp:208) and as MTA does
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientSound.cpp:143 and :757):
//   DownloadsOf(kind)  which files a Want may go out for: none, those a window listed, or all
//   MayShow(kind)      may a held picture be shown
// Each is one atomic load. The game thread recomputes both on every event that can change them: the content.custom row
// (a set, a reset, the ini), the connect to a host (its proved key read), a disconnect, and an answer. A client under
// `ask` shows only on a yes for THIS host, given this session (which governs it) or else remembered (server_memory), and
// downloads all of the host's files on a yes it remembers, else those the window listed; `all` downloads all; `cached`
// shows what is held and downloads nothing; `off` and a value the row cannot read (fail-closed) do neither.

#pragma once

#include "coop/content_policy/answer_rule.h"
#include "coop/content_policy/content_kind.h"
#include "coop/content_policy/server_memory.h"

#include <string>

namespace coop::content_policy {

// Which of a kind's files may be downloaded. Listed: those a window showed and the player said yes to.
enum class Downloads : uint8_t { None, Listed, All };

// Until the first resolve, and for a process that is not a connected client, nothing is downloaded or shown: a host and a
// solo player do not apply the policy (its world's content is what it loaded and accepted) and never ask a gate, and a
// client's stay shut from boot until the connect edge has read its host's key.
// Consumers never read the row: a Want asks DownloadsOf, a paint asks MayShow, and a consumer that must act on a change
// (bump a generation, repaint) registers with OnChange.
Downloads DownloadsOf(Kind kind);
bool MayShow(Kind kind);

// Called on the game thread after an effective change of DownloadsOf or MayShow for `kind`, in registration order. The
// list only grows (a registration is never removed), and a function registers once, at boot, game thread.
void OnChange(void (*onChange)(Kind));

// Boot, game thread, before any session: reads the remembered servers, subscribes the content.custom row, runs the
// selftest and resolves the row once.
void Init();

// The game thread, on the client's connect edge to the host (its proof of identity is done): this process is a client
// now, and the host's key is read. A disconnect (the aggregate teardown) is the reverse: the key and every session
// answer go, and the gates are shut again.
void OnClientConnected();
void OnDisconnect();

// content.custom as the policy reads it. Closed is a value the row refused or an ini it could not read: nothing is
// fetched and nothing shown, which is what a fail-closed row governs. Any thread.
enum class Mode : uint8_t { Ask, All, Cached, Off, Closed };
Mode CurrentMode();

// Forget every remembered server (Settings > Multiplayer: Custom content, Remembered servers; game thread): the file is
// rewritten empty and the gates recomputed, so a remembered yes stops applying at once, and a yes of this session that
// ticked Remember covers from then on what its window listed alone.
void ForgetRemembered();

// What the offer asks: this process is a client and content.custom is `ask` (any thread); the host's proved key ("" when
// none) and whether this host has no answer for a kind, neither remembered nor given this session (game thread).
bool Asking();
std::string HostKey();
bool Unasked(Kind kind);
// Whether the answer in force is a yes to every file the host names: a remembered one, or this session's with Remember
// ticked. Game thread.
bool LastingYes(Kind kind);
// Whether the kind's answer was kept: a remembered one, or this session's given with Remember ticked. Game thread.
bool Kept(Kind kind);

// The answer in force for this host and kind: this session's, else the remembered one; Unasked when there is neither.
// Game thread.
server_memory::Answer AnswerInForce(Kind kind);

// The window's click (game thread), applied per kind by answer_rule; what it keeps is written to server_memory under the
// host's key, and a yes given with Remember covers every file the host names whether or not the file could be written.
// `upTo` is the window's mark: a yes lets what it listed be downloaded, a no lets nothing of the kind. False, and nothing
// changed, when `hostKey` is not the host connected now (a reconnect between the window and the click).
bool ApplyAnswer(const std::string& hostKey, const std::string& nick, const answer_rule::Click& click, uint32_t upTo);

// The un-gated boot selftest of the truth table and the publish step. Once per process; a later call returns the first
// verdict silently.
bool RunSelftest();

}  // namespace coop::content_policy

// coop/content_policy/policy.h -- what THIS client takes of the custom content a host offers: two gates per kind, kept
// apart as Source keeps a download and a display (cl_spraydisable, read at draw time,
// reference/source-sdk-2013/src/game/client/c_te_playerdecal.cpp:208) and as MTA does
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientSound.cpp:143 and :757):
//   MayFetch(kind)  may a Want go out
//   MayShow(kind)   may a held picture be shown
// Each is one atomic load. The game thread recomputes both on every event that can change them: the content.custom row
// (a set, a reset, the ini), the connect to a host (its proved key read), a disconnect, and an answer. A client under
// `ask` fetches and shows only on a yes for THIS host, given this session (which governs it) or else remembered
// (server_memory); `cached` shows what is held and fetches nothing; `off` and a value the row cannot read (fail-closed)
// do neither.

#pragma once

#include "coop/content_policy/content_kind.h"

namespace coop::content_policy {

// Until the first resolve, and for a client the gates have not yet read, both are false. A host and a solo player do
// not apply the policy: its world's content is what it loaded and accepted, and hiding it would make one player's
// display setting change the shared world, so its gates are open.
// Consumers never read the row: a Want asks MayFetch, a paint asks MayShow, and a consumer that must act on a change
// (bump a generation, repaint) registers with OnChange.
bool MayFetch(Kind kind);
bool MayShow(Kind kind);

// Called on the game thread after an effective change of MayFetch or MayShow for `kind`, in registration order. The
// list only grows (a registration is never removed), and a function registers once, at boot, game thread.
void OnChange(void (*onChange)(Kind));

// Boot, game thread, before any session: reads the remembered servers, subscribes the content.custom row, runs the
// selftest and resolves the row once.
void Init();

// The game thread, on the client's connect edge to the host (its proof of identity is done): this process is a client
// now, and the host's key is read. A disconnect (the aggregate teardown) is the reverse: the key and every session
// answer go, and the gates open again for a process that serves its own content.
void OnClientConnected();
void OnDisconnect();

// The un-gated boot selftest of the truth table and the publish step. Once per process; a later call returns the first
// verdict silently.
bool RunSelftest();

}  // namespace coop::content_policy

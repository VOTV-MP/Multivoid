// coop/props/joint_sync_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the joint lane's files share.
// joint_sync.cpp holds the watches, the client's asks, the host's words and a client's copies of them;
// joint_sync_judge.cpp the host's judge of a client's asks. Game thread only.

#pragma once

#include "coop/net/protocol.h"
#include "coop/props/joint_sync.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::joint_sync::detail {

namespace N = coop::net;
namespace R = ue_wrap::reflection;

extern N::Session* g_session;
extern bool g_applying;   // a weld, a strut, a tie or a point this lane runs
extern Counts g_counts;

bool IsHost();
bool IsClient();

template <class T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

constexpr const wchar_t* kMakerClass = L"prop_gstMaker_C";
constexpr const wchar_t* kBottleClass = L"prop_glue_C";

// A prop's eid, 0 for anything else (the level, a creature, a building piece).
uint32_t PropEid(void* a);
// The live prop an eid names here, null for none.
void* Prop(uint32_t eid);
// A place in a prop's frame within the bound a prop's own frame allows, finite.
bool RelValid(const float (&rel)[3]);

// The [dev] reds of the joint drill (coop/config/config_registry_rows_dev_joint.inc), each read once.
bool WeldAskOff();
bool WeldBornOff();
bool GstAskOff();
bool GstTieOff();
bool GlueBornOff();
bool GlueTickOff();
bool GlueAskOff();
bool JoinOff();
bool JudgeOff();

// ---- joint_sync.cpp: the host's makings ----

// HOST: a weld of the two props at the ask's places, made as the welder makes one; null when a prop is not here or
// the weld refused itself.
void* HostWeld(const N::WeldAskPayload& p);
// HOST: a weld its world made, given its key and sent to every peer (`asker` 0xFF for the host's own).
void SendWeld(void* weld, const N::WeldBornPayload& p);
// HOST: a strut made as the strut maker's release makes one; false when the spawn did not stand.
bool HostStrut(const N::GstAskPayload& p);
// HOST: a glue point on a prop, made and sent to every peer; false when the prop is not here or the point did not stand.
bool HostGlue(const N::GlueBornPayload& p);

// ---- joint_sync_judge.cpp ----

// HOST: a client's ask, its fields checked, queued behind the sender's others.
void QueueWeld(uint8_t slot, const N::WeldAskPayload& p);
void QueueGst(uint8_t slot, const N::GstAskPayload& p);
void QueueGlue(uint8_t slot, const N::GlueBornPayload& p);
// HOST: a refusal at the door, before any queue (a field out of range).
void RefuseAtDoor(uint8_t slot, Why why);
// HOST: each sender's queue head served. Once a frame.
void JudgeTick();
// HOST: the asks waiting in every sender's queues.
uint32_t Queued();

}  // namespace coop::joint_sync::detail

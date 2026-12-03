// coop/props/joint_sync.h -- a weld, a strut and a glue point are the host's. Game thread.
// Each ties two props, and each was made on the machine of the player who made it, so the props stood tied there alone:
//   WELD  -- weld_C.weld (the welder, and the toolgun's weld tools) attaches prop A to prop B. A client's weld is an
//            ask (WeldAsk) the host welds; the host's own and every asked one go to all (WeldBorn) with the save key,
//            and every peer welds its copies. A joiner's save has them.
//   STRUT -- the strut maker's release spawns a prop_gst_C between two ends and ties it there (`attach`). A client's
//            release is an ask (GstAsk) the host makes; the strut crosses as the host's prop, and each tie goes to all
//            (GstTie), a joiner every one, so every copy is tied as the host's.
//   GLUE  -- a glue bottle's tick leaves a gluePoint where its nozzle touches; two that meet tie their props. A client
//            refuses the bottle's own tick; the host's points on a prop go to all (GlueBorn), a joiner every one.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WeldAskPayload;
struct WeldBornPayload;
struct GstAskPayload;
struct GstTiePayload;
struct GlueBornPayload;
}  // namespace coop::net

namespace coop::joint_sync {

void Install(coop::net::Session* session);
void Tick();

void OnWeldAsk(int senderSlot, const coop::net::WeldAskPayload& p);
void OnWeldBorn(const coop::net::WeldBornPayload& p);
void OnGstAsk(int senderSlot, const coop::net::GstAskPayload& p);
void OnGlueAsk(int senderSlot, const coop::net::GlueBornPayload& p);   // HOST
void OnGstTie(const coop::net::GstTiePayload& p);
void OnGlueBorn(const coop::net::GlueBornPayload& p);

void OnDisconnect();

}  // namespace coop::joint_sync

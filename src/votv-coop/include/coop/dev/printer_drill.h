// coop/dev/printer_drill.h -- drill: a 3D print is the host's job and every peer draws it (ini printer_drill=off|host-print|
// client-print|client-print-revoked|stand-in|stand-in-differs|join-mid / env VOTVCOOP_PRINTER_DRILL; BOTH peers, a fresh host).
// Each arm ends on one `rig: VERDICT printer-drill PASS|FAIL|INVALID` line (coop/session/rig_verdict.h): the host says PASS, a
// peer says FAIL where it decides, a bound or an unreadable world says INVALID. The peers pace each other with drill_chat
// lines; the client is walked by the director. The model folder 'mvtest' must stand in the rig's asset folder (rig_asset_folder,
// the same on both peers), which each peer points its game at before any print.
//   host-print            the host prints; the client's mirror reads the host's reveal within 5 cm at the same sample number
//                         (first sample, a later one, the end), and the client holds one product. Red printer_job_off (host).
//   client-print          the client is walked to the printer and presses: the ask is answered 'printing', the host runs the job.
//   client-print-revoked  the same with the host's node multivoid.printer.use withheld: node-refused, the hint, no job: FAIL.
//   stand-in              the client has printer_model_fake=missing: its mirror and product are boxes, and a trace from its
//                         player hits the product. Red printer_standin_off (client): the trace passes through.
//   stand-in-differs      the same with printer_model_fake=differs.
//   join-mid              the client leaves while the host prints (--rejoin, --rejoin-marker "printer-drill: CLIENT leaving");
//                         its rejoined mirror reads the host's reveal within 5 cm five samples on. Red printer_job_join_off.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::printer_drill {

// Advance this peer's steps. Every pump tick in a world. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// The session ended: back to the first step (the join arm remembers the first life).
void OnDisconnect();

}  // namespace coop::dev::printer_drill

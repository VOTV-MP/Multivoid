// coop/dev/host_code_drill.h -- [dev] DOES A HOSTED GAME GET A JOIN CODE, AND DOES THE PAGE AND THE MASTER AGREE WITH IT?
//
// Run on the HOST against a local master that keeps codes (COOP_CODE_SECRET), with `k2_drill` naming the arm. Every step decides at an
// event of coop/session/host_code and never on a clock; one line says each (tagged K2-DRILL: step <name> PASS), and the run ends with one
// verdict, `rig: VERDICT host-code PASS|FAIL|INVALID -- <why>`: a FAIL at its step at once, a PASS after the last. The code is held in
// memory where a step compares it, and never logged. A control step stands in front of services-on, fields, page, port and renew
// (and of the insecure launch's own step): it turns one defect on, the SAME judge as the step after it must report it, and the
// defect goes off before that step runs. A control whose judge does not report the defect is a FAIL, `<step> control: the check
// did not catch the defect`. `insecure` is a launch of its own (a master that counts as cleartext off this machine, started with
// Online services off).

#pragma once

namespace coop::dev::host_code_drill {

// `all`: one hosted session, a port forwarding host that is hidden, started with Online services OFF (the Public master set to the local
// one by `public_master_override`). The steps, in order, each at its own event:
//   services-off    the start's announce step ended: the state is ServicesOff, no lobby and no create were made, no contact was refused.
//   services-on     the drill turns the switch on and the announce that follows ends: Getting was seen, then the state is Code.
//   fields          the create and a beat built after the defect changed (the one after the next answered) are read by field name
//                   (never a value): players, a described desc, day, mode, links, world or custom is a FAIL, as is no `started`.
//   page, port      the Players page holds the state's code; then the session's open port (INVALID on the default: mp.py --port).
//   renew           New code is pressed (host_code::Renew); when its answer is in the code differs, the old one answers "no such code"
//                   and the new one is joinable, both asked of the master by a code lookup.
//   hand-off        the NEW code goes to the client's file (join_code_handoff::Deliver) and the host's own `peer-world-ready` says the
//                   client joined, whichever way: this PASS is the host's half, and that the join was by the code is the client's own
//                   verdict. Needs a client with `join_code_file`; the host's `join_code_handoff` row names the file.
//   off-mid-game    the drill turns the switch off: the state stays Code, until the game ends, with New code and Retry not offered.
//   session-end     the lobby ends and the state is Empty.
// Boot, once: subscribes to host_code's lists when `k2_drill` names an arm; otherwise nothing. Game thread or boot thread.
void Install();

}  // namespace coop::dev::host_code_drill

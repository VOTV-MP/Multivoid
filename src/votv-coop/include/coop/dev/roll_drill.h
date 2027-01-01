// coop/dev/roll_drill.h -- [dev] the drill of a guest's lay and take-up of rugs and posters (coop/building/roll_act). Ini
// roll_drill / env VOTVCOOP_ROLL_DRILL on both peers (a host and one guest), VOTVCOOP_CAN_DIR absolute, a fresh host world
// with the custom content rule on, the guest's content.custom all and roll_act_hold=ask, rig_asset_folder on the host.
// The host leads and alone says `rig: VERDICT roll-act PASS|FAIL|INVALID`; each leg says one line `roll-act: leg <name>
// ok <facts>` or `roll-act: leg <name> FAIL|INVALID: <why>`, and a FAIL ends the run. roll_drill_legs names the legs to run
// (empty: all of the arm), so a red runs only its own.
//   green: here, hand, pic_rug, pic_poster, twice, far, taken, crate, edge, wall, take_rug, take_poster, tool, leave, join.
//   leave ends the guest's first life (`roll-act: client life 1 done`); join needs the rejoin, the guest's second life with
//   VOTVCOOP_ROLL_DRILL_REJOIN=1.
//   forged: away, mid-air, host-roll, again, rule-off, here-poster, nan, tilted, junk -- the guest sends requests past its
//   own checks, each refused with nothing changed on either peer.
//   record (the guest with drop_record_withheld=1): record -- a lay whose record never lands is refused.
// Reds (roll_act_red on the peer it names, mv_name_record_off on the host): ask_off (guest, here), yaw_host (here),
// mv_name_record_off (pic_rug, pic_poster), swallow_off (guest, twice), reach_actor (far), surface_off (mid-air),
// own_drop_off (host-roll), mark_kept (again), wait_off (record).

#pragma once

#include <windows.h>

namespace coop::dev::roll_drill {

// The arm candle (no custom content needed): candle, candle_light, candle_leave, candle_join, candle_take -- a candle the guest lays
// from its hand, lights with its lighter, meets again after a rejoin and takes up. candle_leave and candle_join are green's
// leave and join. Its reds, on the guest: roll_act_red=ask_off (candle), candle_ask_off (candle_light).
// The arm faucet (no custom content needed): faucet_dry, faucet, faucet_tap, faucet_leave, faucet_join, faucet_take -- a faucet the
// guest may not put on a dry floor, puts in earth over water, turns on, meets again after a rejoin and takes up. Its reds:
// roll_act_red=ask_off on the guest (faucet), surface_off on the host (faucet_dry).

// The drill's thread, spawned by the harness when the row is not off; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::roll_drill

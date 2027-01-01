// coop/dev/laptop_camera_drill.h -- [dev] the drill of the laptop cameras: the host and two guests work the base's laptop,
// a TV and a kerfur's camera, one guest leaves and rejoins, and what each peer reads of the cameras is judged.
//   HOST   -- alone, switches two cameras on and picks them at the laptop. Then each step
//             (laptop_camera_drill_steps.cpp): a guest or the host acts, the host's own state must be what the step
//             asked for, and after the host's lane has nothing under way each guest sends what it reads.
//   GUESTS -- do the host's words as a player does (the director's walk, the laptop's enter, the camera slots, sliders
//             and name box, the TV's interface) and report what they read.
// One verdict, `rig: VERDICT camera`, said by the host; a time bound only says INVALID. A step that could not be
// measured is given up and the next one runs: the end is then INVALID and names each. Red arms: camera_light_off,
// camera_aim_off, camera_name_off, camera_join_off and tv_camera_off (the host), kerfur_camera_key_off (every peer);
// armed reds must all be seen, and each is said in FAIL wording as it shows.
// Run: laptop_camera_drill=1 on all three (--clients 2), the guests held back by --client-after "camera drill: the host
// alone is done", and guest two rejoined by --rejoin --rejoin-role client2 --rejoin-marker "camera drill: guest two may
// leave now" --rejoin-when "camera drill: guest two is away".

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::laptop_camera_drill {

bool IsEnabled();

// Game thread, once per pump tick; a single bool read when off.
void Tick(coop::net::Session* session);

// The session's end: the run starts over in the next. A host whose last guest left keeps its run.
void OnDisconnect();

}  // namespace coop::dev::laptop_camera_drill

// coop/config/config_registry_rows_dev_media.inc -- the [dev] rows of the placed radio and TV drill (coop/world/media_device_sync):
// its arm and its two reds. Included by config_registry_rows_dev.inc after the robot cleaner rows, so each row keeps its place
// in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(media_device_drill, "media_device_drill", "dev", "off", "off|radio|tv|atv|join", "VOTVCOOP_MEDIA_DEVICE_DRILL",
    "Drill, the placed radio, TV and the ATV's radio; set on BOTH peers, with rig_asset_folder and VOTVCOOP_CAN_DIR on both. "
    "Before its arm each peer checks that the game's asset folder is rig_asset_folder (written after each of the game's two copies of it) and refills the radio and TV lists from it "
    "(the game's own import_radio and import_tv), so the catalog is the rig's two tracks per device and not the player's; none "
    "there ends the arm INVALID. radio, tv, atv -- the host places the device (atv: the world's first ATV's radio); the client opens "
    "its interface and picks a track, stops, plays and changes the mode (the TV: a channel and the picture), each judged "
    "on the host once the host has taken the edit and sent its answer; then the host picks another track and the "
    "client's copy must follow, at the same time: 'rig: VERDICT media-radio|media-tv|media-atv PASS|FAIL|INVALID' and "
    "'media-drill: DONE on host'. join -- with the rig's --rejoin: the host places a radio and a TV, each with a track and "
    "stopped, the client leaves, and at the rejoined client's ready edge (second life: VOTVCOOP_MEDIA_DRILL_REJOIN=1) the "
    "host must have sent both and the joiner's copies must read them: 'rig: VERDICT media-join PASS|FAIL|INVALID'. Red "
    "arms: media_device_edit_off on the client and media_device_send_off on the host (radio, tv, atv and join). It MUTATES "
    "the world (a radio and a TV are placed). Run it on a fresh host world started with new_game_rules=customContent=1, the "
    "Custom Content rule every join brings to the client.")
CFG_FLAG(media_device_edit_off, "media_device_edit_off", "dev", false, "VOTVCOOP_MEDIA_DEVICE_EDIT_OFF",
    "Developer red arm of the media device drill: never set; the client. What the player changed through a radio's or TV's "
    "interface is never asked of the host, so the host takes no edit and the drill must FAIL at the client's first one, "
    "decided where the lane refused it.")
CFG_FLAG(media_device_send_off, "media_device_send_off", "dev", false, "VOTVCOOP_MEDIA_DEVICE_SEND_OFF",
    "Developer red arm of the media device drill: never set; the host. The host's state of a radio or TV is never sent, so "
    "no copy follows it and a joiner is told nothing: the drill must FAIL at the host, where its lane refused the answer "
    "to the client's first edit (radio, tv, atv) or the joiner's resend (join).")
CFG_STRING(rig_asset_folder, "rig_asset_folder", "dev", "", "VOTVCOOP_RIG_ASSET_FOLDER", false,
    "The rig's one asset folder, for the media device drill (media_device_drill) and the printer drill (printer_drill); set on "
    "BOTH peers to the SAME folder, which holds radio/a.mp3, radio/b.mp3, tv/a.mp4 and tv/b.mp4 and "
    "meshes/printer/mvtest/mvtest.obj (tools/rig_media.py writes it). Each peer's game holds the asset folder here (coop/dev/rig_asset_folder writes it after each of the game's two copies) "
    "and either drill checks the Custom Content rule the host's save gives every peer, so the player's own folder is neither read nor written; a drill with it unset "
    "says INVALID. A rig game, never a play game.")

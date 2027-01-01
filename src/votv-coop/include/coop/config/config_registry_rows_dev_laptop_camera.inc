// coop/config/config_registry_rows_dev_laptop_camera.inc -- the [dev] rows of the laptop cameras: their drill and the red
// arms of what it judges. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(laptop_camera_drill, "laptop_camera_drill", "dev", false, "VOTVCOOP_LAPTOP_CAMERA_DRILL",
    "Developer drill of the laptop cameras (every peer; the host and two guests): never set. The guests and the host "
    "work the base's laptop, a TV and a kerfur's camera, one guest leaves and rejoins, and what each peer reads of the "
    "cameras is judged against the host's. The run ends with one line, rig: VERDICT camera.")
CFG_FLAG(kerfur_camera_key_off, "kerfur_camera_key_off", "dev", false, "VOTVCOOP_KERFUR_CAMERA_KEY_OFF",
    "Developer red arm of the laptop cameras (every peer): never set. A kerfur's camera is not named by its creature's "
    "element id, so each peer keys it by its own minted Key and a check that the key is equal on all must FAIL.")
CFG_FLAG(camera_light_off, "camera_light_off", "dev", false, "VOTVCOOP_CAMERA_LIGHT_OFF",
    "Developer red arm of the laptop cameras (the host): never set. The host judges a camera pick and holds its word "
    "back, so the guests' cameras keep their own light and a check that one camera is lit on all must FAIL.")
CFG_FLAG(camera_join_off, "camera_join_off", "dev", false, "VOTVCOOP_CAMERA_JOIN_OFF",
    "Developer red arm of the laptop cameras (the host): never set. A player who left and joins again is sent nothing "
    "about the cameras at its world-ready, so a check of its cameras after the rejoin must FAIL.")
CFG_FLAG(camera_aim_off, "camera_aim_off", "dev", false, "VOTVCOOP_CAMERA_AIM_OFF",
    "Developer red arm of the laptop cameras (the host): never set. The host judges a turned or zoomed camera and holds "
    "its word back, so a check that the aim is equal on all must FAIL.")
CFG_FLAG(camera_name_off, "camera_name_off", "dev", false, "VOTVCOOP_CAMERA_NAME_OFF",
    "Developer red arm of the laptop cameras (the host): never set. The host judges a changed camera name and holds its "
    "word back, so a check that the name is the same on all must FAIL.")
CFG_FLAG(tv_camera_off, "tv_camera_off", "dev", false, "VOTVCOOP_TV_CAMERA_OFF",
    "Developer red arm of the laptop cameras (the host): never set. The host judges a TV's screen set to a camera and "
    "sends the TV's state without the camera, so a check that every TV shows it must FAIL.")

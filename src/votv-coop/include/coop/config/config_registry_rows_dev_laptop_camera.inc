// coop/config/config_registry_rows_dev_laptop_camera.inc -- the [dev] rows of the laptop cameras: the red arms of what
// their drill judges. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(kerfur_camera_key_off, "kerfur_camera_key_off", "dev", false, "VOTVCOOP_KERFUR_CAMERA_KEY_OFF",
    "Developer red arm of the laptop cameras (every peer): never set. A kerfur's camera is not named by its creature's "
    "element id, so each peer keys it by its own minted Key and a check that the key is equal on all must FAIL.")

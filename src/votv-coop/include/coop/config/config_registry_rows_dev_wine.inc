// coop/config/config_registry_rows_dev_wine.inc -- the [dev] row of the Wine thread-error drill
// (coop/dev/wine_cpp_error_drill). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(wine_cpp_error_drill, "wine_cpp_error_drill", "dev", "off", "off|fixed|red", "VOTVCOOP_WINE_CPP_ERROR_DRILL",
    "Drill of a failed thread or mutex call under Wine or Proton (a host alone will do; INVALID on Windows). fixed: the import "
    "of the library's throw by the game's exe or UE4SS.dll is called at boot and must throw an error that can be caught, "
    "'rig: VERDICT wine_cpp_error PASS'; an error nobody catches still ends the game. red: the import is left as Wine's "
    "stub; the drill says FAIL, and Wine then aborts the mod's boot.")

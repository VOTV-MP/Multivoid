// coop/config/config_registry_rows_dev_fixture_wash.inc -- the [dev] rows of the fixture wash drill (coop/dev/fixture_wash_drill).
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(fixture_wash_drill, "fixture_wash_drill", "dev", "off", "off|wash|join", "VOTVCOOP_FIXTURE_WASH_DRILL",
    "Drill, how clean a sink, a shower and a toilet are (coop/dev/fixture_wash_drill.h): wash (host and slot 1), slot 1 washes each, "
    "tries it with an empty hand and uses the toilet, and the host uses it; join (three players), the host uses it while slot 2 "
    "loads. The copies must agree. The host says 'rig: VERDICT fixturewash'. Reds: fixture_wash_red. MUTATES the world.")
CFG_ENUM(fixture_wash_red, "fixture_wash_red", "dev", "off", "off|send|judge|host|join", "VOTVCOOP_FIXTURE_WASH_RED",
    "Red arms of the fixture wash drill: send, on slot 1, its change is not asked of the host; judge, on the host, the hand is not "
    "judged; host, on the host, its own change is not told; join, on the host, a joiner is told nothing. Each must say "
    "'rig: VERDICT fixturewash FAIL'.")

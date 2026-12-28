// coop/config/config_registry_rows_dev_chair.inc -- the [dev] rows of the chair drill (coop/dev/chair_drill). Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(chair_drill, "chair_drill", "dev", "off", "off|sit|join", "VOTVCOOP_CHAIR_DRILL",
    "Drill (host and slot 1), players on one sofa (coop/dev/chair_drill.h): sit, each sees the other on a cushion of its own, "
    "and a taken cushion, a sofa in another's hand and a far ask are refused; join, slot 1 joins and sees the host seated. The "
    "host says 'rig: VERDICT chair'. Reds: chair_red. MUTATES the world.")
CFG_ENUM(chair_red, "chair_red", "dev", "off", "off|tell|show|box|taken|hand|reach|stand|join|bind", "VOTVCOOP_CHAIR_RED",
    "Red arms of the chair drill. sit: tell (either), its sits reach nobody; show (either), a sitter's body is left standing; "
    "box (both), every seat is a prop's first; taken (host), a taken cushion seats another; hand (host), a prop in another's "
    "hand keeps its sitter; reach (host), a far ask is granted; stand (client), its stand is not told. join: join (host), the "
    "joiner is told of no seat; bind (client), a late copy seats nobody. Each must say 'rig: VERDICT chair FAIL'.")

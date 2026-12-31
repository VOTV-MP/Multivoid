// coop/config/config_registry_rows_dev_chair.inc -- the [dev] rows of the chair drill (coop/dev/chair_drill). Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(chair_drill, "chair_drill", "dev", "off", "off|on", "VOTVCOOP_CHAIR_DRILL",
    "Drill (host and slot 1), players on two sofas (coop/dev/chair_drill.h): the host sits alone, slot 1 joins and sees it "
    "seated, each sees the other on a cushion of its own, and a taken cushion, a far ask and a sofa in another's hand are "
    "refused. The host says 'rig: VERDICT chair'. Reds: chair_red. MUTATES the world.")
CFG_STRING(chair_red, "chair_red", "dev", "off", "VOTVCOOP_CHAIR_RED", false,
    "Red arms of the chair drill: off, or words joined by +. join (host), the joiner is told of no seat; bind (client), a late "
    "copy seats nobody; tell (either), its sits reach nobody; show (either), a sitter's body is left standing; taken (host), a "
    "taken cushion seats another; stand (client), its stand is not told; reach (host), a far ask is granted; pace (host), an "
    "ask past the sender's pace is dropped; box (client), every seat is a prop's first; hand (host), a prop in another's hand "
    "keeps its sitter. With reds armed the drill notes each FAIL one of them can show and goes on, ending FAIL 'every red was "
    "seen', or INVALID naming the red not seen; any other FAIL ends it at once.")

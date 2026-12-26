// coop/config/config_registry_rows_dev_erie.inc -- the [dev] rows of the living Erie's lane: its drill and red arms. Included
// by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(erie_rows_off, "erie_rows_off", "dev", false, "VOTVCOOP_ERIE_ROWS_OFF",
    "Developer red arm of the Erie drill (the CLIENT): never set. The spawn authority leaves its Erie rows out (the hold's "
    "mint, the zone's tick, the rise's two, the plush's turn), so those bodies run on the client's copies and the drill's arm "
    "must say FAIL.")
CFG_FLAG(erie_birth_unlisted, "erie_birth_unlisted", "dev", false, "VOTVCOOP_ERIE_BIRTH_UNLISTED",
    "Developer staging of the Erie drill's saved arm (the HOST), and the red of its plush-birth arm: never set otherwise. The "
    "birth catch leaves a living Erie out, so the one the drill lays stands with no element, as one a save load made does, "
    "and only the walk of the standing ones can name it.")
CFG_FLAG(erie_walk_off, "erie_walk_off", "dev", false, "VOTVCOOP_ERIE_WALK_OFF",
    "Developer red arm of the Erie drill's saved arm (the HOST): never set. The walk that enrols the standing creatures "
    "leaves the living Eries out, so the joiner gets none and the drill must say FAIL.")
CFG_ENUM(erie_red, "erie_red", "dev", "off", "off|noask|noclaim|swingboth|nospend|nohash|notool|collect", "VOTVCOOP_ERIE_RED",
    "Developer red arms of the Erie drill: never set; each removes one half, and its arm must say FAIL. "
    "'noask' (the CLIENT, feed, cut): a feed or a cut on the Erie mirror is cancelled and asks nothing. "
    "'noclaim' (the CLIENT, hit): the hit lane's claim passes the Erie mirror by, so a swing at it sends no intent. "
    "'swingboth' (the CLIENT, cut): a press that cuts is not told apart, so its swing is claimed as a hit too. "
    "'nospend' (the HOST, feed-again): a hold already spent feeds again. "
    "'nohash' (the HOST, feed-wrong-hash): the held item is not compared with the hash the ask names. "
    "'notool' (the HOST, cut-bare): a cut needs no knife. "
    "'collect' (the CLIENT, pickup, collect): the pick-up and the drag's collect run on the client's mirror.")
CFG_ENUM(erie_drill, "erie_drill", "dev", "off",
    "off|mirror|join|join-drag|saved|guest-hold|plush-birth|leave|alone|measure|walk|feed|feed-again|feed-wrong-hash|feed-full|"
    "hit|cut|cut-bare|pickup|collect", "VOTVCOOP_ERIE_DRILL",
    "Drill (the HOST and the client, the same value; alone: the host, no client): the living Erie is the host's. Each "
    "verdict is 'rig: VERDICT erie PASS|FAIL|INVALID'; a bound passing says INVALID. "
    "mirror: the host lays a hold, whose begin play mints a living Erie; PASS when it stands on slot 1 as its one living "
    "Erie, a mirror, and the copy stands through its own fireDamage past its life. "
    "join: the hold is laid before the client is in; the joiner holds the host's Erie as its one living Erie. "
    "join-drag: the same with an Erie's drag laid; the joiner's own save's drag ends by its landing, so this arm has no red. "
    "saved (the host also sets erie_birth_unlisted): the Erie stands with no element before the client is in, the walk of "
    "the standing creatures names it at the join, and the joiner holds it as its one living Erie. "
    "guest-hold: the client lays a hold of its own; one Erie stands on the host and as a mirror here, no hold on either. "
    "plush-birth: the client's own turn of the host's plush is refused; the host's turns it, and one Erie stands on both. "
    "leave: the client sees the host's Erie and leaves; the host's Erie stands and eats the host's cheese. "
    "alone: no client ever; the host's hold becomes an Erie that eats the host's cheese. "
    "measure: whether a copy built from a record of class and name alone stands in slot 1's hand, and whether a press "
    "reaches the mirrored drag; 'MEASURE' lines, then PASS. "
    "walk: the host's Erie walks 5 m by its own graph; PASS when the client's copy covered the way and its animation walked. "
    "feed: the client's cheese is eaten by the host's Erie with one use spent, and its own cheese ends. "
    "feed-again: a second ask for one hold is refused by the spend. feed-wrong-hash: an ask naming another item is refused. "
    "feed-full: a feed while the Erie eats spends nothing, and the same cheese is taken after. "
    "hit: the client's swing with a crowbar ends the host's Erie through one hit intent. cut: its knife's press ends it "
    "through one cut and no intent. cut-bare: an empty hand cuts nothing. "
    "pickup, collect: the pick-up of the Erie and the collect of its drag are refused on the client's mirror. "
    "Reds: mirror_brain_red=eriePlushLive_C (mirror: the client), erie_rows_off (guest-hold: with births_red guest), "
    "erie_birth_unlisted (plush-birth: the host), births_red=brings (join, join-drag: the joiner), "
    "erie_walk_off (saved: the host), and erie_red (see its row).")

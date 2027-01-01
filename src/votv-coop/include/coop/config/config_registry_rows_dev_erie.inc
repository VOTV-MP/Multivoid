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
CFG_ENUM(erie_red, "erie_red", "dev", "off",
    "off|noask|noclaim|swingboth|nospend|nohash|notool|collect|latemark|noattached|noserve|nopropmesh|nocarry|noflat|nomeshturn|"
    "letgo|noback|nohold|nothrow|noletgo|noleave",
    "VOTVCOOP_ERIE_RED",
    "Developer red arms of the Erie drill: never set; each removes one half, and its arm must say FAIL. "
    "'noask' (the CLIENT, feed, cut): a feed, a cut or a pick-up on the Erie mirror is cancelled and asks nothing. "
    "'noclaim' (the CLIENT, hit): the hit lane's claim passes the Erie mirror by, so a swing at it sends no intent. "
    "'swingboth' (the CLIENT, cut): a press that cuts is not told apart, so its swing is claimed as a hit too. "
    "'nospend' (the HOST, feed-again): a hold already spent feeds again. "
    "'nohash' (the HOST, feed-wrong-hash): the held item is not compared with the hash the ask names. "
    "'notool' (the HOST, cut-bare): a cut needs no knife. "
    "'collect' (the CLIENT, pickup, collect): the pick-up and the drag's collect run on the client's mirror. "
    "'nohold' (the HOST, pickup): the carried drag's grip gets no target; FAIL, it does not follow the guest's view. "
    "'nothrow' (the HOST, pickup-throw): a throw only lets go; FAIL, the Erie lands at the feet. "
    "'noletgo' (the HOST, pickup-fall): a guest that fell keeps its drag; FAIL, its hold still stands as it lies. "
    "'noleave' (the HOST, pickup-leave): a guest's leave ends no hold; FAIL, no hold was ended by the leave. "
    "'latemark' (the CLIENT, born-parked): a mirrored Erie is marked after its finish, so its begin play runs; FAIL on rep. "
    "'noattached' (the HOST, eat-seen): an attached effect is not sent; FAIL, no happy effect on spawnEmote. "
    "'noserve' (the HOST, feed-turn): a feed turns the Erie to the host's own player; FAIL on the yaw off the guest. "
    "'nopropmesh' (the HOST, eat-seen): a mesh said by a row name is not sent; FAIL, no food in the hand. "
    "'nocarry' (the CLIENT, carry): the copy's carrying timeline is not started; FAIL, the arms hang. "
    "'noflat' (the HOST, evil): a sound with no place is not sent; FAIL, the laugh played 0 times. "
    "'nomeshturn' (the HOST, walk): the mesh's yaw is not streamed; FAIL, the copy's mesh faces off the host's. "
    "'letgo' (the CLIENT, feed-kept, feed-kept-full): the fed item does not leave the hand at the press; FAIL, the food "
    "stayed. 'noback' (the CLIENT, feed-kept, feed-kept-full): the uneaten item is dropped for good; FAIL, it did not come "
    "back.")
CFG_ENUM(erie_drill, "erie_drill", "dev", "off",
    "off|mirror|join|join-drag|saved|guest-hold|plush-birth|leave|alone|measure|walk|feed|feed-again|feed-wrong-hash|feed-full|"
    "hit|cut|cut-bare|pickup|collect|born-parked|eat-seen|feed-turn|carry|evil|join-eating|join-own-save|many|feed-kept|"
    "feed-kept-full|pickup-throw|pickup-fall|pickup-leave",
    "VOTVCOOP_ERIE_DRILL",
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
    "walk: the host's Erie walks 5 m by its own graph; PASS when the client's copy covered the way, its animation walked, it "
    "played no montage and had no controller, and its mesh faces as the host's. "
    "feed: the client's cheese is eaten by the host's Erie with one use spent, and its own cheese ends. "
    "feed-again: a second ask for one hold is refused by the spend. feed-wrong-hash: an ask naming another item is refused. "
    "feed-full: a press while the Erie eats asks nothing and the cheese stays, and it is eaten after. "
    "feed-kept (the host's Erie is set to eat nothing): the client's cheese leaves its hand at the press and is back in it "
    "at the answer. feed-kept-full: the client takes a crowbar at once; it keeps the crowbar, and "
    "the cheese is back once the hand is emptied. "
    "hit: the client's swing with a crowbar ends the host's Erie through one hit intent. cut: its knife's press ends it "
    "through one cut and no intent. cut-bare: an empty hand cuts nothing. "
    "pickup: the client picks the host's Erie up by the mirror's own verb, turns, and the host's drag follows its view on "
    "both; its use press lets go, and one Erie stands near its feet on both. pickup-throw: the same, let go by a fire press, and "
    "the Erie lands away from it, ahead of where it looked. pickup-fall: the client falls while it carries, and the drag "
    "leaves its hand. pickup-leave: the client leaves while it carries, the leave ends the hold and one Erie stands. "
    "collect: the collect of the Erie's drag is refused on the client's mirror. "
    "born-parked: five of the host's Eries stand as mirrors born parked. eat-seen: the client sees the host's meal. "
    "feed-turn: after the client's feed from a side, the Erie faces the client. carry: the copy's arms go up "
    "once the host's Erie carries what it stole, and down after its throw. evil: the client hears the laugh "
    "once as the evil one stands. "
    "join-eating: the joiner sees the host's meal from its middle. join-own-save: the joiner's own save bears neither of "
    "its two Eries. many: fifty Eries, a MEASURE line a second on each side for thirty seconds, then PASS. "
    "Reds: mirror_brain_red=eriePlushLive_C (mirror: the client), erie_rows_off (guest-hold: with births_red guest), "
    "erie_birth_unlisted (plush-birth: the host); join has none, since the reconcile after a join ends a twin before the look; "
    "erie_walk_off (saved: the host), show_drill_red=states (join-eating: the host), births_red=brings (join-own-save: the "
    "joiner), mirror_brain_red=eriePlushLive_C (walk: the client), and erie_red (see its row).")

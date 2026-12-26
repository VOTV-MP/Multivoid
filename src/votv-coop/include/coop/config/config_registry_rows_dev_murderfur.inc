// coop/config/config_registry_rows_dev_murderfur.inc -- the [dev] row of the murder kerfur's red arms. Included by
// config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(murderfur_red, "murderfur_red", "dev", "off",
    "off|brain|event|bind|look|aim|claim|hit|serve|retarget|grave|step|timer|kind|birth|join|census|alone|ask|finish",
    "VOTVCOOP_MURDERFUR_RED",
    "Developer red arms of the murder kerfur's drill: never set; each removes one half, and its arm must say FAIL. "
    "'brain' (the CLIENT): the copy's graph runs whole, so the guest's health falls with no hit delivered. "
    "'event' (the HOST): no event count is kept for a murder kerfur, so the guest's count does not follow. "
    "'bind' (the CLIENT): a bound copy is given no presentation, no event count and no looks, so it shows no stage. "
    "'look' (the HOST): no look of the kerfur is sent, so the copy wears no shape, light or spike of the host's. "
    "'aim' (the HOST): the spike's aim is not sent. "
    "'claim' (the HOST): a guest's swing at the kerfur is judged as one at a prop, so its health does not fall. "
    "'hit' (the HOST): the kerfur's hit on a guest is not sent, so the guest applies none. "
    "'serve' (the HOST): the kerfur's target is chosen and said but not served to it, so it hunts the host alone. "
    "'retarget' (the HOST): its attack on a player's body does not make that player its target. "
    "Its grave's: 'grave' (the HOST): no grave is sent. 'step' (the CLIENT): the copy takes no later step. "
    "'timer' (the CLIENT): the copy's own dig timer runs. 'kind' (the HOST): a grave's number is not checked to name a "
    "grave. 'birth' (the CLIENT): the copy bears its own kerfur and dirt hole. 'join' (the CLIENT): the first step is "
    "applied as a later one. 'census' (the CLIENT): the census-end leaves a grave the host lacks. "
    "'alone' (the HOST): with no guest, the grave refuses its own timer and digs as a client's copy does. "
    "'ask' (the HOST): every grave ask is refused as NoGrave. 'finish' (the HOST): a grave dug through is not refused.")

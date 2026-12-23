// coop/config/config_registry_rows_dev_menu.inc -- the [dev] row of the developer's menu (ui/dev_menu): the key that opens
// it. Included by config_registry_rows_dev_siblings.inc, so its row keeps its place in every expansion of the list. The
// entry forms are config_registry_rows.inc's.

CFG_STRING(dev_menu_key, "dev_menu_key", "dev", "", nullptr, false,
    "The key that opens and closes the developer's menu while the dev switch is on: a single letter or digit, or a "
    "virtual-key number. Empty = no key. F1 is the Tools window's.")

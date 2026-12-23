// coop/config/config_registry_rows_dev_ping.inc -- the [dev] rows of the ping's drills: each red arm removes one piece of the
// ping, so the drill's check of that piece must FAIL. Included by config_registry_rows_dev_siblings.inc, so it keeps its place
// in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(ping_drill, "ping_drill", "dev", false, "VOTVCOOP_PING_DRILL",
    "[dev] Two players: a ping both ways, the host's refusals, the mark on screen, the key and its gates, the mark's ends.")
CFG_FLAG(ping_perf, "ping_perf", "dev", false, "VOTVCOOP_PING_PERF",
    "[dev] Two players: idle, then a ping a cooldown from each, to read the perf probe's ping buckets (needs perf_probe).")
CFG_FLAG(ping_broadcast_off, "ping_broadcast_off", "dev", false, "VOTVCOOP_PING_BROADCAST_OFF",
    "[dev] The ping drill's red: the host applies a ping and sends no Ping to the clients, so the client's wait for its own mark "
    "must FAIL.")
CFG_FLAG(ping_judge_off, "ping_judge_off", "dev", false, "VOTVCOOP_PING_JUDGE_OFF",
    "[dev] The ping drill's red: the host takes a client's ask without judging its point or its rate, so a bad or repeated ask "
    "raises a mark and the drill must FAIL.")
CFG_FLAG(ping_marks_off, "ping_marks_off", "dev", false, "VOTVCOOP_PING_MARKS_OFF",
    "[dev] The ping drill's red: the view builds no widget for a mark, so the first mark has none and the drill must FAIL.")
CFG_FLAG(ping_gate_off, "ping_gate_off", "dev", false, "VOTVCOOP_PING_GATE_OFF",
    "[dev] The ping drill's red: the key pings without asking its gates, so a press under one of them raises a mark and the "
    "drill must FAIL.")
CFG_FLAG(ping_leave_off, "ping_leave_off", "dev", false, "VOTVCOOP_PING_LEAVE_OFF",
    "[dev] The ping drill's red: a leaver's mark is not ended by the leave, so it ends by another cause and the drill must FAIL.")

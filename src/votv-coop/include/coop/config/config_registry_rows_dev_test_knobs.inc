// coop/config/config_registry_rows_dev_test_knobs.inc -- the rows of the [net] and [voice] sections that only a test
// or a drill sets: the auto-start role and peer, the send-rate and send-buffer knobs, the rate law's controls, the eight
// simulated-link knobs, and the voice test tone and loopback. Their keys and sections are what the rig and the tools
// write, so only the file they sit in is the [dev] one. Included by config_registry_rows.inc in its dev section. The entry
// forms are config_registry_rows.inc's.

CFG_ENUM(net_role, "net.role", "net", "", "host|client", "VOTVCOOP_NET_ROLE",
    "Auto-start role for the LAN test framework. Leave unset for normal play -- the in-game "
    "Multiplayer menu handles hosting and joining.")
CFG_STRING(net_peer, "net.peer", "net", "127.0.0.1", "VOTVCOOP_NET_PEER", false,
    "Test framework: the host address a client connects to at auto-start (lan topology).")
CFG_ROWFLAGS(net_peer, kRowAddress)
CFG_INT(net_sendbuf_kb, "net.sendbuf_kb", "net", 0, 0, 262144, "VOTVCOOP_NET_SENDBUF_KB",
    "Per-connection network send buffer, KB. 0 = the mod's default. Testing knob -- lowering "
    "it forces send-buffer backpressure (the delivery-queue drill).")
CFG_INT(net_sendrate_kbs, "net.sendrate_kbs", "net", 0, 0, 1048576, "VOTVCOOP_NET_SENDRATE_KBS",
    "Fixed network send rate, KB/s (sets the transport's min+max rate clamp). 0 = the mod's "
    "default. Testing knob -- lowering it simulates a slow link end-to-end.")
CFG_FLAG(net_ratecontrol, "net.ratecontrol", "net", true, "VOTVCOOP_NET_RATECONTROL",
    "Whether the mod paces each connection at a rate it MEASURES. On by default, and the only "
    "thing that writes a send rate: nothing is pinned globally any more. Turning it OFF is a "
    "drill's control arm, not a fallback to the old behaviour -- with no writer at all the "
    "transport runs every link at its own stock 256 KB/s for the session's life. "
    "net.sendrate_kbs above overrides both.")
CFG_INT(net_fakelink_kbs, "net.fakelink_kbs", "net", 0, 0, 1048576, "VOTVCOOP_NET_FAKELINK_KBS",
    "Simulated OUTBOUND link capacity, KB/s (GNS FakeRateLimit_Send: a process-global policer "
    "that silently DROPS packets beyond the budget -- worst-case thin-uplink physics). 0 = off. "
    "Testing knob for the overdrive drill; pair with net.sendrate_kbs above this value.")
CFG_INT(net_fakelag_ms, "net.fakelag_ms", "net", 0, 0, 2000, "VOTVCOOP_NET_FAKELAG_MS",
    "Simulated extra one-way delay on every OUTBOUND packet, ms (GNS FakePacketLag_Send, "
    "process-global), so the round trip grows by this much when both peers set it. 0 = off. "
    "Testing knob for the send-rate law on a long link.")
CFG_FLAG(net_rate_base_off, "net.rate_base_off", "net", false, "VOTVCOOP_NET_RATE_BASE_OFF",
    "Drill knob, the no-probe condition (not a red): the send-rate law admits no probe to a link's base round trip, as on "
    "a link busy from its first second (a joiner's world stream), so every join takes the ping-floor base. "
    "Pair with net.fakelag_ms for a long link.")
CFG_INT(net_fakeloss_send_pct, "net.fakeloss_send_pct", "net", 0, 0, 100,
    "VOTVCOOP_NET_FAKELOSS_SEND_PCT",
    "Percent of OUTBOUND packets silently discarded (GNS FakePacketLoss_Send, process-global). "
    "0 = off. Testing knob for the send-rate law on a lossy link.")
CFG_INT(net_fakeloss_recv_pct, "net.fakeloss_recv_pct", "net", 0, 0, 100,
    "VOTVCOOP_NET_FAKELOSS_RECV_PCT",
    "Percent of RECEIVED packets silently discarded (GNS FakePacketLoss_Recv, process-global). "
    "0 = off. Testing knob for the send-rate law on a lossy link.")
CFG_INT(net_fakejitter_ms, "net.fakejitter_ms", "net", 0, 0, 1000, "VOTVCOOP_NET_FAKEJITTER_MS",
    "Mean extra random delay on every OUTBOUND packet, ms (GNS FakePacketJitter_Send_Avg, "
    "exponentially distributed, applied to every packet; packets are clumped, not reordered). "
    "0 = off. Testing knob for the send-rate law on a link whose round trip wanders.")
CFG_STRING(net_fakelink_steps, "net.fakelink_steps", "net", "", "VOTVCOOP_NET_FAKELINK_STEPS", false,
    "Changes the fake-link knobs above DURING a run, timed from the world transfer's own events: "
    "steps separated by ';', each <origin>+<seconds>:<key>=<value>[&<key>=<value>] (keys join "
    "with '&', because the rig's --config splits on commas). Origin: begin "
    "(the world blob's announce -- the joiner's Begin, the host's first chunk) or wr (the "
    "joiner's world-ready -- its announce, the host's receipt of it). Keys: lag, jitter, "
    "loss_send, loss_recv, kbs (net.fakelink_kbs). Example: begin+3:lag=150&loss_send=2;wr+0:lag=0. "
    "A schedule that does not parse is ignored whole. Every session start first returns all five "
    "knobs to their own rows' values. Empty = none. Testing knob.")
CFG_INT(net_fakereorder_pct, "net.fakereorder_pct", "net", 0, 0, 100, "VOTVCOOP_NET_FAKEREORDER_PCT",
    "Percent of RECEIVED packets held back by net.fakereorder_ms (GNS FakePacketReorder_Recv, "
    "process-global), so the packets behind them arrive first: a reordering link, which a LAN "
    "never is. 0 = off. Testing knob for the newest-wins stream stores.")
CFG_INT(net_fakereorder_ms, "net.fakereorder_ms", "net", 50, 1, 1000, "VOTVCOOP_NET_FAKEREORDER_MS",
    "How long net.fakereorder_pct holds a received packet back, ms (GNS FakePacketReorder_Time).")
CFG_FLAG(voice_test_tone, "voice.test_tone", "voice", false, "VOTVCOOP_VOICE_TEST_TONE",
    "Dev: replace the microphone with a generated test tone.")
CFG_FLAG(voice_loopback, "voice.loopback", "voice", false, "VOTVCOOP_VOICE_LOOPBACK",
    "Dev: play your own transmitted voice back locally.")

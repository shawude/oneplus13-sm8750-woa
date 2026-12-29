"""Small, auditable WinPE-only variants, applied exclusively to new build copies.

Never edits the checkout, the pinned Linux tree or previous binaries. Inspect
out/<tag>/changes.diff. A source mismatch aborts the build, not a partial patch.
"""
from pathlib import Path
import difflib
import re

PROFILES = ("baseline", "trace", "aligned", "quiet", "polled", "ordered", "paired", "windowed", "credit", "scanfill", "modeack", "wrppage", "scanrings", "scanfull", "compact", "postlast", "pjzstock", "ce2room", "ringack", "eachring", "supply", "reverse", "destfirst", "primed", "macorder", "upper5", "fwreturn", "dualrx", "primary", "plainrx", "twopool", "singlemac", "nearby", "station", "rescan", "discover")


def replace(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError(f"Expected {count} occurrences of {old!r}, got {text.count(old)}")
    return text.replace(old, new)


def align_rx(text, is_mon):
    # skb_pull cannot move data on an empty packet. Only advance the head
    # and tail together at the four receive-buffer allocation sites.
    pattern = r"skb_pull\((skb,\s+PTR_ALIGN\(skb->data, (?:DP_RX_BUFFER_ALIGN_SIZE|RX_MON_STATUS_BUF_ALIGN)\)\s*-\s*skb->data\);)"
    text, count = re.subn(pattern, r"skb_reserve(\1", text)
    if count != (3 if is_mon else 1):
        raise ValueError("Expected only fresh RX skbs at the matched alignment sites")
    if is_mon:
        text = replace(text, "dev_alloc_skb(RX_MON_STATUS_BUF_SIZE);",
                       "dev_alloc_skb(RX_MON_STATUS_BUF_SIZE + RX_MON_STATUS_BUF_ALIGN);", 2)
    return text


def trace_rx(text, quiet):
    # Preserve the exact wire format of the existing per-step probes. If a
    # command wasn't sent, don't let a coincidental hp == tp count as success.
    text = replace(text, "return (tp == s3->u.src_ring.hp) ? 0 : -1;",
                   "return (!r && tp == s3->u.src_ring.hp) ? 0 : -1;")
    if quiet:
        # No diagnostic WMI transactions. Only actual initialization and scan.
        start = text.index("static int nw_probe_wmi(")
        end = text.index("int ath12k_dp_rx_htt_setup(", start)
        text = text[:start] + text[end:]
        text, n = re.subn(r"^\s*if \(!dead\) dead = nw_probe_wmi\(ab, [^;]+;\n", "", text, flags=re.M)
        if n != 5:
            raise ValueError("Unexpected set of WMI diagnostic probes")
        text = replace(text, "int i, ret, dead = 0;", "int i, ret;")
    text = replace(text, "ath12k_dp_rx_bufs_replenish(ath12k_ab_to_dp(ab), rx_ring, &list, 0);",
                   'int done = ath12k_dp_rx_bufs_replenish(ath12k_ab_to_dp(ab), rx_ring, &list, 0);\n'
                   '\tath12k_info(ab, "rx_fill ring=%u entries=%u filled=%d\\n",\n'
                   '\t\t     rx_ring->refill_buf_ring.ring_id, rx_ring->bufs_max, done);')
    return text


def trace_htt(text, quiet):
    # Record the encoded control words, not packet payloads or device addresses.
    send = "\tret = ath12k_htc_send(&ab->htc, dp->eid, skb);"
    cfg = r'''	ath12k_info(ab, "htt_cfg ring=%u mac=%d count=%u i0=%08x i1=%08x i2=%08x hp_ok=%u tp_ok=%u base_align=%u\n",
		     ring_id, mac_id, params.num_entries, (u32)cmd->info0, (u32)cmd->info1,
		     (u32)cmd->info2, !!hp_addr, !!tp_addr, (u32)(params.ring_base_paddr & 127));'''
    sel = r'''	ath12k_info(ab, "htt_sel ring=%u mac=%d i0=%08x i1=%08x i2=%08x i3=%08x filter=%08x\n",
		     ring_id, mac_id, (u32)cmd->info0, (u32)cmd->info1, (u32)cmd->info2,
		     (u32)cmd->info3, (u32)cmd->rx_filter_tlv);'''
    for marker, record in (("cmd = (struct htt_srng_setup_cmd *)skb->data;", cfg),
                           ("cmd = (struct htt_rx_ring_selection_cfg_cmd *)skb->data;", sel)):
        start = text.index(marker)
        end = text.index(send, start)
        if "\n}" in text[start:end]:
            raise ValueError("HTT setup function changed")
        suffix = ""
        if quiet:
            suffix = f"\n\tif (!ret) op13_sample_htt(ab, dp->eid, ring_id, {int(record == sel)});"
        text = text[:end] + record + "\n" + send + suffix + text[end+len(send):]
    if quiet:
        marker = "int ath12k_dp_tx_htt_srng_setup("
        helper = r'''/* Sample the existing HTT source ring only. Do not issue diagnostic
 * WMI commands: those consume the same credits needed for vdev creation. */
static void op13_sample_htt(struct ath12k_base *ab, unsigned int eid, u32 ring, int sel)
{
	if (eid >= ATH12K_HTC_EP_COUNT)
		return;
	unsigned int ce = ab->htc.endpoint[eid].ul_pipe_id;
	if (ce >= ARRAY_SIZE(ab->ce.ce_pipe) || !ab->ce.ce_pipe[ce].src_ring)
		return;
	unsigned int id = ab->ce.ce_pipe[ce].src_ring->hal_ring_id;
	if (id >= ARRAY_SIZE(ab->hal.srng_list))
		return;
	struct hal_srng *s = &ab->hal.srng_list[id];
	volatile u32 *tail = s->u.src_ring.tp_addr;
	if (!tail)
		return;
	u32 head = s->u.src_ring.hp;
	u32 before = *tail;
	msleep(20);
	u32 early = *tail;
	if (early != head)
		msleep(100);
	ath12k_info(ab, "htt_sample ring=%u sel=%d ce=%u hp=%u tp=%u initial=%u early=%u cr=%d\n",
		     ring, sel, ce, head, *tail, before, early,
		     ab->htc.endpoint[ATH12K_HTC_EP_2].tx_credits);
}

'''
        text = replace(text, marker, helper + marker)
    return text


def trace_board(text, profile):
    text = replace(text, '(ULONG)sizeof(g_log), &off0, NULL);',
                   '(ULONG)(g_log_pos + 1), &off0, NULL);')
    text = replace(text, 'append_line("PianoWcn7860: worker awake");',
                   'append_line("PianoWcn7860: worker awake");\n'
                   f'    append_line("[wifi] lab profile={profile} v=2");')
    # All these records arrive on the same worker as the existing log writer.
    # Flush the last HTT/scan evidence even if nw_wifi_step() has not returned.
    text = replace(text, 'if (!g_wifi_ready) flush_log();', '''if (!g_wifi_ready ||
                    (s[0]=='h' && s[1]=='t' && s[2]=='t' && s[3]=='_') ||
                    (s[0]=='s' && s[1]=='t' && s[2]=='u' && s[3]=='c' && s[4]=='k' && s[5]==':') ||
                    (s[0]=='w' && s[1]=='i' && s[2]=='f' && s[3]=='i' && s[4]==':'))
                    flush_log();''')
    text = replace(text, 'pw_text_str(&t, "[wifi] stage4_scan");', '''pw_text_str(&t, "[wifi] stage4_scan");
                pw_text_kd(&t, "blocks", g_dma->count);
                pw_text_kd(&t, "peak", g_dma->peak);
                pw_text_kd(&t, "failures", g_dma->failures);
                pw_text_kd(&t, "last_fail", g_dma->last_failed_size);''')
    return text


def polled_rx(text):
    """Keep the small layout on constrained pools and on other devices."""
    marker = "int ath12k_dp_rx_alloc(struct ath12k_base *ab)\n{"
    text = replace(text, marker, "extern int nw_board_option(const char *name, int fallback);\n\n" + marker)
    begin = text.index(marker)
    head, alloc = text[:begin], text[begin:]
    alloc = replace(alloc, "\tidr_init(&dp->rxdma_mon_buf_ring.bufs_idr);", r'''	/* OnePlus 13 Peach only. The 512/128 layout was for a smaller
	 * contiguous DMA window. Never enlarge only one side of the pair. */
	bool full = ab->id.device == 0x110e && ab->hw_params->rx_mac_buf_ring &&
		    ab->hw_params->num_rxdma_per_pdev == 2 &&
		    ATH12K_RX_DESC_COUNT(ab) >= 4096 && nw_board_option("rx64", 0);
	int refill_entries = full ? 4096 : DP_RXDMA_BUF_RING_SIZE;
	int mac_entries = full ? 2048 : DP_RX_MAC_BUF_RING_SIZE;
	ath12k_info(ab, "rx_fill plan=%d mac=%d full=%d\n", refill_entries, mac_entries, full);
	idr_init(&dp->rxdma_mon_buf_ring.bufs_idr);''')
    alloc = replace(alloc, "DP_RXDMA_BUF_RING_SIZE);", "refill_entries);")
    alloc = replace(alloc, "DP_RX_MAC_BUF_RING_SIZE);", "mac_entries);")
    # The source ring always leaves one entry unoccupied. A partial refill
    # must fail here, before a command publishes the LMAC ring to firmware.
    head = replace(head, "rx_ring->refill_buf_ring.ring_id, rx_ring->bufs_max, done);",
                   "rx_ring->refill_buf_ring.ring_id, rx_ring->bufs_max, done);\n"
                   "\tif (ab->id.device == 0x110e && (done < 1 || done + 1 != rx_ring->bufs_max))\n"
                   "\t\treturn -ENOMEM;")
    return head + alloc


def polled_htt(text):
    # The Windows shim services CE and NAPI by polling. Only the six LMAC
    # setup messages are changed; leave PCIe, MHI and CE interrupts intact.
    marker = '\tath12k_dbg(ab, ATH12K_DBG_HAL,\n\t\t   "%s msi_addr_lo:'
    text = replace(text, marker, r'''	if (ab->id.device == 0x110e &&
	    (ring_type == HAL_RXDMA_BUF || ring_type == HAL_RXDMA_DST ||
	     ring_type == HAL_RXDMA_MONITOR_STATUS)) {
		/* No LMAC MSI target or low-watermark interrupt in this PE. */
		cmd->ring_msi_addr_lo = 0;
		cmd->ring_msi_addr_hi = 0;
		cmd->msi_data = 0;
		cmd->intr_info = 0;
		cmd->info2 = 0;
	}

''' + marker)
    # Keep samples comparable with quiet. Allow an outstanding CE4 packet
    # a bounded drain interval before submitting the next setup request.
    text = replace(text, "\tif (early != head)\n\t\tmsleep(100);",
                   "\tfor (int retry = 0; retry < 50 && *tail != head; ++retry)\n\t\tmsleep(10);")
    return text


def polled_board(text):
    text = replace(text, 'extern "C" int nw_board_option(const char *name, int fallback) {',
                   '''static int op13_rx64;
extern "C" int nw_board_option(const char *name, int fallback) {
    if (name && name[0]=='r' && name[1]=='x' && name[2]=='6' && name[3]=='4' && !name[4])
        return op13_rx64;''')
    text = replace(text, "    int wr = nw_wifi_start_seh(&plat, &board);",
                   "    op13_rx64 = dma_bytes >= (64u << 20) && dma_bus <= 0x100000000ULL - dma_bytes;\n"
                   "    int wr = nw_wifi_start_seh(&plat, &board);")
    # nw_sta_start queues a wildcard scan at stage 4. A second kick used to
    # retry after a failed first submission and obscure the original error.
    text = replace(text, "int scan_sent = 0, scan_logged = 0;", "int scan_observed = 0, scan_logged = 0;")
    text = replace(text, "if (!scan_sent && nw_wifi_stats.stage >= 4) {",
                   "if (!scan_observed && nw_wifi_stats.stage >= 4) {")
    text = replace(text, "scan_sent = 1;\n                int sr = nw_wifi_scan(NULL, 0);",
                   "scan_observed = 1; // nw_sta owns the initial request")
    text = replace(text, 'pw_text_kd(&t, "rc", sr);', 'pw_text_kd(&t, "auto", 1);')
    # No SSID or BSSID in the lab report. The count is sufficient for Q4.
    i = text.index("                for (int i = 0; i < cnt && i < 20; ++i) {")
    j = text.index("                if (cnt == 0) {", i)
    text = text[:i] + text[j:]
    return text


def defer_station(text):
    """Queue the phone's one STA until the complete data path is online."""
    old = "  if (g_hooks.registered) g_hooks.registered(hw); return 0; }"
    text = replace(text, old, '''  op13_queue_hw(hw);
  return 0; }''')
    text = replace(text, "static struct nw_wifi_hooks g_hooks;", r'''static struct nw_wifi_hooks g_hooks;

/* OP13 ordered begin. Registration occurs inside ath12k_mac_register(),
 * before the per-pdev HTT rings and interrupts. Do not call ->start() or
 * ->add_interface() recursively on that stack. The PE dispatcher is serial. */
static struct ieee80211_hw *op13_queued;
static int op13_online;
static void op13_queue_hw(struct ieee80211_hw *hw)
{
    op13_queued = hw;
    op13_online = 0;
}
static void op13_cancel_hw(struct ieee80211_hw *hw)
{
    if (op13_queued == hw) {
        op13_queued = 0;
        op13_online = 0;
    }
}
void op13_group_complete(void)
{
    if (op13_queued && op13_queued == g_hw)
        op13_online = 1;
}
int op13_dispatch_station(void)
{
    struct ieee80211_hw *hw = op13_queued;
    if (!op13_online || !hw || g_hw != hw)
        return 0;
    op13_cancel_hw(hw);
    if (!g_hooks.registered)
        return 0;
    lx_log(6, "wifi: station start after HTT and IRQ enable");
    g_hooks.registered(hw);
    return 1;
}
/* OP13 ordered end. */''')
    text = replace(text,"if (!hw) return; lx_free(hw->priv);",
                   "if (!hw) return; op13_cancel_hw(hw); lx_free(hw->priv);")
    return replace(text,"void ieee80211_unregister_hw(struct ieee80211_hw *hw) { (void)hw; }",
                   "void ieee80211_unregister_hw(struct ieee80211_hw *hw) { op13_cancel_hw(hw); }")


def ordered_core(text):
    marker = r'ath12k_dbg(ab, ATH12K_DBG_BOOT, "group %d started\n", ag->id);'
    assert text.index("ret = ath12k_core_hw_group_start(ag);") < text.index(marker)
    return replace(text, marker, marker + '''
        {
            extern void op13_group_complete(void);
            op13_group_complete();
        }''')


def ordered_worker(text):
    text = replace(text, "int nw_wifi_step(void) {", "extern int op13_dispatch_station(void);\nint nw_wifi_step(void) {")
    return replace(text, "irq_poll(); lx_pump(); nw_peach_step(); nw_sta_run(); wmi_stuck();",
                   """irq_poll(); lx_pump(); nw_peach_step();
  /* Wait for the outer worker, never a nested lx_pump(). Allow one more
   * IRQ drain between initial station setup and its first scan. */
  if (op13_dispatch_station()) { wmi_stuck(); return 1; }
  nw_sta_run(); wmi_stuck();""")


def paired_rx(text, windowed=False):
    # Keep the 4K ring but publish one 2K batch for the two 2K MAC rings.
    # The small-pool path still uses all usable entries. Replenishment after
    # startup is unchanged; no invented completions, duplicate slots or credits.
    text = replace(text,
        "int done = ath12k_dp_rx_bufs_replenish(ath12k_ab_to_dp(ab), rx_ring, &list, 0);",
        """int initial = ab->id.device == 0x110e && rx_ring->bufs_max == 4096 ? 2048 : 0;
	int done = ath12k_dp_rx_bufs_replenish(ath12k_ab_to_dp(ab), rx_ring, &list, initial);""")
    if windowed:
        # Q6 advanced past 169 but stopped after consuming 546 refill slots.
        # Publish a smaller first window only. Keep all normal replenishment
        # and each ring's capacity unchanged.
        text = replace(text,"rx_ring->bufs_max == 4096 ? 2048 : 0;",
                       "rx_ring->bufs_max == 4096 ? 256 : 0;")
    return replace(text, "done < 1 || done + 1 != rx_ring->bufs_max",
                   "done < 1 || (initial ? done != initial : done + 1 != rx_ring->bufs_max)")


def paired_htt(text):
    # Don't hold the setup sequence open for at least 20ms at every ring.
    # Match the polled transport: advance as soon as the shared tail catches
    # the head. Each wait is bounded. Sample only DMA memory in existing rings.
    old = """	msleep(20);
	u32 early = *tail;
	for (int retry = 0; retry < 50 && *tail != head; ++retry)
		msleep(10);"""
    new = r'''	u32 early = before;
	for (int retry = 0; retry < 250 && *tail != head; ++retry) {
		msleep(1);
		if (retry < 20)
			early = *tail;
	}
	if (!sel && (ring == 161 || ring == 169 || ring == 193)) {
		struct hal_srng *pool = &ab->hal.srng_list[160];
		struct hal_srng *a = &ab->hal.srng_list[161];
		struct hal_srng *b = &ab->hal.srng_list[169];
		if (pool->initialized && a->initialized && b->initialized &&
		    pool->ring_dir == HAL_SRNG_DIR_SRC && a->ring_dir == HAL_SRNG_DIR_SRC &&
		    b->ring_dir == HAL_SRNG_DIR_SRC && pool->u.src_ring.tp_addr &&
		    a->u.src_ring.tp_addr && b->u.src_ring.tp_addr) {
			dma_rmb();
			ath12k_info(ab, "rx_fill checkpoint=%u sent=%u consumed=%u mac0=%u mac1=%u\n",
				ring, pool->u.src_ring.hp, READ_ONCE(*pool->u.src_ring.tp_addr),
				READ_ONCE(*a->u.src_ring.tp_addr), READ_ONCE(*b->u.src_ring.tp_addr));
		}
	}'''
    return replace(text, old, new)


def paired_board(text):
    # File I/O in the middle of LMAC setup perturbs timing. Continue buffering
    # the same logs, and flush once after setup or immediately on a failure.
    text = replace(text, "(s[0]=='h' && s[1]=='t' && s[2]=='t' && s[3]=='_') ||",
                   "(s[0]=='h' && s[1]=='t' && s[2]=='t' && s[3]=='_' && s[4]=='s' && s[5]=='e') ||")
    return text


def drain_wmi(text):
    """Service real CE2 completions while waiting for the next WMI credit."""
    marker = "int ath12k_wmi_cmd_send(struct ath12k_wmi_pdev *wmi, struct sk_buff *skb,"
    helper = r'''/* Single PE worker. If an IRQ has not scheduled the receive work yet,
 * drain only a completed CE2 entry. Never infer a credit from a TX tail. */
static int op13_ce2_busy;
static unsigned op13_ce2_polls;
static unsigned op13_wmi_samples;
static struct hal_srng *op13_wmi_status(struct ath12k_base *ab)
{
	struct ath12k_ce_pipe *p = &ab->ce.ce_pipe[2];
	if (ab->id.device != 0x110e || !p->recv_cb || !p->status_ring ||
	    p->status_ring->hal_ring_id >= ARRAY_SIZE(ab->hal.srng_list))
		return NULL;
	struct hal_srng *s = &ab->hal.srng_list[p->status_ring->hal_ring_id];
	return s->initialized && s->ring_dir == HAL_SRNG_DIR_DST &&
	       s->u.dst_ring.hp_addr ? s : NULL;
}
static void op13_receive_credit(struct ath12k_base *ab)
{
	struct hal_srng *s = op13_wmi_status(ab);
	if (!s || op13_ce2_busy || test_bit(ATH12K_FLAG_CRASH_FLUSH, &ab->dev_flags))
		return;
	dma_rmb();
	u32 head = READ_ONCE(*s->u.dst_ring.hp_addr);
	if (head == s->u.dst_ring.tp || !s->entry_size || head >= s->ring_size ||
	    (head % s->entry_size))
		return;
	op13_ce2_busy = 1;
	++op13_ce2_polls;
	ath12k_ce_per_engine_service(ab, 2);
	op13_ce2_busy = 0;
}

'''
    text = replace(text,marker,helper+marker)
    text = replace(text,"ret = ath12k_wmi_cmd_send_nowait(wmi, skb, cmd_id);",
                   """ret = ath12k_wmi_cmd_send_nowait(wmi, skb, cmd_id);
		if (ret == -EAGAIN && cmd_id == WMI_PDEV_SET_PARAM_CMDID)
			op13_receive_credit(wmi_ab->ab);""")
    old = "ret = ath12k_wmi_cmd_send(wmi, skb, WMI_PDEV_SET_PARAM_CMDID);"
    return replace(text,old,r'''struct hal_srng *reply = op13_wmi_status(ar->ab);
	unsigned eid = wmi->eid;
	int trace = reply && eid < ATH12K_HTC_EP_COUNT && op13_wmi_samples < 8;
	int before = trace ? ar->ab->htc.endpoint[eid].tx_credits : -1;
	ret = ath12k_wmi_cmd_send(wmi, skb, WMI_PDEV_SET_PARAM_CMDID);
	if (trace) {
		++op13_wmi_samples;
		/* Give the firmware one worker turn. No synthetic grants or
		 * diagnostic transactions. The skb belongs to HTC on success. */
		if (!ret && !op13_ce2_busy) {
			msleep(1);
			op13_receive_credit(ar->ab);
		}
		ath12k_info(ar->ab, "rx_fill wmi=%u rc=%d eid=%u cr0=%d cr1=%d ce2h=%u ce2t=%u need=%u polls=%u\n",
			    param_id, ret, eid, before, ar->ab->htc.endpoint[eid].tx_credits,
			    READ_ONCE(*reply->u.dst_ring.hp_addr), reply->u.dst_ring.tp,
			    ar->ab->ce.ce_pipe[2].rx_buf_needed, op13_ce2_polls);
	}''')


def late_seed(text):
    """Allocate the empty SRNGs normally. Keep the first fill inside the
    existing allocator, just before scan, without rewinding either cursor."""
    mark = "static int ath12k_dp_rxdma_ring_buf_setup("
    start = text.index(mark)
    stop = text.index("\n}", start)+2
    code = text[start:stop].replace(mark,"static int op13_fill_rx(")
    code += r'''

static int ath12k_dp_rxdma_ring_buf_setup(struct ath12k_base *ab,
					  struct dp_rxdma_ring *rx_ring)
{
	if (ab->id.device != 0x110e)
		return op13_fill_rx(ab, rx_ring);
	struct hal_srng *ring = &ab->hal.srng_list[HAL_SRNG_SW2RXDMA_BUF0];
	if (rx_ring->refill_buf_ring.ring_id != HAL_SRNG_SW2RXDMA_BUF0 ||
	    !ring->initialized || ring->ring_dir != HAL_SRNG_DIR_SRC ||
	    !(ring->flags & HAL_SRNG_FLAGS_LMAC_RING) || ring->u.src_ring.hp ||
	    !ring->u.src_ring.tp_addr || READ_ONCE(*ring->u.src_ring.tp_addr))
		return -EINVAL;
	rx_ring->bufs_max = ring->num_entries;
	ath12k_info(ab, "rx_fill deferred entries=%u\n", ring->num_entries);
	return 0;
}

int op13_scan_refill(struct ath12k_base *ab)
{
	if (ab->id.device != 0x110e)
		return 0;
	struct ath12k_dp *dp = ath12k_ab_to_dp(ab);
	struct dp_rxdma_ring *rx = &dp->rx_refill_buf_ring;
	struct hal_srng *s = &ab->hal.srng_list[HAL_SRNG_SW2RXDMA_BUF0];
	if (!s->initialized || s->ring_dir != HAL_SRNG_DIR_SRC ||
	    !(s->flags & HAL_SRNG_FLAGS_LMAC_RING) || !s->u.src_ring.tp_addr ||
	    rx->refill_buf_ring.ring_id != HAL_SRNG_SW2RXDMA_BUF0 ||
	    rx->bufs_max != s->num_entries)
		return -EINVAL;
	/* Only the first scan on a freshly initialized ring is responsible
	 * for priming it. Normal completion-driven refills retain ownership. */
	if (s->u.src_ring.hp || READ_ONCE(*s->u.src_ring.tp_addr))
		return 0;
	return op13_fill_rx(ab, rx);
}'''
    return text[:start]+code+text[stop:]


def scan_refill(text):
    return replace(text,"\tret = ath12k_wmi_send_scan_start_cmd(ar, arg);",
                   """	extern int op13_scan_refill(struct ath12k_base *ab);
	ret = op13_scan_refill(ar->ab);
	if (ret)
		return ret;
	ret = ath12k_wmi_send_scan_start_cmd(ar, arg);""")


def mode_response(text):
    """Serialize the Peach DBS switch and HTT negotiation on the PE worker."""
    marker = "int ath12k_wmi_set_hw_mode(struct ath12k_base *ab,"
    helper = r'''/* One serialized PE dispatcher. Only a matching PDEV response can
 * finish this command. No pointer into the received skb is retained. */
struct op13_mode_ack {
	struct ath12k_base *owner;
	struct completion done;
	u32 status, mode;
};
static struct op13_mode_ack op13_mode;

static void op13_mode_event(struct ath12k_base *ab, const u8 *buf, u32 n)
{
	if (!ab || ab != op13_mode.owner || completion_done(&op13_mode.done))
		return;
	while (n >= sizeof(__le32)) {
		__le32 hdr;
		memcpy(&hdr, buf, sizeof(hdr));
		u32 length = le32_get_bits(hdr, WMI_TLV_LEN);
		u32 tag = le32_get_bits(hdr, WMI_TLV_TAG);
		buf += sizeof(hdr);
		n -= sizeof(hdr);
		if (length > n)
			return;
		if (tag == WMI_TAG_PDEV_SET_HW_MODE_RESPONSE_EVENT) {
			__le32 fields[3];
			if (length < sizeof(fields))
				return;
			memcpy(fields, buf, sizeof(fields));
			if (le32_to_cpu(fields[0]) == WMI_PDEV_ID_SOC) {
				op13_mode.status = le32_to_cpu(fields[1]);
				op13_mode.mode = le32_to_cpu(fields[2]);
				complete(&op13_mode.done);
				return;
			}
		}
		buf += length;
		n -= length;
	}
}

static int op13_wait_mode(struct ath12k_base *ab, u32 mode)
{
	long got = wait_for_completion_timeout(&op13_mode.done, msecs_to_jiffies(500));
	op13_mode.owner = NULL;
	int result = !got ? -ETIMEDOUT :
		(op13_mode.status || op13_mode.mode != mode) ? -EPROTO : 0;
	ath12k_info(ab, "rx_fill dbs ack=%u status=%u mode=%u rc=%d\n",
		    !!got, op13_mode.status, op13_mode.mode, result);
	return result;
}

'''
    text = replace(text, marker, helper + marker)
    issue = "\tret = ath12k_wmi_cmd_send(&wmi_ab->wmi[0], skb, WMI_PDEV_SET_HW_MODE_CMDID);"
    text = replace(text, issue, r'''	bool sync = ab->id.device == 0x110e && mode == WMI_HOST_HW_MODE_DBS;
	if (sync) {
		if (op13_mode.owner) {
			dev_kfree_skb(skb);
			return -EBUSY;
		}
		init_completion(&op13_mode.done);
		op13_mode.mode = op13_mode.status = ~0U;
		op13_mode.owner = ab;
	}
''' + issue + r'''
	if (sync) {
		/* A successful submission transfers skb ownership to HTC,
		 * even when the following response times out. */
		if (!ret)
			return op13_wait_mode(ab, mode);
		op13_mode.owner = NULL;
	}''')
    return replace(text, "\t\t/* Process all the WMI events here */", r'''		/* Process all the WMI events here */
	case WMI_PDEV_SET_HW_MODE_RESP_EVENTID:
		op13_mode_event(ab, skb->data, skb->len);
		break;''')


def transport_status(text):
    """Retain counters in the C8 report. Never send register addresses."""
    text = replace(text, 'lx_log(3, "stuck: ce%d status sw ', 'lx_log(3, "rx_fill ce%d status sw ')
    text = replace(text, 'lx_log(3, "stuck: ce%d buf sw ', 'lx_log(3, "rx_fill ce%d buf sw ')
    text = replace(text, 'lx_log(3, "stuck: aer at %x ue %08x mask %08x ce %08x cap %08x", at, ue, uem, ces, cap);',
                   'lx_log(3, "rx_fill aer ue=%08x ce=%08x", ue, ces);')
    return replace(text, 'lx_log(3, "stuck: sh984=', r'''lx_log(3, "rx_fill mhi status=%x ctrl=%x rdp4k=%u wrp4k=%u",
             readl(m + 0x48), readl(m + 0x38), !(ab->hal.rdp.paddr & 4095), !(ab->hal.wrp.paddr & 4095));
      lx_log(3, "stuck: sh984=''')


def page_wrp(text):
    """Give only the 110e write-pointer table its own coherent page."""
    marker = 'static int ath12k_hal_alloc_cont_wrp(struct ath12k_hal *hal)'
    line = '\tsize = sizeof(u32) * (HAL_SRNG_NUM_PMAC_RINGS + HAL_SRNG_NUM_DMAC_RINGS);'
    text = replace(text, line, '\tsize = op13_wrp_size(hal);', 2)
    text = replace(text, marker, r'''static size_t op13_wrp_size(struct ath12k_hal *hal)
{
	const struct ath12k_base *ab = container_of(hal, struct ath12k_base, hal);
	size_t bytes = sizeof(u32) * (HAL_SRNG_NUM_PMAC_RINGS + HAL_SRNG_NUM_DMAC_RINGS);

	if (ab->id.device == 0x110e && bytes < PAGE_SIZE)
		return PAGE_SIZE;
	return bytes;
}

''' + marker)
    mark = '\tif (!hal->wrp.vaddr)\n\t\treturn -ENOMEM;'
    return replace(text, mark, mark + r'''
	if (size == PAGE_SIZE && (hal->wrp.paddr & (PAGE_SIZE - 1))) {
		dma_free_coherent(hal->dev, size, hal->wrp.vaddr, hal->wrp.paddr);
		hal->wrp.vaddr = NULL;
		return -EINVAL;
	}''')


def scan_rings(text):
    """Publish the HTC receive setup only after the scan vdev exists."""
    start = 'int ath12k_dp_rx_htt_setup(struct ath12k_base *ab)'
    text = replace(text, start, 'static int op13_configure_rings(struct ath12k_base *ab)')
    marker = 'extern int nw_board_option(const char *name, int fallback);'
    helper = r'''/* OP13 scan rings begin. One PE worker, one radio. Never submit a
 * second copy of a partially programmed ring set on the same bring-up. */
static struct ath12k_base *op13_ring_owner;
enum op13_ring_state { OP13_NONE, OP13_WAIT, OP13_BUSY, OP13_READY, OP13_FAILED };
static enum op13_ring_state op13_rings;

int ath12k_dp_rx_htt_setup(struct ath12k_base *ab)
{
	if (ab->id.device != 0x110e)
		return op13_configure_rings(ab);
	if (op13_rings == OP13_BUSY)
		return -EBUSY;
	op13_ring_owner = ab;
	op13_rings = OP13_WAIT;
	ath12k_info(ab, "rx_fill rings=queued\n");
	return 0;
}

int op13_prime_scan(struct ath12k_base *ab)
{
	if (ab->id.device != 0x110e)
		return 0;
	if (op13_ring_owner != ab || op13_rings == OP13_NONE)
		return -EINVAL;
	if (op13_rings == OP13_READY)
		return 0;
	if (op13_rings != OP13_WAIT)
		return -EBUSY;

	op13_rings = OP13_BUSY;
	int ret = op13_scan_refill(ab);
	if (!ret)
		ret = op13_configure_rings(ab);
	op13_rings = ret ? OP13_FAILED : OP13_READY;
	ath12k_info(ab, "rx_fill rings=scan rc=%d cr=%d\n", ret,
		    ab->htc.endpoint[ATH12K_HTC_EP_2].tx_credits);
	return ret;
}
/* OP13 scan rings end. */

'''
    return replace(text, marker, helper + marker)


def call_scan_rings(text):
    text = replace(scan_refill(text), 'op13_scan_refill(', 'op13_prime_scan(', 2)
    marker = '\tret = ath12k_wmi_send_scan_start_cmd(ar, arg);'
    return replace(text, marker, marker + r'''
	if (ar->ab->id.device == 0x110e)
		ath12k_info(ar->ab, "rx_fill scan_submit rc=%d cr=%d\n", ret,
			    ar->ab->htc.endpoint[ATH12K_HTC_EP_2].tx_credits);''')


def scan_events(text):
    """Track firmware progress without collecting AP data or packet contents."""
    marker = "static void ath12k_scan_event(struct ath12k_base *ab, struct sk_buff *skb)"
    helper = r'''/* Scan counters for one dispatch thread. Clear before publishing the
 * receive rings. No pointers, channel numbers or frame data enter the log. */
static struct op13_scan_events {
	unsigned events, last, raw, bad, other, mapped, mask, reason, mgmt;
} op13_evt;

void op13_scan_trace(struct ath12k_base *ab, int point, int rc)
{
	if (ab->id.device != 0x110e)
		return;
	if (point == 0)
		memset(&op13_evt, 0, sizeof(op13_evt));
	struct hal_srng *s = op13_wmi_status(ab);
	u32 head = s ? READ_ONCE(*s->u.dst_ring.hp_addr) : ~0U;
	u32 tail = s ? s->u.dst_ring.tp : ~0U;
	ath12k_info(ab, "rx_fill scan_pt=%d rc=%d cr=%d ce2=%u/%u ev=%u last=%x raw=%u bad=%u other=%u map=%u mask=%x reason=%u mgmt=%u\n",
		    point, rc, ab->htc.endpoint[ATH12K_HTC_EP_2].tx_credits, head, tail,
		    op13_evt.events, op13_evt.last, op13_evt.raw, op13_evt.bad,
		    op13_evt.other, op13_evt.mapped, op13_evt.mask, op13_evt.reason,
		    op13_evt.mgmt);
}

'''
    text = replace(text, marker, helper + marker)
    site = "\tswitch (id) {\n\t\t/* Process all the WMI events here */"
    text = replace(text, site, r'''	if (ab->id.device == 0x110e) {
		++op13_evt.events;
		op13_evt.last = id;
		if (id == WMI_MGMT_RX_EVENTID)
			++op13_evt.mgmt;
		if (id == WMI_SCAN_EVENTID)
			++op13_evt.raw;
	}
''' + site)
    text = replace(text, '\t\tath12k_warn(ab, "failed to extract scan event");',
                   '\t\t++op13_evt.bad;\n\t\tath12k_warn(ab, "failed to extract scan event");')
    text = replace(text, '\t\tath12k_warn(ab, "Received scan event for unknown vdev");',
                   '\t\t++op13_evt.other;\n\t\tath12k_warn(ab, "Received scan event for unknown vdev");')
    label = '\tswitch (le32_to_cpu(scan_ev.event_type)) {'
    return replace(text, label, r'''	++op13_evt.mapped;
	op13_evt.mask |= le32_to_cpu(scan_ev.event_type);
	op13_evt.reason = le32_to_cpu(scan_ev.reason);
''' + label)


def scan_progress(text):
    text = call_scan_rings(text)
    marker = '\tret = op13_prime_scan(ar->ab);'
    text = replace(text, marker, '''	extern void op13_scan_trace(struct ath12k_base *, int, int);
	op13_scan_trace(ar->ab, 0, 0);
''' + marker)
    marker = '\tret = ath12k_wmi_send_scan_start_cmd(ar, arg);'
    text = replace(text, marker, '\top13_scan_trace(ar->ab, 1, 0);\n' + marker)
    marker = '\tret = wait_for_completion_timeout(&ar->scan.started, 1 * HZ);'
    text = replace(text, marker, marker + '\n\top13_scan_trace(ar->ab, 2, !!ret);')
    code = '\t\tret = ath12k_scan_stop(ar);\n\t\tif (ret)\n\t\t\tath12k_warn(ar->ab, "failed to stop scan: %d\\n", ret);'
    start = text.index('static int ath12k_start_scan(')
    stop = text.index('\n}', start)
    body = replace(text[start:stop], code, code.replace('if (ret)', 'op13_scan_trace(ar->ab, 3, ret);\n\t\tif (ret)'))
    text = text[:start]+body+text[stop:]
    # The stock exit path submits an unrelated background 11d scan even
    # when foreground setup failed. Complete its preparation in that case.
    begin = text.index('\tif (ar->state_11d == ATH12K_11D_PREPARING &&', text.index('ret = ath12k_start_scan(ar, arg);'))
    end = text.index('\n\treturn ret;', begin)
    old = text[begin:end]
    target = '\t\tath12k_mac_11d_scan_start(ar, arvif->vdev_id);'
    return text[:begin]+replace(old,target,r'''	{
		if (ret && ar->ab->id.device == 0x110e) {
			ar->state_11d = ATH12K_11D_IDLE;
			complete(&ar->completed_11d_scan);
		} else {
			ath12k_mac_11d_scan_start(ar, arvif->vdev_id);
		}
	}''')+text[end:]


def compact_rings(text):
    """Use the smaller, matched scan layout on the two-MAC PE target only."""
    text = replace(text, "int refill_entries = full ? 4096 :", "int refill_entries = full ? 512 :")
    text = replace(text, "int mac_entries = full ? 2048 :", "int mac_entries = full ? 512 :")
    text = replace(text, "DP_RXDMA_ERR_DST_RING_SIZE);", "full ? 128 : DP_RXDMA_ERR_DST_RING_SIZE);")
    text = replace(text, "DP_RXDMA_MON_STATUS_RING_SIZE);", "full ? 64 : DP_RXDMA_MON_STATUS_RING_SIZE);")
    return replace(text, "rx_fill plan=%d mac=%d full=%d", "rx_fill plan=%d mac=%d compact=%d")


def require_consumed(text):
    """An accepted HTC skb already belongs to HTC. Never free it on timeout."""
    i = text.index("static void op13_sample_htt(")
    j = text.index("\n}", i)
    body = replace(text[i:j], "static void op13_sample_htt(", "static int op13_sample_htt(")
    body = replace(body, "return;", "return -EINVAL;", 4)
    body = replace(body, "\tvolatile u32 *tail =", """	if (!s->initialized || s->ring_dir != HAL_SRNG_DIR_SRC)
		return -EINVAL;
	volatile u32 *tail =""")
    text = text[:i]+body+r'''
	dma_rmb();
	if (ab->id.device == 0x110e && READ_ONCE(*tail) != head) {
		ath12k_info(ab, "rx_fill stalled=%u sel=%d hp=%u tp=%u\n",
			    ring, sel, head, READ_ONCE(*tail));
		return -ETIMEDOUT;
	}
	return 0;'''+text[j:]
    for selection in (0, 1):
        old = f"\tif (!ret) op13_sample_htt(ab, dp->eid, ring_id, {selection});"
        text = replace(text, old, f"""	if (!ret && ab->id.device == 0x110e)
		return op13_sample_htt(ab, dp->eid, ring_id, {selection});""")
    return text


def publish_after_config(text):
    """Keep the supply head at zero through both MACs and both filters."""
    old = r'''	op13_rings = OP13_BUSY;
	int ret = op13_scan_refill(ab);
	if (!ret)
		ret = op13_configure_rings(ab);'''
    new = r'''	op13_rings = OP13_BUSY;
	struct hal_srng *s = &ab->hal.srng_list[HAL_SRNG_SW2RXDMA_BUF0];
	if (!s->initialized || s->ring_dir != HAL_SRNG_DIR_SRC ||
	    !(s->flags & HAL_SRNG_FLAGS_LMAC_RING) || !s->u.src_ring.tp_addr ||
	    s->u.src_ring.hp || READ_ONCE(*s->u.src_ring.tp_addr)) {
		op13_rings = OP13_FAILED;
		return -EINVAL;
	}
	int ret = op13_configure_rings(ab);
	dma_rmb();
	if (!ret && (s->u.src_ring.hp || READ_ONCE(*s->u.src_ring.tp_addr)))
		ret = -EBUSY;
	if (!ret)
		ret = op13_scan_refill(ab);
	if (!ret && !s->u.src_ring.hp)
		ret = -EIO;
	ath12k_info(ab, "rx_fill posted_after_config hp=%u tp=%u rc=%d\n",
		    s->u.src_ring.hp, READ_ONCE(*s->u.src_ring.tp_addr), ret);'''
    return replace(text, old, new)


def observe_start(text):
    site = "\tret = op13_prime_scan(ar->ab);\n\tif (ret)\n\t\treturn ret;"
    return replace(text, site, """	ret = op13_prime_scan(ar->ab);
	if (ret) {
		op13_scan_trace(ar->ab, 4, ret);
		return ret;
	}""")


def ce_reply_space(text):
    """Give Peach CE2 room for a full inbound HTC frame, never enlarge TX."""
    site = "static int ath12k_ce_rx_buf_enqueue_pipe("
    text = replace(text,site,r'''static unsigned int op13_rx_room(struct ath12k_base *ab, int id,
				 const struct ce_attr *attr)
{
	if (ab->id.device == 0x110e && id == 2 && !attr->src_nentries &&
	    attr->dest_nentries == 64 && attr->src_sz_max == 2048 && attr->recv_cb)
		return ATH12K_HTC_MAX_LEN;
	return attr->src_sz_max;
}

static unsigned int op13_peak_rx, op13_dropped_rx;
void op13_rx_counters(unsigned int *peak, unsigned int *dropped)
{
	*peak = op13_peak_rx;
	*dropped = op13_dropped_rx;
}

''' + site)
    text = replace(text,'params.max_buffer_len = ab->hw_params->host_ce_config[ce_id].src_sz_max;',
                   'params.max_buffer_len = op13_rx_room(ab, ce_id, &ab->hw_params->host_ce_config[ce_id]);')
    text = replace(text,'pipe->buf_sz = attr->src_sz_max;',r'''pipe->buf_sz = op13_rx_room(ab, i, attr);
		if (i == 2)
			op13_peak_rx = op13_dropped_rx = 0;''')
    marker='\t\tif (unlikely(max_nbytes < nbytes || nbytes == 0)) {'
    return replace(text,marker,r'''		if (pipe->pipe_num == 2) {
			if (nbytes > op13_peak_rx)
				op13_peak_rx = nbytes;
			if (max_nbytes < nbytes || !nbytes)
				++op13_dropped_rx;
		}
''' + marker)


def scan_io(text):
    """Only report counters sampled from existing rings, no payloads."""
    marker = '\t\t    op13_evt.mgmt);'
    return replace(text,marker,marker+r'''
	extern void op13_rx_counters(unsigned int *, unsigned int *);
	unsigned peak, dropped;
	op13_rx_counters(&peak, &dropped);
	u32 write = ~0U, read = ~0U, rxhead = ~0U, rxtail = ~0U;
	struct ath12k_ce_ring *w = ab->ce.ce_pipe[3].src_ring;
	dma_rmb();
	if (w && w->hal_ring_id < ARRAY_SIZE(ab->hal.srng_list)) {
		struct hal_srng *tx = &ab->hal.srng_list[w->hal_ring_id];
		if (tx->initialized && tx->ring_dir == HAL_SRNG_DIR_SRC && tx->u.src_ring.tp_addr) {
			write = tx->u.src_ring.hp;
			read = READ_ONCE(*tx->u.src_ring.tp_addr);
		}
	}
	struct hal_srng *rx = &ab->hal.srng_list[HAL_SRNG_SW2RXDMA_BUF0];
	if (rx->initialized && rx->ring_dir == HAL_SRNG_DIR_SRC && rx->u.src_ring.tp_addr) {
		rxhead = rx->u.src_ring.hp;
		rxtail = READ_ONCE(*rx->u.src_ring.tp_addr);
	}
	ath12k_info(ab, "rx_fill io_pt=%d ce3=%u/%u refill=%u/%u room=%u peak=%u badlen=%u\n",
		    point, write, read, rxhead, rxtail, ab->ce.ce_pipe[2].buf_sz, peak, dropped);''')


def setup_reply(text):
    """Check the 110e HTT version before using the longer setup message.

    Wire definitions: OnePlusOSS SM8750 fw-api/fw/htt.h, HTT 3.68,
    htt_sring_setup_t and htt_sring_setup_done_t. Only the 6 LMAC
    setup commands can request a completion. The HTC TX callback still
    owns successful sends; a setup failure cannot free its buffer.
    """
    before = 'void ath12k_dp_htt_htc_t2h_msg_handler('
    helper = r'''/* OP13 HTT reply begin */
struct op13_htt_pending {
	struct ath12k_base *owner;
	struct completion done;
	u32 match, status;
	int supported;
};
static struct op13_htt_pending op13_reply;

static bool op13_extended_setup(struct ath12k_base *ab, struct ath12k_dp *dp)
{
	return ab->id.device == 0x110e && dp->htt_tgt_ver_major == 3 &&
	       dp->htt_tgt_ver_minor >= 68;
}

static void op13_on_setup(struct ath12k_base *ab, const u8 *bytes, unsigned int n)
{
	__le32 raw;
	if (n != sizeof(raw) || !ab || ab != op13_reply.owner ||
	    completion_done(&op13_reply.done))
		return;
	memcpy(&raw, bytes, sizeof(raw));
	u32 word = le32_to_cpu(raw);
	if ((word & 0xffffffU) != op13_reply.match)
		return;
	op13_reply.status = word >> 24;
	complete(&op13_reply.done);
}

static int op13_expect_setup(struct ath12k_base *ab, struct htt_srng_setup_cmd *cmd)
{
	if (op13_reply.owner)
		return -EBUSY;
	op13_reply.match = (le32_to_cpu(cmd->info0) & 0xffff00U) | 0x1a;
	op13_reply.status = ~0U;
	init_completion(&op13_reply.done);
	op13_reply.owner = ab;
	cmd->info2 |= cpu_to_le32(HTT_SRNG_SETUP_CMD_INFO2_RESPONSE_REQUIRED);
	return 0;
}

static int op13_finish_setup(struct ath12k_base *ab, u32 ring, int transport)
{
	if (op13_reply.owner != ab)
		return transport;
	long got = !transport && wait_for_completion_timeout(&op13_reply.done, msecs_to_jiffies(250));
	op13_reply.owner = NULL;
	if (transport)
		return transport;
	if (got)
		op13_reply.supported = 1;
	else if (!op13_reply.supported)
		op13_reply.supported = -1;
	/* A target that never answered the first request gets the stock
	 * no-reply path. Do not count this as a successful firmware ACK. */
	int rc = got ? (op13_reply.status ? -EPROTO : 0) :
		op13_reply.supported > 0 ? -ETIMEDOUT : 0;
	ath12k_info(ab, "rx_fill setup=%u ack=%d status=%u rc=%d\n",
		    ring, !!got, op13_reply.status, rc);
	return rc;
}
/* OP13 HTT reply end. */
'''
    text = replace(text, before, helper + before)
    marker = '\ttype = le32_get_bits(resp->version_msg.version, HTT_T2H_MSG_TYPE);'
    text = replace(text, marker, r'''	if (skb->len < sizeof(__le32)) {
		dev_kfree_skb_any(skb);
		return;
	}
''' + marker + r'''
	if ((unsigned int)type == 0x1a && ab->id.device == 0x110e) {
		op13_on_setup(ab, skb->data, skb->len);
		dev_kfree_skb_any(skb);
		return;
	}''')
    start = text.index('int ath12k_dp_tx_htt_srng_setup(')
    end = text.index('\n}',start)
    fn = text[start:end]
    fn = replace(fn,'int len = sizeof(*cmd);',r'''bool extended = op13_extended_setup(ab, dp);
	_Static_assert(sizeof(*cmd) == 52, "Verify the HTT setup extension");
	int len = sizeof(*cmd) + (extended ? sizeof(__le32) : 0);''')
    fn = replace(fn,'cmd = (struct htt_srng_setup_cmd *)skb->data;',
                 '''cmd = (struct htt_srng_setup_cmd *)skb->data;
	/* The added IPA thresholds and the enable bit remain zero. */
	memset(cmd, 0, len);''')
    mark = '\tath12k_info(ab, "htt_cfg ring='
    fn = replace(fn,mark,r'''	if (extended) {
		if (ring_id == HAL_SRNG_SW2RXDMA_BUF0 && !op13_reply.owner)
			op13_reply.supported = 0;
		if (op13_reply.supported >= 0) {
			ret = op13_expect_setup(ab, cmd);
			if (ret)
				goto err_free;
		}
	}
''' + mark)
    send = r'''	if (!ret && ab->id.device == 0x110e)
		return op13_sample_htt(ab, dp->eid, ring_id, 0);'''
    fn = replace(fn,send,r'''	if (ret && extended)
		op13_finish_setup(ab, ring_id, ret);
	if (!ret && ab->id.device == 0x110e) {
		int rc = op13_sample_htt(ab, dp->eid, ring_id, 0);
		return extended ? op13_finish_setup(ab, ring_id, rc) : rc;
	}''')
    return text[:start]+fn+text[end:]


def wmi_echo(text):
    """Compare a standard local firmware echo before/after RX setup."""
    marker = "static void ath12k_wmi_op_rx(struct ath12k_base *ab, struct sk_buff *skb)"
    helper = r'''/* OP13 WMI echo begin */
static struct op13_echo {
	struct ath12k_base *owner;
	struct completion done;
	u32 value;
	int enabled;
} op13_echo;

static void op13_on_echo(struct ath12k_base *ab, const u8 *data, unsigned n)
{
	__le32 pair[2];
	if (n != sizeof(pair) || !ab || op13_echo.owner != ab ||
	    completion_done(&op13_echo.done))
		return;
	memcpy(pair, data, sizeof(pair));
	if (le32_get_bits(pair[0], WMI_TLV_TAG) == WMI_TAG_ECHO_EVENT &&
	    le32_get_bits(pair[0], WMI_TLV_LEN) == sizeof(__le32) &&
	    le32_to_cpu(pair[1]) == op13_echo.value)
		complete(&op13_echo.done);
}

void op13_check_echo(struct ath12k_base *ab, int point)
{
	if (!ab || ab->id.device != 0x110e || op13_echo.owner ||
	    (point && !op13_echo.enabled))
		return;
	if (!point)
		op13_echo.enabled = 0;
	struct ath12k_wmi_pdev *wmi = &ab->wmi_ab.wmi[0];
	__le32 payload[2];
	struct sk_buff *skb = ath12k_wmi_alloc_skb(&ab->wmi_ab, sizeof(payload));
	if (!skb)
		return;
	payload[0] = ath12k_wmi_tlv_cmd_hdr(WMI_TAG_ECHO_CMD, sizeof(payload));
	payload[1] = cpu_to_le32(++op13_echo.value);
	memcpy(skb->data, payload, sizeof(payload));
	init_completion(&op13_echo.done);
	op13_echo.owner = ab;
	int ret = -EAGAIN;
	/* Only try to queue if the transport can take the packet. A timeout
	 * of this optional measurement must not replace the real scan error. */
	for (int i = 0; i < 100 && ret == -EAGAIN; ++i) {
		if (test_bit(ATH12K_FLAG_CRASH_FLUSH, &ab->dev_flags)) {
			ret = -ESHUTDOWN;
			break;
		}
		ret = ath12k_wmi_cmd_send_nowait(wmi, skb, WMI_ECHO_CMDID);
		if (ret == -EAGAIN)
			msleep(1);
	}
	if (ret)
		dev_kfree_skb(skb);
	long got = !ret && wait_for_completion_timeout(&op13_echo.done, msecs_to_jiffies(300));
	op13_echo.owner = NULL;
	op13_echo.enabled = !!got;
	ath12k_info(ab, "rx_fill echo_pt=%d submit=%d ack=%d cr=%d\n",
		    point, ret, !!got, ab->htc.endpoint[ATH12K_HTC_EP_2].tx_credits);
}
/* OP13 WMI echo end. */

'''
    text = replace(text,marker,helper+marker)
    return replace(text, '\tcase WMI_PDEV_SET_HW_MODE_RESP_EVENTID:',
                   '''	case WMI_ECHO_EVENTID:
		op13_on_echo(ab, skb->data, skb->len);
		break;
	case WMI_PDEV_SET_HW_MODE_RESP_EVENTID:''')


def ring_echo(text):
    return replace(text,'\tint ret = op13_configure_rings(ab);',r'''	extern void op13_check_echo(struct ath12k_base *, int);
	struct ath12k_dp *dp = ath12k_ab_to_dp(ab);
	ath12k_info(ab, "rx_fill htt_version=%u.%u\n",
		    dp->htt_tgt_ver_major, dp->htt_tgt_ver_minor);
	op13_check_echo(ab, 0);
	int ret = op13_configure_rings(ab);
	op13_check_echo(ab, ret ? 2 : 1);''')


def trace_control_steps(text):
    """Keep a bounded summary at the end of the USB history window."""
    marker = "static struct op13_echo {"
    text = replace(text,marker,r'''static struct op13_control_path {
	int tried, passed, last, first_miss, rc;
} op13_path;

void op13_echo_summary(struct ath12k_base *ab)
{
	ath12k_info(ab, "rx_fill path tried=%d passed=%d last=%d miss=%d rc=%d\n",
		    op13_path.tried, op13_path.passed, op13_path.last,
		    op13_path.first_miss, op13_path.rc);
}

''' + marker)
    text = replace(text,"""	if (!point)
		op13_echo.enabled = 0;""",r'''	if (!point) {
		op13_echo.enabled = 0;
		op13_path = (struct op13_control_path){ .last = -1, .first_miss = -1 };
	}
	++op13_path.tried;''')
    i = text.index('void op13_check_echo(')
    j = text.index('\n}',i)
    part = text[i:j]
    part = replace(part,"\tif (!skb)\n\t\treturn;",r'''	if (!skb) {
		op13_path.first_miss = point;
		op13_path.rc = -ENOMEM;
		op13_echo.enabled = 0;
		return;
	}''')
    part = replace(part,"\top13_echo.enabled = !!got;",r'''	op13_echo.enabled = !!got;
	if (got) {
		++op13_path.passed;
		op13_path.last = point;
	} else {
		op13_path.first_miss = point;
		op13_path.rc = ret ? ret : -ETIMEDOUT;
	}''')
    return text[:i]+part+text[j:]


def trace_setup_steps(text):
    """Only retain reply metadata and the matching sequence number."""
    marker = "static struct op13_htt_pending op13_reply;"
    text = replace(text,marker,marker+r'''
static struct op13_setup_stats {
	unsigned requests, replies, accepted, rejected, size, pdev, ring, status;
} op13_setup_stats;

extern void op13_check_echo(struct ath12k_base *, int);
void op13_setup_summary(struct ath12k_base *ab)
{
	struct op13_setup_stats *m = &op13_setup_stats;
	struct ath12k_dp *dp = ath12k_ab_to_dp(ab);
	ath12k_info(ab, "rx_fill setup_summary ver=%u.%u req=%u rx=%u ok=%u err=%u size=%u pdev=%u id=%u status=%u\n",
		    dp->htt_tgt_ver_major, dp->htt_tgt_ver_minor, m->requests, m->replies,
		    m->accepted, m->rejected, m->size, m->pdev, m->ring, m->status);
}
''')
    marker = "\t\top13_on_setup(ab, skb->data, skb->len);"
    text = replace(text,marker,r'''		/* Diagnostic only. Exact length, owner, and tag checks below
		 * remain mandatory to complete an outstanding request. */
		u32 word = le32_to_cpu(resp->version_msg.version);
		op13_setup_stats.replies++;
		op13_setup_stats.size = skb->len;
		op13_setup_stats.pdev = (word >> 8) & 0xff;
		op13_setup_stats.ring = (word >> 16) & 0xff;
		op13_setup_stats.status = word >> 24;
''' + marker)
    text = replace(text,"\top13_reply.status = word >> 24;",r'''	op13_reply.status = word >> 24;
	if (op13_reply.status)
		op13_setup_stats.rejected++;
	else
		op13_setup_stats.accepted++;''')
    text = replace(text,"\top13_reply.owner = ab;",r'''	op13_reply.owner = ab;
	++op13_setup_stats.requests;''')
    text = replace(text,"""		if (ring_id == HAL_SRNG_SW2RXDMA_BUF0 && !op13_reply.owner)
			op13_reply.supported = 0;""",r'''		if (ring_id == HAL_SRNG_SW2RXDMA_BUF0 && !op13_reply.owner) {
			op13_reply.supported = 0;
			op13_setup_stats = (struct op13_setup_stats){};
		}''')
    text = replace(text, '\t\treturn extended ? op13_finish_setup(ab, ring_id, rc) : rc;',r'''		if (extended)
			rc = op13_finish_setup(ab, ring_id, rc);
		if (!rc)
			op13_check_echo(ab, ring_id);
		return rc;''')
    return replace(text, '''	if (!ret && ab->id.device == 0x110e)
		return op13_sample_htt(ab, dp->eid, ring_id, 1);''',r'''	if (!ret && ab->id.device == 0x110e) {
		int rc = op13_sample_htt(ab, dp->eid, ring_id, 1);
		if (!rc)
			op13_check_echo(ab, 1000 + ring_id);
		return rc;
	}''')


def summarize_setup(text):
    return replace(text,"\top13_check_echo(ab, ret ? 2 : 1);",r'''	extern void op13_setup_summary(struct ath12k_base *);
	extern void op13_echo_summary(struct ath12k_base *);
	op13_setup_summary(ab);
	op13_echo_summary(ab);''')


def prime_after_common(text):
    """Send the firmware supply ring first, then fill it before either MAC."""
    start = text.index('static int op13_configure_rings(')
    stop = text.index('\n}',start)
    part = text[start:stop]
    marker = '\tif (ab->hw_params->rx_mac_buf_ring) {'
    part = replace(part,marker,r'''	if (ab->id.device == 0x110e) {
		extern void op13_check_echo(struct ath12k_base *, int);
		struct hal_srng *pool = &ab->hal.srng_list[HAL_SRNG_SW2RXDMA_BUF0];
		dma_rmb();
		if (!pool->initialized || pool->ring_dir != HAL_SRNG_DIR_SRC ||
		    !(pool->flags & HAL_SRNG_FLAGS_LMAC_RING) || !pool->u.src_ring.tp_addr ||
		    pool->u.src_ring.hp || READ_ONCE(*pool->u.src_ring.tp_addr))
			return -EBUSY;
		ret = op13_scan_refill(ab);
		if (ret || !pool->u.src_ring.hp)
			return ret ? ret : -EIO;
		op13_check_echo(ab, 1600);
	}

''' + marker)
    text = text[:start]+part+text[stop:]
    old = r'''	if (!ret && (s->u.src_ring.hp || READ_ONCE(*s->u.src_ring.tp_addr)))
		ret = -EBUSY;
	if (!ret)
		ret = op13_scan_refill(ab);
'''
    text = replace(text,old,'')
    return replace(text,'rx_fill posted_after_config hp=', 'rx_fill before_mac hp=')


def check_all_replies(text):
    # The first shared-ring response on PJZ110 reported a different ID.
    # Keep each match strict. Do not drop the request bit for the MACs.
    old = r'''		if (op13_reply.supported >= 0) {
			ret = op13_expect_setup(ab, cmd);
			if (ret)
				goto err_free;
		}'''
    new = r'''		ret = op13_expect_setup(ab, cmd);
		if (ret)
			goto err_free;'''
    return replace(text,old,new)


def second_mac_first(text):
    """Keep each MAC with its allocated rings. Only swap the two submissions."""
    a = text.index('static int op13_configure_rings(')
    b = text.index('\n}',a)
    part = text[a:b]
    begin = part.index('\t\t\tring_id = dp->rx_mac_buf_ring[i].ring_id;')
    end = part.index('\n\t\t}',begin)
    loop = part[begin:end]
    pair = r'''			/* OP13 MAC submission begin */
			int mac = ab->id.device == 0x110e &&
				  ab->hw_params->num_rxdma_per_pdev == 2 ? 1 - i : i;
'''
    loop = replace(loop, "dp->rx_mac_buf_ring[i]", "dp->rx_mac_buf_ring[mac]")
    loop = replace(loop, "i, HAL_RXDMA_BUF);", "mac, HAL_RXDMA_BUF);")
    loop = replace(loop, "i, ret);", "mac, ret);")
    part = part[:begin]+pair+loop+'\n\t\t\t/* OP13 MAC submission end. */'+part[end:]
    return text[:a]+part+text[b:]


def prepare_status_first(text):
    """Have the error and status destinations ready before enabling MAC RX."""
    pos = text.index("static int op13_configure_rings(")
    end = text.index("\n}",pos)
    fn = text[pos:end]
    a = fn.index("\tif (ab->hw_params->rx_mac_buf_ring) {")
    b = fn.index("\tfor (i = 0; i < ab->hw_params->num_rxdma_dst_ring;",a)
    c = fn.index("\tret = ab->hw_params->hw_ops->rxdma_ring_sel_config(ab);",b)
    # Reuse the upstream loops exactly, including error handling. There is
    # one call per ring. Other devices keep their original order.
    before = replace(fn[:a],"\tint i, ret;", "\tint ret;")
    def group(name,body):
        return f"""static int op13_{name}(struct ath12k_base *ab)
{{
	struct ath12k_dp *dp = ath12k_ab_to_dp(ab);
	u32 ring_id;
	int i, ret;
{body}
	return 0;
}}

"""
    helpers = group("mac_pairs",fn[a:b])+group("rx_destinations",fn[b:c])
    calls = r'''	bool early = ab->id.device == 0x110e && ab->hw_params->rx_mac_buf_ring &&
		     !ab->hw_params->rxdma1_enable &&
		     ab->hw_params->num_rxdma_per_pdev == 2 &&
		     ab->hw_params->num_rxdma_dst_ring == 1;
	ret = early ? op13_rx_destinations(ab) : op13_mac_pairs(ab);
	if (ret)
		return ret;
	ret = early ? op13_mac_pairs(ab) : op13_rx_destinations(ab);
	if (ret)
		return ret;

'''
    return text[:pos]+helpers+before+calls+fn[c:]+text[end:]


def prefill_supply(text):
    """Present a nonempty supply to firmware on its first look at ring 160."""
    start = text.index('static int op13_configure_rings(')
    end = text.index('\n}',start)
    fn = text[start:end]
    before = fn.index('\tring_id = dp->rx_refill_buf_ring.refill_buf_ring.ring_id;')
    block = fn.index('\tif (ab->id.device == 0x110e) {',before)
    stop = fn.index('\tbool early =',block)
    seed=fn[block:stop]
    if seed.count('ret = op13_scan_refill(ab);') != 1 or seed.count('op13_check_echo(ab, 1600);') != 1:
        raise ValueError('Cannot find the guarded first fill')
    new = fn[:before]+seed+fn[before:block]+fn[stop:]
    return text[:start]+new+text[end:]


def first_filter_error(text):
    """The second filter must not overwrite the first transport error."""
    # wifi7/dp_rx.c and dp_rx.c have different local headers with the same
    # name. Resolve the generated wifi7 copy against its actual upstream path.
    for name in ('dp_rx.h', 'hal_qcn9274.h', 'hal_wcn7850.h', 'hal_qcc2072.h'):
        text = replace(text, f'#include "{name}"', f'#include "wifi7/{name}"')
    for name in ('dp_tx.h','peer.h'):
        text = replace(text, f'#include "../{name}"', f'#include "{name}"')
    a = text.index('int ath12k_dp_rxdma_ring_sel_config_qcc2072(')
    b = text.index('\n}',a)
    part = replace(text[a:b], '&tlv_filter);', '''&tlv_filter);
		if (ret && ab->id.device == 0x110e)
			return ret;''')
    return text[:a]+part+text[b:]


def mac_cursors(text):
    """Read the MAC producer as well as the consumer. Do not read payloads."""
    marker = 'void op13_scan_trace(struct ath12k_base *ab, int point, int rc)'
    helper = r'''/* OP13 MAC cursors begin */
static int op13_get_mac_cursors(struct hal_srng *s, u32 *head, u32 *tail)
{
	if (!s->initialized || s->ring_dir != HAL_SRNG_DIR_SRC ||
	    !(s->flags & HAL_SRNG_FLAGS_LMAC_RING) || !s->u.src_ring.hp_addr ||
	    !s->u.src_ring.tp_addr || s->entry_size != 2 || !s->num_entries ||
	    s->ring_size / 2 != s->num_entries || s->ring_size % 2)
		return 0;
	dma_rmb();
	u32 h = READ_ONCE(*s->u.src_ring.hp_addr);
	u32 t = READ_ONCE(*s->u.src_ring.tp_addr);
	if (h >= s->ring_size || t >= s->ring_size || ((h | t) & 1))
		return 0;
	*head = h / 2;
	*tail = t / 2;
	return 1;
}
/* OP13 MAC cursors end. */
'''
    text = replace(text, marker, helper+marker)
    mark = '\t\t    point, write, read, rxhead, rxtail, ab->ce.ce_pipe[2].buf_sz, peak, dropped);'
    return replace(text,mark,mark+r'''
	if (point > 0 && ab->hw_params->rx_mac_buf_ring &&
	    ab->hw_params->num_rxdma_per_pdev == 2) {
		struct ath12k_dp *dp = ath12k_ab_to_dp(ab);
		u32 i = dp->rx_mac_buf_ring[0].ring_id;
		u32 j = dp->rx_mac_buf_ring[1].ring_id;
		u32 h0=0,t0=0,h1=0,t1=0;
		int ok = i==161 && j==169 && j < ARRAY_SIZE(ab->hal.srng_list) &&
			op13_get_mac_cursors(&ab->hal.srng_list[i],&h0,&t0) &&
			op13_get_mac_cursors(&ab->hal.srng_list[j],&h1,&t1);
		ath12k_info(ab, "rx_fill mac_pt=%d valid=%d m0=%u/%u m1=%u/%u\n",
			    point, ok, h0, t0, h1, t1);
	}''')


def op13_one_rx_path(text, signature):
    """Select only the second MAC for the isolated upper-5 GHz scan."""
    a = text.index(signature)
    b = text.index('\n}',a)
    fn = text[a:b]
    marker = "for (i = 0; i < ab->hw_params->num_rxdma_per_pdev; i++) {"
    indent = "\t\t\t" if "op13_mac_pairs" in signature else "\t\t"
    fn = replace(fn, marker, marker+"\n"+indent+"""if (ab->id.device == 0x110e && i != 1)
"""+indent+"\tcontinue;")
    return text[:a]+fn+text[b:]


def upper_filter_source(text):
    return op13_one_rx_path(text, "int ath12k_dp_rxdma_ring_sel_config_qcc2072(")


def upper_setup_source(text):
    text = op13_one_rx_path(text, "static int op13_mac_pairs(")
    marker = "\top13_rings = OP13_BUSY;"
    return replace(text,marker,r'''	if (!ab->hw_params->rx_mac_buf_ring ||
	    ab->hw_params->num_rxdma_per_pdev != 2 ||
	    ath12k_ab_to_dp(ab)->rx_mac_buf_ring[1].ring_id != 169)
		return -EINVAL;
''' + marker)


def upper_scan(text):
    """A passive receive-only experiment, narrowed to enabled channels 149..165."""
    marker = 'static int ath12k_mac_initiate_hw_scan('
    helper = r'''static int op13_upper_channels(struct ath12k_wmi_scan_req_arg *arg,
			       struct ieee80211_channel **list, int n)
{
	if (!arg || !list || n <= 0 || !arg->chan_list ||
	    arg->num_chan != (u32)n || arg->extraie.len)
		return -EINVAL;

	unsigned available = 0, count = 0;
	for (int i = 0; i < n; i++) {
		const struct ieee80211_channel *ch = list[i];
		if (!ch || ch->band != NL80211_BAND_5GHZ ||
		    (ch->flags & (IEEE80211_CHAN_DISABLED | IEEE80211_CHAN_RADAR)))
			continue;
		u32 freq = ch->center_freq;
		if (freq < 5745 || freq > 5825 || (freq - 5745) % 20)
			continue;
		unsigned bit = 1U << ((freq - 5745) / 20);
		if (!(available & bit)) {
			arg->chan_list[count++] = freq;
			available |= bit;
		}
	}
	arg->num_chan = count;
	if (!arg->num_chan)
		return -EINVAL;
	arg->num_ssids = 0;
	arg->n_probes = 0;
	arg->scan_f_passive = 1;
	arg->scan_f_strict_passive_pch = 1;
	arg->scan_f_bcast_probe = 0;
	arg->scan_f_force_active_dfs_chn = 0;
	arg->scan_f_offchan_mgmt_tx = 0;
	arg->scan_f_offchan_data_tx = 0;
	arg->scan_ev_start_failed = 1;
	arg->scan_ev_foreign_chn_exit = 1;
	return 0;
}

'''
    text = replace(text, marker, helper+marker)
    a = text.index(marker)
    b = text.index('\n}',a)
    fn = text[a:b]
    fn = replace(fn,"\tret = ath12k_start_scan(ar, arg);",r'''	if (ar->ab->id.device == 0x110e) {
		ret = op13_upper_channels(arg, chan_list, n_channels);
		ath12k_info(ar->ab, "rx_fill passive mac=1 enabled=%u rc=%d\n",
			    arg->num_chan, ret);
	} else {
		ret = 0;
	}
	if (!ret)
		ret = ath12k_start_scan(ar, arg);''')
    # No second background scan on an unconfigured path; retain all
    # channel and regulatory restrictions from the board/firmware.
    fn = replace(fn, "if (ret && ar->ab->id.device == 0x110e) {",
                  "if (ar->ab->id.device == 0x110e) {")
    return text[:a]+fn+text[b:]


def upper_scan_wire(text):
    first = text.index("int ath12k_wmi_send_scan_start_cmd(")
    last = text.index("\n}",first)
    fn = text[first:last]
    marker = '\tlen = sizeof(*cmd);'
    fn = replace(fn,marker,r'''	if (ar->ab->id.device == 0x110e) {
		if (!arg->scan_f_passive || !arg->scan_f_strict_passive_pch ||
		    arg->n_probes || arg->num_ssids || arg->scan_f_bcast_probe ||
		    arg->scan_f_force_active_dfs_chn || arg->scan_f_offchan_mgmt_tx ||
		    arg->scan_f_offchan_data_tx || arg->extraie.len ||
		    !arg->num_chan || arg->num_chan > 5 || !arg->chan_list)
			return -EINVAL;
		for (i = 0; i < arg->num_chan; ++i) {
			u32 f = arg->chan_list[i];
			if (f < 5745 || f > 5825 || (f - 5745) % 20)
				return -EINVAL;
		}
	}

''' + marker)
    marker = '\tath12k_wmi_copy_scan_event_cntrl_flags(cmd, arg);'
    fn = replace(fn,marker,marker+r'''
	if (ar->ab->id.device == 0x110e) {
		cmd->scan_priority = cpu_to_le32(arg->scan_priority);
		ath12k_info(ar->ab, "rx_fill scan_wire channels=%u flags=%x events=%x probes=%u\n",
			    arg->num_chan, le32_to_cpu(cmd->scan_ctrl_flags),
			    le32_to_cpu(cmd->notify_scan_events), arg->n_probes);
	}''')
    return text[:first]+fn+text[last:]


def fw_return(text):
    """Only the single-radio, receive-only PE experiment uses FW returns."""
    marker = 'int ath12k_hal_srng_init(struct ath12k_base *ab)'
    helper = r'''/* The PE worker owns a single radio. Preserve the original read-only
 * table and its cookie conversion mask. Do not affect other chip IDs. */
static struct ath12k_hw_hal_params op13_passive_hal;
static void op13_select_return_path(struct ath12k_base *ab)
{
	const struct ath12k_hw_hal_params *defaults = ab->hal.hal_params;
	if (ab->id.device != 0x110e || ab->hw_rev != ATH12K_HW_QCC2072_HW10 ||
	    !defaults || defaults->rx_buf_rbm != HAL_RX_BUF_RBM_SW1_BM)
		return;
	op13_passive_hal = *defaults;
	op13_passive_hal.rx_buf_rbm = HAL_RX_BUF_RBM_FW_BM;
	ab->hal.hal_params = &op13_passive_hal;
}

'''
    text=replace(text, marker, helper+marker)
    start=text.index(marker)
    end=text.index("\n}",start)
    return text[:start]+replace(text[start:end],'\tret = hal->ops->create_srng_config(hal);',
                               '\top13_select_return_path(ab);\n\tret = hal->ops->create_srng_config(hal);')+text[end:]


def mac_slot_counts(text):
    """Count occupied address slots in known 512-entry rings; never follow addresses."""
    marker = "static int op13_get_mac_cursors("
    helper = r'''static int op13_occupied(struct hal_srng *s, u32 id)
{
	if (!s || !s->initialized || s->ring_id != id || (id != 160 && id != 161 && id != 169) ||
	    s->ring_dir != HAL_SRNG_DIR_SRC || !(s->flags & HAL_SRNG_FLAGS_LMAC_RING) ||
	    s->num_entries != 512 || s->entry_size != 2 || s->ring_size != 1024 ||
	    !s->ring_base_vaddr)
		return -1;
	dma_rmb();
	int n = 0;
	for (u32 j = 0; j < 1024; j += 2)
		if (READ_ONCE(s->ring_base_vaddr[j]))
			n++;
	return n;
}

'''
    text=replace(text,marker,helper+marker)
    mark='\t\t\t    point, ok, h0, t0, h1, t1);'
    return replace(text,mark,mark+r'''
		if ((point == 4 || point == 2) && ok && ab->hal.hal_params) {
			int pool=op13_occupied(&ab->hal.srng_list[160],160);
			int m0=op13_occupied(&ab->hal.srng_list[i],i);
			int m1=op13_occupied(&ab->hal.srng_list[j],j);
			ath12k_info(ab, "rx_fill slots rbm=%u pool=%d m0=%d m1=%d\n",
				    ab->hal.hal_params->rx_buf_rbm, pool, m0, m1);
		}''')


DUAL_ALLOWED = r'''/* Bits 0..10 for 2.4 GHz, 11..14 and 15..19 for non-DFS 5 GHz.
 * The board's enabled-channel list is always the outer constraint. */
static u32 op13_channel_mask(u32 f)
{
	if (f >= 2412 && f <= 2462 && !((f - 2412) % 5))
		return 1U << ((f - 2412) / 5);
	if (f >= 5180 && f <= 5240 && !((f - 5180) % 20))
		return 1U << (11 + (f - 5180) / 20);
	if (f >= 5745 && f <= 5825 && !((f - 5745) % 20))
		return 1U << (15 + (f - 5745) / 20);
	return 0;
}

'''


def dual_scan(text):
    """Reuse the passive policy, permit only enabled channels on both bands."""
    text=upper_scan(text)
    text=replace(text,"static int op13_upper_channels(",DUAL_ALLOWED+"static int op13_dual_channels(")
    text=replace(text,"op13_upper_channels(arg, chan_list, n_channels)","op13_dual_channels(arg, chan_list, n_channels)")
    text=replace(text,"rx_fill passive mac=1 enabled=","rx_fill passive dual=1 enabled=")
    a=text.index("\t\tif (!ch || ch->band != NL80211_BAND_5GHZ ||",text.index("static int op13_dual_channels("))
    b=text.index("\t\tif (!(available & bit))",a)
    text=text[:a]+r'''		if (!ch || (ch->flags & (IEEE80211_CHAN_DISABLED | IEEE80211_CHAN_RADAR)))
			continue;
		u32 freq = ch->center_freq;
		u32 bit = op13_channel_mask(freq);
		if (!bit || ch->band != (freq < 3000 ? NL80211_BAND_2GHZ : NL80211_BAND_5GHZ))
			continue;
'''+text[b:]
    marker="\tieee80211_scan_completed(ah->hw, info);"
    return replace(text,marker,r'''	if (ar->ab->id.device == 0x110e && info) {
		extern bool op13_scan_finished(struct ath12k_base *, bool);
		if (!op13_scan_finished(ar->ab, info->aborted))
			info->aborted = true;
	}
''' + marker)


def dual_setup(text):
    marker="\top13_rings = OP13_BUSY;"
    return replace(text,marker,r'''	if (!ab->hw_params->rx_mac_buf_ring ||
	    ab->hw_params->num_rxdma_per_pdev != 2 ||
	    ath12k_ab_to_dp(ab)->rx_mac_buf_ring[0].ring_id != 161 ||
	    ath12k_ab_to_dp(ab)->rx_mac_buf_ring[1].ring_id != 169)
		return -EINVAL;
''' + marker)


def dual_wire(text):
    text=upper_scan_wire(text)
    start=text.index("int ath12k_wmi_send_scan_start_cmd(")
    a=text.index("\t\t    !arg->num_chan || arg->num_chan > 5",start)
    b=text.index("\n\t}\n",a)
    text=text[:a]+r'''		    !arg->num_chan || arg->num_chan > 20 || !arg->chan_list)
			return -EINVAL;
		u32 seen = 0;
		for (i = 0; i < arg->num_chan; ++i) {
			u32 bit = op13_channel_mask(arg->chan_list[i]);
			if (!bit || (seen & bit))
				return -EINVAL;
			seen |= bit;
		}
		op13_track = (struct op13_scan_track){
			.owner = ar->ab, .scan = arg->scan_id, .request = arg->scan_req_id,
			.vdev = arg->vdev_id, .channels = seen, .reason = ~0U
		};'''+text[b:]
    text=text[:start]+DUAL_ALLOWED+r'''/* The WinPE bench owns one scan at a time. A driver cleanup callback
 * alone is insufficient evidence of completion. Match all three IDs. */
static struct op13_scan_track {
	struct ath12k_base *owner;
	u32 scan, request, vdev, channels, visited, left, started, done, reason, unmatched, failed;
} op13_track;

static void op13_track_scan(struct ath12k_base *ab, const struct wmi_scan_event *ev)
{
	struct op13_scan_track *s = &op13_track;
	if (!ab || s->owner != ab)
		return;
	if (s->scan != le32_to_cpu(ev->scan_id) || s->request != le32_to_cpu(ev->scan_req_id) ||
	    s->vdev != le32_to_cpu(ev->vdev_id)) {
		s->unmatched++;
		return;
	}
	u32 kind = le32_to_cpu(ev->event_type);
	if (kind == WMI_SCAN_EVENT_STARTED) {
		s->started++;
	} else if (kind == WMI_SCAN_EVENT_COMPLETED) {
		if (s->started != 1)
			s->failed = 1;
		s->done++;
		s->reason = le32_to_cpu(ev->reason);
	} else if (kind == WMI_SCAN_EVENT_FOREIGN_CHAN || kind == WMI_SCAN_EVENT_FOREIGN_CHAN_EXIT) {
		if (s->started == 1 && !s->done) {
			u32 bit = op13_channel_mask(le32_to_cpu(ev->channel_freq)) & s->channels;
			if (kind == WMI_SCAN_EVENT_FOREIGN_CHAN)
				s->visited |= bit;
			else
				s->left |= bit;
		}
	} else if (kind == WMI_SCAN_EVENT_DEQUEUED || kind == WMI_SCAN_EVENT_START_FAILED) {
		s->failed = 1;
	}
}

'''+text[start:]
    marker="\t++op13_evt.mapped;"
    text=replace(text, marker,"\top13_track_scan(ab, &scan_ev);\n"+marker)
    marker="} op13_evt;"
    return replace(text,marker,marker+r'''

static u32 op13_bit_count(u32 value)
{
	u32 n = 0;
	while (value) {
		value &= value - 1;
		n++;
	}
	return n;
}

bool op13_scan_finished(struct ath12k_base *ab, bool aborted)
{
	struct op13_scan_track *s = &op13_track;
	if (!ab || s->owner != ab)
		return false;
	bool ok = !aborted && !s->failed && s->started == 1 && s->done == 1 &&
		  s->reason == WMI_SCAN_REASON_COMPLETED;
	ath12k_info(ab, "rx_fill scan_end ok=%u start=%u done=%u reason=%u late=%u visits=%u exits=%u mgmt=%u\n",
		    (u32)ok, s->started, s->done, s->reason, s->unmatched,
		    op13_bit_count(s->visited), op13_bit_count(s->left), op13_evt.mgmt);
	s->owner = NULL;
	return ok;
}''')


def primary_only(text, signature):
    """Isolate MAC0 without moving MAC1's DMA storage or changing its IDs."""
    return replace(op13_one_rx_path(text,signature),
                   "if (ab->id.device == 0x110e && i != 1)",
                   "if (ab->id.device == 0x110e && i != 0)")


def primary_band(text):
    """Use the same 2.4 GHz-only whitelist at selection and serialization."""
    a=text.index(DUAL_ALLOWED)
    mask=DUAL_ALLOWED[:DUAL_ALLOWED.index("\tif (f >= 5180")]+"\treturn 0;\n}\n\n"
    mask=mask[mask.index("static u32 op13_channel_mask"):]
    tail=text[a+len(DUAL_ALLOWED):]
    if "rx_fill passive dual=1" in tail:
        tail=replace(tail,"rx_fill passive dual=1","rx_fill passive mac=0")
    else:
        tail=replace(tail,"arg->num_chan > 20","arg->num_chan > 11")
    return text[:a]+mask+tail


def plain_htt(text):
    """The 13-word receive setup used by the polling host, without optional replies."""
    marker="int ath12k_dp_tx_htt_srng_setup("
    text=replace(text,marker,r'''static bool op13_short_setup(struct ath12k_base *ab, u32 ring, enum hal_ring_type kind)
{
	if (ab->id.device != 0x110e || ab->hw_rev != ATH12K_HW_QCC2072_HW10)
		return false;
	if (kind == HAL_RXDMA_BUF)
		return ring == 160 || ring == 161 || ring == 169;
	if (kind == HAL_RXDMA_DST)
		return ring == 186;
	return kind == HAL_RXDMA_MONITOR_STATUS && (ring == 185 || ring == 193);
}

''' + marker)
    return replace(text,"bool extended = op13_extended_setup(ab, dp);",
                   "bool extended = op13_extended_setup(ab, dp) && !op13_short_setup(ab, ring_id, ring_type);")


def two_mac_supply(text):
    """Give both 512-entry receivers one shared 1024-entry supply on the large arena."""
    text=replace(text,"int refill_entries = full ? 512 :", "int refill_entries = full ? 1024 :")
    text=replace(text,"/* OnePlus 13 Peach only. The 512/128 layout was for a smaller\n"
                      "\t * contiguous DMA window. Never enlarge only one side of the pair. */",
                      "/* OnePlus 13: keep the 2:1 host supply to per-MAC ratio of the full layout. */")
    return replace(text,"rx_fill plan=%d mac=%d compact=%d","rx_fill plan=%d mac=%d twopool=%d")


def count_shared(text):
    a=text.index("static int op13_occupied(")
    b=text.index("\n}",a)
    fn=replace(text[a:b],"\tif (!s ||", "\tu32 entries = id == 160 ? 1024 : 512;\n\tif (!s ||")
    fn=replace(fn,"s->num_entries != 512 || s->entry_size != 2 || s->ring_size != 1024",
                  "s->num_entries != entries || s->entry_size != 2 || s->ring_size != 2 * entries")
    return text[:a]+replace(fn,"j < 1024","j < 2 * entries")+text[b:]


def single_radio_core(text):
    old="\t\tret = ath12k_wmi_set_hw_mode(ab, WMI_HOST_HW_MODE_DBS);"
    text=replace(text,old,r'''		extern bool op13_single_available(struct ath12k_base *);
		enum wmi_host_hw_mode_config_type mode = WMI_HOST_HW_MODE_DBS;
		if (ab->id.device == 0x110e) {
			if (!op13_single_available(ab)) {
				ath12k_info(ab, "rx_fill single available=0\n");
				ret = -EOPNOTSUPP;
				goto err_reo_cleanup;
			}
			mode = WMI_HOST_HW_MODE_SINGLE;
		}
		ret = ath12k_wmi_set_hw_mode(ab, mode);''')
    text=replace(text, "/* put hardware to DBS mode */", "/* Select one advertised PHY for both bands on the test board. */")
    return replace(text,"failed to send dbs mode: %d","failed to set radio mode: %d")


def single_radio_wire(text):
    """Re-use the negotiated service-ready ranges. Never infer support from mode 5."""
    anchor="int ath12k_wmi_set_hw_mode("
    text=replace(text,anchor,r'''static struct ath12k_base *op13_single_board;

bool op13_single_available(struct ath12k_base *ab)
{
	if (!ab || ab->id.device != 0x110e || ab->hw_rev != ATH12K_HW_QCC2072_HW10 ||
	    op13_single_board != ab)
		return false;
	const struct ath12k_hw_mode_freq_range_arg *range =
		&ab->wmi_ab.hw_mode_info.freq_range_caps[ATH12K_HW_MODE_SMM][0];
	return range->low_2ghz_freq && range->low_2ghz_freq <= 2412 &&
		range->high_2ghz_freq >= 2462 && range->low_5ghz_freq &&
		range->low_5ghz_freq <= 5180 && range->high_5ghz_freq >= 5825;
}

'''+anchor)
    a=text.index("static int ath12k_wmi_hw_mode_caps(")
    b=text.index("\n}",a)
    fn=text[a:b]
    marker="\tsvc_rdy_ext->n_hw_mode_caps = 0;"
    fn=replace(fn,marker,"\tif (soc->id.device == 0x110e)\n\t\top13_single_board = NULL;\n"+marker)
    marker="\t\tmode = le32_to_cpu(hw_mode_caps->hw_mode_id);"
    fn=replace(fn,marker,marker+r'''
		if (soc->id.device == 0x110e && mode == WMI_HOST_HW_MODE_SINGLE &&
		    le32_to_cpu(hw_mode_caps->hw_mode_config_type) == WMI_HOST_HW_MODE_SINGLE &&
		    le32_to_cpu(hw_mode_caps->phy_id_map) == 1)
			op13_single_board = soc;''')
    text=text[:a]+fn+text[b:]
    text=replace(text,"bool sync = ab->id.device == 0x110e && mode == WMI_HOST_HW_MODE_DBS;",
                 "bool sync = ab->id.device == 0x110e &&\n\t\t(mode == WMI_HOST_HW_MODE_DBS || mode == WMI_HOST_HW_MODE_SINGLE);")
    text=replace(text,"rx_fill dbs ack=","rx_fill single ack=")
    scan="int ath12k_wmi_send_scan_start_cmd("
    text=replace(text,scan,"static bool op13_single_ready(struct ath12k_base *ab);\n\n"+scan)
    text=replace(text,anchor,r'''static bool op13_single_ready(struct ath12k_base *ab)
{
	if (!op13_single_available(ab) || op13_mode.mode != WMI_HOST_HW_MODE_SINGLE ||
	    op13_mode.status || !completion_done(&op13_mode.done))
		return false;
	ath12k_info(ab, "rx_fill mode_ack single=1 mode=%u status=%u\n",
		    op13_mode.mode, op13_mode.status);
	return true;
}

'''+anchor)
    marker="\t\top13_track = (struct op13_scan_track){"
    return replace(text,marker,r'''		if (!op13_single_ready(ar->ab))
			return -EPROTO;
'''+marker)


def band_counts(text):
    """Only counts leave the PE. No identifiers or signal levels."""
    marker="static void on_scan_done(struct ieee80211_hw *hw, bool aborted) { (void)hw; nw_sta_scan_done(aborted); }"
    return replace(text,marker,r'''static void on_scan_done(struct ieee80211_hw *hw, bool aborted)
{
	(void)hw;
	if (!aborted) {
		unsigned b24=0, b5=0, other=0;
		int n=nw_wifi_bss_count();
		if (n>=0 && n<=48) {
			for (int i=0;i<n;i++) {
				struct nw_bss_info b;
				if (nw_wifi_bss_get(i,&b)) {
					other++;
					continue;
				}
				if (b.freq_mhz>=2412 && b.freq_mhz<=2484)
					b24++;
				else if (b.freq_mhz>=4900 && b.freq_mhz<5925)
					b5++;
				else
					other++;
			}
			lx_log(6, "rx_fill bands count=%u b24=%u b5=%u other=%u", (unsigned)n,b24,b5,other);
		}
	}
	nw_sta_scan_done(aborted);
}''')


def pe_join_board(text):
    """Wire the optional kernel-only adapter port. No changes to the legacy service."""
    marker='#include "PianoWcnIoctl.h"'
    text=replace(text,marker,marker+r'''
void Op13RadioInstall(PDRIVER_OBJECT,PDEVICE_OBJECT);
void Op13RadioReceive(const uint8_t *,size_t);
void Op13RadioPump(void);
void Op13RadioClose(void);
int op13_can_join(const struct nw_bss_info *);''')
    text=replace(text,"    nw_wifi_set_events(&ev);",
                 "    ev.rx = Op13RadioReceive;\n    nw_wifi_set_events(&ev);")
    text=replace(text,"            int busy = nw_wifi_step();",
                 "            int busy = nw_wifi_step();\n            Op13RadioPump();")
    text=replace(text,"    g_worker_done = 1;",
                 "    g_wifi_ready = 0;\n    Op13RadioClose();\n    g_worker_done = 1;")
    text=replace(text,"        mj[IRP_MJ_CREATE] = WcnDispatchCreateClose;",
                 "        Op13RadioInstall(DriverObject,g_wcn_dev);\n        mj[IRP_MJ_CREATE] = WcnDispatchCreateClose;")
    # The legacy BSS reply has a reserved byte. Only the matching pinned
    # client interprets this byte, and old drivers leave it zero.
    text=replace(text,"                out->age_ms = bss.age_ms;",
                 "                out->age_ms = bss.age_ms;\n                out->pad0 = op13_can_join(&bss) ? 1 : 0;")
    a=text.index("        if (in_len >= sizeof(PianoWcnConnectReq))")
    b=text.index("    } else if (code == PIANO_WCN_IOCTL(PIANO_WCN_METHOD_DISCONNECT))",a)
    return text[:a]+r'''        st = STATUS_INVALID_PARAMETER;
        if (buf && in_len == sizeof(PianoWcnConnectReq) && !out_len) {
            const PianoWcnConnectReq *req = (const PianoWcnConnectReq *)buf;
            if (req->ssid_len && req->ssid_len <= 32 && req->has_bssid == 1 &&
                req->pass_len >= 8 && req->pass_len <= 63) {
                int rc = nw_wifi_connect(req->ssid,req->ssid_len,req->bssid,req->pass,req->pass_len);
                st = !rc ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
            }
        }
        if (buf && in_len) {
            volatile uint8_t *bytes = (volatile uint8_t *)buf;
            for (ULONG i=0; i<in_len && i<sizeof(PianoWcnConnectReq); ++i) bytes[i]=0;
        }
'''+text[b:]


def pe_join_station(text):
    """One explicit station request. The PE worker owns the active copy."""
    text=replace(text,"static struct { int kind; u8 ssid[32];",r'''static void op13_forget(void *data, size_t len) {
  volatile u8 *p = data;
  while (len--) *p++ = 0;
}
static int op13_join_pending;
static struct op13_request { int kind; u8 ssid[32];''')
    start=text.index("static void start_connect(void) {")
    # The upstream implementation closes the function on the final line.
    end=text.index("send_auth();",start)+len("send_auth();")
    end=text.index("}",end)+1
    fn=text[start:end]
    if "g_req.has_pass" not in fn or "C.state = NW_STA_AUTH" not in fn:
        raise ValueError("Unexpected station request layout")
    fn=replace(fn,"static void start_connect(void) {",
                  "static void op13_start_request(const struct op13_request *request) {")
    fn=fn.replace("g_req.","request->")
    # Log only the radio state. Never place the selected BSSID in diagnostics.
    a=fn.index('  lx_log(6, "wifi: connecting to ')
    b=fn.index(");",a)+2
    fn=fn[:a]+'  lx_log(6, "wifi: starting local association");'+fn[b:]
    text=text[:start]+fn+r'''

static void start_connect(void) {
  struct op13_request request;
  lock();
  if (!op13_join_pending) { unlock(); return; }
  request = g_req;
  op13_forget(g_req.pass, sizeof(g_req.pass));
  g_req.pass_len = g_req.has_pass = 0;
  unlock();
  op13_start_request(&request);
  op13_forget(&request, sizeof(request));
  lock(); op13_join_pending = 0; unlock();
}'''+text[end:]
    # Do not replace an in-flight station request with a background scan.
    text=replace(text,"{ lock(); g_req.kind = REQ_SCAN;",
        "{ lock(); if (op13_join_pending || g_req.kind != REQ_NONE) { unlock(); return -1; } g_req.kind = REQ_SCAN;")
    a=text.index("int nw_wifi_connect(")
    b=text.index("void nw_wifi_status_get(",a)
    text=text[:a]+r'''int op13_can_join(const struct nw_bss_info *b) {
  if (!b || !b->ssid_len || b->ssid_len>32 || b->ie_len>sizeof(b->ie) ||
      !(b->caps & 0x10) || b->freq_mhz<2412 || b->freq_mhz>2462 ||
      (b->freq_mhz-2412)%5) return 0;
  return rsn_check(find_rsn(b->ie,b->ie_len))==0;
}

int nw_wifi_connect(const uint8_t *ssid, size_t len, const uint8_t *bssid, const char *pass, size_t plen) {
  if (!ssid || !bssid || !len || len>32 || !pass || plen<8 || plen>63) return -1;
  lock();
  if (!g_vif || C.state!=NW_STA_IDLE || g_scan_running || g_connect_waits ||
      op13_join_pending || g_req.kind!=REQ_NONE) { unlock(); return -1; }
  int found=0;
  for (int i=0;i<g_nbss;i++) {
    const struct bss *b=&g_bss[i];
    if (b->ssid_len!=len || memcmp(b->ssid,ssid,len) || memcmp(b->bssid,bssid,6)) continue;
    if (!(b->caps & 0x10) || b->freq<2412 || b->freq>2462 || (b->freq-2412)%5 ||
        rsn_check(find_rsn(b->ie,b->ie_len))) break;
    found=1;break;
  }
  if (!found) { unlock(); return -1; }
  op13_forget(&g_req,sizeof(g_req));
  g_req.ssid_len=len; memcpy(g_req.ssid,ssid,len);
  memcpy(g_req.bssid,bssid,6); g_req.has_bssid=1;
  memcpy(g_req.pass,pass,plen); g_req.has_pass=1; g_req.pass_len=plen;
  op13_join_pending=1; g_req.kind=REQ_CONNECT;
  unlock();return 0;
}
void nw_wifi_disconnect(void) {
  lock();
  op13_forget(&g_req,sizeof(g_req));op13_join_pending=0;g_req.kind=REQ_DISCONNECT;
  unlock();
}
'''+text[b:]
    marker="  if (notify_lost) { C.state = NW_STA_IDLE;"
    text=replace(text,marker,r'''  op13_forget(C.pmk,sizeof(C.pmk));
  op13_forget(C.ptk,sizeof(C.ptk));
  op13_forget(C.gtk,sizeof(C.gtk));
'''+marker)
    return text


def refresh_station(text):
    """Publish only a completed scan. A failure never replaces the previous list."""
    start=text.index("static void note_bss(")
    end=text.index("int nw_wifi_bss_count(",start)
    original=text[start:end]
    note=replace(original,"  lock();\n  int at",r'''  lock();
  if (!g_scan_running) {
    if (C.state >= NW_STA_AUTH && !memcmp(b.bssid, C.ap.bssid, 6)) C.ap.signal=b.signal;
    unlock();
    return;
  }
  int at''')
    note=replace(note,"g_bss[at] = b; nw_wifi_stats.bss_seen = g_nbss;","g_bss[at] = b;")
    note=note.replace("g_bss","op13_fresh").replace("g_nbss","op13_nfresh")
    text=text[:start]+r'''static struct bss op13_fresh[MAX_BSS];
static int op13_nfresh,op13_scan_queued;

static void op13_begin_scan(void) {
  lock();
  op13_nfresh=0;
  g_scan_running=1;
  op13_scan_queued=0;
  C.state=NW_STA_SCANNING;
  nw_wifi_stats.last_err=0;
  nw_wifi_stats.stage=5;
  unlock();
}

static void op13_end_scan(int error,int completed) {
  lock();
  if (!error && completed) {
    memcpy(g_bss,op13_fresh,sizeof(*g_bss)*op13_nfresh);
    if (op13_nfresh<g_nbss)
      op13_forget(&g_bss[op13_nfresh],sizeof(*g_bss)*(g_nbss-op13_nfresh));
    g_nbss=op13_nfresh;
    nw_wifi_stats.bss_seen=g_nbss;
  }
  op13_forget(op13_fresh,sizeof(*op13_fresh)*op13_nfresh);
  op13_nfresh=0;
  g_scan_running=op13_scan_queued=0;
  if (C.state==NW_STA_SCANNING) C.state=NW_STA_IDLE;
  nw_wifi_stats.last_err=error;
  if (completed)nw_wifi_stats.scans++;
  nw_wifi_stats.stage=completed?6:5;
  unlock();
}

'''+note+text[end:]
    text=replace(text,"  g_scan_running = 1; nw_wifi_stats.stage = 5;","  op13_begin_scan();")
    text=replace(text,"struct cfg80211_ssid), 1); if (!rq) return;",
        "struct cfg80211_ssid), 1); if (!rq) { op13_end_scan(-12,0); if (g_ev.scan_done) g_ev.scan_done(); return; }")
    text=replace(text,"nw_wifi_stats.last_err = r; g_scan_running = 0; if (g_ev.scan_done)",
        "op13_end_scan(r,0); if (g_ev.scan_done)")
    text=replace(text,"  g_scan_running = 0; nw_wifi_stats.scans++; nw_wifi_stats.stage = 6;",
        "  if (!g_scan_running) return;\n  op13_end_scan(aborted ? -125 : 0,1);")
    text=replace(text,"  if (C.state == NW_STA_SCANNING) C.state = NW_STA_IDLE;\n","")
    a=text.index("int nw_wifi_scan(")
    b=text.index("int op13_can_join(",a)
    text=text[:a]+r'''int nw_wifi_scan(const uint8_t *ssid, size_t len) {
  if (ssid || len) return -1;
  lock();
  if (!g_hw || !g_vif || C.state!=NW_STA_IDLE || g_req.kind!=REQ_NONE ||
      op13_join_pending || op13_scan_queued || g_scan_running || g_connect_waits) {
    unlock();return -1;
  }
  g_scan_directed=0;g_scan_ssid_len=0;
  op13_scan_queued=1;g_req.kind=REQ_SCAN;
  nw_wifi_stats.last_err=0;nw_wifi_stats.stage=5;
  unlock();return 0;
}
'''+text[b:]
    text=replace(text,"      op13_join_pending || g_req.kind!=REQ_NONE)",
                 "      op13_join_pending || op13_scan_queued || g_req.kind!=REQ_NONE)")
    return replace(text,"  op13_forget(&g_req,sizeof(g_req));op13_join_pending=0;g_req.kind=REQ_DISCONNECT;",
        "  if (op13_scan_queued || g_scan_running) { unlock(); return; }\n"
        "  op13_forget(&g_req,sizeof(g_req));op13_join_pending=0;g_req.kind=REQ_DISCONNECT;")


def refresh_ids(text):
    # The one PE worker has one radio. Do not change remain-on-channel operations.
    anchor="static int ath12k_scan_stop("
    text=replace(text,anchor,"static u32 op13_current_id = ATH12K_SCAN_ID;\n"
        "static u32 op13_scan_sequence;\n\n"+anchor)
    text=replace(text,".scan_id = ATH12K_SCAN_ID,",
        ".scan_id = (ar->ab->id.device == 0x110e && !ar->scan.is_roc) ? op13_current_id : ATH12K_SCAN_ID,")
    start=text.index("static int ath12k_mac_initiate_hw_scan(")
    end=text.index("\n}",start)
    fn=replace(text[start:end],"\targ->scan_id = ATH12K_SCAN_ID;",r'''	arg->scan_id = ATH12K_SCAN_ID;
	if (ar->ab->id.device == 0x110e) {
		op13_current_id = ATH12K_SCAN_ID | (op13_scan_sequence++ & 0xfffU);
		arg->scan_id = op13_current_id;
	}''')
    return text[:start]+fn+text[end:]


def ignore_stale_scan(text):
    start=text.index("static void ath12k_scan_event(")
    end=text.index("\n}",start)
    fn=replace(text[start:end],"\trcu_read_lock();",r'''	/* Ignore an old completion before it can finish a newer scan. */
	if (op13_track.owner == ab &&
	    (op13_track.scan != le32_to_cpu(scan_ev.scan_id) ||
	     op13_track.request != le32_to_cpu(scan_ev.scan_req_id) ||
	     op13_track.vdev != le32_to_cpu(scan_ev.vdev_id))) {
		op13_track.unmatched++;
		return;
	}
	rcu_read_lock();''')
    return text[:start]+fn+text[end:]


def fresh_counts(text):
    text=replace(text,"\tnw_sta_scan_done(aborted);\n}", "}")
    return replace(text,"\t(void)hw;\n\tif (!aborted) {",
                   "\t(void)hw;\n\tnw_sta_scan_done(aborted);\n\tif (!aborted) {")


def refresh_board(text):
    text=replace(text,"        int scan_observed = 0, scan_logged = 0;","        int scan_observed = 0;")
    return replace(text,"            if (s_scan_done && !scan_logged) {\n                scan_logged = 1;",
                   "            if (s_scan_done) {\n                s_scan_done = 0;")


def discover_mac(text):
    """Longer first listen, normal wildcard discovery only on a user rescan."""
    a=text.index("static int op13_dual_channels(")
    b=text.index("\n}",a)
    fn=text[a:b]
    marker="\tunsigned available = 0, count = 0;"
    fn=replace(fn,marker,r'''	/* The first scan stays passive. A second request is available only
	 * after the user asks the idle station to refresh the nearby list. */
	bool active = arg->scan_id != ATH12K_SCAN_ID && arg->num_ssids == 1 &&
		      arg->ssid[0].ssid_len == 0;
	u32 allowed = 0, restricted = 0;
'''+marker)
    marker="\t\tif (!(available & bit)) {"
    fn=replace(fn,marker,r'''		if (ch->flags & IEEE80211_CHAN_NO_IR)
			restricted |= bit;
		else
			allowed |= bit;
'''+marker)
    marker="\targ->num_chan = count;"
    fn=replace(fn,marker,r'''	allowed &= ~restricted;
	active = active && allowed;
	if (active) {
		unsigned used = 0;
		for (unsigned i=0;i<count;i++) {
			u32 f = arg->chan_list[i];
			if (op13_channel_mask(f) & allowed)
				arg->chan_list[used++] = f;
		}
		count=used;
	}
'''+marker)
    fn=replace(fn,"\targ->num_ssids = 0;\n\targ->n_probes = 0;\n\targ->scan_f_passive = 1;",r'''	arg->dwell_time_passive = 350;
	arg->num_ssids = active ? 1 : 0;
	arg->n_probes = active ? 2 : 0;
	arg->scan_f_passive = !active;
	if (active) {
		memset(&arg->ssid[0],0,sizeof(arg->ssid[0]));
		arg->scan_f_filter_prb_req = 1;
		arg->scan_f_ofdm_rates = 1;
		arg->dwell_time_active = 100;
		arg->dwell_time_active_2g = 100;
	}''')
    fn=replace(fn,"\targ->scan_f_bcast_probe = 0;","\targ->scan_f_bcast_probe = active;")
    text=text[:a]+fn+text[b:]
    return replace(text,"rx_fill passive mac=0 enabled=","rx_fill discover mac=0 enabled=")


def discover_wire(text):
    a=text.index("int ath12k_wmi_send_scan_start_cmd(")
    b=text.index("\n}",a)
    fn=text[a:b]
    old=r'''		if (!arg->scan_f_passive || !arg->scan_f_strict_passive_pch ||
		    arg->n_probes || arg->num_ssids || arg->scan_f_bcast_probe ||'''
    fn=replace(fn,old,r'''		bool active = !arg->scan_f_passive;
		if (active) {
			if (arg->scan_id == ATH12K_SCAN_ID || !arg->scan_f_bcast_probe ||
			    arg->num_ssids != 1 || arg->ssid[0].ssid_len ||
			    arg->n_probes != 2 || arg->num_bssid != 1 ||
			    memcmp(arg->bssid_list[0].addr, "\xff\xff\xff\xff\xff\xff",6))
				return -EINVAL;
		} else if (arg->n_probes || arg->num_ssids || arg->scan_f_bcast_probe) {
			return -EINVAL;
		}
		if (!arg->scan_f_strict_passive_pch ||''')
    fn=replace(fn,"\t\t\tseen |= bit;",r'''			const struct ieee80211_channel *ch =
				ieee80211_get_channel(ath12k_ar_to_hw(ar)->wiphy,arg->chan_list[i]);
			if (!ch || ch->band != NL80211_BAND_2GHZ ||
			    (ch->flags & (IEEE80211_CHAN_DISABLED | IEEE80211_CHAN_RADAR)) ||
			    (active && (ch->flags & IEEE80211_CHAN_NO_IR)))
				return -EINVAL;
			seen |= bit;''')
    return text[:a]+fn+text[b:]


def stage(root, out, profile):
    if profile == "baseline":
        return {}
    if profile not in PROFILES:
        raise ValueError("Unknown profile")
    out = Path(out)
    folder = out / "generated"
    folder.mkdir()
    edits = {}
    diff = []
    def edit(f, transform):
        old = f.read_text(encoding="utf-8")
        new = transform(old)
        if new == old:
            raise ValueError(f"Empty transformation {f}")
        # Keep source-relative includes working through -I<original-dir>.
        dst = folder / ("wifi7_"+f.name if f.parent.name=="wifi7" else f.name)
        if dst.exists(): raise ValueError(f"Generated name collision: {dst.name}")
        dst.write_bytes(new.encode("utf-8"))
        edits[f] = dst
        diff.extend(difflib.unified_diff(old.splitlines(True), new.splitlines(True),
                                        f.relative_to(root).as_posix(), "generated/"+dst.name))
    ath = root / "Ath12kWifi"
    src = ath / "out_win" / "ath12k-src"
    discover = profile == "discover"
    rescan = discover or profile == "rescan"
    station = rescan or profile == "station"
    nearby = station or profile == "nearby"
    singlemac = profile == "singlemac"
    twopool = profile == "twopool"
    plainrx = twopool or profile == "plainrx"
    primary = nearby or singlemac or profile == "primary"
    dualrx = plainrx or primary or profile == "dualrx"
    fwreturn = dualrx or profile == "fwreturn"
    upper5 = fwreturn or profile == "upper5"
    macorder = upper5 or profile == "macorder"
    primed = macorder or profile == "primed"
    destfirst = primed or profile == "destfirst"
    reverse = destfirst or profile == "reverse"
    supply = reverse or profile == "supply"
    eachring = supply or profile == "eachring"
    ringack = eachring or profile == "ringack"
    ce2room = ringack or profile == "ce2room"
    pjzstock = ce2room or profile == "pjzstock"
    postlast = pjzstock or profile == "postlast"
    compact = postlast or profile == "compact"
    scanfull = compact or profile == "scanfull"
    scanrings = scanfull or profile == "scanrings"
    wrppage = scanrings or profile == "wrppage"
    modeack = wrppage or profile == "modeack"
    delayed = modeack or profile == "scanfill"
    credit = delayed or profile == "credit"
    windowed = credit or profile == "windowed"
    paired = windowed or profile == "paired"
    ordered = paired or profile == "ordered"
    polling = ordered or profile == "polled"
    quiet = polling or profile == "quiet"
    def board(s):
        traced = trace_board(s, profile)
        if polling: traced = polled_board(traced)
        if paired: traced = paired_board(traced)
        if station: traced = pe_join_board(traced)
        return refresh_board(traced) if rescan else traced
    edit(root / "PianoWcn7860.cpp", board)
    if station: edit(ath / "src" / "nw_sta.c", lambda s: refresh_station(pe_join_station(s)) if rescan else pe_join_station(s))
    if macorder:
        def filter_source(s):
            s = first_filter_error(s)
            if primary:
                return primary_only(s, "int ath12k_dp_rxdma_ring_sel_config_qcc2072(")
            return upper_filter_source(s) if upper5 and not dualrx else s
        edit(src / "wifi7" / "dp_rx.c", filter_source)
    if wrppage:
        edit(src / "hal.c", lambda s: fw_return(page_wrp(s)) if fwreturn else page_wrp(s))
    if delayed:
        def mac(s):
            result = scan_progress(s) if scanfull else call_scan_rings(s) if scanrings else scan_refill(s)
            if postlast: result = observe_start(result)
            if discover: return discover_mac(refresh_ids(primary_band(dual_scan(result))))
            if rescan: return refresh_ids(primary_band(dual_scan(result)))
            if primary and not singlemac: return primary_band(dual_scan(result))
            if dualrx: return dual_scan(result)
            return upper_scan(result) if upper5 else result
        edit(src / "mac.c", mac)
    if ce2room:
        edit(src / "ce.c", ce_reply_space)
    if credit:
        def wmi(s):
            result = drain_wmi(s)
            if modeack: result = mode_response(result)
            if scanfull: result = scan_events(result)
            if ce2room: result = scan_io(result)
            if ringack: result = wmi_echo(result)
            if eachring: result = trace_control_steps(result)
            if macorder: result = mac_cursors(result)
            if singlemac: result = single_radio_wire(dual_wire(result))
            elif primary: result = primary_band(dual_wire(result))
            elif dualrx: result = dual_wire(result)
            elif upper5: result = upper_scan_wire(result)
            if rescan: result = ignore_stale_scan(result)
            if discover: result = discover_wire(result)
            if fwreturn: result = mac_slot_counts(result)
            return count_shared(result) if twopool else result
        edit(src / "wmi.c", wmi)
    if ordered:
        edit(ath / "src" / "nw_mac80211.c", defer_station)
        edit(src / "core.c", lambda s: single_radio_core(ordered_core(s)) if singlemac else ordered_core(s))
    def worker(s):
        if ordered: s = ordered_worker(s)
        if singlemac or nearby: s = band_counts(s)
        if rescan: s = fresh_counts(s)
        return transport_status(s) if modeack else s
    edit(ath / "src" / "nw_wifi.c", lambda s: replace(worker(s),
        'lx_log(3, "stuck: asking for the RAM dump: %d", mhi_force_rddm_mode(ath12k_pci_priv(ab)->mhi_ctrl));',
        'lx_log(3, "stuck: captured state; no forced RDDM");'))
    def htt(s):
        traced = trace_htt(s, quiet)
        if polling: traced = polled_htt(traced)
        if paired: traced = paired_htt(traced)
        if compact: traced = require_consumed(traced)
        if ringack: traced = setup_reply(traced)
        if eachring: traced = trace_setup_steps(traced)
        if supply: traced = check_all_replies(traced)
        return plain_htt(traced) if plainrx else traced
    edit(src / "dp_htt.c", htt)
    aligned = quiet or profile == "aligned"
    def rx(s):
        traced = trace_rx(align_rx(s, False) if aligned else s, quiet)
        if polling: traced = polled_rx(traced)
        if paired and not scanfull: traced = paired_rx(traced, windowed)
        if delayed: traced = late_seed(traced)
        if scanrings: traced = scan_rings(traced)
        if compact: traced = compact_rings(traced)
        if twopool: traced = two_mac_supply(traced)
        if postlast: traced = publish_after_config(traced)
        if ringack: traced = ring_echo(traced)
        if eachring: traced = summarize_setup(traced)
        if supply: traced = prime_after_common(traced)
        if reverse and not macorder: traced = second_mac_first(traced)
        if destfirst: traced = prepare_status_first(traced)
        if primed: traced = prefill_supply(traced)
        if primary: return primary_only(dual_setup(traced), "static int op13_mac_pairs(")
        if dualrx: return dual_setup(traced)
        return upper_setup_source(traced) if upper5 else traced
    edit(src / "dp_rx.c", rx)
    if aligned:
        edit(src / "dp_mon.c", lambda s: align_rx(s, True))
    (out / "changes.diff").write_bytes("".join(diff).encode("utf-8"))
    return edits

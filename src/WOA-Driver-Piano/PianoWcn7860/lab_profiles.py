"""Small, auditable WinPE-only variants, applied exclusively to new build copies.

Never edits the checkout, the pinned Linux tree or previous binaries. Inspect
out/<tag>/changes.diff. A source mismatch aborts the build, not a partial patch.
"""
from pathlib import Path
import difflib
import re

PROFILES = ("baseline", "trace", "aligned", "quiet")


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
        dst = folder / f.name
        dst.write_bytes(new.encode("utf-8"))
        edits[f] = dst
        diff.extend(difflib.unified_diff(old.splitlines(True), new.splitlines(True),
                                        f.relative_to(root).as_posix(), "generated/"+f.name))
    ath = root / "Ath12kWifi"
    src = ath / "out_win" / "ath12k-src"
    edit(root / "PianoWcn7860.cpp", lambda s: trace_board(s, profile))
    edit(ath / "src" / "nw_wifi.c", lambda s: replace(s,
        'lx_log(3, "stuck: asking for the RAM dump: %d", mhi_force_rddm_mode(ath12k_pci_priv(ab)->mhi_ctrl));',
        'lx_log(3, "stuck: captured state; no forced RDDM");'))
    edit(src / "dp_htt.c", lambda s: trace_htt(s, profile == "quiet"))
    aligned = profile in ("aligned", "quiet")
    edit(src / "dp_rx.c", lambda s: trace_rx(align_rx(s, False) if aligned else s, profile == "quiet"))
    if aligned:
        edit(src / "dp_mon.c", lambda s: align_rx(s, True))
    (out / "changes.diff").write_bytes("".join(diff).encode("utf-8"))
    return edits

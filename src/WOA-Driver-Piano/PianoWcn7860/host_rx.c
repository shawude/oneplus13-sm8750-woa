/* OnePlus 13 WinPE RX buffer regression. No device access, no kernel code. */
#include "lx_pci.h"
#include "lx_plat.h"
#include "dp.h"
#include "WifiDma.h"

__declspec(dllimport) void __stdcall ExitProcess(unsigned);
__declspec(dllimport) void *__stdcall GetStdHandle(unsigned);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, unsigned, unsigned *, void *);
__declspec(dllimport) int __cdecl wsprintfA(char *, const char *, ...);

static PwDma arena;
static __declspec(align(4096)) unsigned char sim[64u << 20];
#if defined(OP13_RX_POLL)
enum { normal = 4096 - 1,
#else
enum { normal = DP_RXDMA_BUF_RING_SIZE - 1,
#endif
       monitor = 2 * (DP_RXDMA_MON_STATUS_RING_SIZE - 1), total = normal + monitor };
static struct sk_buff packets[total];
static unsigned pos;
void *lx_alloc(size_t size, int zero) {
    if (size != sizeof(struct sk_buff) || !zero || pos >= total) return 0;
    struct sk_buff *s = packets + pos++;
    volatile u8 *p = (volatile u8 *)s;
    for (unsigned i = 0; i < size; ++i) p[i] = 0;
    return s;
}
void lx_free(const void *p) { (void)p; }
static void *buf_alloc(size_t n, uint64_t *bus) { return pw_dma_alloc(&arena, n, bus); }
static void buf_free(size_t n, void *p, uint64_t bus) {
    (void)n; (void)bus; pw_dma_free(&arena, p);
}
static const struct lx_platform api = {.dma_alloc = buf_alloc, .dma_free = buf_free};
const struct lx_platform *lx_plat = &api;

static unsigned trial(int fixed) {
    unsigned bad = 0, min_data = 9999, min_mon = 9999;
    pos = 0;
    if (pw_dma_init(&arena, sim + 4096, 0x180001000ULL, sizeof(sim) - 4096)) return 2;
#ifdef OP13_RX_POLL
    // Include a live 24 MiB reservation and 512 small control allocations.
    // Leave the device enough room to send commands with a full RX ring.
    uint64_t base;
    void *kept = pw_dma_alloc(&arena, 24u << 20, &base);
    static void *control[512];
    if (!kept) return 9;
    for (unsigned i=0;i<512;++i)
        if (!(control[i]=pw_dma_alloc(&arena,160+(i%7)*48,&base))) return 10;
#endif
    for (unsigned i = 0; i < total; ++i) {
        int mon = i >= normal;
        int payload = mon ? RX_MON_STATUS_BUF_SIZE : DP_RX_BUFFER_SIZE;
        unsigned align = mon ? RX_MON_STATUS_BUF_ALIGN : DP_RX_BUFFER_ALIGN_SIZE;
        struct sk_buff *s = dev_alloc_skb(payload + (mon && !fixed ? 0 : align));
        if (!s) return 3;
        unsigned delta = (unsigned)(PTR_ALIGN(s->data, align) - s->data);
        if (delta) {
            if (fixed) skb_reserve(s, delta);
            else skb_pull(s, delta);
        }
        uint64_t addr = pw_dma_bus(&arena, s->data);
        if (!addr || pw_dma_va(&arena,addr,payload) != s->data) return 4;
        if (addr % align || (uintptr_t)s->data % align) ++bad;
        if (s->len || s->tail != s->data || skb_tailroom(s) < (unsigned)payload) return 5;
        if (mon && min_mon > skb_tailroom(s)) min_mon = skb_tailroom(s);
        if (!mon && min_data > skb_tailroom(s)) min_data = skb_tailroom(s);
        if (skb_put(s, payload) != s->data || s->tail > s->end) return 6;
    }
    char line[300]; unsigned written;
    int n = wsprintfA(line, "%s: refill=%u monitor=%u unaligned=%u min_tailroom=%u/%u needed=%u/%u blocks=%u/%u peak=%u alloc_failures=%u\r\n",
          fixed ? "reserve" : "pull", normal, monitor, bad, min_data, min_mon,
          DP_RX_BUFFER_SIZE, (unsigned)RX_MON_STATUS_BUF_SIZE, arena.count,
          PW_DMA_BLOCKS, arena.peak, arena.failures);
    WriteFile(GetStdHandle((unsigned)-11), line, n, &written, 0);
    if (bad != (fixed ? 0u : (unsigned)total) || arena.failures) return 7;
    for (int i = total; i-- > 0; ) kfree_skb(&packets[i]);
#ifdef OP13_RX_POLL
    for (int i=511;i>=0;--i) pw_dma_free(&arena,control[i]);
    pw_dma_free(&arena,kept);
#endif
    if (arena.count != 1 || arena.allocs != arena.frees || arena.in_use) return 8;
    return 0;
}
void entry(void) {
    unsigned err = trial(0);
    ExitProcess(err ? err : trial(1));
}

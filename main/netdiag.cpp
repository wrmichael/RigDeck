// Network memory snapshot, to trace internal DMA-capable RAM held by TCP connections (mobile unit at the
// edge of home Wi-Fi, 2026-12-16/17). lwIP keeps its lists to its own thread, so the snapshot is taken
// there (tcpip_try_callback) into a PSRAM buffer, and logged by the control task on its next round
// (lwIP's thread has a 3 kB stack): the caller (the control task, which also runs TX) never waits.
// One line: the counts, then each TCP connection that holds data.
#include "netdiag.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "lwip/tcpip.h"
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"

static const char* TAG = "netdiag";
static std::atomic<bool> s_pending{false};       // asked, not logged yet
static std::atomic<bool> s_ready{false};         // collected, to be logged
static char s_why[48];
static char* s_out;                              // PSRAM, kOut bytes: the line
static char* s_conn;                             // PSRAM, kConn bytes: its per-connection part
static const size_t kOut = 640, kConn = 480;

static const char* stateName(int s) {
    static const char* const n[] = {"closed", "listen", "syn-sent", "syn-rcvd", "open", "fin-wait-1",
                                    "fin-wait-2", "close-wait", "closing", "last-ack", "time-wait"};
    return s >= 0 && s < (int)(sizeof n / sizeof n[0]) ? n[s] : "?";
}

static unsigned segBytes(const struct tcp_seg* s, unsigned& n) {
    unsigned b = 0;
    for (; s; s = s->next) { b += s->p ? s->p->tot_len : 0; n++; }
    return b;
}

static void collect(void*) {
    char* out = s_conn;                           // in PSRAM: lwIP's thread has a small stack
    const size_t outCap = kConn;
    out[0] = 0;
    size_t len = 0;
    int open = 0, holding = 0, tw = 0, more = 0;
    unsigned totalBytes = 0;
    for (struct tcp_pcb* p = tcp_active_pcbs; p; p = p->next) {
        open++;
        unsigned nUna = 0, nUns = 0, nOo = 0;
        unsigned una = segBytes(p->unacked, nUna), uns = segBytes(p->unsent, nUns), oo = 0;
#if TCP_QUEUE_OOSEQ
        oo = segBytes(p->ooseq, nOo);
#endif
        unsigned refused = p->refused_data ? p->refused_data->tot_len : 0;
        unsigned rxHeld = p->rcv_wnd < TCP_WND ? (unsigned)(TCP_WND - p->rcv_wnd) : 0;   // received, not yet read
        if (!una && !uns && !oo && !refused && !rxHeld && p->state == ESTABLISHED) continue;
        holding++;
        totalBytes += una + uns + oo + refused;
        if (len + 200 > outCap) { more++; continue; }
        const ip4_addr_t* ra = ip_2_ip4(&p->remote_ip);
        len += snprintf(out + len, outCap - len, "%s:%u<-.%u:%u %s", len ? "; " : "", p->local_port,
                        IP_IS_V4(&p->remote_ip) ? ip4_addr4(ra) : 0, p->remote_port, stateName(p->state));
        if (una) len += snprintf(out + len, outCap - len, " unacked %u B/%u", una, nUna);
        if (uns) len += snprintf(out + len, outCap - len, " unsent %u B/%u", uns, nUns);
        if (oo) len += snprintf(out + len, outCap - len, " out-of-order %u B/%u", oo, nOo);
        if (refused) len += snprintf(out + len, outCap - len, " refused %u B", refused);
        if (rxHeld) len += snprintf(out + len, outCap - len, " unread ~%u B", rxHeld);
        if (p->nrtx) len += snprintf(out + len, outCap - len, " resends %u", p->nrtx);
    }
    for (struct tcp_pcb* p = tcp_tw_pcbs; p; p = p->next) tw++;
    snprintf(s_out, kOut, "tcp (%s): %d connections, %d holding %u B in queues, %d closing (time-wait)%s%s%s", s_why,
             open, holding, totalBytes, tw, len ? ": " : "", out, more ? " (more not shown)" : "");
    s_ready = true;
}

void netdiag_tcp_log(const char* why) {
    if (!s_out) s_out = (char*)heap_caps_malloc(kOut, MALLOC_CAP_SPIRAM);
    if (!s_conn) s_conn = (char*)heap_caps_malloc(kConn, MALLOC_CAP_SPIRAM);
    if (!s_out || !s_conn) return;
    if (s_pending.exchange(true)) return;            // the last one has not been logged yet
    strncpy(s_why, why ? why : "", sizeof s_why - 1);
    s_why[sizeof s_why - 1] = 0;
    if (tcpip_try_callback(collect, nullptr) != ERR_OK) s_pending = false;
}

void netdiag_poll() {
    if (!s_ready) return;
    ESP_LOGW(TAG, "%s", s_out);
    s_ready = false;
    s_pending = false;
}
